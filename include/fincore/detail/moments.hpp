#pragma once

#include <fincore/detail/rolling_scan.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <span>

namespace fincore::detail {

struct online_moments {
    std::size_t count = 0U;
    double mean = 0.0;
    double m2 = 0.0;
    double m3 = 0.0;
    double m4 = 0.0;

    constexpr void push(const double value) noexcept {
        if (!std::isfinite(value)) {
            return;
        }
        const std::size_t n1 = count;
        ++count;
        const double n = static_cast<double>(count);
        const double delta = value - mean;
        const double delta_n = delta / n;
        const double delta_n2 = delta_n * delta_n;
        const double term1 = delta * delta_n * static_cast<double>(n1);
        mean += delta_n;
        m4 += term1 * delta_n2 * (n * n - 3.0 * n + 3.0) +
              6.0 * delta_n2 * m2 - 4.0 * delta_n * m3;
        m3 += term1 * delta_n * (n - 2.0) - 3.0 * delta_n * m2;
        m2 += term1;
    }

    [[nodiscard]] static constexpr online_moments merge(
        const online_moments& lhs, const online_moments& rhs) noexcept {
        if (lhs.count == 0U) {
            return rhs;
        }
        if (rhs.count == 0U) {
            return lhs;
        }
        online_moments combined;
        combined.count = lhs.count + rhs.count;
        const double na = static_cast<double>(lhs.count);
        const double nb = static_cast<double>(rhs.count);
        const double n = static_cast<double>(combined.count);
        const double delta = rhs.mean - lhs.mean;
        const double delta2 = delta * delta;
        const double delta3 = delta2 * delta;
        const double delta4 = delta2 * delta2;

        combined.mean = lhs.mean + delta * (nb / n);
        combined.m2 = lhs.m2 + rhs.m2 + delta2 * (na * nb / n);
        combined.m3 = lhs.m3 + rhs.m3 +
                      delta3 * (na * nb * (na - nb) / (n * n)) +
                      3.0 * delta * (na * rhs.m2 - nb * lhs.m2) / n;
        combined.m4 =
            lhs.m4 + rhs.m4 +
            delta4 * (na * nb * (na * na - na * nb + nb * nb) / (n * n * n)) +
            6.0 * delta2 * (na * na * rhs.m2 + nb * nb * lhs.m2) / (n * n) +
            4.0 * delta * (na * rhs.m3 - nb * lhs.m3) / n;
        return combined;
    }

    [[nodiscard]] constexpr double population_variance() const noexcept {
        if (count == 0U) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        return m2 / static_cast<double>(count);
    }

    [[nodiscard]] constexpr double sample_variance() const noexcept {
        if (count < 2U) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        return m2 / static_cast<double>(count - 1U);
    }

    [[nodiscard]] inline double sample_std() const noexcept {
        const double var = sample_variance();
        return std::isnan(var) ? var : std::sqrt(var);
    }

    [[nodiscard]] inline double population_skewness() const noexcept {
        if (count < 3U || !(m2 > 0.0)) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        return std::sqrt(static_cast<double>(count)) * m3 /
               std::pow(m2, 1.5);
    }

    [[nodiscard]] inline double excess_kurtosis() const noexcept {
        if (count < 4U || !(m2 > 0.0)) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        return static_cast<double>(count) * m4 / (m2 * m2) - 3.0;
    }
};

[[nodiscard]] inline online_moments summarize_finite_moments(
    const std::span<const double> values) noexcept {
    online_moments acc;
    for (const double v : values) {
        acc.push(v);
    }
    return acc;
}

}  // namespace fincore::detail
