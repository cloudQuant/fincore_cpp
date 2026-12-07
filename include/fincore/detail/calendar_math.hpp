#pragma once

#include <fincore/dataframe.hpp>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fincore::detail {

inline constexpr std::int64_t nanoseconds_per_utc_day = 86'400'000'000'000LL;

[[nodiscard]] constexpr std::int64_t floor_div_i64(
    const std::int64_t value, const std::int64_t unit) noexcept {
    std::int64_t quotient = value / unit;
    if ((value % unit != 0) && ((value < 0) != (unit < 0))) {
        --quotient;
    }
    return quotient;
}

[[nodiscard]] constexpr std::pair<std::int64_t, std::int64_t>
floor_divmod_utc_day(const timestamp ts) noexcept {
    std::int64_t quotient = ts / nanoseconds_per_utc_day;
    std::int64_t remainder = ts % nanoseconds_per_utc_day;
    if (remainder < 0) {
        --quotient;
        remainder += nanoseconds_per_utc_day;
    }
    return {quotient, remainder};
}

[[nodiscard]] constexpr std::int64_t utc_day_count(
    const timestamp ts) noexcept {
    return floor_div_i64(ts, nanoseconds_per_utc_day);
}

[[nodiscard]] constexpr timestamp utc_day_floor(const timestamp ts) noexcept {
    return static_cast<timestamp>(
        utc_day_count(ts) * nanoseconds_per_utc_day);
}

[[nodiscard]] constexpr double elapsed_utc_days(const timestamp start,
                                                const timestamp end) noexcept {
    const auto [end_days, end_rem] = floor_divmod_utc_day(end);
    const auto [start_days, start_rem] = floor_divmod_utc_day(start);
    std::int64_t days = end_days - start_days;
    const std::int64_t rem = end_rem - start_rem;
    if (rem < 0) {
        --days;
    } else if (rem >= nanoseconds_per_utc_day) {
        ++days;
    }
    return static_cast<double>(days);
}

[[nodiscard]] constexpr std::size_t business_days_inclusive(
    const timestamp start, const timestamp end) noexcept {
    if (end < start) {
        return 0U;
    }
    const std::int64_t start_day = utc_day_count(start);
    const std::int64_t end_day = utc_day_count(end);
    const auto total_days =
        static_cast<std::uint64_t>(end_day) -
        static_cast<std::uint64_t>(start_day) + 1ULL;
    const std::uint64_t full_weeks = total_days / 7ULL;
    const std::uint64_t remainder = total_days % 7ULL;
    std::size_t count = static_cast<std::size_t>(full_weeks * 5ULL);
    // 1970-01-01 (day 0) is Thursday -> Monday=0..Thursday=3..Sunday=6.
    const std::int64_t start_weekday = ((start_day % 7) + 7 + 3) % 7;
    for (std::uint64_t offset = 0ULL; offset < remainder; ++offset) {
        if ((start_weekday + static_cast<std::int64_t>(offset)) % 7 < 5) {
            ++count;
        }
    }
    return count;
}

}  // namespace fincore::detail
