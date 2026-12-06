#include <fincore/data/providers.hpp>

#include <fincore/calendar.hpp>
#include <fincore/dataframe.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace fincore {
namespace {

timestamp parse_iso_utc(const std::string_view text) {
  const auto fail = []() -> timestamp {
    throw fincore_error{validation_error("Invalid date values")};
  };
  if (text.size() < 10U || text[4] != '-' || text[7] != '-') {
    return fail();
  }
  const auto number = [&text](const std::size_t offset,
                              const std::size_t length) -> int {
    int value = 0;
    const auto result =
        std::from_chars(text.data() + offset, text.data() + offset + length,
                        value);
    if (result.ec != std::errc{} ||
        result.ptr != text.data() + offset + length) {
      throw fincore_error{validation_error("Invalid date values")};
    }
    return value;
  };
  const int year = number(0U, 4U);
  const int month = number(5U, 2U);
  const int day = number(8U, 2U);
  int hour = 0;
  int minute = 0;
  int second = 0;
  unsigned nanosecond = 0U;
  if (text.size() > 10U) {
    if ((text[10] != 'T' && text[10] != ' ') || text.size() < 19U) {
      return fail();
    }
    hour = number(11U, 2U);
    if (text[13] != ':') {
      return fail();
    }
    minute = number(14U, 2U);
    if (text[16] != ':') {
      return fail();
    }
    second = number(17U, 2U);
    if (text.size() > 19U) {
      if (text[19] != '.' || text.size() > 29U) {
        return fail();
      }
      unsigned fraction = 0U;
      std::size_t digits = 0U;
      for (std::size_t index = 20U; index < text.size(); ++index) {
        if (text[index] < '0' || text[index] > '9') {
          return fail();
        }
        if (digits < 9U) {
          fraction = fraction * 10U +
                     static_cast<unsigned>(text[index] - '0');
          ++digits;
        }
      }
      while (digits < 9U) {
        fraction *= 10U;
        ++digits;
      }
      nanosecond = fraction;
    }
  }
  try {
    return utc_timestamp(year, static_cast<unsigned>(month),
                         static_cast<unsigned>(day),
                         static_cast<unsigned>(hour),
                         static_cast<unsigned>(minute),
                         static_cast<unsigned>(second), nanosecond);
  } catch (const std::exception&) {
    return fail();
  }
}

std::map<std::string, std::string> batch_error_fields(
    const std::string& provider,
    const std::map<std::string, std::string>& errors) {
  std::vector<std::string> symbols;
  symbols.reserve(errors.size());
  for (const auto& [symbol, message] : errors) {
    (void)message;
    symbols.push_back(symbol);
  }
  std::sort(symbols.begin(), symbols.end());
  std::string joined;
  for (std::size_t index = 0U; index < symbols.size(); ++index) {
    if (index != 0U) {
      joined += ", ";
    }
    joined += symbols[index];
  }
  return {{"provider", provider},
          {"symbols", joined},
          {"error_count", std::to_string(errors.size())}};
}

std::string batch_error_message(
    const std::string& provider,
    const std::map<std::string, std::string>& errors) {
  std::vector<std::string> symbols;
  symbols.reserve(errors.size());
  for (const auto& [symbol, message] : errors) {
    (void)message;
    symbols.push_back(symbol);
  }
  std::sort(symbols.begin(), symbols.end());
  std::string joined;
  for (std::size_t index = 0U; index < symbols.size(); ++index) {
    if (index != 0U) {
      joined += ", ";
    }
    joined += symbols[index];
  }
  return "Failed to fetch " + std::to_string(errors.size()) +
         " symbol(s) from " + provider + ": " + joined;
}

bool equals_ascii_case_insensitive(const std::string_view left,
                                   const std::string_view right) noexcept {
  if (left.size() != right.size()) {
    return false;
  }
  for (std::size_t index = 0U; index < left.size(); ++index) {
    const unsigned char a = static_cast<unsigned char>(left[index]);
    const unsigned char b = static_cast<unsigned char>(right[index]);
    const unsigned char lower_a =
        (a >= 'A' && a <= 'Z') ? static_cast<unsigned char>(a - 'A' + 'a') : a;
    const unsigned char lower_b =
        (b >= 'A' && b <= 'Z') ? static_cast<unsigned char>(b - 'A' + 'a') : b;
    if (lower_a != lower_b) {
      return false;
    }
  }
  return true;
}

bool is_sensitive_query_key(const std::string_view key) noexcept {
  return equals_ascii_case_insensitive(key, "apikey") ||
         equals_ascii_case_insensitive(key, "api_key") ||
         equals_ascii_case_insensitive(key, "token") ||
         equals_ascii_case_insensitive(key, "access_token") ||
         equals_ascii_case_insensitive(key, "secret") ||
         equals_ascii_case_insensitive(key, "key");
}

bool is_value_terminator(const char ch) noexcept {
  return ch == '&' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' ||
         ch == '"' || ch == '\'' || ch == ')' || ch == ']' || ch == '>' ||
         ch == '#';
}

std::string sanitize_provider_error(const std::string_view message) {
  std::string sanitized;
  sanitized.reserve(message.size());
  std::size_t cursor = 0U;
  while (cursor < message.size()) {
    const char ch = message[cursor];
    if (ch == '?' || ch == '&') {
      sanitized.push_back(ch);
      ++cursor;
      const std::size_t key_start = cursor;
      while (cursor < message.size() && message[cursor] != '=' &&
             message[cursor] != '&' && !is_value_terminator(message[cursor])) {
        ++cursor;
      }
      const std::string_view key = message.substr(key_start, cursor - key_start);
      sanitized.append(key);
      if (cursor < message.size() && message[cursor] == '=' &&
          is_sensitive_query_key(key)) {
        sanitized.push_back('=');
        ++cursor;
        while (cursor < message.size() && !is_value_terminator(message[cursor])) {
          ++cursor;
        }
        sanitized.append("***");
        continue;
      }
      continue;
    }
    if ((ch == 'B' || ch == 'b') && cursor + 7U <= message.size() &&
        equals_ascii_case_insensitive(message.substr(cursor, 7U), "bearer ")) {
      sanitized.append(message.substr(cursor, 7U));
      cursor += 7U;
      while (cursor < message.size() && !is_value_terminator(message[cursor])) {
        ++cursor;
      }
      sanitized.append("***");
      continue;
    }
    sanitized.push_back(ch);
    ++cursor;
  }
  return sanitized;
}

std::map<std::string, std::string> sanitize_error_map(
    std::map<std::string, std::string> errors) {
  for (auto& [symbol, message] : errors) {
    (void)symbol;
    message = sanitize_provider_error(message);
  }
  return errors;
}

}  // namespace

batch_fetch_error::batch_fetch_error(
    std::string provider, std::map<std::string, std::string> errors,
    std::map<std::string, dataframe> partial_results)
    : fincore_error(make_error(
          "BatchFetchError", "fincore.data.batch_fetch",
          batch_error_message(provider, errors),
          batch_error_fields(provider, errors))),
      provider_(std::move(provider)),
      errors_(sanitize_error_map(std::move(errors))),
      partial_results_(std::move(partial_results)) {}

std::map<std::string, dataframe> data_provider::fetch_multiple(
    const std::vector<std::string>& symbols, std::string_view start,
    std::string_view end, std::string_view interval,
    std::optional<bool> adjust, bool strict) const {
  const bool adjust_value = adjust.value_or(batch_adjust_default());
  std::map<std::string, dataframe> results;
  std::map<std::string, std::string> errors;
  for (const auto& symbol : symbols) {
    try {
      results[symbol] = fetch(symbol, start, end, interval, adjust_value);
    } catch (const std::exception& error) {
      errors[symbol] = sanitize_provider_error(error.what());
      if (!strict) {
        results[symbol] = dataframe{};
      }
    }
  }
  if (strict && !errors.empty()) {
    throw batch_fetch_error(provider_name(), std::move(errors),
                            std::move(results));
  }
  return results;
}

std::vector<double> data_provider::to_returns(
    const dataframe& price_data, std::string_view column) const {
  std::string selected(column);
  if (!price_data.has_column(selected.c_str())) {
    selected = "Close";
  }
  const auto values = require_double_column(price_data, selected);
  std::vector<double> returns;
  if (values.size() < 2U) {
    return returns;
  }
  returns.reserve(values.size() - 1U);
  for (std::size_t index = 1U; index < values.size(); ++index) {
    const double previous = values[index - 1U];
    const double current = values[index];
    double change = std::numeric_limits<double>::quiet_NaN();
    if (!std::isnan(previous) && !std::isnan(current)) {
      if (previous == 0.0) {
        change = current == 0.0
                     ? std::numeric_limits<double>::quiet_NaN()
                     : std::copysign(std::numeric_limits<double>::infinity(),
                                     current);
      } else {
        change = (current - previous) / previous;
      }
    }
    if (!std::isnan(change)) {
      returns.push_back(change);
    }
  }
  return returns;
}

std::pair<timestamp, timestamp> data_provider::validate_dates(
    std::string_view start, std::string_view end) {
  const timestamp start_timestamp = parse_iso_utc(start);
  const timestamp end_timestamp = parse_iso_utc(end);
  if (start_timestamp >= end_timestamp) {
    throw fincore_error{
        validation_error("start date must be before end date")};
  }
  return {start_timestamp, end_timestamp};
}

}  // namespace fincore
