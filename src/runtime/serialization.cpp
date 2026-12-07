#include "serialization_internal.hpp"

namespace fincore::runtime_serial_internal {

void validate_utf8(const std::string_view value) {
  for (std::size_t offset = 0U; offset < value.size();) {
    const auto lead = static_cast<unsigned char>(value[offset]);
    if (lead < 0x80U) {
      ++offset;
      continue;
    }
    std::size_t length = 0U;
    std::uint32_t code_point = 0U;
    if ((lead & 0xE0U) == 0xC0U) {
      length = 2U;
      code_point = lead & 0x1FU;
      if (code_point < 2U) {
        throw input_error{"runtime result text must be valid UTF-8"};
      }
    } else if ((lead & 0xF0U) == 0xE0U) {
      length = 3U;
      code_point = lead & 0x0FU;
    } else if ((lead & 0xF8U) == 0xF0U) {
      length = 4U;
      code_point = lead & 0x07U;
      if (code_point > 4U) {
        throw input_error{"runtime result text must be valid UTF-8"};
      }
    } else {
      throw input_error{"runtime result text must be valid UTF-8"};
    }
    if (offset + length > value.size()) {
      throw input_error{"runtime result text must be valid UTF-8"};
    }
    for (std::size_t index = 1U; index < length; ++index) {
      const auto continuation =
          static_cast<unsigned char>(value[offset + index]);
      if ((continuation & 0xC0U) != 0x80U) {
        throw input_error{"runtime result text must be valid UTF-8"};
      }
      code_point = (code_point << 6U) | (continuation & 0x3FU);
    }
    if ((length == 3U && code_point < 0x800U) ||
        (length == 4U && code_point < 0x10000U) ||
        (code_point >= 0xD800U && code_point <= 0xDFFFU) ||
        code_point > 0x10FFFFU) {
      throw input_error{"runtime result text must be valid UTF-8"};
    }
    offset += length;
  }
}

void append_utf8(std::string &output, const std::uint32_t code_point) {
  if (code_point <= 0x7FU) {
    output.push_back(static_cast<char>(code_point));
  } else if (code_point <= 0x7FFU) {
    output.push_back(static_cast<char>(0xC0U | (code_point >> 6U)));
    output.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
  } else if (code_point <= 0xFFFFU) {
    output.push_back(static_cast<char>(0xE0U | (code_point >> 12U)));
    output.push_back(static_cast<char>(0x80U | ((code_point >> 6U) & 0x3FU)));
    output.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
  } else if (code_point <= 0x10FFFFU) {
    output.push_back(static_cast<char>(0xF0U | (code_point >> 18U)));
    output.push_back(static_cast<char>(0x80U | ((code_point >> 12U) & 0x3FU)));
    output.push_back(static_cast<char>(0x80U | ((code_point >> 6U) & 0x3FU)));
    output.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
  } else {
    invalid_json("Unicode escape is out of range");
  }
}

class json_parser {
public:
  explicit json_parser(const std::string_view input) : input_(input) {}

  json_value parse() {
    skip_space();
    auto value = parse_value(0U);
    skip_space();
    if (position_ != input_.size()) {
      invalid_json("trailing characters");
    }
    return value;
  }

private:
  static constexpr std::size_t maximum_depth = 128U;

  void skip_space() {
    while (position_ < input_.size()) {
      const char character = input_[position_];
      if (character != ' ' && character != '\t' && character != '\n' &&
          character != '\r') {
        break;
      }
      ++position_;
    }
  }

  bool consume(const char character) {
    if (position_ < input_.size() && input_[position_] == character) {
      ++position_;
      return true;
    }
    return false;
  }

  void require(const char character) {
    if (!consume(character)) {
      invalid_json("unexpected token");
    }
  }

  json_value parse_value(const std::size_t depth) {
    if (depth > maximum_depth || position_ >= input_.size()) {
      invalid_json("unexpected end or excessive nesting");
    }
    switch (input_[position_]) {
    case 'n':
      parse_literal("null");
      return null_value();
    case 't':
      parse_literal("true");
      return bool_value(true);
    case 'f':
      parse_literal("false");
      return bool_value(false);
    case '"':
      return string_value(parse_string());
    case '[':
      return parse_array(depth + 1U);
    case '{':
      return parse_object(depth + 1U);
    default:
      if (input_[position_] == '-' ||
          (input_[position_] >= '0' && input_[position_] <= '9')) {
        return parse_number();
      }
      invalid_json("unexpected token");
    }
  }

  void parse_literal(const std::string_view literal) {
    if (input_.substr(position_, literal.size()) != literal) {
      invalid_json("invalid literal");
    }
    position_ += literal.size();
  }

  std::uint16_t parse_hex_quad() {
    if (input_.size() - position_ < 4U) {
      invalid_json("incomplete Unicode escape");
    }
    std::uint16_t result = 0U;
    for (std::size_t index = 0U; index < 4U; ++index) {
      const char character = input_[position_++];
      unsigned digit = 0U;
      if (character >= '0' && character <= '9') {
        digit = static_cast<unsigned>(character - '0');
      } else if (character >= 'a' && character <= 'f') {
        digit = static_cast<unsigned>(character - 'a' + 10);
      } else if (character >= 'A' && character <= 'F') {
        digit = static_cast<unsigned>(character - 'A' + 10);
      } else {
        invalid_json("invalid Unicode escape");
      }
      result = static_cast<std::uint16_t>(
          (static_cast<unsigned int>(result) << 4U) |
          static_cast<unsigned int>(digit));
    }
    return result;
  }

  std::string parse_string() {
    require('"');
    std::string result;
    while (position_ < input_.size()) {
      const auto character = static_cast<unsigned char>(input_[position_++]);
      if (character == '"') {
        validate_utf8(result);
        return result;
      }
      if (character < 0x20U) {
        invalid_json("unescaped control character");
      }
      if (character != '\\') {
        result.push_back(static_cast<char>(character));
        continue;
      }
      if (position_ >= input_.size()) {
        invalid_json("incomplete escape");
      }
      const char escaped = input_[position_++];
      switch (escaped) {
      case '"':
      case '\\':
      case '/':
        result.push_back(escaped);
        break;
      case 'b':
        result.push_back('\b');
        break;
      case 'f':
        result.push_back('\f');
        break;
      case 'n':
        result.push_back('\n');
        break;
      case 'r':
        result.push_back('\r');
        break;
      case 't':
        result.push_back('\t');
        break;
      case 'u': {
        const std::uint16_t first = parse_hex_quad();
        std::uint32_t code_point = first;
        if (first >= 0xD800U && first <= 0xDBFFU) {
          if (position_ + 2U > input_.size() || input_[position_] != '\\' ||
              input_[position_ + 1U] != 'u') {
            invalid_json("unpaired high surrogate");
          }
          position_ += 2U;
          const std::uint16_t second = parse_hex_quad();
          if (second < 0xDC00U || second > 0xDFFFU) {
            invalid_json("invalid surrogate pair");
          }
          code_point = 0x10000U +
                       ((static_cast<std::uint32_t>(first) - 0xD800U) << 10U) +
                       (static_cast<std::uint32_t>(second) - 0xDC00U);
        } else if (first >= 0xDC00U && first <= 0xDFFFU) {
          invalid_json("unpaired low surrogate");
        }
        append_utf8(result, code_point);
        break;
      }
      default:
        invalid_json("unknown escape");
      }
    }
    invalid_json("unterminated string");
  }

  json_value parse_number() {
    const std::size_t start = position_;
    consume('-');
    if (consume('0')) {
      if (position_ < input_.size() && input_[position_] >= '0' &&
          input_[position_] <= '9') {
        invalid_json("leading zero in number");
      }
    } else {
      parse_digits(true);
    }
    if (consume('.')) {
      parse_digits(true);
    }
    if (consume('e') || consume('E')) {
      if (!consume('+')) {
        consume('-');
      }
      parse_digits(true);
    }
    return number_value(std::string(input_.substr(start, position_ - start)));
  }

  void parse_digits(const bool required) {
    const std::size_t start = position_;
    while (position_ < input_.size() && input_[position_] >= '0' &&
           input_[position_] <= '9') {
      ++position_;
    }
    if (required && position_ == start) {
      invalid_json("expected digits");
    }
  }

  json_value parse_array(const std::size_t depth) {
    require('[');
    skip_space();
    json_value::array result;
    if (consume(']')) {
      return array_value(std::move(result));
    }
    while (true) {
      skip_space();
      result.push_back(parse_value(depth));
      skip_space();
      if (consume(']')) {
        break;
      }
      require(',');
    }
    return array_value(std::move(result));
  }

  json_value parse_object(const std::size_t depth) {
    require('{');
    skip_space();
    json_value::object result;
    std::set<std::string> keys;
    if (consume('}')) {
      return object_value(std::move(result));
    }
    while (true) {
      skip_space();
      if (position_ >= input_.size() || input_[position_] != '"') {
        invalid_json("object key must be a string");
      }
      auto key = parse_string();
      if (!keys.insert(key).second) {
        invalid_json("duplicate object key");
      }
      skip_space();
      require(':');
      skip_space();
      result.emplace_back(std::move(key), parse_value(depth));
      skip_space();
      if (consume('}')) {
        break;
      }
      require(',');
    }
    return object_value(std::move(result));
  }

  std::string_view input_;
  std::size_t position_ = 0U;
};

void append_json(std::string &output, const json_value &value,
                 const std::size_t depth = 0U) {
  if (depth > 128U) {
    invalid_json("excessive JSON nesting depth");
  }
  if (std::holds_alternative<std::nullptr_t>(value.data)) {
    output += "null";
  } else if (const auto *boolean = std::get_if<bool>(&value.data)) {
    output += *boolean ? "true" : "false";
  } else if (const auto *number = std::get_if<json_number>(&value.data)) {
    output += number->text;
  } else if (const auto *string = std::get_if<std::string>(&value.data)) {
    validate_utf8(*string);
    detail::append_json_string(output, *string);
  } else if (const auto *array = std::get_if<json_value::array>(&value.data)) {
    output.push_back('[');
    bool first = true;
    for (const auto &item : *array) {
      if (!first) {
        output.push_back(',');
      }
      first = false;
      append_json(output, item, depth + 1U);
    }
    output.push_back(']');
  } else {
    const auto &object = std::get<json_value::object>(value.data);
    output.push_back('{');
    bool first = true;
    for (const auto &[key, item] : object) {
      if (!first) {
        output.push_back(',');
      }
      first = false;
      validate_utf8(key);
      detail::append_json_string(output, key);
      output.push_back(':');
      append_json(output, item, depth + 1U);
    }
    output.push_back('}');
  }
}

std::string json_string(const json_value &value) {
  const auto *result = std::get_if<std::string>(&value.data);
  if (result == nullptr) {
    invalid_json("expected string");
  }
  return *result;
}

const json_value::object &json_object(const json_value &value) {
  const auto *result = std::get_if<json_value::object>(&value.data);
  if (result == nullptr) {
    invalid_json("expected object");
  }
  return *result;
}

const json_value::array &json_array(const json_value &value) {
  const auto *result = std::get_if<json_value::array>(&value.data);
  if (result == nullptr) {
    invalid_json("expected array");
  }
  return *result;
}

const json_value &member(const json_value &value, const std::string_view key) {
  const auto &object = json_object(value);
  for (const auto &[name, item] : object) {
    if (name == key) {
      return item;
    }
  }
  invalid_json("missing object field");
}

void exact_keys(const json_value &value,
                const std::initializer_list<std::string_view> expected) {
  const auto &object = json_object(value);
  if (object.size() != expected.size()) {
    invalid_json("unexpected or missing object field");
  }
  for (const auto key : expected) {
    static_cast<void>(member(value, key));
  }
}

bool json_bool(const json_value &value) {
  const auto *result = std::get_if<bool>(&value.data);
  if (result == nullptr) {
    invalid_json("expected boolean");
  }
  return *result;
}

std::string number_text(const json_value &value) {
  const auto *result = std::get_if<json_number>(&value.data);
  if (result == nullptr) {
    invalid_json("expected JSON number");
  }
  return result->text;
}

std::int64_t signed_integer(const json_value &value) {
  const auto text = json_string(value);
  std::int64_t result = 0;
  const auto parsed =
      std::from_chars(text.data(), text.data() + text.size(), result);
  if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) {
    invalid_json("signed integer is out of range or malformed");
  }
  return result;
}

std::uint64_t unsigned_integer(const json_value &value) {
  const auto text = json_string(value);
  std::uint64_t result = 0U;
  const auto parsed =
      std::from_chars(text.data(), text.data() + text.size(), result);
  if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) {
    invalid_json("unsigned integer is out of range or malformed");
  }
  return result;
}

int small_integer(const json_value &value) {
  const auto text = number_text(value);
  int result = 0;
  const auto parsed =
      std::from_chars(text.data(), text.data() + text.size(), result);
  if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) {
    invalid_json("schema integer is out of range or malformed");
  }
  return result;
}

// Floating-point values travel as their raw IEEE bit pattern in hexadecimal, so a
// NaN payload, a signed zero and an infinity all come back byte-identical; decimal
// text would lose the payload and the sign of zero.
std::string hex_bits(const std::uint64_t bits, const std::size_t digits) {
  static constexpr char alphabet[] = "0123456789abcdef";
  std::string result(digits, '0');
  for (std::size_t offset = 0U; offset < digits; ++offset) {
    const auto shift = static_cast<unsigned>((digits - offset - 1U) * 4U);
    result[offset] = alphabet[(bits >> shift) & 0xFU];
  }
  return result;
}

// Lowercase and exactly the expected number of digits, with no prefix or padding
// accepted: a document written by another encoder would have to differ
// representationally to be read here, which is what makes the round trip the only
// supported path.
std::uint64_t parse_hex_bits(const json_value &value,
                             const std::size_t digits) {
  const auto text = json_string(value);
  if (text.size() != digits) {
    invalid_json("floating-point bit string has the wrong length");
  }
  std::uint64_t result = 0U;
  for (const char character : text) {
    unsigned digit = 0U;
    if (character >= '0' && character <= '9') {
      digit = static_cast<unsigned>(character - '0');
    } else if (character >= 'a' && character <= 'f') {
      digit = static_cast<unsigned>(character - 'a' + 10);
    } else {
      invalid_json("floating-point bit string must be lowercase hex");
    }
    result = (result << 4U) | digit;
  }
  return result;
}

json_value float64_value(const double value) {
  return object_of({{"$f64", string_value(hex_bits(
                                 std::bit_cast<std::uint64_t>(value), 16U))}});
}

double parse_float64(const json_value &value) {
  exact_keys(value, {"$f64"});
  return std::bit_cast<double>(parse_hex_bits(member(value, "$f64"), 16U));
}

json_value float32_value(const float value) {
  return object_of({{"$f32", string_value(hex_bits(
                                 std::bit_cast<std::uint32_t>(value), 8U))}});
}

float parse_float32(const json_value &value) {
  exact_keys(value, {"$f32"});
  return std::bit_cast<float>(
      static_cast<std::uint32_t>(parse_hex_bits(member(value, "$f32"), 8U)));
}


json_value string_vector(const std::vector<std::string> &values) {
  json_value::array result;
  result.reserve(values.size());
  for (const auto &value : values) {
    result.push_back(string_value(value));
  }
  return array_value(std::move(result));
}

json_value string_map(const std::map<std::string, std::string> &values) {
  json_value::object result;
  result.reserve(values.size());
  for (const auto &[key, value] : values) {
    result.emplace_back(key, string_value(value));
  }
  return object_value(std::move(result));
}

std::map<std::string, std::string> parse_string_map(const json_value &value) {
  std::map<std::string, std::string> result;
  for (const auto &[key, item] : json_object(value)) {
    result.emplace(key, json_string(item));
  }
  return result;
}

json_value size_value(const std::size_t value) {
  return string_value(std::to_string(static_cast<std::uint64_t>(value)));
}

std::size_t parse_size(const json_value &value) {
  const auto parsed = unsigned_integer(value);
  if (parsed >
      static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
    invalid_json("size value is out of range");
  }
  return static_cast<std::size_t>(parsed);
}

json_value optional_string_value(const std::optional<std::string> &value) {
  return value.has_value() ? string_value(*value) : null_value();
}

std::optional<std::string> parse_optional_string(const json_value &value) {
  if (std::holds_alternative<std::nullptr_t>(value.data)) {
    return std::nullopt;
  }
  return json_string(value);
}

json_value optional_double_value(const std::optional<double> &value) {
  return value.has_value() ? float64_value(*value) : null_value();
}

std::optional<double> parse_optional_double(const json_value &value) {
  if (std::holds_alternative<std::nullptr_t>(value.data)) {
    return std::nullopt;
  }
  return parse_float64(value);
}

json_value optional_bool_value(const std::optional<bool> &value) {
  return value.has_value() ? bool_value(*value) : null_value();
}

std::optional<bool> parse_optional_bool(const json_value &value) {
  if (std::holds_alternative<std::nullptr_t>(value.data)) {
    return std::nullopt;
  }
  return json_bool(value);
}

json_value report_cell_value(const report_cell &cell) {
  std::string kind;
  switch (cell.type) {
  case report_cell::kind::missing:
    kind = "missing";
    break;
  case report_cell::kind::number:
    kind = "number";
    break;
  case report_cell::kind::text:
    kind = "text";
    break;
  case report_cell::kind::boolean:
    kind = "boolean";
    break;
  default:
    throw input_error{"invalid report cell kind"};
  }
  return object_of({{"type", string_value(std::move(kind))},
                    {"number", float64_value(cell.number)},
                    {"boolean", bool_value(cell.boolean)},
                    {"text", string_value(cell.text)}});
}


}  // namespace fincore::runtime_serial_internal

namespace fincore {
using namespace runtime_serial_internal;

namespace {

report_cell parse_report_cell(const json_value &value) {
  exact_keys(value, {"type", "number", "boolean", "text"});
  report_cell result;
  const auto kind = json_string(member(value, "type"));
  if (kind == "missing") {
    result.type = report_cell::kind::missing;
  } else if (kind == "number") {
    result.type = report_cell::kind::number;
  } else if (kind == "text") {
    result.type = report_cell::kind::text;
  } else if (kind == "boolean") {
    result.type = report_cell::kind::boolean;
  } else {
    invalid_json("unknown report cell type");
  }
  result.number = parse_float64(member(value, "number"));
  result.boolean = json_bool(member(value, "boolean"));
  result.text = json_string(member(value, "text"));
  return result;
}

json_value report_table_value(const report_table &table) {
  json_value::array rows;
  rows.reserve(table.rows.size());
  for (const auto &row : table.rows) {
    json_value::array cells;
    cells.reserve(row.size());
    for (const auto &cell : row) {
      cells.push_back(report_cell_value(cell));
    }
    rows.push_back(array_value(std::move(cells)));
  }
  return object_of({{"key", string_value(table.key)},
                    {"title", string_value(table.title)},
                    {"columns", string_vector(table.columns)},
                    {"rows", array_value(std::move(rows))}});
}

report_table parse_report_table(const json_value &value) {
  exact_keys(value, {"key", "title", "columns", "rows"});
  report_table result;
  result.key = json_string(member(value, "key"));
  result.title = json_string(member(value, "title"));
  for (const auto &column : json_array(member(value, "columns"))) {
    result.columns.push_back(json_string(column));
  }
  for (const auto &row_value : json_array(member(value, "rows"))) {
    std::vector<report_cell> row;
    for (const auto &cell : json_array(row_value)) {
      row.push_back(parse_report_cell(cell));
    }
    result.rows.push_back(std::move(row));
  }
  return result;
}

json_value report_series_value(const report_series &series) {
  return object_of({{"key", string_value(series.key)},
                    {"title", string_value(series.title)},
                    {"x_label", string_value(series.x_label)},
                    {"y_label", string_value(series.y_label)},
                    {"unit", string_value(series.unit)},
                    {"x", float_vector(series.x)},
                    {"y", float_vector(series.y)}});
}

report_series parse_report_series(const json_value &value) {
  exact_keys(value, {"key", "title", "x_label", "y_label", "unit", "x", "y"});
  report_series result;
  result.key = json_string(member(value, "key"));
  result.title = json_string(member(value, "title"));
  result.x_label = json_string(member(value, "x_label"));
  result.y_label = json_string(member(value, "y_label"));
  result.unit = json_string(member(value, "unit"));
  for (const auto &item : json_array(member(value, "x"))) {
    result.x.push_back(parse_float64(item));
  }
  for (const auto &item : json_array(member(value, "y"))) {
    result.y.push_back(parse_float64(item));
  }
  return result;
}

json_value report_metric_value(const report_metric &metric) {
  return object_of({{"key", string_value(metric.key)},
                    {"label", string_value(metric.label)},
                    {"unit", string_value(metric.unit)},
                    {"number", optional_double_value(metric.number)},
                    {"boolean", optional_bool_value(metric.boolean)},
                    {"text", optional_string_value(metric.text)}});
}

report_metric parse_report_metric(const json_value &value) {
  exact_keys(value, {"key", "label", "unit", "number", "boolean", "text"});
  report_metric result;
  result.key = json_string(member(value, "key"));
  result.label = json_string(member(value, "label"));
  result.unit = json_string(member(value, "unit"));
  result.number = parse_optional_double(member(value, "number"));
  result.boolean = parse_optional_bool(member(value, "boolean"));
  result.text = parse_optional_string(member(value, "text"));
  return result;
}

json_value report_section_value(const report_section &section) {
  json_value::array metrics;
  metrics.reserve(section.metrics.size());
  for (const auto &metric : section.metrics) {
    metrics.push_back(report_metric_value(metric));
  }
  json_value::array tables;
  tables.reserve(section.tables.size());
  for (const auto &table : section.tables) {
    tables.push_back(report_table_value(table));
  }
  json_value::array series;
  series.reserve(section.series.size());
  for (const auto &item : section.series) {
    series.push_back(report_series_value(item));
  }
  return object_of({{"key", string_value(section.key)},
                    {"title", string_value(section.title)},
                    {"metrics", array_value(std::move(metrics))},
                    {"tables", array_value(std::move(tables))},
                    {"series", array_value(std::move(series))},
                    {"notes", string_vector(section.notes)},
                    {"units", string_map(section.units)},
                    {"legends", string_map(section.legends)}});
}

report_section parse_report_section(const json_value &value) {
  exact_keys(value, {"key", "title", "metrics", "tables", "series", "notes",
                     "units", "legends"});
  report_section result;
  result.key = json_string(member(value, "key"));
  result.title = json_string(member(value, "title"));
  for (const auto &item : json_array(member(value, "metrics"))) {
    result.metrics.push_back(parse_report_metric(item));
  }
  for (const auto &item : json_array(member(value, "tables"))) {
    result.tables.push_back(parse_report_table(item));
  }
  for (const auto &item : json_array(member(value, "series"))) {
    result.series.push_back(parse_report_series(item));
  }
  for (const auto &item : json_array(member(value, "notes"))) {
    result.notes.push_back(json_string(item));
  }
  result.units = parse_string_map(member(value, "units"));
  result.legends = parse_string_map(member(value, "legends"));
  return result;
}

json_value report_document_value(const report_document &document) {
  // Reuse the report model's validation boundary so native runtime
  // serialization accepts exactly the documents accepted by report APIs.
  static_cast<void>(document.to_json());
  json_value::array sections;
  sections.reserve(document.sections.size());
  for (const auto &section : document.sections) {
    sections.push_back(report_section_value(section));
  }
  return object_of({{"domain", string_value(document.domain)},
                    {"title", string_value(document.title)},
                    {"sections", array_value(std::move(sections))},
                    {"metadata", string_map(document.metadata)},
                    {"schema_version",
                     number_value(std::to_string(document.schema_version))},
                    {"offline_assets", string_map(document.offline_assets)}});
}

report_document parse_report_document(const json_value &value) {
  exact_keys(value, {"domain", "title", "sections", "metadata",
                     "schema_version", "offline_assets"});
  report_document result;
  result.domain = json_string(member(value, "domain"));
  result.title = json_string(member(value, "title"));
  for (const auto &section : json_array(member(value, "sections"))) {
    result.sections.push_back(parse_report_section(section));
  }
  result.metadata = parse_string_map(member(value, "metadata"));
  result.schema_version = small_integer(member(value, "schema_version"));
  result.offline_assets = parse_string_map(member(value, "offline_assets"));
  static_cast<void>(result.to_json());
  return result;
}


json_value runtime_value_json(const runtime_value &value) {
  if (std::holds_alternative<std::monostate>(value.data)) {
    return object_of({{"type", string_value("null")}, {"data", null_value()}});
  }
  if (const auto *item = std::get_if<bool>(&value.data)) {
    return object_of(
        {{"type", string_value("bool")}, {"data", bool_value(*item)}});
  }
  if (const auto *item = std::get_if<std::int64_t>(&value.data)) {
    return object_of({{"type", string_value("int64")},
                      {"data", string_value(std::to_string(*item))}});
  }
  if (const auto *item = std::get_if<double>(&value.data)) {
    return object_of(
        {{"type", string_value("double")}, {"data", float64_value(*item)}});
  }
  if (const auto *item = std::get_if<std::string>(&value.data)) {
    return object_of(
        {{"type", string_value("string")}, {"data", string_value(*item)}});
  }
  if (const auto *item = std::get_if<dataframe>(&value.data)) {
    return object_of({{"type", string_value("dataframe")},
                      {"data", dataframe_value(*item)}});
  }
  if (const auto *item = std::get_if<report_document>(&value.data)) {
    return object_of({{"type", string_value("report_document")},
                      {"data", report_document_value(*item)}});
  }
  if (const auto *item = std::get_if<risk_model_spec>(&value.data)) {
    return object_of({{"type", string_value("risk_model_spec")},
                      {"data", risk_model_spec_value(*item)}});
  }
  if (const auto *item = std::get_if<walk_forward_var_result>(&value.data)) {
    return object_of({{"type", string_value("walk_forward_var_result")},
                      {"data", walk_forward_value(*item)}});
  }
  if (const auto *item = std::get_if<risk_validation_report>(&value.data)) {
    return object_of({{"type", string_value("risk_validation_report")},
                      {"data", risk_validation_report_value(*item)}});
  }
  return object_of(
      {{"type", string_value("portfolio_transactions")},
       {"data", transactions_value(std::get<std::vector<portfolio_transaction>>(
                    value.data))}});
}

runtime_value parse_runtime_value(const json_value &value) {
  exact_keys(value, {"type", "data"});
  const auto type = json_string(member(value, "type"));
  const auto &data = member(value, "data");
  if (type == "null") {
    if (!std::holds_alternative<std::nullptr_t>(data.data)) {
      invalid_json("null runtime value must have null data");
    }
    return runtime_value{};
  }
  if (type == "bool") {
    return runtime_value(json_bool(data));
  }
  if (type == "int64") {
    return runtime_value(signed_integer(data));
  }
  if (type == "double") {
    return runtime_value(parse_float64(data));
  }
  if (type == "string") {
    return runtime_value(json_string(data));
  }
  if (type == "dataframe") {
    return runtime_value(parse_dataframe(data));
  }
  if (type == "report_document") {
    return runtime_value(parse_report_document(data));
  }
  if (type == "risk_model_spec") {
    return runtime_value(parse_risk_model_spec(data));
  }
  if (type == "walk_forward_var_result") {
    return runtime_value(parse_walk_forward(data));
  }
  if (type == "risk_validation_report") {
    return runtime_value(parse_risk_validation_report(data));
  }
  if (type == "portfolio_transactions") {
    return runtime_value(parse_transactions(data));
  }
  invalid_json("unknown runtime value type");
}

json_value payload_json(const runtime_result_payload &payload) {
  if (payload.schema_version != runtime_result_schema_version) {
    throw input_error{"unsupported runtime result schema version"};
  }
  return object_of(
      {{"schema", string_value("fincore.runtime_result")},
       {"schema_version", number_value(std::to_string(payload.schema_version))},
       {"value", runtime_value_json(payload.value)},
       {"metadata", string_map(payload.metadata)}});
}

runtime_result_payload parse_payload(const json_value &value) {
  exact_keys(value, {"schema", "schema_version", "value", "metadata"});
  if (json_string(member(value, "schema")) != "fincore.runtime_result") {
    invalid_json("unknown schema identifier");
  }
  runtime_result_payload result;
  result.schema_version = small_integer(member(value, "schema_version"));
  if (result.schema_version != runtime_result_schema_version) {
    invalid_json("unsupported schema version");
  }
  result.value = parse_runtime_value(member(value, "value"));
  result.metadata = parse_string_map(member(value, "metadata"));
  return result;
}


}  // namespace

runtime_result_payload to_payload(const runtime_result &result) {
  return {runtime_result_schema_version, result.value, result.metadata};
}

runtime_result from_payload(const runtime_result_payload &payload) {
  if (payload.schema_version != runtime_result_schema_version) {
    throw input_error{"unsupported runtime result schema version"};
  }
  // Apply the same supported-value and nested-shape checks as the JSON
  // boundary, even when the caller starts with an owning C++ payload.
  const auto validated = parse_payload(payload_json(payload));
  return {validated.value, validated.metadata};
}

std::string to_json(const runtime_result &result) {
  const auto payload = to_payload(result);
  const auto value = payload_json(payload);
  std::string output;
  append_json(output, value);
  return output;
}

runtime_result from_json(const std::string_view json) {
  const auto parsed = json_parser(json).parse();
  return from_payload(parse_payload(parsed));
}

std::string semantic_digest(const runtime_result &result) {
  auto stable_payload = to_payload(result);
  for (auto entry = stable_payload.metadata.begin();
       entry != stable_payload.metadata.end();) {
    const auto &key = entry->first;
    const bool volatile_field =
        key == "duration_ns" || key == "finished_ns" || key == "run_id" ||
        key == "started_ns" || key == "temporary_path" ||
        key == "workspace_path" || key.ends_with("_path");
    if (volatile_field) {
      entry = stable_payload.metadata.erase(entry);
    } else {
      ++entry;
    }
  }
  std::string canonical;
  const auto value = payload_json(stable_payload);
  append_json(canonical, value);
  std::string payload{"fincore.runtime_result.semantic_digest:v1"};
  payload.push_back('\0');
  payload += canonical;
  return detail::sha256_hex(std::span<const std::uint8_t>(
      reinterpret_cast<const std::uint8_t *>(payload.data()), payload.size()));
}

runtime_result copy_for_consumer(const runtime_result &result) {
  return {result.value, result.metadata};
}

runtime_result
with_metadata(const runtime_result &result,
              const std::map<std::string, std::string> &metadata) {
  auto copy = copy_for_consumer(result);
  for (const auto &[key, value] : metadata) {
    copy.metadata.insert_or_assign(key, value);
  }
  return copy;
}

} // namespace fincore
