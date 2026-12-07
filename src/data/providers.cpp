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

timestamp parse_iso_utc(std::string_view text) {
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
    if (text.ends_with('Z') || text.ends_with('z')) {
      text.remove_suffix(1U);
    } else if (text.ends_with("+00:00") || text.ends_with("-00:00")) {
      text.remove_suffix(6U);
    }
    if (text.size() < 19U) {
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
      if (text[19] != '.' || text.size() == 20U || text.size() > 29U) {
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

// Both helpers sort the failing symbols before joining them, so the order a map
// happens to iterate in cannot leak into an error string that callers compare or
// log; the two joins are kept identical on purpose so the structured fields and
// the sentence name the same symbols in the same sequence.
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
         equals_ascii_case_insensitive(key, "auth_token") ||
         equals_ascii_case_insensitive(key, "session_token") ||
         equals_ascii_case_insensitive(key, "refresh_token") ||
         equals_ascii_case_insensitive(key, "secret") ||
         equals_ascii_case_insensitive(key, "client_secret") ||
         equals_ascii_case_insensitive(key, "password") ||
         equals_ascii_case_insensitive(key, "passwd") ||
         equals_ascii_case_insensitive(key, "pwd") ||
         equals_ascii_case_insensitive(key, "private_key") ||
         equals_ascii_case_insensitive(key, "key");
}

bool is_value_terminator(const char ch) noexcept {
  return ch == '&' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' ||
         ch == '"' || ch == '\'' || ch == ')' || ch == ']' || ch == '>' ||
         ch == '#' || ch == ',' || ch == ';';
}

bool is_ascii_alnum(const char ch) noexcept {
  return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') ||
         (ch >= 'a' && ch <= 'z');
}

std::string sanitize_provider_error(const std::string_view message) {
  std::string sanitized;
  sanitized.reserve(message.size());
  std::size_t cursor = 0U;
  while (cursor < message.size()) {
    const char ch = message[cursor];
    if (ch == ':' && cursor > 0U && cursor + 3U < message.size() &&
        message[cursor + 1U] == '/' && message[cursor + 2U] == '/') {
      std::size_t auth_start = cursor + 3U;
      std::size_t auth_end = auth_start;
      while (auth_end < message.size() && message[auth_end] != '/' &&
             message[auth_end] != '?' && !is_value_terminator(message[auth_end])) {
        ++auth_end;
      }
      const std::string_view authority =
          message.substr(auth_start, auth_end - auth_start);
      const std::size_t at_offset = authority.rfind('@');
      if (at_offset != std::string_view::npos) {
        sanitized.append("://");
        const std::string_view userinfo = authority.substr(0U, at_offset);
        const std::size_t colon_offset = userinfo.find(':');
        if (colon_offset != std::string_view::npos) {
          sanitized.append(userinfo.substr(0U, colon_offset));
          sanitized.append(":***@");
        } else {
          sanitized.append("***@");
        }
        cursor = auth_start + at_offset + 1U;
        continue;
      }
    }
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
    const bool token_boundary =
        cursor == 0U || !is_ascii_alnum(message[cursor - 1U]);
    if (token_boundary) {
      bool matched_header = false;
      for (const std::string_view header : {"x-api-key:", "api-key:"}) {
        if (cursor + header.size() <= message.size() &&
            equals_ascii_case_insensitive(message.substr(cursor, header.size()),
                                          header)) {
          sanitized.append(message.substr(cursor, header.size()));
          cursor += header.size();
          while (cursor < message.size() &&
                 (message[cursor] == ' ' || message[cursor] == '\t')) {
            sanitized.push_back(message[cursor]);
            ++cursor;
          }
          while (cursor < message.size() &&
                 !is_value_terminator(message[cursor])) {
            ++cursor;
          }
          sanitized.append("***");
          matched_header = true;
          break;
        }
      }
      if (matched_header) {
        continue;
      }
      if (cursor + 7U <= message.size() &&
          equals_ascii_case_insensitive(message.substr(cursor, 7U), "bearer ")) {
        sanitized.append(message.substr(cursor, 7U));
        cursor += 7U;
        while (cursor < message.size() && !is_value_terminator(message[cursor])) {
          ++cursor;
        }
        sanitized.append("***");
        continue;
      }
      if (cursor + 6U <= message.size() &&
          (message.substr(cursor, 6U) == "Basic " ||
           message.substr(cursor, 6U) == "Token ")) {
        sanitized.append(message.substr(cursor, 6U));
        cursor += 6U;
        while (cursor < message.size() && !is_value_terminator(message[cursor])) {
          ++cursor;
        }
        sanitized.append("***");
        continue;
      }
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
  // A lenient batch still keys the failed symbol, with an empty frame standing
  // in for the data, so a caller that indexes the result by symbol finds every
  // entry it asked for; strict mode keeps the same partial map but hands it to
  // the error instead of returning it.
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
  // Unusable steps are dropped rather than emitted as NaN, so the result can be
  // shorter than the price series minus one and is not positionally aligned with
  // the input. A zero price is kept as a signed infinity when the next print
  // moves, and as a dropped step when the price stays at zero, because no ratio
  // can say what 0 to 0 grew by.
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
