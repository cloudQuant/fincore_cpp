#include <fincore/factor/timedelta.hpp>

#include <fincore/factor/exceptions.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace fincore {
namespace {

constexpr std::int64_t nanoseconds_per_hour = 3'600'000'000'000LL;
constexpr std::int64_t nanoseconds_per_minute = 60'000'000'000LL;
constexpr std::int64_t nanoseconds_per_second = 1'000'000'000LL;
constexpr std::int64_t nanoseconds_per_millisecond = 1'000'000LL;
constexpr std::int64_t nanoseconds_per_microsecond = 1'000LL;

constexpr std::int64_t max_calendar_span_days = 150'000LL;
constexpr std::int64_t max_holiday_skip_days = 36'600LL;

std::int64_t checked_add_i64(const std::int64_t a, const std::int64_t b,
                             const char* message) {
    if ((b > 0 && a > std::numeric_limits<std::int64_t>::max() - b) ||
        (b < 0 && a < std::numeric_limits<std::int64_t>::min() - b)) {
        throw factor_data_error{message};
    }
    return a + b;
}

std::int64_t checked_mul_i64(const std::int64_t a, const std::int64_t b,
                             const char* message) {
    if (a == 0 || b == 0) {
        return 0;
    }
    if (a > 0) {
        if (b > 0) {
            if (a > std::numeric_limits<std::int64_t>::max() / b) {
                throw factor_data_error{message};
            }
        } else if (b < std::numeric_limits<std::int64_t>::min() / a) {
            throw factor_data_error{message};
        }
    } else {
        if (b > 0) {
            if (a < std::numeric_limits<std::int64_t>::min() / b) {
                throw factor_data_error{message};
            }
        } else if (a == std::numeric_limits<std::int64_t>::min() ||
                   b == std::numeric_limits<std::int64_t>::min() ||
                   (-a) > std::numeric_limits<std::int64_t>::max() / (-b)) {
            throw factor_data_error{message};
        }
    }
    return a * b;
}

std::pair<std::int64_t, std::int64_t> split_day_and_nanos(
    const std::int64_t value) noexcept {
    std::int64_t days = value / nanoseconds_per_day;
    std::int64_t rem = value % nanoseconds_per_day;
    if (rem < 0) {
        rem += nanoseconds_per_day;
        --days;
    }
    return {days, rem};
}

std::int64_t day_number(const timestamp value) {
    return split_day_and_nanos(value).first;
}

bool in_holidays(const std::vector<std::int64_t>& holidays,
                 const std::int64_t day) {
    return std::binary_search(holidays.begin(), holidays.end(), day);
}

void require_active_weekday(const trading_calendar& calendar) {
    for (const bool active : calendar.weekdays) {
        if (active) {
            return;
        }
    }
    throw factor_data_error{"trading calendar has no active trading weekdays"};
}

std::int64_t next_trading_day(const trading_calendar& calendar,
                              std::int64_t day) {
    require_active_weekday(calendar);
    for (std::int64_t skipped = 0; skipped <= max_holiday_skip_days; ++skipped) {
        if (calendar.is_trading_day(day)) {
            return day;
        }
        if (day == std::numeric_limits<std::int64_t>::max()) {
            break;
        }
        ++day;
    }
    throw factor_data_error{"no trading day found within search bound"};
}

std::int64_t previous_trading_day(const trading_calendar& calendar,
                                  std::int64_t day) {
    require_active_weekday(calendar);
    for (std::int64_t skipped = 0; skipped <= max_holiday_skip_days; ++skipped) {
        if (calendar.is_trading_day(day)) {
            return day;
        }
        if (day == std::numeric_limits<std::int64_t>::min()) {
            break;
        }
        --day;
    }
    throw factor_data_error{"no trading day found within search bound"};
}

// Rolling from a day that is not a session spends that step on finding the
// anchor, which is why the remaining count is one smaller in both directions
// and why a zero shift snaps an off-session timestamp onto the next or previous
// session rather than leaving it where it is.
std::int64_t roll_day(const trading_calendar& calendar, const timestamp value,
                      const std::int64_t whole_days) {
    const std::int64_t day = day_number(value);
    if (calendar.is_trading_day(day)) {
        return checked_add_i64(day, whole_days, "calendar timedelta overflow");
    }
    if (whole_days >= 0) {
        return checked_add_i64(next_trading_day(calendar, day),
                               whole_days == 0 ? 0 : whole_days - 1,
                               "calendar timedelta overflow");
    }
    return checked_add_i64(previous_trading_day(calendar, day), whole_days + 1,
                           "calendar timedelta overflow");
}

std::int64_t parse_signed_number(const std::string& text,
                                 std::size_t& position) {
    const std::size_t start = position;
    std::int64_t value = 0;
    while (position < text.size() &&
           std::isdigit(static_cast<unsigned char>(text[position])) != 0) {
        const int digit = text[position] - '0';
        // Tested before the multiply and written as a divided bound, so the
        // comparison itself never forms an overflowing intermediate.
        if (value > (std::numeric_limits<std::int64_t>::max() - digit) / 10) {
            throw factor_data_error{"timedelta component is too large"};
        }
        value = value * 10 + digit;
        ++position;
    }
    if (position == start) {
        throw factor_data_error{"timedelta label must contain digits"};
    }
    return value;
}

std::int64_t unit_multiplier(const char unit) {
    switch (unit) {
        case 'd':
        case 'D':
            return nanoseconds_per_day;
        case 'h':
        case 'H':
            return nanoseconds_per_hour;
        case 'm':
        case 'M':
            // Pandas distinguishes m (minute) from M (month); the pinned
            // forward-return grammar only uses the minute suffix.
            return nanoseconds_per_minute;
        case 's':
        case 'S':
            return nanoseconds_per_second;
        default:
            throw factor_data_error{"unsupported timedelta unit"};
    }
}

}  // namespace

bool trading_calendar::is_trading_day(const std::int64_t day) const noexcept {
    // Day zero is a Thursday and the weekday array is Monday-first, hence the
    // offset of three. The negative branch adds seven because C++ modulo keeps
    // the sign of the dividend, so pre-epoch days would otherwise index the
    // array out of order.
    if (day < 0) {
        const std::int64_t weekday = ((day % 7) + 7 + 3) % 7;
        if (!weekdays[static_cast<std::size_t>(weekday)]) {
            return false;
        }
        return !in_holidays(holidays, day);
    }
    const std::int64_t weekday = ((day % 7) + 3) % 7;
    if (!weekdays[static_cast<std::size_t>(weekday)]) {
        return false;
    }
    return !in_holidays(holidays, day);
}

bool trading_calendar::is_session(const timestamp value) const noexcept {
    return is_trading_day(day_number(value));
}

// Half-open on both sides: the end day is never counted, which is what makes
// reversing the arguments negate the same set of days instead of shifting the
// window by one, and what makes an empty range report zero rather than one.
std::int64_t trading_calendar::busday_count(
    const std::int64_t start_day, const std::int64_t end_day) const noexcept {
    if (start_day == end_day) {
        return 0;
    }
    if (start_day < end_day) {
        std::int64_t count = 0;
        for (std::int64_t day = start_day; day < end_day; ++day) {
            if (is_trading_day(day)) {
                ++count;
            }
        }
        return count;
    }
    std::int64_t count = 0;
    for (std::int64_t day = end_day + 1; day <= start_day; ++day) {
        if (is_trading_day(day)) {
            ++count;
        }
    }
    return -count;
}

trading_calendar all_days_calendar() {
    trading_calendar calendar;
    for (bool& weekday : calendar.weekdays) {
        weekday = true;
    }
    return calendar;
}

trading_calendar business_day_calendar() {
    return trading_calendar{};
}

void deduplicate_sorted(std::vector<timestamp>& values) {
    if (values.empty()) {
        return;
    }
    std::size_t write = 1U;
    for (std::size_t read = 1U; read < values.size(); ++read) {
        if (values[read] != values[write - 1U]) {
            values[write++] = values[read];
        }
    }
    values.resize(write);
}

trading_calendar infer_trading_calendar(
    const std::vector<timestamp>& factor_dates,
    const std::vector<timestamp>& price_dates) {
    std::vector<timestamp> union_dates;
    union_dates.reserve(factor_dates.size() + price_dates.size());
    union_dates.insert(union_dates.end(), factor_dates.begin(),
                       factor_dates.end());
    union_dates.insert(union_dates.end(), price_dates.begin(),
                       price_dates.end());
    if (union_dates.empty()) {
        throw factor_data_error{
            "cannot infer a trading calendar from empty indexes"};
    }
    std::sort(union_dates.begin(), union_dates.end());
    deduplicate_sorted(union_dates);

    const std::int64_t first_day = day_number(union_dates.front());
    const std::int64_t last_day = day_number(union_dates.back());
    if (last_day < first_day || last_day - first_day > max_calendar_span_days) {
        throw factor_data_error{
            "calendar date span exceeds maximum supported range"};
    }

    trading_calendar calendar;
    for (bool& weekday : calendar.weekdays) {
        weekday = false;
    }
    std::vector<std::unordered_set<std::int64_t>> used_by_weekday(7U);
    for (const timestamp value : union_dates) {
        const std::int64_t day = day_number(value);
        const std::int64_t weekday = ((day % 7) + 7 + 3) % 7;
        used_by_weekday[static_cast<std::size_t>(weekday)].insert(day);
        calendar.weekdays[static_cast<std::size_t>(weekday)] = true;
    }
    const std::int64_t first_weekday = ((first_day % 7) + 7 + 3) % 7;
    for (std::size_t weekday = 0U; weekday < 7U; ++weekday) {
        if (!calendar.weekdays[weekday]) {
            continue;
        }
        const std::int64_t offset =
            (static_cast<std::int64_t>(weekday) - first_weekday + 7) % 7;
        for (std::int64_t day = first_day + offset; day <= last_day;
             day += 7) {
            if (!used_by_weekday[weekday].contains(day)) {
                calendar.holidays.push_back(day);
            }
        }
    }
    std::sort(calendar.holidays.begin(), calendar.holidays.end());
    deduplicate_sorted(calendar.holidays);
    return calendar;
}

timestamp add_custom_calendar_timedelta(const timestamp input,
                                        const std::int64_t delta,
                                        const trading_calendar& calendar) {
    const auto [whole_days, remainder] = split_day_and_nanos(delta);
    const std::int64_t rolled = roll_day(calendar, input, whole_days);
    const std::int64_t time_of_day = split_day_and_nanos(input).second;
    const std::int64_t subday_sum = time_of_day + remainder;
    const std::int64_t final_days = checked_add_i64(
        rolled, subday_sum / nanoseconds_per_day, "calendar timedelta overflow");
    const std::int64_t final_subday = subday_sum % nanoseconds_per_day;
    if (final_days == -106'752LL) {
        return checked_add_i64(-106'751LL * nanoseconds_per_day,
                               final_subday - nanoseconds_per_day,
                               "calendar timedelta overflow");
    }
    const std::int64_t base_ns = checked_mul_i64(
        final_days, nanoseconds_per_day, "calendar timedelta overflow");
    return checked_add_i64(base_ns, final_subday,
                           "calendar timedelta overflow");
}

std::vector<timestamp> add_custom_calendar_timedelta(
    const std::vector<timestamp>& input, const std::int64_t delta,
    const trading_calendar& calendar) {
    std::vector<timestamp> result;
    result.reserve(input.size());
    for (const timestamp value : input) {
        result.push_back(add_custom_calendar_timedelta(value, delta, calendar));
    }
    return result;
}

std::int64_t diff_custom_calendar_timedeltas(
    const timestamp start, const timestamp end,
    const trading_calendar& calendar) {
    // Only the whole-day part of the wall gap is replaced by the session count,
    // so a partial final day stays in the nanosecond remainder instead of being
    // rounded up into the number of trading days between the two timestamps.
    const std::int64_t start_day = day_number(start);
    const std::int64_t end_day = day_number(end);
    const std::int64_t actual_days = calendar.busday_count(start_day, end_day);
    const std::int64_t wall = checked_add_i64(
        end, checked_mul_i64(start, -1LL, "calendar timedelta overflow"),
        "calendar timedelta overflow");
    const std::int64_t component_days = split_day_and_nanos(wall).first;
    const std::int64_t skipped_days = checked_add_i64(
        component_days,
        checked_mul_i64(actual_days, -1LL, "calendar timedelta overflow"),
        "calendar timedelta overflow");
    const std::int64_t adjustment = checked_mul_i64(
        skipped_days, nanoseconds_per_day, "calendar timedelta overflow");
    return checked_add_i64(
        wall, checked_mul_i64(adjustment, -1LL, "calendar timedelta overflow"),
        "calendar timedelta overflow");
}

std::string timedelta_to_string(const std::int64_t delta) {
    const auto [days, initial_remainder] = split_day_and_nanos(delta);
    std::int64_t remainder = initial_remainder;
    const std::int64_t hours = remainder / nanoseconds_per_hour;
    remainder -= hours * nanoseconds_per_hour;
    const std::int64_t minutes = remainder / nanoseconds_per_minute;
    remainder -= minutes * nanoseconds_per_minute;
    const std::int64_t seconds = remainder / nanoseconds_per_second;
    remainder -= seconds * nanoseconds_per_second;
    const std::int64_t milliseconds = remainder / nanoseconds_per_millisecond;
    remainder -= milliseconds * nanoseconds_per_millisecond;
    const std::int64_t microseconds = remainder / nanoseconds_per_microsecond;
    const std::int64_t nanoseconds = remainder - microseconds * nanoseconds_per_microsecond;

    std::string result;
    if (days != 0) {
        result += std::to_string(days);
        result.push_back('D');
    }
    const std::pair<std::int64_t, const char*> components[] = {
        {hours, "h"}, {minutes, "m"}, {seconds, "s"},
        {milliseconds, "ms"}, {microseconds, "us"}, {nanoseconds, "ns"}};
    for (const auto& [value, suffix] : components) {
        if (value != 0) {
            result += std::to_string(value);
            result += suffix;
        }
    }
    return result;
}

std::vector<int> timedelta_strings_to_integers(
    const std::vector<std::string>& sequence) {
    std::vector<int> result;
    result.reserve(sequence.size());
    for (const std::string& label : sequence) {
        const std::int64_t nanoseconds = parse_timedelta_nanoseconds(label);
        const std::int64_t days = split_day_and_nanos(nanoseconds).first;
        if (days < std::numeric_limits<int>::min() ||
            days > std::numeric_limits<int>::max()) {
            throw factor_data_error{"timedelta day component is out of range"};
        }
        result.push_back(static_cast<int>(days));
    }
    return result;
}

std::int64_t parse_timedelta_nanoseconds(const std::string& label) {
    if (label.empty()) {
        throw factor_data_error{"timedelta label must not be empty"};
    }
    std::size_t position = 0U;
    bool negative = false;
    if (label[position] == '+' || label[position] == '-') {
        negative = label[position] == '-';
        ++position;
    }
    if (position == label.size()) {
        throw factor_data_error{"timedelta label must contain a component"};
    }
    const std::uint64_t max_magnitude =
        negative ? static_cast<std::uint64_t>(
                       std::numeric_limits<std::int64_t>::max()) +
                       1ULL
                 : static_cast<std::uint64_t>(
                       std::numeric_limits<std::int64_t>::max());
    std::uint64_t total = 0U;
    while (position < label.size()) {
        const auto value =
            static_cast<std::uint64_t>(parse_signed_number(label, position));
        if (position >= label.size()) {
            throw factor_data_error{"timedelta component must name a unit"};
        }
        const char unit = label[position];
        ++position;
        std::uint64_t multiplier = 0U;
        if ((unit == 'm' || unit == 'M' || unit == 'u' || unit == 'U' ||
             unit == 'n' || unit == 'N') &&
            position < label.size() &&
            (label[position] == 's' || label[position] == 'S')) {
            const char prefix = static_cast<char>(
                std::tolower(static_cast<unsigned char>(unit)));
            ++position;
            multiplier = static_cast<std::uint64_t>(
                prefix == 'm'   ? nanoseconds_per_millisecond
                : prefix == 'u' ? nanoseconds_per_microsecond
                                : 1LL);
        } else {
            multiplier = static_cast<std::uint64_t>(unit_multiplier(unit));
        }
        if (multiplier != 0U && value > max_magnitude / multiplier) {
            throw factor_data_error{"timedelta component is too large"};
        }
        const std::uint64_t term = value * multiplier;
        if (term > max_magnitude - total) {
            throw factor_data_error{"timedelta component is too large"};
        }
        total += term;
    }
    if (negative) {
        if (total == max_magnitude) {
            return std::numeric_limits<std::int64_t>::min();
        }
        return -static_cast<std::int64_t>(total);
    }
    return static_cast<std::int64_t>(total);
}

}  // namespace fincore
