#include <fincore/metrics/perf_stats.hpp>

#include <fincore/metrics/alpha_beta.hpp>
#include <fincore/metrics/drawdown.hpp>
#include <fincore/metrics/ratios.hpp>
#include <fincore/metrics/returns.hpp>
#include <fincore/metrics/risk.hpp>
#include <fincore/metrics/stats.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fincore {
namespace {

constexpr double nan = std::numeric_limits<double>::quiet_NaN();
constexpr std::size_t bootstrap_metric_count = 13U;

double linear_percentile(const std::vector<double>& sorted,
                         const double percentile) {
    if (sorted.empty()) {
        return nan;
    }
    const double virtual_index =
        static_cast<double>(sorted.size() - 1) * (percentile / 100.0);
    const auto lower = static_cast<std::size_t>(std::floor(virtual_index));
    const auto upper = static_cast<std::size_t>(std::ceil(virtual_index));
    if (lower == upper) {
        return sorted[lower];
    }
    const double difference = sorted[upper] - sorted[lower];
    const double fraction = virtual_index - static_cast<double>(lower);
    return fraction < 0.5
               ? sorted[lower] + difference * fraction
               : sorted[upper] - difference * (1.0 - fraction);
}

struct population_rank_table {
    std::vector<double> unique_sorted;
    std::vector<std::uint32_t> slot_to_rank;

    explicit population_rank_table(const std::span<const double> values) {
        const std::size_t n = values.size();
        slot_to_rank.resize(n);
        std::vector<std::size_t> order(n);
        std::iota(order.begin(), order.end(), 0U);
        std::sort(order.begin(), order.end(),
                  [&values](const std::size_t a, const std::size_t b) {
                      return values[a] < values[b];
                  });
        unique_sorted.reserve(n);
        for (std::size_t pos = 0U; pos < n; ++pos) {
            const double val = values[order[pos]];
            if (unique_sorted.empty() || val != unique_sorted.back()) {
                unique_sorted.push_back(val);
            }
            slot_to_rank[order[pos]] =
                static_cast<std::uint32_t>(unique_sorted.size() - 1U);
        }
    }
};

std::pair<double, double> percentiles_05_95_from_rank_counts(
    const std::span<const double> unique_sorted,
    const std::span<const std::uint32_t> rank_counts,
    const std::size_t total_n) {
    if (total_n == 0U) {
        return {nan, nan};
    }
    if (total_n == 1U || unique_sorted.size() == 1U) {
        for (std::size_t r = 0U; r < rank_counts.size(); ++r) {
            if (rank_counts[r] > 0U) {
                return {unique_sorted[r], unique_sorted[r]};
            }
        }
        return {nan, nan};
    }

    const double pos05 = 0.05 * static_cast<double>(total_n - 1U);
    const auto lo05 = static_cast<std::size_t>(std::floor(pos05));
    const auto hi05 = static_cast<std::size_t>(std::ceil(pos05));

    const double pos95 = 0.95 * static_cast<double>(total_n - 1U);
    const auto lo95 = static_cast<std::size_t>(std::floor(pos95));
    const auto hi95 = static_cast<std::size_t>(std::ceil(pos95));

    // Scan from left for lo05 and hi05 (~5% of buckets).
    std::size_t cum = 0U;
    double v_lo05 = unique_sorted.front();
    double v_hi05 = unique_sorted.front();
    bool got_lo05 = false;
    for (std::size_t r = 0U; r < rank_counts.size(); ++r) {
        const std::size_t c = rank_counts[r];
        if (c == 0U) {
            continue;
        }
        const std::size_t next_cum = cum + c;
        if (!got_lo05 && next_cum > lo05) {
            v_lo05 = unique_sorted[r];
            got_lo05 = true;
        }
        if (got_lo05 && next_cum > hi05) {
            v_hi05 = unique_sorted[r];
            break;
        }
        cum = next_cum;
    }
    const double p05 =
        v_lo05 + (pos05 - static_cast<double>(lo05)) * (v_hi05 - v_lo05);

    // Scan from right for hi95 and lo95 (~5% of buckets).
    std::size_t rem = total_n;
    double v_hi95 = unique_sorted.back();
    double v_lo95 = unique_sorted.back();
    bool got_hi95 = false;
    for (std::size_t r = rank_counts.size(); r > 0U; --r) {
        const std::size_t idx = r - 1U;
        const std::size_t c = rank_counts[idx];
        if (c == 0U) {
            continue;
        }
        const std::size_t prev_cum = rem - c;
        if (!got_hi95 && prev_cum <= hi95) {
            v_hi95 = unique_sorted[idx];
            got_hi95 = true;
        }
        if (got_hi95 && prev_cum <= lo95) {
            v_lo95 = unique_sorted[idx];
            break;
        }
        rem = prev_cum;
    }
    const double p95 =
        v_lo95 + (pos95 - static_cast<double>(lo95)) * (v_hi95 - v_lo95);
    return {p05, p95};
}

struct bootstrap_workspace {
    std::vector<double> valid;
    std::vector<double> finite;
    std::vector<double> log_cum;
    std::vector<double> sort_buf;
    std::vector<std::uint32_t> rank_counts;

    explicit bootstrap_workspace(const std::size_t capacity,
                                 const std::size_t rank_count = 0U) {
        valid.reserve(capacity);
        finite.reserve(capacity);
        log_cum.reserve(capacity);
        sort_buf.reserve(capacity);
        rank_counts.assign(rank_count, 0U);
    }
};

std::pair<double, double> select_percentiles_05_95(std::vector<double>& buf) {
    const std::size_t n = buf.size();
    if (n == 0U) {
        return {nan, nan};
    }
    if (n == 1U) {
        return {buf[0], buf[0]};
    }

    const double pos05 = 0.05 * static_cast<double>(n - 1U);
    const auto lo05 = static_cast<std::size_t>(std::floor(pos05));
    const auto hi05 = static_cast<std::size_t>(std::ceil(pos05));

    const double pos95 = 0.95 * static_cast<double>(n - 1U);
    const auto lo95 = static_cast<std::size_t>(std::floor(pos95));
    const auto hi95 = static_cast<std::size_t>(std::ceil(pos95));

    std::nth_element(buf.begin(),
                     buf.begin() + static_cast<std::ptrdiff_t>(lo05),
                     buf.end());
    const double v_lo05 = buf[lo05];
    const double v_hi05 =
        (hi05 == lo05)
            ? v_lo05
            : *std::min_element(
                  buf.begin() + static_cast<std::ptrdiff_t>(lo05 + 1U),
                  buf.end());
    const double p05 =
        v_lo05 + (pos05 - static_cast<double>(lo05)) * (v_hi05 - v_lo05);

    double v_lo95 = v_lo05;
    double v_hi95 = v_hi05;
    if (lo95 > lo05) {
        std::nth_element(buf.begin() + static_cast<std::ptrdiff_t>(lo05 + 1U),
                         buf.begin() + static_cast<std::ptrdiff_t>(lo95),
                         buf.end());
        v_lo95 = buf[lo95];
        v_hi95 =
            (hi95 == lo95)
                ? v_lo95
                : *std::min_element(
                      buf.begin() + static_cast<std::ptrdiff_t>(lo95 + 1U),
                      buf.end());
    } else if (hi95 != hi05) {
        v_hi95 =
            (hi95 == lo95)
                ? v_lo95
                : *std::min_element(
                      buf.begin() + static_cast<std::ptrdiff_t>(lo95 + 1U),
                      buf.end());
    }
    const double p95 =
        v_lo95 + (pos95 - static_cast<double>(lo95)) * (v_hi95 - v_lo95);
    return {p05, p95};
}

void evaluate_bootstrap_metrics_all_finite(
    const std::span<const double> sample,
    const std::span<const double> sample_log1p,
    const bool all_log1p_finite,
    const std::span<const double> unique_sorted,
    const std::span<const std::uint32_t> rank_counts,
    const double annualization,
    std::array<double, bootstrap_metric_count>& out) {
    const std::size_t n = sample.size();
    if (n == 0U) {
        out.fill(nan);
        return;
    }

    // 1. Pure branchless SIMD pass for additive statistics.
    double total = 0.0;
    double gains = 0.0;
    double losses = 0.0;
    double squared_downside = 0.0;
    const double* s_ptr = sample.data();
    for (std::size_t i = 0U; i < n; ++i) {
        const double v = s_ptr[i];
        total += v;
        const double pos = v > 0.0 ? v : 0.0;
        const double neg = v < 0.0 ? v : 0.0;
        gains += pos;
        losses -= neg;
        squared_downside += neg * neg;
    }

    // 2. Prefix scan pass for wealth, drawdown, and cumulative log returns
    // (with O(1) accumulator algebra for Stability so zero ws.log_cum writes!).
    double wealth = 1.0;
    double dd_wealth = 100.0;
    double dd_peak = 100.0;
    double min_trough = 100.0;
    double max_dd = 0.0;
    bool dd_fallback = false;

    const bool log_ok = all_log1p_finite && (n >= 2U);
    double cumulative_log = 0.0;
    double log_sum = 0.0;
    double log_sq_sum = 0.0;
    double log_idx_sum = 0.0;
    const double* l_ptr = sample_log1p.data();

    for (std::size_t i = 0U; i < n; ++i) {
        const double factor = 1.0 + s_ptr[i];
        wealth *= factor;
        dd_wealth *= factor;
        if (!std::isfinite(dd_wealth) || dd_wealth <= 0.0) {
            dd_fallback = true;
        } else if (dd_wealth >= dd_peak) {
            if (min_trough < dd_peak) {
                const double dd = (min_trough - dd_peak) / dd_peak;
                if (dd < max_dd) {
                    max_dd = dd;
                }
            }
            dd_peak = dd_wealth;
            min_trough = dd_wealth;
        } else if (dd_wealth < min_trough) {
            min_trough = dd_wealth;
        }

        if (log_ok) {
            cumulative_log += l_ptr[i];
            log_sum += cumulative_log;
            log_sq_sum += cumulative_log * cumulative_log;
            log_idx_sum += static_cast<double>(i) * cumulative_log;
        }
    }

    if (!dd_fallback) {
        if (min_trough < dd_peak) {
            const double dd = (min_trough - dd_peak) / dd_peak;
            if (dd < max_dd) {
                max_dd = dd;
            }
        }
    } else {
        dd_wealth = 100.0;
        dd_peak = 100.0;
        max_dd = nan;
        for (const double v : sample) {
            dd_wealth *= 1.0 + v;
            dd_peak = std::fmax(dd_peak, dd_wealth);
            const double dd = (dd_wealth - dd_peak) / dd_peak;
            if (!std::isnan(dd) && (std::isnan(max_dd) || dd < max_dd)) {
                max_dd = dd;
            }
        }
    }

    const double cum_ret = wealth - 1.0;
    const double ending_wealth = cum_ret + 1.0;
    const double fn = static_cast<double>(n);
    const double ann_ret =
        ending_wealth <= 0.0
            ? -1.0
            : std::pow(ending_wealth, annualization / fn) - 1.0;

    double calmar = nan;
    if (max_dd < 0.0) {
        const double abs_dd = std::fabs(max_dd);
        if (abs_dd != 0.0) {
            const double q = ann_ret / abs_dd;
            calmar = std::isfinite(q) ? q : nan;
        }
    }

    // 3. Pure SIMD pass for central moments m2, m3, m4.
    const double mean = total / fn;
    const double sqrt_ann = std::sqrt(annualization);
    double m2_tot = 0.0;
    double m3_tot = 0.0;
    double m4_tot = 0.0;
    for (std::size_t i = 0U; i < n; ++i) {
        const double dev = s_ptr[i] - mean;
        const double sq = dev * dev;
        m2_tot += sq;
        m3_tot += sq * dev;
        m4_tot += sq * sq;
    }

    double ann_vol = nan;
    double sharpe = nan;
    double sortino = nan;
    if (n >= 2U) {
        const double sample_std =
            std::sqrt(m2_tot / static_cast<double>(n - 1U));
        ann_vol = sample_std * sqrt_ann;
        sharpe = mean * sqrt_ann / sample_std;

        const double ann_mean = mean * annualization;
        const double ann_downside =
            std::sqrt(squared_downside / fn) * sqrt_ann;
        sortino = ann_mean / ann_downside;
    }

    double omega = nan;
    if (n >= 2U && losses > 0.0 && std::isfinite(gains) &&
        std::isfinite(losses)) {
        const double q = gains / losses;
        omega = std::isfinite(q) ? q : nan;
    }

    double stability = nan;
    if (log_ok && std::isfinite(log_sum) && std::isfinite(log_sq_sum) &&
        std::isfinite(log_idx_sum)) {
        const double mean_time = (fn - 1.0) / 2.0;
        const double mean_response = log_sum / fn;
        const double time_ss = fn * (fn * fn - 1.0) / 12.0;
        const double resp_ss = log_sq_sum - fn * mean_response * mean_response;
        const double cross_sum = log_idx_sum - mean_time * log_sum;
        // Guard against cancellation if cumulative log returns are near-constant
        if (time_ss > 0.0 && resp_ss > 1.0e-24 * log_sq_sum &&
            std::isfinite(cross_sum)) {
            const double r2 = (cross_sum * cross_sum) / (time_ss * resp_ss);
            stability = std::isfinite(r2) ? std::clamp(r2, 0.0, 1.0) : nan;
        } else if (time_ss > 0.0) {
            double exact_resp_ss = 0.0;
            double exact_cross = 0.0;
            double c_log = 0.0;
            for (std::size_t pos = 0U; pos < n; ++pos) {
                c_log += l_ptr[pos];
                const double tr = static_cast<double>(pos) - mean_time;
                const double rr = c_log - mean_response;
                exact_resp_ss += rr * rr;
                exact_cross += tr * rr;
            }
            if (exact_resp_ss > 0.0 && std::isfinite(exact_cross)) {
                const double r2 =
                    (exact_cross * exact_cross) / (time_ss * exact_resp_ss);
                stability = std::isfinite(r2) ? r2 : nan;
            }
        }
    }

    double skew = nan;
    double kurt = nan;
    if (n >= 3U) {
        const double m2 = m2_tot / fn;
        const double m3 = m3_tot / fn;
        const double m4 = m4_tot / fn;
        if (m2 > 0.0 && std::isfinite(m2)) {
            if (std::isfinite(m3)) {
                const double denom = m2 * std::sqrt(m2);
                if (denom > 0.0 && std::isfinite(denom)) {
                    const double s = m3 / denom;
                    skew = std::isfinite(s) ? s : nan;
                }
            }
            if (n >= 4U && std::isfinite(m4)) {
                const double denom = m2 * m2;
                if (denom > 0.0 && std::isfinite(denom)) {
                    const double k = m4 / denom - 3.0;
                    kurt = std::isfinite(k) ? k : nan;
                }
            }
        }
    }

    const auto [p05, p95] =
        percentiles_05_95_from_rank_counts(unique_sorted, rank_counts, n);
    double tail = nan;
    const double abs_p05 = std::abs(p05);
    if (abs_p05 != 0.0) {
        tail = std::abs(p95) / abs_p05;
    }

    out[0] = ann_ret;
    out[1] = cum_ret;
    out[2] = ann_vol;
    out[3] = sharpe;
    out[4] = calmar;
    out[5] = stability;
    out[6] = max_dd;
    out[7] = omega;
    out[8] = sortino;
    out[9] = skew;
    out[10] = kurt;
    out[11] = tail;
    out[12] = p05;
}

void evaluate_bootstrap_metrics_general(
    const std::span<const double> sample,
    const double annualization,
    bootstrap_workspace& ws,
    std::array<double, bootstrap_metric_count>& out) {
    const std::size_t total_count = sample.size();
    if (total_count == 0U) {
        out.fill(nan);
        return;
    }

    ws.valid.clear();
    ws.finite.clear();

    double wealth = 1.0;
    double dd_wealth = 100.0;
    double dd_peak = 100.0;
    double max_dd = nan;

    for (const double value : sample) {
        const double adjusted = std::isnan(value) ? 0.0 : value;
        wealth *= 1.0 + adjusted;
        dd_wealth *= 1.0 + adjusted;
        dd_peak = std::fmax(dd_peak, dd_wealth);
        const double dd = (dd_wealth - dd_peak) / dd_peak;
        if (!std::isnan(dd) && (std::isnan(max_dd) || dd < max_dd)) {
            max_dd = dd;
        }
        if (!std::isnan(value)) {
            ws.valid.push_back(value);
            if (std::isfinite(value)) {
                ws.finite.push_back(value);
            }
        }
    }

    const double cum_ret = wealth - 1.0;
    const double ending_wealth = cum_ret + 1.0;
    const double ann_ret =
        ending_wealth <= 0.0
            ? -1.0
            : std::pow(ending_wealth,
                       annualization / static_cast<double>(total_count)) -
                  1.0;

    double calmar = nan;
    if (max_dd < 0.0) {
        const double abs_dd = std::fabs(max_dd);
        if (abs_dd != 0.0) {
            const double q = ann_ret / abs_dd;
            calmar = std::isfinite(q) ? q : nan;
        }
    }

    const std::size_t valid_count = ws.valid.size();
    double ann_vol = nan;
    double sharpe = nan;
    double sortino = nan;

    if (valid_count > 0U) {
        double valid_total = 0.0;
        double squared_downside = 0.0;
        for (const double value : ws.valid) {
            valid_total += value;
            if (value < 0.0) {
                squared_downside += value * value;
            }
        }
        const double valid_mean =
            valid_total / static_cast<double>(valid_count);
        const double sqrt_ann = std::sqrt(annualization);

        if (valid_count >= 2U) {
            double sq_dev = 0.0;
            for (const double value : ws.valid) {
                const double dev = value - valid_mean;
                sq_dev += dev * dev;
            }
            const double sample_std =
                std::sqrt(sq_dev / static_cast<double>(valid_count - 1U));
            ann_vol = sample_std * sqrt_ann;
            sharpe = valid_mean * sqrt_ann / sample_std;
        }

        if (total_count >= 2U) {
            const double ann_mean = valid_mean * annualization;
            const double ann_downside =
                std::sqrt(squared_downside / static_cast<double>(valid_count)) *
                sqrt_ann;
            sortino = ann_mean / ann_downside;
        }
    }

    const std::size_t finite_count = ws.finite.size();
    double stability = nan;
    double omega = nan;
    double skew = nan;
    double kurt = nan;
    double tail = nan;
    double daily_var = nan;

    if (finite_count >= 2U) {
        double gains = 0.0;
        double losses = 0.0;
        ws.log_cum.clear();
        double cumulative_log = 0.0;
        double log_total = 0.0;
        bool log_ok = true;

        for (const double value : ws.finite) {
            if (value > 0.0) {
                gains += value;
            } else if (value < 0.0) {
                losses -= value;
            }
            if (log_ok) {
                const double lr = std::log1p(value);
                if (!std::isfinite(lr)) {
                    log_ok = false;
                } else {
                    cumulative_log += lr;
                    if (!std::isfinite(cumulative_log)) {
                        log_ok = false;
                    } else {
                        ws.log_cum.push_back(cumulative_log);
                        log_total += cumulative_log;
                    }
                }
            }
        }

        if (losses > 0.0 && std::isfinite(gains) && std::isfinite(losses)) {
            const double q = gains / losses;
            omega = std::isfinite(q) ? q : nan;
        }

        if (log_ok) {
            const double fc = static_cast<double>(finite_count);
            const double mean_time = (fc - 1.0) / 2.0;
            const double mean_response = log_total / fc;
            double time_ss = 0.0;
            double resp_ss = 0.0;
            double cross_sum = 0.0;
            for (std::size_t pos = 0U; pos < finite_count; ++pos) {
                const double tr = static_cast<double>(pos) - mean_time;
                const double rr = ws.log_cum[pos] - mean_response;
                time_ss += tr * tr;
                resp_ss += rr * rr;
                cross_sum += tr * rr;
            }
            if (time_ss > 0.0 && resp_ss > 0.0 && std::isfinite(cross_sum)) {
                const double r2 = (cross_sum * cross_sum) / (time_ss * resp_ss);
                stability = std::isfinite(r2) ? r2 : nan;
            }
        }
    }

    if (finite_count >= 3U) {
        double f_total = 0.0;
        for (const double value : ws.finite) {
            f_total += value;
        }
        const double fc = static_cast<double>(finite_count);
        const double f_mean = f_total / fc;
        double m2_tot = 0.0;
        double m3_tot = 0.0;
        double m4_tot = 0.0;
        for (const double value : ws.finite) {
            const double dev = value - f_mean;
            const double sq = dev * dev;
            m2_tot += sq;
            m3_tot += sq * dev;
            m4_tot += sq * sq;
        }
        const double m2 = m2_tot / fc;
        const double m3 = m3_tot / fc;
        const double m4 = m4_tot / fc;
        if (m2 > 0.0 && std::isfinite(m2)) {
            if (std::isfinite(m3)) {
                const double denom = m2 * std::sqrt(m2);
                if (denom > 0.0 && std::isfinite(denom)) {
                    const double s = m3 / denom;
                    skew = std::isfinite(s) ? s : nan;
                }
            }
            if (finite_count >= 4U && std::isfinite(m4)) {
                const double denom = m2 * m2;
                if (denom > 0.0 && std::isfinite(denom)) {
                    const double k = m4 / denom - 3.0;
                    kurt = std::isfinite(k) ? k : nan;
                }
            }
        }
    }

    if (finite_count > 0U) {
        ws.sort_buf.assign(ws.finite.begin(), ws.finite.end());
        const auto [p05, p95] = select_percentiles_05_95(ws.sort_buf);
        const double abs_p05 = std::abs(p05);
        if (abs_p05 != 0.0) {
            tail = std::abs(p95) / abs_p05;
        }
        if (finite_count == total_count) {
            daily_var = p05;
        }
    }

    out[0] = ann_ret;
    out[1] = cum_ret;
    out[2] = ann_vol;
    out[3] = sharpe;
    out[4] = calmar;
    out[5] = stability;
    out[6] = max_dd;
    out[7] = omega;
    out[8] = sortino;
    out[9] = skew;
    out[10] = kurt;
    out[11] = tail;
    out[12] = daily_var;
}

const std::array<const char*, bootstrap_metric_count>&
bootstrap_metric_names() {
    static constexpr std::array<const char*, bootstrap_metric_count> names{
        "Annual return",       "Cumulative returns", "Annual volatility",
        "Sharpe ratio",        "Calmar ratio",       "Stability",
        "Max drawdown",        "Omega ratio",        "Sortino ratio",
        "Skew",                "Kurtosis",           "Tail ratio",
        "Daily value at risk"};
    return names;
}

std::vector<bootstrap_metric_stats> make_bootstrap_metric_results(
    const std::size_t sample_count) {
    std::vector<bootstrap_metric_stats> result;
    result.reserve(bootstrap_metric_names().size());
    for (const char* name : bootstrap_metric_names()) {
        result.push_back({name, {}, {}});
        result.back().samples.reserve(sample_count);
    }
    return result;
}

void finish_bootstrap_metric_results(
    std::vector<bootstrap_metric_stats>& result) {
    for (auto& metric : result) {
        metric.summary = calc_distribution_stats(metric.samples);
    }
}

void validate_bootstrap_draws(
    const std::span<const std::vector<std::size_t>> draw_indices,
    const std::size_t population_size) {
    for (const auto& draw : draw_indices) {
        if (draw.size() != population_size) {
            throw input_error{
                "performance bootstrap draw length must match the input population"};
        }
        for (const std::size_t index : draw) {
            if (index >= population_size) {
                throw input_error{
                    "performance bootstrap draw index is outside the input population"};
            }
        }
    }
}

std::size_t draw_uniform_index(std::mt19937_64& engine,
                               const std::uint64_t bound,
                               const std::uint64_t threshold) noexcept {
#if defined(__SIZEOF_INT128__)
    unsigned __int128 product = static_cast<unsigned __int128>(engine()) * bound;
    auto low = static_cast<std::uint64_t>(product);
    if (low < bound) {
        while (low < threshold) {
            product = static_cast<unsigned __int128>(engine()) * bound;
            low = static_cast<std::uint64_t>(product);
        }
    }
    return static_cast<std::size_t>(product >> 64U);
#else
    std::uniform_int_distribution<std::size_t> pick(
        0U, static_cast<std::size_t>(bound - 1U));
    static_cast<void>(threshold);
    return pick(engine);
#endif
}

std::map<std::string, double> unary_statistics(
    const dataframe& returns,
    const double annualization,
    const std::string_view returns_column_name) {
    return {
        {"Annual return",
         annual_return(returns, annualization, returns_column_name)},
        {"Cumulative returns", cumulative_return(returns, returns_column_name)},
        {"Annual volatility",
         annual_volatility(returns, annualization, returns_column_name)},
        {"Sharpe ratio",
         sharpe_ratio(returns, 0.0, annualization, returns_column_name)},
        {"Calmar ratio",
         calmar_ratio(returns, 0.0, annualization, returns_column_name)},
        {"Stability", stability_of_timeseries(returns, returns_column_name)},
        {"Max drawdown", max_drawdown(returns, returns_column_name)},
        {"Omega ratio",
         omega_ratio(returns, 0.0, 0.0, daily_annualization,
                     returns_column_name)},
        {"Sortino ratio",
         sortino_ratio(returns, 0.0, annualization, returns_column_name)},
        {"Skew", skewness(returns, returns_column_name)},
        {"Kurtosis", kurtosis(returns, returns_column_name)},
        {"Tail ratio", tail_ratio(returns, returns_column_name)},
        {"Daily value at risk",
         historical_value_at_risk(returns, 0.05, returns_column_name)},
    };
}

}  // namespace

std::map<std::string, double> perf_stats(
    const dataframe& returns,
    const frequency period,
    const std::string_view returns_column_name) {
    static_cast<void>(require_double_column(returns, returns_column_name));
    const double annualization = annualization_factor(period);
    return unary_statistics(returns, annualization, returns_column_name);
}

std::map<std::string, double> perf_stats(
    const dataframe& returns,
    const dataframe& benchmark,
    const frequency period,
    const std::string_view returns_column_name,
    const std::string_view benchmark_column_name) {
    static_cast<void>(require_double_column(returns, returns_column_name));
    static_cast<void>(require_double_column(benchmark, benchmark_column_name));
    const double annualization = annualization_factor(period);

    auto result = unary_statistics(returns, annualization, returns_column_name);
    const auto [alpha_value, beta_value] = alpha_beta(
        returns, benchmark, 0.0, daily_annualization, returns_column_name,
        benchmark_column_name);
    result.emplace("Alpha", alpha_value);
    result.emplace("Beta", beta_value);
    return result;
}

distribution_stats calc_distribution_stats(
    const std::span<const double> values) {
    if (values.empty() ||
        std::any_of(values.begin(), values.end(),
                    [](const double value) { return std::isnan(value); })) {
        return {nan, nan, nan, nan, nan, nan, nan, nan};
    }
    std::vector<double> sorted(values.begin(), values.end());
    std::sort(sorted.begin(), sorted.end());
    double total = 0.0;
    for (const double value : sorted) {
        total += value;
    }
    const double mean = total / static_cast<double>(sorted.size());
    double squared_total = 0.0;
    for (const double value : sorted) {
        const double deviation = value - mean;
        squared_total += deviation * deviation;
    }
    const double standard_deviation =
        std::sqrt(squared_total / static_cast<double>(sorted.size()));
    const double p25 = linear_percentile(sorted, 25.0);
    const double p75 = linear_percentile(sorted, 75.0);
    return {mean,
            linear_percentile(sorted, 50.0),
            standard_deviation,
            linear_percentile(sorted, 5.0),
            p25,
            p75,
            linear_percentile(sorted, 95.0),
            p75 - p25};
}

std::vector<bootstrap_metric_stats> perf_stats_bootstrap(
    const dataframe& returns,
    const std::size_t n_samples,
    const std::uint64_t seed,
    const std::string_view column) {
    if (column.find('\0') != std::string_view::npos) {
        throw input_error{"column name must not contain an embedded NUL"};
    }
    const auto values = require_double_column(returns, column);
    const double annualization = daily_annualization;
    auto result = make_bootstrap_metric_results(n_samples);
    if (values.empty()) {
        finish_bootstrap_metric_results(result);
        return result;
    }

    bool pop_all_finite = true;
    bool pop_all_log1p_finite = true;
    std::vector<double> pop_log1p(values.size());
    for (std::size_t i = 0U; i < values.size(); ++i) {
        if (!std::isfinite(values[i])) {
            pop_all_finite = false;
            pop_all_log1p_finite = false;
            break;
        }
        pop_log1p[i] = std::log1p(values[i]);
        if (!std::isfinite(pop_log1p[i])) {
            pop_all_log1p_finite = false;
        }
    }

    std::mt19937_64 engine{seed};
    const auto bound = static_cast<std::uint64_t>(values.size());
    const std::uint64_t threshold = (std::uint64_t{0} - bound) % bound;

    std::vector<double> resampled(values.size());
    std::array<double, bootstrap_metric_count> metrics{};
    const double* val_ptr = values.data();

    if (pop_all_finite) {
        const population_rank_table rank_table{values};
        std::vector<double> resampled_log1p(values.size());
        bootstrap_workspace ws{0U, rank_table.unique_sorted.size()};
        const double* log_ptr = pop_log1p.data();
        const std::uint32_t* s2r = rank_table.slot_to_rank.data();

        for (std::size_t sample = 0; sample < n_samples; ++sample) {
            std::fill(ws.rank_counts.begin(), ws.rank_counts.end(), 0U);
            for (std::size_t position = 0; position < values.size();
                 ++position) {
                const std::size_t idx =
                    draw_uniform_index(engine, bound, threshold);
                resampled[position] = val_ptr[idx];
                resampled_log1p[position] = log_ptr[idx];
                ++ws.rank_counts[s2r[idx]];
            }
            evaluate_bootstrap_metrics_all_finite(
                resampled, resampled_log1p, pop_all_log1p_finite,
                rank_table.unique_sorted, ws.rank_counts, annualization,
                metrics);
            for (std::size_t idx = 0U; idx < bootstrap_metric_count; ++idx) {
                result[idx].samples.push_back(metrics[idx]);
            }
        }
    } else {
        bootstrap_workspace ws{values.size()};
        for (std::size_t sample = 0; sample < n_samples; ++sample) {
            for (std::size_t position = 0; position < values.size();
                 ++position) {
                const std::size_t idx =
                    draw_uniform_index(engine, bound, threshold);
                resampled[position] = val_ptr[idx];
            }
            evaluate_bootstrap_metrics_general(resampled, annualization, ws,
                                               metrics);
            for (std::size_t idx = 0U; idx < bootstrap_metric_count; ++idx) {
                result[idx].samples.push_back(metrics[idx]);
            }
        }
    }
    finish_bootstrap_metric_results(result);
    return result;
}

std::vector<bootstrap_metric_stats> perf_stats_bootstrap(
    const dataframe& returns,
    const std::span<const std::vector<std::size_t>> draw_indices,
    const std::string_view column) {
    if (column.find('\0') != std::string_view::npos) {
        throw input_error{"column name must not contain an embedded NUL"};
    }
    const auto values = require_double_column(returns, column);
    if (values.empty() && !draw_indices.empty()) {
        throw input_error{
            "performance bootstrap cannot draw from an empty input population"};
    }
    validate_bootstrap_draws(draw_indices, values.size());

    bool pop_all_finite = true;
    bool pop_all_log1p_finite = true;
    std::vector<double> pop_log1p(values.size());
    for (std::size_t i = 0U; i < values.size(); ++i) {
        if (!std::isfinite(values[i])) {
            pop_all_finite = false;
            pop_all_log1p_finite = false;
            break;
        }
        pop_log1p[i] = std::log1p(values[i]);
        if (!std::isfinite(pop_log1p[i])) {
            pop_all_log1p_finite = false;
        }
    }

    auto result = make_bootstrap_metric_results(draw_indices.size());
    std::vector<double> resampled(values.size());
    std::array<double, bootstrap_metric_count> metrics{};
    const double* val_ptr = values.data();

    if (pop_all_finite && !values.empty()) {
        const population_rank_table rank_table{values};
        std::vector<double> resampled_log1p(values.size());
        bootstrap_workspace ws{0U, rank_table.unique_sorted.size()};
        const double* log_ptr = pop_log1p.data();
        const std::uint32_t* s2r = rank_table.slot_to_rank.data();

        for (const auto& draw : draw_indices) {
            std::fill(ws.rank_counts.begin(), ws.rank_counts.end(), 0U);
            for (std::size_t position = 0; position < draw.size(); ++position) {
                const std::size_t idx = draw[position];
                resampled[position] = val_ptr[idx];
                resampled_log1p[position] = log_ptr[idx];
                ++ws.rank_counts[s2r[idx]];
            }
            evaluate_bootstrap_metrics_all_finite(
                resampled, resampled_log1p, pop_all_log1p_finite,
                rank_table.unique_sorted, ws.rank_counts, daily_annualization,
                metrics);
            for (std::size_t idx = 0U; idx < bootstrap_metric_count; ++idx) {
                result[idx].samples.push_back(metrics[idx]);
            }
        }
    } else {
        bootstrap_workspace ws{values.size()};
        for (const auto& draw : draw_indices) {
            for (std::size_t position = 0; position < draw.size(); ++position) {
                resampled[position] = val_ptr[draw[position]];
            }
            evaluate_bootstrap_metrics_general(resampled, daily_annualization,
                                               ws, metrics);
            for (std::size_t idx = 0U; idx < bootstrap_metric_count; ++idx) {
                result[idx].samples.push_back(metrics[idx]);
            }
        }
    }
    finish_bootstrap_metric_results(result);
    return result;
}

}  // namespace fincore
