#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace fincore::detail {

template <typename State, typename MakeElem, typename Combine, typename Eval>
inline void two_way_window_scan(const std::size_t length,
                                const std::size_t window,
                                MakeElem&& make_elem,
                                Combine&& combine,
                                Eval&& eval) {
    if (window == 0U || length < window) {
        return;
    }
    const std::size_t num_windows = length - window + 1U;
    if (window == 1U) {
        for (std::size_t index = 0U; index < length; ++index) {
            eval(index, make_elem(index));
        }
        return;
    }

    std::vector<State> suffix(window);
    for (std::size_t block_start = 0U; block_start < num_windows;
         block_start += window) {
        const std::size_t boundary = block_start + window;
        suffix[window - 1U] = make_elem(boundary - 1U);
        for (std::size_t offset = window - 1U; offset > 0U; --offset) {
            const std::size_t k = offset - 1U;
            suffix[k] = combine(make_elem(block_start + k), suffix[k + 1U]);
        }

        eval(block_start, suffix[0]);

        State prefix{};
        for (std::size_t offset = 1U;
             offset < window && block_start + offset < num_windows; ++offset) {
            const State elem = make_elem(boundary + offset - 1U);
            prefix = (offset == 1U) ? elem : combine(prefix, elem);
            eval(block_start + offset, combine(suffix[offset], prefix));
        }
    }
}

struct moment1d_state {
    std::size_t n = 0U;
    std::size_t nan_count = 0U;
    std::size_t inf_count = 0U;
    double mean = 0.0;
    double m2 = 0.0;
};

inline moment1d_state make_moment1d_elem(const double raw_value,
                                         const double shift) noexcept {
    if (std::isnan(raw_value)) {
        return {0U, 1U, 0U, 0.0, 0.0};
    }
    if (!std::isfinite(raw_value)) {
        return {0U, 0U, 1U, 0.0, 0.0};
    }
    const double shifted = raw_value - shift;
    if (!std::isfinite(shifted)) {
        return {0U, 0U, 1U, 0.0, 0.0};
    }
    return {1U, 0U, 0U, shifted, 0.0};
}

inline moment1d_state combine_moment1d(const moment1d_state& left,
                                       const moment1d_state& right) noexcept {
    moment1d_state out;
    out.nan_count = left.nan_count + right.nan_count;
    out.inf_count = left.inf_count + right.inf_count;
    if (out.inf_count > 0U) {
        return out;
    }
    if (left.n == 0U) {
        out.n = right.n;
        out.mean = right.mean;
        out.m2 = right.m2;
        return out;
    }
    if (right.n == 0U) {
        out.n = left.n;
        out.mean = left.mean;
        out.m2 = left.m2;
        return out;
    }
    out.n = left.n + right.n;
    const double total = static_cast<double>(out.n);
    const double right_weight = static_cast<double>(right.n) / total;
    const double delta = right.mean - left.mean;
    out.mean = left.mean + delta * right_weight;
    out.m2 = left.m2 + right.m2 +
             delta * delta * (static_cast<double>(left.n) * right_weight);
    if (!std::isfinite(out.mean) || !std::isfinite(out.m2)) {
        ++out.inf_count;
    }
    return out;
}

inline double direct_annual_volatility_span(const std::span<const double> values,
                                            const double annualization) noexcept {
    constexpr double qnan = std::numeric_limits<double>::quiet_NaN();
    std::size_t count = 0U;
    double sum = 0.0;
    for (const double v : values) {
        if (!std::isnan(v)) {
            sum += v;
            ++count;
        }
    }
    if (count < 2U) {
        return qnan;
    }
    const double avg = sum / static_cast<double>(count);
    double sq = 0.0;
    for (const double v : values) {
        if (!std::isnan(v)) {
            const double d = v - avg;
            sq += d * d;
        }
    }
    return std::sqrt(sq / static_cast<double>(count - 1U)) *
           std::sqrt(annualization);
}

inline double direct_sharpe_span(const std::span<const double> values,
                                 const double risk_free,
                                 const double annualization) noexcept {
    constexpr double qnan = std::numeric_limits<double>::quiet_NaN();
    std::size_t count = 0U;
    double sum = 0.0;
    for (const double v : values) {
        if (!std::isnan(v)) {
            sum += v - risk_free;
            ++count;
        }
    }
    if (count < 2U) {
        return qnan;
    }
    const double avg = sum / static_cast<double>(count);
    double sq = 0.0;
    for (const double v : values) {
        if (!std::isnan(v)) {
            const double ex = v - risk_free;
            const double d = ex - avg;
            sq += d * d;
        }
    }
    const double sd = std::sqrt(sq / static_cast<double>(count - 1U));
    return avg * std::sqrt(annualization) / sd;
}

struct sortino_state {
    std::size_t n = 0U;
    std::size_t inf_count = 0U;
    double sum_excess = 0.0;
    double sum_downside_sq = 0.0;
};

inline sortino_state make_sortino_elem(const double raw_value,
                                       const double required_return) noexcept {
    if (std::isnan(raw_value)) {
        return {};
    }
    if (!std::isfinite(raw_value)) {
        return {0U, 1U, 0.0, 0.0};
    }
    const double ex = raw_value - required_return;
    if (!std::isfinite(ex)) {
        return {0U, 1U, 0.0, 0.0};
    }
    const double down_sq = ex < 0.0 ? ex * ex : 0.0;
    if (!std::isfinite(down_sq)) {
        return {0U, 1U, 0.0, 0.0};
    }
    return {1U, 0U, ex, down_sq};
}

inline sortino_state combine_sortino(const sortino_state& left,
                                     const sortino_state& right) noexcept {
    sortino_state out;
    out.inf_count = left.inf_count + right.inf_count;
    if (out.inf_count > 0U) {
        return out;
    }
    out.n = left.n + right.n;
    out.sum_excess = left.sum_excess + right.sum_excess;
    out.sum_downside_sq = left.sum_downside_sq + right.sum_downside_sq;
    if (!std::isfinite(out.sum_excess) || !std::isfinite(out.sum_downside_sq)) {
        ++out.inf_count;
    }
    return out;
}

inline double direct_sortino_span(const std::span<const double> values,
                                  const double required_return,
                                  const double annualization) noexcept {
    constexpr double qnan = std::numeric_limits<double>::quiet_NaN();
    if (values.size() < 2U) {
        return qnan;
    }
    std::size_t count = 0U;
    double sum_ex = 0.0;
    double down_sq = 0.0;
    for (const double v : values) {
        if (!std::isnan(v)) {
            const double ex = v - required_return;
            sum_ex += ex;
            if (ex < 0.0) {
                down_sq += ex * ex;
            }
            ++count;
        }
    }
    if (count == 0U) {
        return qnan;
    }
    const double ann_mean = (sum_ex / static_cast<double>(count)) * annualization;
    const double ann_down =
        std::sqrt(down_sq / static_cast<double>(count)) * std::sqrt(annualization);
    return ann_mean / ann_down;
}

struct drawdown_state {
    std::size_t special_count = 0U;
    double gross = 1.0;
    double peak = 1.0;
    double trough = 1.0;
    double max_dd = 0.0;
};

inline drawdown_state make_drawdown_elem(const double raw_value,
                                         const bool propagate_nan) noexcept {
    if (std::isnan(raw_value)) {
        if (propagate_nan) {
            return {1U, 1.0, 1.0, 1.0, 0.0};
        }
        return {0U, 1.0, 1.0, 1.0, 0.0};
    }
    if (!std::isfinite(raw_value)) {
        return {1U, 1.0, 1.0, 1.0, 0.0};
    }
    const double g = 1.0 + raw_value;
    if (!(g > 1.0e-100 && g < 1.0e100)) {
        return {1U, 1.0, 1.0, 1.0, 0.0};
    }
    const double peak = g > 1.0 ? g : 1.0;
    const double trough = g < 1.0 ? g : 1.0;
    const double dd = g < 1.0 ? (g - 1.0) : 0.0;
    return {0U, g, peak, trough, dd};
}

inline drawdown_state combine_drawdown(const drawdown_state& left,
                                       const drawdown_state& right) noexcept {
    if (left.special_count > 0U || right.special_count > 0U) {
        return {left.special_count + right.special_count, 1.0, 1.0, 1.0, 0.0};
    }
    const double gross = left.gross * right.gross;
    if (!(gross > 1.0e-150 && gross < 1.0e150)) {
        return {1U, 1.0, 1.0, 1.0, 0.0};
    }
    const double scaled_peak = left.gross * right.peak;
    const double scaled_trough = left.gross * right.trough;
    const double cross_dd = (scaled_trough - left.peak) / left.peak;
    const double max_dd = std::min({left.max_dd, right.max_dd, cross_dd});
    return {0U, gross, std::max(left.peak, scaled_peak),
            std::min(left.trough, scaled_trough), max_dd};
}

inline double direct_max_drawdown_span(const std::span<const double> values,
                                       const bool propagate_nan) noexcept {
    constexpr double qnan = std::numeric_limits<double>::quiet_NaN();
    if (propagate_nan) {
        double wealth = 1.0;
        double running_maximum = 1.0;
        double result = 0.0;
        for (const double value : values) {
            wealth *= 1.0 + value;
            if (wealth > running_maximum) {
                running_maximum = wealth;
            }
            const double drawdown = (wealth - running_maximum) / running_maximum;
            if (!std::isnan(drawdown) &&
                (std::isnan(result) || drawdown < result)) {
                result = drawdown;
            }
        }
        return result;
    }
    double wealth = 100.0;
    double peak = wealth;
    double result = qnan;
    for (const double value : values) {
        wealth *= 1.0 + (std::isnan(value) ? 0.0 : value);
        peak = std::fmax(peak, wealth);
        const double drawdown = (wealth - peak) / peak;
        if (!std::isnan(drawdown) &&
            (std::isnan(result) || drawdown < result)) {
            result = drawdown;
        }
    }
    return result;
}

struct paired_cov_state {
    std::size_t n = 0U;
    std::size_t inf_count = 0U;
    double mean_x = 0.0;
    double mean_y = 0.0;
    double m2_x = 0.0;
    double c_xy = 0.0;
};

inline paired_cov_state make_paired_cov_elem(const double raw_x,
                                             const double raw_y,
                                             const double shift,
                                             const bool drop_inf) noexcept {
    if (std::isnan(raw_x) || std::isnan(raw_y)) {
        return {};
    }
    if (!std::isfinite(raw_x) || !std::isfinite(raw_y)) {
        return drop_inf ? paired_cov_state{}
                        : paired_cov_state{0U, 1U, 0.0, 0.0, 0.0, 0.0};
    }
    const double x = raw_x - shift;
    const double y = raw_y - shift;
    if (!std::isfinite(x) || !std::isfinite(y)) {
        return {0U, 1U, 0.0, 0.0, 0.0, 0.0};
    }
    return {1U, 0U, x, y, 0.0, 0.0};
}

inline paired_cov_state combine_paired_cov(
    const paired_cov_state& left, const paired_cov_state& right) noexcept {
    paired_cov_state out;
    out.inf_count = left.inf_count + right.inf_count;
    if (out.inf_count > 0U) {
        return out;
    }
    if (left.n == 0U) {
        return right;
    }
    if (right.n == 0U) {
        return left;
    }
    out.n = left.n + right.n;
    const double total = static_cast<double>(out.n);
    const double right_weight = static_cast<double>(right.n) / total;
    const double scale = static_cast<double>(left.n) * right_weight;
    const double dx = right.mean_x - left.mean_x;
    const double dy = right.mean_y - left.mean_y;
    out.mean_x = left.mean_x + dx * right_weight;
    out.mean_y = left.mean_y + dy * right_weight;
    out.m2_x = left.m2_x + right.m2_x + dx * dx * scale;
    out.c_xy = left.c_xy + right.c_xy + dx * dy * scale;
    if (!std::isfinite(out.mean_x) || !std::isfinite(out.mean_y) ||
        !std::isfinite(out.m2_x) || !std::isfinite(out.c_xy)) {
        ++out.inf_count;
    }
    return out;
}

inline std::pair<double, double> direct_alpha_beta_span(
    const std::span<const double> returns,
    const std::span<const double> benchmark,
    const double risk_free,
    const double annualization,
    const bool drop_inf) noexcept {
    constexpr double qnan = std::numeric_limits<double>::quiet_NaN();
    constexpr double min_var = 1.0e-30;
    std::size_t count = 0U;
    double b_sum = 0.0;
    for (std::size_t i = 0U; i < returns.size(); ++i) {
        const double r = returns[i];
        const double b = benchmark[i];
        const bool ok = drop_inf ? (std::isfinite(r) && std::isfinite(b))
                                 : (!std::isnan(r) && !std::isnan(b));
        if (ok) {
            b_sum += b - risk_free;
            ++count;
        }
    }
    if (count < 2U) {
        return {qnan, qnan};
    }
    const double b_mean = b_sum / static_cast<double>(count);
    double cov = 0.0;
    double b_var = 0.0;
    for (std::size_t i = 0U; i < returns.size(); ++i) {
        const double r = returns[i];
        const double b = benchmark[i];
        const bool ok = drop_inf ? (std::isfinite(r) && std::isfinite(b))
                                 : (!std::isnan(r) && !std::isnan(b));
        if (ok) {
            const double br = (b - risk_free) - b_mean;
            cov += br * (r - risk_free);
            b_var += br * br;
        }
    }
    cov /= static_cast<double>(count);
    b_var /= static_cast<double>(count);
    if (!(b_var >= min_var)) {
        return {qnan, qnan};
    }
    const double beta_val = cov / b_var;
    if (!std::isfinite(beta_val)) {
        return {qnan, qnan};
    }
    double total_alpha = 0.0;
    for (std::size_t i = 0U; i < returns.size(); ++i) {
        const double r = returns[i];
        const double b = benchmark[i];
        const bool ok = drop_inf ? (std::isfinite(r) && std::isfinite(b))
                                 : (!std::isnan(r) && !std::isnan(b));
        if (ok) {
            total_alpha += (r - risk_free) - beta_val * (b - risk_free);
        }
    }
    const double alpha_val =
        std::pow(1.0 + total_alpha / static_cast<double>(count), annualization) -
        1.0;
    return {std::isfinite(alpha_val) ? alpha_val : qnan, beta_val};
}

struct capture_side_state {
    std::size_t n = 0U;
    std::size_t special_count = 0U;
    double gross_r = 1.0;
    double gross_b = 1.0;
};

struct capture_both_state {
    capture_side_state up{};
    capture_side_state down{};
};

inline capture_side_state make_capture_side(const double r,
                                            const double b) noexcept {
    const double gr = 1.0 + r;
    const double gb = 1.0 + b;
    if (!(gr > 1.0e-100 && gr < 1.0e100 && gb > 1.0e-100 && gb < 1.0e100)) {
        return {1U, 1U, 1.0, 1.0};
    }
    return {1U, 0U, gr, gb};
}

inline capture_side_state combine_capture_side(
    const capture_side_state& left, const capture_side_state& right) noexcept {
    capture_side_state out;
    out.n = left.n + right.n;
    out.special_count = left.special_count + right.special_count;
    if (out.special_count > 0U) {
        return out;
    }
    out.gross_r = left.gross_r * right.gross_r;
    out.gross_b = left.gross_b * right.gross_b;
    if (!(out.gross_r > 1.0e-150 && out.gross_r < 1.0e150 &&
          out.gross_b > 1.0e-150 && out.gross_b < 1.0e150)) {
        ++out.special_count;
    }
    return out;
}

inline capture_both_state make_capture_both_elem(const double r,
                                                 const double b) noexcept {
    if (!std::isfinite(r) || !std::isfinite(b)) {
        return {};
    }
    if (b > 0.0) {
        return {make_capture_side(r, b), {}};
    }
    if (b < 0.0) {
        return {{}, make_capture_side(r, b)};
    }
    return {};
}

inline capture_both_state combine_capture_both(
    const capture_both_state& left, const capture_both_state& right) noexcept {
    return {combine_capture_side(left.up, right.up),
            combine_capture_side(left.down, right.down)};
}

inline double eval_capture_side_fast(const capture_side_state& state,
                                     const double annualization) noexcept {
    constexpr double qnan = std::numeric_limits<double>::quiet_NaN();
    if (state.n == 0U) {
        return qnan;
    }
    const double scale = annualization / static_cast<double>(state.n);
    const double ann_r = std::pow(state.gross_r, scale) - 1.0;
    const double ann_b = std::pow(state.gross_b, scale) - 1.0;
    if (!std::isfinite(ann_r) || !std::isfinite(ann_b) || ann_b == 0.0) {
        return qnan;
    }
    const double q = ann_r / ann_b;
    return std::isfinite(q) ? q : qnan;
}

inline double direct_capture_side_span(const std::span<const double> returns,
                                       const std::span<const double> benchmark,
                                       const double annualization,
                                       const bool positive) noexcept {
    constexpr double qnan = std::numeric_limits<double>::quiet_NaN();
    std::size_t count = 0U;
    double wealth_r = 1.0;
    double wealth_b = 1.0;
    for (std::size_t i = 0U; i < returns.size(); ++i) {
        const double r = returns[i];
        const double b = benchmark[i];
        if (!std::isfinite(r) || !std::isfinite(b)) {
            continue;
        }
        if (positive ? (b > 0.0) : (b < 0.0)) {
            wealth_r *= 1.0 + r;
            wealth_b *= 1.0 + b;
            ++count;
        }
    }
    if (count == 0U) {
        return qnan;
    }
    const double scale = annualization / static_cast<double>(count);
    const double ann_r =
        wealth_r <= 0.0 ? -1.0 : (std::pow(wealth_r, scale) - 1.0);
    const double ann_b =
        wealth_b <= 0.0 ? -1.0 : (std::pow(wealth_b, scale) - 1.0);
    if (!std::isfinite(ann_r) || !std::isfinite(ann_b) || ann_b == 0.0) {
        return qnan;
    }
    const double q = ann_r / ann_b;
    return std::isfinite(q) ? q : qnan;
}

}  // namespace fincore::detail
