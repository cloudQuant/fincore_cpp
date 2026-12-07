#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace fincore::detail {

[[nodiscard]] inline double linear_quantile_inplace(
    const std::span<double> values, const double q) {
    constexpr double qnan = std::numeric_limits<double>::quiet_NaN();
    if (values.empty() || !std::isfinite(q) || q < 0.0 || q > 1.0) {
        return qnan;
    }

    const double pos = q * static_cast<double>(values.size() - 1U);
    const auto lower = static_cast<std::size_t>(std::floor(pos));
    const auto upper = static_cast<std::size_t>(std::ceil(pos));
    std::nth_element(values.begin(),
                     values.begin() + static_cast<std::ptrdiff_t>(lower),
                     values.end());
    const double lower_val = values[lower];
    if (lower == upper) {
        return lower_val;
    }
    const double upper_val = *std::min_element(
        values.begin() + static_cast<std::ptrdiff_t>(lower + 1U), values.end());
    return lower_val +
           (pos - static_cast<double>(lower)) * (upper_val - lower_val);
}

[[nodiscard]] inline double linear_quantile(
    const std::span<const double> values, const double q) {
    constexpr double qnan = std::numeric_limits<double>::quiet_NaN();
    if (values.empty() || !std::isfinite(q) || q < 0.0 || q > 1.0) {
        return qnan;
    }
    std::vector<double> scratch{values.begin(), values.end()};
    return linear_quantile_inplace(std::span<double>{scratch}, q);
}

[[nodiscard]] inline std::pair<double, double> linear_quantile_pair_inplace(
    const std::span<double> values, const double q_low, const double q_high) {
    constexpr double qnan = std::numeric_limits<double>::quiet_NaN();
    if (values.empty() || !std::isfinite(q_low) || !std::isfinite(q_high) ||
        q_low < 0.0 || q_high > 1.0 || q_low > q_high) {
        return {qnan, qnan};
    }
    if (q_low == q_high) {
        const double v = linear_quantile_inplace(values, q_low);
        return {v, v};
    }

    const double pos_hi = q_high * static_cast<double>(values.size() - 1U);
    const auto lo_hi = static_cast<std::size_t>(std::floor(pos_hi));
    const auto up_hi = static_cast<std::size_t>(std::ceil(pos_hi));
    std::nth_element(values.begin(),
                     values.begin() + static_cast<std::ptrdiff_t>(lo_hi),
                     values.end());
    const double hi_lower_val = values[lo_hi];
    double high_result = hi_lower_val;
    if (lo_hi != up_hi) {
        const double hi_upper_val = *std::min_element(
            values.begin() + static_cast<std::ptrdiff_t>(lo_hi + 1U),
            values.end());
        high_result = hi_lower_val +
                      (pos_hi - static_cast<double>(lo_hi)) *
                          (hi_upper_val - hi_lower_val);
    }

    // Partitioning at lo_hi placed all elements <= values[lo_hi] in [0..lo_hi],
    // so the lower quantile only needs to partition the prefix [0..lo_hi + 1)!
    const double pos_lo = q_low * static_cast<double>(values.size() - 1U);
    const auto lo_lo = static_cast<std::size_t>(std::floor(pos_lo));
    const auto up_lo = static_cast<std::size_t>(std::ceil(pos_lo));
    const std::size_t prefix_end = std::min(values.size(), lo_hi + 1U);
    std::nth_element(values.begin(),
                     values.begin() + static_cast<std::ptrdiff_t>(lo_lo),
                     values.begin() + static_cast<std::ptrdiff_t>(prefix_end));
    const double lo_lower_val = values[lo_lo];
    double low_result = lo_lower_val;
    if (lo_lo != up_lo) {
        const double lo_upper_val = *std::min_element(
            values.begin() + static_cast<std::ptrdiff_t>(lo_lo + 1U),
            values.begin() + static_cast<std::ptrdiff_t>(prefix_end));
        low_result = lo_lower_val +
                     (pos_lo - static_cast<double>(lo_lo)) *
                         (lo_upper_val - lo_lower_val);
    }
    return {low_result, high_result};
}

[[nodiscard]] inline double median_inplace(const std::span<double> values) {
    if (values.empty()) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const std::size_t mid = values.size() / 2U;
    std::nth_element(values.begin(),
                     values.begin() + static_cast<std::ptrdiff_t>(mid),
                     values.end());
    const double upper = values[mid];
    if ((values.size() & 1U) != 0U) {
        return upper;
    }
    const double lower = *std::max_element(
        values.begin(), values.begin() + static_cast<std::ptrdiff_t>(mid));
    return 0.5 * (lower + upper);
}

}  // namespace fincore::detail
