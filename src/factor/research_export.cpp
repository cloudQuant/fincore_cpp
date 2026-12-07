#include <fincore/factor/research.hpp>
#include "research_detailed_internal.hpp"

#include "research_export_internal.hpp"

#include <fincore/detail/factor_compute.hpp>
#include <fincore/detail/json.hpp>
#include <fincore/factor/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>


namespace fincore {

namespace {

void append_csv_escape(std::string& output, const std::string& text) {
    if (text.find_first_of(",\"\n\r") == std::string::npos) {
        output += text;
        return;
    }
    output.push_back('"');
    for (const char character : text) {
        if (character == '"') {
            output.push_back('"');
        }
        output.push_back(character);
    }
    output.push_back('"');
}

std::string csv_number(const double value) {
    if (!std::isfinite(value)) {
        return {};
    }
    std::string result;
    detail::append_python_float(result, value, "research export");
    return result;
}

std::string json_escape(const std::string& text) {
    std::string escaped;
    for (const char character : text) {
        switch (character) {
            case '"': escaped += "\\\""; break;
            case '\\': escaped += "\\\\"; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default: escaped.push_back(character); break;
        }
    }
    return escaped;
}

void append_row_text(std::string& line,
                     const std::vector<std::string>& cells) {
    std::size_t reserve = cells.size();
    for (const auto& cell : cells) {
        reserve += cell.size() + 3U;
    }
    line.reserve(line.size() + reserve);
    for (std::size_t index = 0; index < cells.size(); ++index) {
        if (index > 0U) {
            line.push_back(',');
        }
        append_csv_escape(line, cells[index]);
    }
    line.push_back('\n');
}

[[maybe_unused]] std::string row_text(const std::vector<std::string>& cells) {
    std::string line;
    append_row_text(line, cells);
    return line;
}

constexpr std::size_t export_buffer_bytes = 1U << 20;

void flush_export_buffer(std::ofstream& stream, std::string& buffer) {
    if (buffer.empty()) {
        return;
    }
    stream.write(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    if (!stream) {
        throw factor_data_error{"could not write research export file"};
    }
    buffer.clear();
}

void finish_output_stream(std::ofstream& stream,
                          const char* write_error_message) {
    stream.flush();
    if (!stream) {
        throw factor_data_error{write_error_message};
    }
    stream.close();
    if (!stream) {
        throw factor_data_error{write_error_message};
    }
}

void validate_matrix_size(const char* name, const std::size_t rows,
                          const std::size_t columns,
                          const std::size_t actual_size) {
    if (columns != 0U &&
        rows > std::numeric_limits<std::size_t>::max() / columns) {
        throw factor_data_error{std::string{"research export "} + name +
                               " dimensions overflow"};
    }
    if (actual_size != rows * columns) {
        throw factor_data_error{std::string{"research export "} + name +
                               " dimensions do not match"};
    }
}

void validate_export_shapes(const research_result& result) {
    const auto label_count = result.information_coefficient.labels.size();
    validate_matrix_size("information coefficient",
                         result.information_coefficient.dates.size(),
                         label_count,
                         result.information_coefficient.values.size());

    const auto& quantile_table = result.quantile_returns;
    if (quantile_table.labels != result.information_coefficient.labels) {
        throw factor_data_error{
            "research export quantile labels do not match IC labels"};
    }
    const auto quantile_count = quantile_table.quantiles.size();
    validate_matrix_size("quantile means", quantile_count, label_count,
                         quantile_table.means.size());
    validate_matrix_size("quantile standard errors", quantile_count,
                         label_count, quantile_table.standard_errors.size());

    const auto validate_series = [](const char* name,
                                    const std::vector<factor_series_result>&
                                        series_collection) {
        for (const auto& series : series_collection) {
            if (series.dates.size() != series.values.size()) {
                throw factor_data_error{std::string{"research export "} +
                                       name +
                                       " dates and values dimensions do not match"};
            }
        }
    };
    validate_series("turnover", result.turnover);
    validate_series("stability", result.stability);
}

void validate_export_manifest(const research_result& result) {
    for (const std::string_view reserved_key : {"status", "exports"}) {
        if (result.manifest.contains(std::string{reserved_key})) {
            throw factor_data_error{
                "research export manifest contains reserved key: " +
                std::string{reserved_key}};
        }
    }
}

class created_directory_guard {
public:
    explicit created_directory_guard(std::filesystem::path path)
        : path_(std::move(path)) {}

    created_directory_guard(const created_directory_guard&) = delete;
    created_directory_guard& operator=(const created_directory_guard&) = delete;

    ~created_directory_guard() {
        if (active_) {
            std::error_code ignored;
            std::filesystem::remove_all(path_, ignored);
        }
    }

    void arm() noexcept { active_ = true; }
    void release() noexcept { active_ = false; }

private:
    std::filesystem::path path_;
    bool active_{false};
};

void write_table_rows_impl(const std::filesystem::path& path,
                           const std::vector<std::string>& header,
                           const std::vector<std::vector<std::string>>& rows) {
    std::ofstream stream(path, std::ios::binary);
    if (!stream) {
        throw factor_data_error{"could not create research export file"};
    }
    std::string buffer;
    buffer.reserve(export_buffer_bytes + 65536U);
    append_row_text(buffer, header);
    for (const auto& row : rows) {
        append_row_text(buffer, row);
        if (buffer.size() >= export_buffer_bytes) {
            flush_export_buffer(stream, buffer);
        }
    }
    flush_export_buffer(stream, buffer);
    finish_output_stream(stream, "could not write research export file");
}

using research_export_detail::row_emitter;
using research_export_detail::table_generator;

void write_table(const std::filesystem::path& path,
                 const std::vector<std::string>& header,
                 const table_generator& generate) {
    std::ofstream stream(path, std::ios::binary);
    if (!stream) {
        throw factor_data_error{"could not create research export file"};
    }
    std::string buffer;
    buffer.reserve(export_buffer_bytes + 65536U);
    append_row_text(buffer, header);
    generate([&stream, &buffer](const std::vector<std::string>& row) {
        append_row_text(buffer, row);
        if (buffer.size() >= export_buffer_bytes) {
            flush_export_buffer(stream, buffer);
        }
    });
    flush_export_buffer(stream, buffer);
    finish_output_stream(stream, "could not write research export file");
}

}  // namespace

namespace research_export_detail {

void write_table_rows(
    const std::filesystem::path& path,
    const std::vector<std::string>& header,
    const std::vector<std::vector<std::string>>& rows) {
    write_table_rows_impl(path, header, rows);
}

}  // namespace research_export_detail


research_export_result research_export_detail::
    export_factor_research_with_writer(
    const research_result& result, const std::string& directory,
    const bool charts,
    const research_export_detail::table_writer& writer) {
    if (charts) {
        throw factor_data_error{
            "chart export requires a raster renderer that is not available "
            "natively"};
    }
    if (directory.empty()) {
        throw factor_data_error{"research export directory must not be empty"};
    }
    if (directory.find('\0') != std::string::npos) {
        throw factor_data_error{
            "research export directory must not contain a null byte"};
    }
    validate_export_shapes(result);
    validate_export_manifest(result);
    if (!writer) {
        throw factor_data_error{"research export writer must not be empty"};
    }

    const std::filesystem::path target{directory};
    created_directory_guard cleanup{target};
    std::error_code error;
    const auto parent = target.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, error);
        if (error) {
            throw factor_data_error{
                "could not create research export directory"};
        }
    }
    error.clear();
    const bool created = std::filesystem::create_directory(target, error);
    if (created) {
        cleanup.arm();
    }
    if (error) {
        throw factor_data_error{"could not create research export directory"};
    }
    if (!created) {
        throw factor_data_error{
            "evaluation export already exists and will not be overwritten"};
    }

    research_export_result exported;
    exported.directory = directory;
    const auto labels = result.information_coefficient.labels;

    std::unordered_map<timestamp, std::string> timestamp_text;
    timestamp_text.reserve(result.information_coefficient.dates.size());
    const auto format_date =
        [&timestamp_text](const timestamp value) -> const std::string& {
        auto [entry, inserted] = timestamp_text.try_emplace(value);
        if (inserted) {
            entry->second = detail::format_timestamp(value);
        }
        return entry->second;
    };

    std::vector<std::string> ic_header{"date"};
    ic_header.insert(ic_header.end(), labels.begin(), labels.end());
    writer(target / "ic.csv", ic_header, [&](const row_emitter& emit) {
        for (std::size_t date = 0;
             date < result.information_coefficient.dates.size(); ++date) {
            std::vector<std::string> row{
                format_date(result.information_coefficient.dates[date])};
            for (std::size_t label = 0; label < labels.size(); ++label) {
                row.push_back(csv_number(
                    result.information_coefficient.values
                        [date * labels.size() + label]));
            }
            emit(row);
        }
    });
    exported.files.push_back("ic.csv");

    writer(target / "ic_summary.csv", {"label", "mean_ic"},
           [&](const row_emitter& emit) {
        for (std::size_t label = 0; label < labels.size(); ++label) {
            emit({labels[label],
                  csv_number(label < result.information_coefficient_summary.means.size()
                                 ? result.information_coefficient_summary.means[label]
                                 : std::nan(""))});
        }
    });
    exported.files.push_back("ic_summary.csv");

    const std::size_t quantiles = result.quantile_returns.quantiles.size();
    writer(target / "quantile_returns.csv",
           {"quantile", "label", "mean", "standard_error"},
           [&](const row_emitter& emit) {
        for (std::size_t quantile = 0; quantile < quantiles; ++quantile) {
            for (std::size_t label = 0; label < labels.size(); ++label) {
                emit({std::to_string(
                          result.quantile_returns.quantiles[quantile]),
                      labels[label],
                      csv_number(result.quantile_returns.means
                                     [quantile * labels.size() + label]),
                      csv_number(result.quantile_returns.standard_errors
                                     [quantile * labels.size() + label])});
            }
        }
    });
    exported.files.push_back("quantile_returns.csv");

    writer(target / "turnover.csv", {"quantile", "date", "value"},
           [&](const row_emitter& emit) {
        for (std::size_t index = 0; index < result.turnover.size(); ++index) {
            const std::string quantile =
                index < quantiles
                    ? std::to_string(result.quantile_returns.quantiles[index])
                    : std::to_string(index + 1U);
            const auto& series = result.turnover[index];
            for (std::size_t date = 0; date < series.dates.size(); ++date) {
                emit({quantile, format_date(series.dates[date]),
                      csv_number(series.values[date])});
            }
        }
    });
    exported.files.push_back("turnover.csv");

    writer(target / "stability.csv", {"lag", "date", "value"},
           [&](const row_emitter& emit) {
        for (std::size_t index = 0; index < result.stability.size(); ++index) {
            const std::string lag =
                index < result.stability_lags.size()
                    ? std::to_string(result.stability_lags[index])
                    : std::to_string(index + 1U);
            const auto& series = result.stability[index];
            for (std::size_t date = 0; date < series.dates.size(); ++date) {
                emit({lag, format_date(series.dates[date]),
                      csv_number(series.values[date])});
            }
        }
    });
    exported.files.push_back("stability.csv");

    writer(target / "spreads.csv", {"label", "spread"},
           [&](const row_emitter& emit) {
        for (std::size_t label = 0; label < labels.size(); ++label) {
            emit({labels[label],
                  csv_number(label < result.spread.size()
                                 ? result.spread[label]
                                 : std::nan(""))});
        }
    });
    exported.files.push_back("spreads.csv");

    writer(target / "coverage.csv", {"label", "count"},
           [&](const row_emitter& emit) {
        for (std::size_t label = 0; label < labels.size(); ++label) {
            emit({labels[label],
                  label < result.coverage.size()
                      ? std::to_string(result.coverage[label])
                      : std::string{}});
        }
    });
    exported.files.push_back("coverage.csv");

    writer(target / "labels.csv", {"date", "asset", "period", "value"},
           [&](const row_emitter& emit) {
        for (const auto& row : result.labels) {
            emit({format_date(row.date), row.asset, row.period,
                  csv_number(row.value)});
        }
    });
    exported.files.push_back("labels.csv");

    writer(target / "signals.csv",
           {"date", "asset", "factor", "direction", "value",
            "processed_value", "preprocess", "group"},
           [&](const row_emitter& emit) {
        for (const auto& row : result.signals) {
            emit({format_date(row.date), row.asset, row.factor,
                  std::to_string(row.direction), csv_number(row.value),
                  csv_number(row.processed_value), row.preprocess, row.group});
        }
    });
    exported.files.push_back("signals.csv");

    writer(target / "diagnostics.csv", {"index", "message"},
           [&](const row_emitter& emit) {
        for (std::size_t index = 0; index < result.diagnostics.size();
             ++index) {
            emit({std::to_string(index + 1U), result.diagnostics[index]});
        }
    });
    exported.files.push_back("diagnostics.csv");

    std::ostringstream manifest;
    manifest << "{\n  \"status\": \"" << json_escape(result.status)
             << "\",\n  \"exports\": [";
    for (std::size_t index = 0; index < exported.files.size(); ++index) {
        if (index > 0U) {
            manifest << ", ";
        }
        manifest << '\"' << json_escape(exported.files[index]) << '\"';
    }
    manifest << "]";
    for (const auto& [key, value] : result.manifest) {
        manifest << ",\n  \"" << json_escape(key) << "\": \""
                 << json_escape(value) << '\"';
    }
    manifest << "\n}\n";
    {
        std::ofstream stream(target / "manifest.json", std::ios::binary);
        if (!stream) {
            throw factor_data_error{"could not create research manifest"};
        }
        stream << manifest.str();
        finish_output_stream(stream, "could not write research manifest");
    }
    exported.files.push_back("manifest.json");
    cleanup.release();
    return exported;
}

research_export_result export_factor_research(
    const research_result& result, const std::string& directory,
    const bool charts) {
    return research_export_detail::export_factor_research_with_writer(
        result, directory, charts, write_table);
}



}  // namespace fincore
