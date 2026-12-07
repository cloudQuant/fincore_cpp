#include <fincore/report/xlsx.hpp>

#include <fincore/detail/json.hpp>
#include <fincore/error.hpp>

#include <array>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fincore {
namespace {

struct xlsx_cell {
    enum class kind { missing, number, text, boolean };
    kind type = kind::missing;
    double number = 0.0;
    bool boolean = false;
    std::string text;
};

struct sheet_definition {
    std::string name;
    std::vector<std::vector<xlsx_cell>> rows;
};

std::string sanitize_excel_text(std::string value) {
    if (value.empty()) {
        return value;
    }
    const auto is_trigger = [](const char ch) noexcept {
        return ch == '=' || ch == '+' || ch == '-' || ch == '@' ||
               ch == '|' || ch == '\t' || ch == '\r' || ch == '\n' ||
               ch == '\v' || ch == '\f';
    };
    if (is_trigger(value.front())) {
        value.insert(value.begin(), '\'');
        return value;
    }
    std::size_t first_non_ws = 0U;
    while (first_non_ws < value.size()) {
        const char ch = value[first_non_ws];
        if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r' &&
            ch != '\v' && ch != '\f') {
            break;
        }
        ++first_non_ws;
    }
    if (first_non_ws < value.size()) {
        const char ch = value[first_non_ws];
        if (ch == '=' || ch == '+' || ch == '-' || ch == '@' || ch == '|') {
            value.insert(value.begin(), '\'');
        }
    }
    return value;
}

xlsx_cell text_cell(std::string value) {
    xlsx_cell cell;
    cell.type = xlsx_cell::kind::text;
    cell.text = sanitize_excel_text(std::move(value));
    return cell;
}

xlsx_cell number_cell(const double value) {
    xlsx_cell cell;
    cell.type = xlsx_cell::kind::number;
    cell.number = value;
    return cell;
}

xlsx_cell boolean_cell(const bool value) {
    xlsx_cell cell;
    cell.type = xlsx_cell::kind::boolean;
    cell.boolean = value;
    return cell;
}

// Two different substitutions keep the output well-formed: a malformed byte
// sequence is replaced one byte at a time, because the decoder cannot know how far
// a valid character was meant to extend, while a correctly encoded code point that
// XML 1.0 does not allow is replaced as a whole unit. The apostrophe is escaped as
// &apos; here, where the HTML builder uses the numeric form the Python reference
// emits.
std::string escape_xml(const std::string_view text) {
    std::string output;
    output.reserve(text.size());
    for (std::size_t index = 0; index < text.size();) {
        const auto first = static_cast<unsigned char>(text[index]);
        std::size_t length = 0U;
        std::uint32_t codepoint = 0U;
        if (first < 0x80U) {
            length = 1U;
            codepoint = first;
        } else if (first >= 0xC2U && first <= 0xDFU) {
            length = 2U;
            codepoint = first & 0x1FU;
        } else if (first >= 0xE0U && first <= 0xEFU) {
            length = 3U;
            codepoint = first & 0x0FU;
        } else if (first >= 0xF0U && first <= 0xF4U) {
            length = 4U;
            codepoint = first & 0x07U;
        }

        bool valid_sequence = length != 0U && length <= text.size() - index;
        for (std::size_t offset = 1U; valid_sequence && offset < length;
             ++offset) {
            const auto continuation =
                static_cast<unsigned char>(text[index + offset]);
            valid_sequence = continuation >= 0x80U && continuation <= 0xBFU;
            if (valid_sequence) {
                codepoint = (codepoint << 6U) | (continuation & 0x3FU);
            }
        }
        if ((length == 3U && codepoint < 0x800U) ||
            (length == 4U && codepoint < 0x10000U) ||
            (codepoint >= 0xD800U && codepoint <= 0xDFFFU) ||
            codepoint > 0x10FFFFU) {
            valid_sequence = false;
        }
        if (!valid_sequence) {
            output.push_back(' ');
            ++index;
            continue;
        }

        // Keep emitted text valid UTF-8 and within XML 1.0's character set.
        const bool valid_xml_character =
            codepoint == 0x9U || codepoint == 0xAU || codepoint == 0xDU ||
            (codepoint >= 0x20U && codepoint <= 0xD7FFU) ||
            (codepoint >= 0xE000U && codepoint <= 0xFFFDU) ||
            (codepoint >= 0x10000U && codepoint <= 0x10FFFFU);
        if (!valid_xml_character) {
            output.push_back(' ');
            index += length;
            continue;
        }

        switch (codepoint) {
            case '&':
                output += "&amp;";
                break;
            case '<':
                output += "&lt;";
                break;
            case '>':
                output += "&gt;";
                break;
            case '"':
                output += "&quot;";
                break;
            case '\'':
                output += "&apos;";
                break;
            default:
                if (codepoint < 0x80U) {
                    output.push_back(static_cast<char>(codepoint));
                } else {
                    output.append(text.substr(index, length));
                }
                break;
        }
        index += length;
    }
    return output;
}

// Bijective base twenty-six, which is why the quotient is reduced by one after
// dividing: without it the sequence would run A..Z then BA instead of AA, and
// there is no zero digit to represent an empty column.
std::string column_name(std::size_t index) {
    std::string name;
    do {
        name.insert(name.begin(), static_cast<char>('A' + index % 26U));
        if (index < 26U) {
            break;
        }
        index = index / 26U - 1U;
    } while (true);
    return name;
}

std::string sheet_xml(const sheet_definition& sheet) {
    std::string xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<worksheet xmlns=\"http://schemas.openxmlformats.org/"
        "spreadsheetml/2006/main\"><sheetData>";
    for (std::size_t row = 0; row < sheet.rows.size(); ++row) {
        xml += "<row r=\"" + std::to_string(row + 1U) + "\">";
        for (std::size_t column = 0; column < sheet.rows[row].size();
             ++column) {
            const auto& cell = sheet.rows[row][column];
            if (cell.type == xlsx_cell::kind::missing) {
                continue;
            }
            const std::string reference =
                column_name(column) + std::to_string(row + 1U);
            switch (cell.type) {
                case xlsx_cell::kind::number:
                    xml += "<c r=\"" + reference + "\"><v>" +
                           detail::python_float(cell.number, "xlsx cell") +
                           "</v></c>";
                    break;
                case xlsx_cell::kind::text:
                    xml += "<c r=\"" + reference +
                           "\" t=\"inlineStr\"><is><t xml:space=\"preserve\">" +
                           escape_xml(cell.text) + "</t></is></c>";
                    break;
                case xlsx_cell::kind::boolean:
                    xml += "<c r=\"" + reference + "\" t=\"b\"><v>" +
                           (cell.boolean ? "1" : "0") + "</v></c>";
                    break;
                case xlsx_cell::kind::missing:
                    break;
            }
        }
        xml += "</row>";
    }
    xml += "</sheetData></worksheet>";
    return xml;
}

std::uint32_t crc32_of(const std::string& data) {
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> values{};
        for (std::uint32_t index = 0; index < 256U; ++index) {
            std::uint32_t value = index;
            for (int bit = 0; bit < 8; ++bit) {
                value = (value & 1U) != 0U ? (value >> 1U) ^ 0xEDB88320U
                                           : value >> 1U;
            }
            values[index] = value;
        }
        return values;
    }();
    std::uint32_t crc = 0xFFFFFFFFU;
    for (const char raw_ch : data) {
        const auto character = static_cast<unsigned char>(raw_ch);
        crc = table[(crc ^ character) & 0xFFU] ^ (crc >> 8U);
    }
    return crc ^ 0xFFFFFFFFU;
}

void put_u16(std::string& output, const std::uint16_t value) {
    output.push_back(static_cast<char>(value & 0xFFU));
    output.push_back(static_cast<char>((value >> 8U) & 0xFFU));
}

void put_u32(std::string& output, const std::uint32_t value) {
    output.push_back(static_cast<char>(value & 0xFFU));
    output.push_back(static_cast<char>((value >> 8U) & 0xFFU));
    output.push_back(static_cast<char>((value >> 16U) & 0xFFU));
    output.push_back(static_cast<char>((value >> 24U) & 0xFFU));
}

std::string build_zip(
    const std::vector<std::pair<std::string, std::string>>& entries) {
    if (entries.size() > std::numeric_limits<std::uint16_t>::max()) {
        throw input_error{"xlsx archive exceeds ZIP32 entry count limit"};
    }
    std::string output;
    std::string central;
    for (const auto& entry : entries) {
        if (entry.first.size() > std::numeric_limits<std::uint16_t>::max() ||
            entry.second.size() > std::numeric_limits<std::uint32_t>::max() ||
            output.size() > std::numeric_limits<std::uint32_t>::max()) {
            throw input_error{"xlsx archive exceeds ZIP32 size limit"};
        }
        const std::uint32_t crc = crc32_of(entry.second);
        const std::uint32_t size =
            static_cast<std::uint32_t>(entry.second.size());
        const std::uint32_t offset =
            static_cast<std::uint32_t>(output.size());
        put_u32(output, 0x04034b50U);
        put_u16(output, 20U);
        put_u16(output, 0x0800U);
        put_u16(output, 0U);
        put_u16(output, 0U);
        put_u16(output, 0x0021U);
        put_u32(output, crc);
        put_u32(output, size);
        put_u32(output, size);
        put_u16(output, static_cast<std::uint16_t>(entry.first.size()));
        put_u16(output, 0U);
        output += entry.first;
        output += entry.second;

        put_u32(central, 0x02014b50U);
        put_u16(central, 20U);
        put_u16(central, 20U);
        put_u16(central, 0x0800U);
        put_u16(central, 0U);
        put_u16(central, 0U);
        put_u16(central, 0x0021U);
        put_u32(central, crc);
        put_u32(central, size);
        put_u32(central, size);
        put_u16(central, static_cast<std::uint16_t>(entry.first.size()));
        put_u16(central, 0U);
        put_u16(central, 0U);
        put_u16(central, 0U);
        put_u16(central, 0U);
        put_u32(central, 0U);
        put_u32(central, offset);
        central += entry.first;
    }
    if (output.size() > std::numeric_limits<std::uint32_t>::max() ||
        central.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw input_error{"xlsx archive exceeds ZIP32 central directory limit"};
    }
    const std::uint32_t central_offset =
        static_cast<std::uint32_t>(output.size());
    output += central;
    put_u32(output, 0x06054b50U);
    put_u16(output, 0U);
    put_u16(output, 0U);
    put_u16(output, static_cast<std::uint16_t>(entries.size()));
    put_u16(output, static_cast<std::uint16_t>(entries.size()));
    put_u32(output, static_cast<std::uint32_t>(central.size()));
    put_u32(output, central_offset);
    put_u16(output, 0U);
    return output;
}

void trim_apostrophes(std::string& value) {
    std::size_t start = 0U;
    while (start < value.size() && value[start] == '\'') {
        ++start;
    }
    std::size_t end = value.size();
    while (end > start && value[end - 1U] == '\'') {
        --end;
    }
    if (start != 0U || end != value.size()) {
        value = value.substr(start, end - start);
    }
}

std::string clean_sheet_base(const std::string_view raw,
                             const std::string_view fallback) {
    std::string cleaned;
    cleaned.reserve(raw.size());
    for (std::size_t index = 0U; index < raw.size();) {
        const auto first = static_cast<unsigned char>(raw[index]);
        std::size_t length = 0U;
        std::uint32_t codepoint = 0U;
        if (first < 0x80U) {
            length = 1U;
            codepoint = first;
        } else if (first >= 0xC2U && first <= 0xDFU) {
            length = 2U;
            codepoint = first & 0x1FU;
        } else if (first >= 0xE0U && first <= 0xEFU) {
            length = 3U;
            codepoint = first & 0x0FU;
        } else if (first >= 0xF0U && first <= 0xF4U) {
            length = 4U;
            codepoint = first & 0x07U;
        }
        bool valid_sequence = length != 0U && length <= raw.size() - index;
        for (std::size_t offset = 1U; valid_sequence && offset < length;
             ++offset) {
            const auto continuation =
                static_cast<unsigned char>(raw[index + offset]);
            valid_sequence = continuation >= 0x80U && continuation <= 0xBFU;
            if (valid_sequence) {
                codepoint = (codepoint << 6U) | (continuation & 0x3FU);
            }
        }
        if ((length == 3U && codepoint < 0x800U) ||
            (length == 4U && codepoint < 0x10000U) ||
            (codepoint >= 0xD800U && codepoint <= 0xDFFFU) ||
            codepoint > 0x10FFFFU) {
            valid_sequence = false;
        }
        if (!valid_sequence) {
            cleaned.push_back('_');
            ++index;
            continue;
        }
        if (codepoint < 0x20U || codepoint == '[' || codepoint == ']' ||
            codepoint == ':' || codepoint == '*' || codepoint == '?' ||
            codepoint == '/' || codepoint == '\\') {
            cleaned.push_back('_');
        } else {
            cleaned.append(raw.substr(index, length));
        }
        index += length;
    }
    trim_apostrophes(cleaned);
    return cleaned.empty() ? std::string{fallback} : cleaned;
}

std::string truncate_utf8_sheet_units(const std::string_view valid_utf8,
                                      const std::size_t max_utf16_units) {
    std::string truncated;
    truncated.reserve(valid_utf8.size());
    std::size_t used_units = 0U;
    for (std::size_t index = 0U; index < valid_utf8.size();) {
        const auto first = static_cast<unsigned char>(valid_utf8[index]);
        const std::size_t byte_len =
            first < 0x80U ? 1U : (first < 0xE0U ? 2U : (first < 0xF0U ? 3U : 4U));
        const std::size_t utf16_units = byte_len == 4U ? 2U : 1U;
        if (used_units + utf16_units > max_utf16_units ||
            index + byte_len > valid_utf8.size()) {
            break;
        }
        truncated.append(valid_utf8.substr(index, byte_len));
        used_units += utf16_units;
        index += byte_len;
    }
    while (!truncated.empty() && truncated.back() == '\'') {
        truncated.pop_back();
    }
    return truncated;
}

std::string fold_sheet_name(const std::string_view name) {
    std::string folded;
    folded.reserve(name.size());
    for (const char raw_ch : name) {
        const auto ch = static_cast<unsigned char>(raw_ch);
        folded.push_back((ch >= 'A' && ch <= 'Z')
                             ? static_cast<char>(ch - 'A' + 'a')
                             : static_cast<char>(ch));
    }
    return folded;
}

std::string sanitize_sheet_name(const std::string_view raw,
                                const std::string_view fallback = "sheet") {
    const std::string cleaned = clean_sheet_base(raw, fallback);
    std::string candidate = truncate_utf8_sheet_units(cleaned, 31U);
    return candidate.empty() ? std::string{fallback} : candidate;
}

std::string deduplicate_sheet_name(const std::string_view raw,
                                   std::set<std::string>& used_folded) {
    const std::string cleaned = clean_sheet_base(raw, "sheet");
    std::string candidate = truncate_utf8_sheet_units(cleaned, 31U);
    if (candidate.empty()) {
        candidate = "sheet";
    }
    if (used_folded.insert(fold_sheet_name(candidate)).second) {
        return candidate;
    }
    for (std::size_t suffix_index = 2U;; ++suffix_index) {
        const std::string suffix = "_" + std::to_string(suffix_index);
        const std::size_t prefix_budget =
            suffix.size() < 31U ? 31U - suffix.size() : 0U;
        std::string deduped =
            truncate_utf8_sheet_units(cleaned, prefix_budget) + suffix;
        if (deduped.size() > 31U && prefix_budget == 0U) {
            deduped.erase(0U, deduped.size() - 31U);
        }
        if (used_folded.insert(fold_sheet_name(deduped)).second) {
            return deduped;
        }
    }
}

std::vector<sheet_definition> build_sheets(
    const report_document& document, const xlsx_render_options& options) {
    std::vector<sheet_definition> sheets;
    std::set<std::string> used_names;
    for (const auto& section : document.sections) {
        sheet_definition sheet;
        sheet.name =
            deduplicate_sheet_name(options.sheet_prefix + section.key, used_names);

        sheet.rows.push_back({text_cell("metric"), text_cell("label"),
                              text_cell("value"), text_cell("unit")});
        for (const auto& metric : section.metrics) {
            std::vector<xlsx_cell> row{
                text_cell(metric.key), text_cell(metric.label)};
            if (metric.number.has_value()) {
                row.push_back(number_cell(*metric.number));
            } else if (metric.boolean.has_value()) {
                row.push_back(boolean_cell(*metric.boolean));
            } else if (metric.text.has_value()) {
                row.push_back(text_cell(*metric.text));
            } else {
                row.push_back({});
            }
            row.push_back(text_cell(metric.unit));
            sheet.rows.push_back(std::move(row));
        }
        sheet.rows.push_back({});
        for (const auto& table : section.tables) {
            sheet.rows.push_back(
                {text_cell(table.key), text_cell(table.title)});
            std::vector<xlsx_cell> header;
            header.reserve(table.columns.size());
            for (const auto& column : table.columns) {
                header.push_back(text_cell(column));
            }
            sheet.rows.push_back(std::move(header));
            for (const auto& table_row : table.rows) {
                if (table_row.size() != table.columns.size()) {
                    throw input_error{
                        "report table rows must match the column count"};
                }
                std::vector<xlsx_cell> row;
                row.reserve(table_row.size());
                for (const auto& cell : table_row) {
                    switch (cell.type) {
                        case report_cell::kind::missing:
                            row.push_back({});
                            break;
                        case report_cell::kind::number:
                            row.push_back(number_cell(cell.number));
                            break;
                        case report_cell::kind::text:
                            row.push_back(text_cell(cell.text));
                            break;
                        case report_cell::kind::boolean:
                            row.push_back(boolean_cell(cell.boolean));
                            break;
                    }
                }
                sheet.rows.push_back(std::move(row));
            }
            sheet.rows.push_back({});
        }
        for (const auto& series : section.series) {
            if (series.x.size() != series.y.size()) {
                throw input_error{
                    "report series x and y must have equal lengths"};
            }
            sheet.rows.push_back(
                {text_cell(series.key), text_cell(series.title)});
            sheet.rows.push_back(
                {text_cell(series.x_label), text_cell(series.y_label)});
            for (std::size_t index = 0; index < series.x.size(); ++index) {
                sheet.rows.push_back({number_cell(series.x[index]),
                                      number_cell(series.y[index])});
            }
            sheet.rows.push_back({});
        }
        sheets.push_back(std::move(sheet));
    }
    if (sheets.empty()) {
        sheets.push_back({sanitize_sheet_name(
                              options.sheet_prefix.empty()
                                  ? "report"
                                  : options.sheet_prefix,
                              "report"),
                          {}});
    }
    return sheets;
}

}  // namespace

std::string render_xlsx(const report_document& document,
                        const xlsx_render_options& options) {
    const auto sheets = build_sheets(document, options);
    std::vector<std::pair<std::string, std::string>> entries;

    std::string content_types =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/"
        "content-types\"><Default Extension=\"rels\" ContentType=\"application/"
        "vnd.openxmlformats-package.relationships+xml\"/><Default "
        "Extension=\"xml\" ContentType=\"application/xml\"/><Override "
        "PartName=\"/xl/workbook.xml\" ContentType=\"application/"
        "vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
        "<Override PartName=\"/xl/styles.xml\" ContentType=\"application/"
        "vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>";
    for (std::size_t index = 0; index < sheets.size(); ++index) {
        content_types +=
            "<Override PartName=\"/xl/worksheets/sheet" +
            std::to_string(index + 1U) +
            ".xml\" ContentType=\"application/vnd.openxmlformats-"
            "officedocument.spreadsheetml.worksheet+xml\"/>";
    }
    content_types += "</Types>";
    entries.emplace_back("[Content_Types].xml", std::move(content_types));

    entries.emplace_back(
        "_rels/.rels",
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/"
        "2006/relationships\"><Relationship Id=\"rId1\" "
        "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/"
        "relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
        "</Relationships>");

    std::string workbook =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/"
        "2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/"
        "officeDocument/2006/relationships\"><sheets>";
    for (std::size_t index = 0; index < sheets.size(); ++index) {
        workbook += "<sheet name=\"" + escape_xml(sheets[index].name) +
                    "\" sheetId=\"" + std::to_string(index + 1U) +
                    "\" r:id=\"rId" + std::to_string(index + 1U) + "\"/>";
    }
    workbook += "</sheets></workbook>";
    entries.emplace_back("xl/workbook.xml", std::move(workbook));

    std::string workbook_rels =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/"
        "2006/relationships\">";
    for (std::size_t index = 0; index < sheets.size(); ++index) {
        workbook_rels +=
            "<Relationship Id=\"rId" + std::to_string(index + 1U) +
            "\" Type=\"http://schemas.openxmlformats.org/officeDocument/"
            "2006/relationships/worksheet\" Target=\"worksheets/sheet" +
            std::to_string(index + 1U) + ".xml\"/>";
    }
    workbook_rels +=
        "<Relationship Id=\"rId" + std::to_string(sheets.size() + 1U) +
        "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/"
        "relationships/styles\" Target=\"styles.xml\"/></Relationships>";
    entries.emplace_back("xl/_rels/workbook.xml.rels",
                         std::move(workbook_rels));

    entries.emplace_back(
        "xl/styles.xml",
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/"
        "2006/main\"><fonts count=\"1\"><font><sz val=\"11\"/><name "
        "val=\"Calibri\"/></font></fonts><fills count=\"1\"><fill>"
        "<patternFill patternType=\"none\"/></fill></fills><borders "
        "count=\"1\"><border/></borders><cellStyleXfs count=\"1\"><xf "
        "numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs>"
        "<cellXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" "
        "borderId=\"0\" xfId=\"0\"/></cellXfs><cellStyles count=\"1\">"
        "<cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/>"
        "</cellStyles></styleSheet>");

    for (std::size_t index = 0; index < sheets.size(); ++index) {
        entries.emplace_back("xl/worksheets/sheet" +
                                 std::to_string(index + 1U) + ".xml",
                             sheet_xml(sheets[index]));
    }
    return build_zip(entries);
}

}  // namespace fincore
