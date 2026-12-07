#pragma once

#include <fincore/runtime/serialization.hpp>

#include <fincore/detail/digest.hpp>
#include <fincore/detail/json.hpp>
#include <fincore/error.hpp>

#include <bit>
#include <charconv>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <type_traits>
#include <typeindex>
#include <utility>
#include <variant>
#include <vector>


namespace fincore::runtime_serial_internal {

struct json_number {
  std::string text;
};

struct json_value {
  using array = std::vector<json_value>;
  using object = std::vector<std::pair<std::string, json_value>>;
  using storage = std::variant<std::nullptr_t, bool, json_number, std::string,
                               array, object>;
  storage data;
};

[[noreturn]] inline void invalid_json(const std::string_view reason) {
  throw input_error{"invalid runtime result JSON: " + std::string(reason)};
}

inline json_value null_value() { return json_value{nullptr}; }
inline json_value bool_value(const bool value) { return json_value{value}; }
inline json_value string_value(std::string value) {
  return json_value{std::move(value)};
}
inline json_value number_value(std::string value) {
  return json_value{json_number{std::move(value)}};
}
inline json_value array_value(json_value::array value = {}) {
  return json_value{std::move(value)};
}
inline json_value object_value(json_value::object value = {}) {
  return json_value{std::move(value)};
}

inline json_value
object_of(std::initializer_list<std::pair<std::string, json_value>> fields) {
  return object_value(json_value::object(fields));
}


std::string json_string(const json_value& value);
const json_value::object& json_object(const json_value& value);
const json_value::array& json_array(const json_value& value);
const json_value& member(const json_value& value, std::string_view key);
void exact_keys(const json_value& value,
                std::initializer_list<std::string_view> expected);
bool json_bool(const json_value& value);
std::string number_text(const json_value& value);
std::int64_t signed_integer(const json_value& value);
std::uint64_t unsigned_integer(const json_value& value);
int small_integer(const json_value& value);
json_value float64_value(double value);
double parse_float64(const json_value& value);
json_value float32_value(float value);
float parse_float32(const json_value& value);

template <typename T> json_value integer_column_value(const T value) {
  if constexpr (std::is_signed_v<T>) {
    return string_value(std::to_string(static_cast<std::int64_t>(value)));
  } else {
    return string_value(std::to_string(static_cast<std::uint64_t>(value)));
  }
}

template <typename T> T parse_integer_column(const json_value &value) {
  if constexpr (std::is_signed_v<T>) {
    const auto parsed = signed_integer(value);
    if (parsed < static_cast<std::int64_t>(std::numeric_limits<T>::min()) ||
        parsed > static_cast<std::int64_t>(std::numeric_limits<T>::max())) {
      invalid_json("signed dataframe value is out of range");
    }
    return static_cast<T>(parsed);
  } else {
    const auto parsed = unsigned_integer(value);
    if (parsed > static_cast<std::uint64_t>(std::numeric_limits<T>::max())) {
      invalid_json("unsigned dataframe value is out of range");
    }
    return static_cast<T>(parsed);
  }
}

template <typename T> json_value float_vector(const std::vector<T> &values) {
  json_value::array result;
  result.reserve(values.size());
  for (const auto value : values) {
    if constexpr (std::is_same_v<T, float>) {
      result.push_back(float32_value(value));
    } else {
      result.push_back(float64_value(value));
    }
  }
  return array_value(std::move(result));
}


json_value string_vector(const std::vector<std::string>& values);
std::vector<std::string> parse_string_vector(const json_value& value);
json_value string_map(const std::map<std::string, std::string>& values);
std::map<std::string, std::string> parse_string_map(const json_value& value);
json_value size_value(std::size_t value);
std::size_t parse_size(const json_value& value);
json_value optional_string_value(const std::optional<std::string>& value);
std::optional<std::string> parse_optional_string(const json_value& value);
json_value optional_double_value(const std::optional<double>& value);
std::optional<double> parse_optional_double(const json_value& value);
json_value optional_bool_value(const std::optional<bool>& value);
std::optional<bool> parse_optional_bool(const json_value& value);
json_value optional_size_value(const std::optional<std::size_t>& value);
std::optional<std::size_t> parse_optional_size(const json_value& value);

json_value dataframe_value(const dataframe &frame);
dataframe parse_dataframe(const json_value &value);
json_value risk_model_spec_value(const risk_model_spec &spec);
risk_model_spec parse_risk_model_spec(const json_value &value);
json_value walk_forward_value(const walk_forward_var_result &result);
walk_forward_var_result parse_walk_forward(const json_value &value);
json_value risk_validation_report_value(const risk_validation_report &report);
risk_validation_report parse_risk_validation_report(const json_value &value);
json_value
transactions_value(const std::vector<portfolio_transaction> &transactions);
std::vector<portfolio_transaction> parse_transactions(const json_value &value);


}  // namespace fincore::runtime_serial_internal
