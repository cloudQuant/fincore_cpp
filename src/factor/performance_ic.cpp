#include "performance_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <typeinfo>
#include <unordered_map>
#include <utility>
#include <vector>

namespace fincore {
namespace factor_perf_internal {

void average_ranks_into(const std::span<const double> values,
                        std::vector<std::size_t>& order,
                        std::vector<double>& ranks) {
    const std::size_t count = values.size();
    order.resize(count);
    std::iota(order.begin(), order.end(), 0U);
    std::sort(order.begin(), order.end(),
              [&values](const std::size_t left,
                        const std::size_t right) {
                  const double lv = values[left];
                  const double rv = values[right];
                  return (lv < rv) || (lv == rv && left < right);
              });
    ranks.assign(count, 0.0);
    std::size_t position = 0U;
    while (position < count) {
        std::size_t end = position + 1U;
        while (end < count &&
               values[order[end]] == values[order[position]]) {
            ++end;
        }
        const double rank = 0.5 * (static_cast<double>(position + 1U) +
                                   static_cast<double>(end));
        for (std::size_t index = position; index < end; ++index) {
            ranks[order[index]] = rank;
        }
        position = end;
    }
}


double pearson(std::span<const double> left,
               std::span<const double> right) {
    if (left.size() != right.size() || left.size() < 2U) {
        return nan;
    }
    const double mean_left =
        std::accumulate(left.begin(), left.end(), 0.0) /
        static_cast<double>(left.size());
    const double mean_right =
        std::accumulate(right.begin(), right.end(), 0.0) /
        static_cast<double>(right.size());
    double covariance = 0.0;
    double variance_left = 0.0;
    double variance_right = 0.0;
    for (std::size_t index = 0; index < left.size(); ++index) {
        const double first = left[index] - mean_left;
        const double second = right[index] - mean_right;
        covariance += first * second;
        variance_left += first * first;
        variance_right += second * second;
    }
    if (!(variance_left > 0.0) || !(variance_right > 0.0)) {
        return nan;
    }
    return covariance / std::sqrt(variance_left * variance_right);
}


double spearman_reuse(const std::span<const double> left,
                      const std::span<const double> right,
                      spearman_workspace& ws) {
    average_ranks_into(left, ws.order, ws.left_ranks);
    average_ranks_into(right, ws.order, ws.right_ranks);
    return pearson(ws.left_ranks, ws.right_ranks);
}


double student_t_two_sided_p_value(const double statistic, const double df) {
    if (std::isnan(statistic) || !(df > 0.0)) {
        return nan;
    }
    if (std::isinf(statistic)) {
        return 0.0;
    }
    const double x = df / (df + statistic * statistic);
    const auto log_beta = std::lgamma(df / 2.0) +
                          std::lgamma(0.5) - std::lgamma(df / 2.0 + 0.5);
    const auto beta_continued = [](const double a, const double b,
                                   const double value) {
        constexpr int max_iterations = 200;
        constexpr double epsilon = 3e-14;
        constexpr double tiny = 1e-300;
        const double qab = a + b;
        const double qap = a + 1.0;
        const double qam = a - 1.0;
        double c = 1.0;
        double d = 1.0 - qab * value / qap;
        if (std::abs(d) < tiny) {
            d = tiny;
        }
        d = 1.0 / d;
        double h = d;
        for (int iteration = 1; iteration <= max_iterations; ++iteration) {
            const int doubled = 2 * iteration;
            double aa = iteration * (b - iteration) * value /
                        ((qam + doubled) * (a + doubled));
            d = 1.0 + aa * d;
            if (std::abs(d) < tiny) {
                d = tiny;
            }
            c = 1.0 + aa / c;
            if (std::abs(c) < tiny) {
                c = tiny;
            }
            d = 1.0 / d;
            h *= d * c;
            aa = -(a + iteration) * (qab + iteration) * value /
                 ((a + doubled) * (qap + doubled));
            d = 1.0 + aa * d;
            if (std::abs(d) < tiny) {
                d = tiny;
            }
            c = 1.0 + aa / c;
            if (std::abs(c) < tiny) {
                c = tiny;
            }
            d = 1.0 / d;
            const double delta = d * c;
            h *= delta;
            if (std::abs(delta - 1.0) < epsilon) {
                break;
            }
        }
        return h;
    };
    const double a = df / 2.0;
    const double b = 0.5;
    double beta_value = 0.0;
    if (x <= 0.0) {
        beta_value = 0.0;
    } else if (x >= 1.0) {
        beta_value = 1.0;
    } else if (x < (a + 1.0) / (a + b + 2.0)) {
        beta_value = std::exp(a * std::log(x) + b * std::log1p(-x) -
                              log_beta) *
                     beta_continued(a, b, x) / a;
    } else {
        beta_value = 1.0 - std::exp(a * std::log(x) + b * std::log1p(-x) -
                                    log_beta) *
                              beta_continued(b, a, 1.0 - x) / b;
    }
    return std::clamp(beta_value, 0.0, 1.0);
}


}  // namespace factor_perf_internal

using namespace factor_perf_internal;

double student_t_two_sided_p(const double statistic, const double df) {
    return student_t_two_sided_p_value(statistic, df);
}

factor_ic_table factor_information_coefficient(
    const prepared_factor_data& factor_data, const bool group_adjust,
    const bool by_group) {
    ++diagnostics_state().information_coefficient_kernel_calls;
    const std::size_t n = factor_data.rows.size();
    const std::size_t labels = factor_data.forward_labels.size();
    factor_ic_table table;
    table.labels = factor_data.forward_labels;

    const auto d_idx = build_date_index(factor_data);
    if (!by_group && !group_adjust) {
        table.dates = d_idx.dates;
        table.values.assign(table.dates.size() * labels, nan);
        if (table.dates.empty() || labels == 0U) {
            return table;
        }
        std::vector<std::size_t> row_bucket(n);
        for (std::size_t r = 0U; r < n; ++r) {
            row_bucket[r] = d_idx.row_date_id[r];
        }
        const auto csr = build_csr_buckets(table.dates.size(), row_bucket);
        std::vector<double> left;
        std::vector<double> right;
        spearman_workspace ws;
        for (std::size_t date = 0U; date < table.dates.size(); ++date) {
            const std::uint32_t beg = csr.offsets[date];
            const std::uint32_t end = csr.offsets[date + 1U];
            const std::size_t m = end - beg;
            if (m < 2U) {
                continue;
            }
            bool all_finite = labels > 1U;
            if (all_finite) {
                for (std::uint32_t pos = beg; pos < end; ++pos) {
                    const auto& row = factor_data.rows[csr.rows[pos]];
                    if (!std::isfinite(row.factor) ||
                        row.forward_returns.size() < labels) {
                        all_finite = false;
                        break;
                    }
                    for (std::size_t l = 0U; l < labels; ++l) {
                        if (!std::isfinite(row.forward_returns[l])) {
                            all_finite = false;
                            break;
                        }
                    }
                    if (!all_finite) {
                        break;
                    }
                }
            }
            if (all_finite) {
                left.resize(m);
                right.resize(m);
                for (std::uint32_t pos = beg; pos < end; ++pos) {
                    left[pos - beg] = factor_data.rows[csr.rows[pos]].factor;
                }
                average_ranks_into(left, ws.order, ws.left_ranks);
                for (std::size_t label = 0U; label < labels; ++label) {
                    for (std::uint32_t pos = beg; pos < end; ++pos) {
                        right[pos - beg] =
                            factor_data.rows[csr.rows[pos]].forward_returns[label];
                    }
                    average_ranks_into(right, ws.order, ws.right_ranks);
                    table.values[date * labels + label] =
                        pearson(ws.left_ranks, ws.right_ranks);
                }
                continue;
            }
            for (std::size_t label = 0U; label < labels; ++label) {
                left.clear();
                right.clear();
                for (std::uint32_t pos = beg; pos < end; ++pos) {
                    const auto& row = factor_data.rows[csr.rows[pos]];
                    if (!std::isfinite(row.factor) ||
                        label >= row.forward_returns.size() ||
                        !std::isfinite(row.forward_returns[label])) {
                        continue;
                    }
                    left.push_back(row.factor);
                    right.push_back(row.forward_returns[label]);
                }
                if (left.size() >= 2U) {
                    table.values[date * labels + label] =
                        spearman_reuse(left, right, ws);
                }
            }
        }
        return table;
    }

    auto forwards = group_adjust
                        ? demean_returns(factor_data, true).values
                        : forward_matrix(factor_data);

    const std::size_t D = d_idx.dates.size();
    group_panel_index g_idx;
    if (by_group) {
        g_idx = build_group_index(
            factor_data,
            "factor_data must contain a group column when by_group=True");
    }
    const std::size_t G = by_group ? g_idx.groups.size() : 1U;
    const std::size_t bucket_count = D * G;
    std::vector<std::size_t> row_bucket(n);
    for (std::size_t r = 0U; r < n; ++r) {
        const std::size_t g = by_group ? g_idx.row_group_id[r] : 0U;
        row_bucket[r] = static_cast<std::size_t>(d_idx.row_date_id[r]) * G + g;
    }
    const auto csr = build_csr_buckets(bucket_count, row_bucket);

    std::vector<std::size_t> bucket_out_pos(bucket_count, 0U);
    if (by_group) {
        for (std::size_t d = 0U; d < D; ++d) {
            for (std::size_t g = 0U; g < G; ++g) {
                const std::size_t b = d * G + g;
                if (csr.offsets[b] == csr.offsets[b + 1U]) {
                    continue;
                }
                bucket_out_pos[b] = table.dates.size();
                table.dates.push_back(d_idx.dates[d]);
                table.groups.push_back(g_idx.groups[g]);
            }
        }
    } else {
        table.dates = d_idx.dates;
        for (std::size_t d = 0U; d < D; ++d) {
            bucket_out_pos[d] = d;
        }
    }

    table.values.assign(table.dates.size() * labels, nan);
    std::vector<double> left;
    std::vector<double> right;
    spearman_workspace ws;
    for (std::size_t b = 0U; b < bucket_count; ++b) {
        const std::uint32_t beg = csr.offsets[b];
        const std::uint32_t end = csr.offsets[b + 1U];
        const std::size_t m = end - beg;
        if (m < 2U) {
            continue;
        }
        const std::size_t position = bucket_out_pos[b];
        bool all_finite = labels > 1U;
        if (all_finite) {
            for (std::uint32_t pos = beg; pos < end; ++pos) {
                const std::uint32_t r = csr.rows[pos];
                if (!std::isfinite(factor_data.rows[r].factor)) {
                    all_finite = false;
                    break;
                }
                for (std::size_t l = 0U; l < labels; ++l) {
                    if (!std::isfinite(forwards[l][r])) {
                        all_finite = false;
                        break;
                    }
                }
                if (!all_finite) {
                    break;
                }
            }
        }
        if (all_finite) {
            left.resize(m);
            right.resize(m);
            for (std::uint32_t pos = beg; pos < end; ++pos) {
                left[pos - beg] = factor_data.rows[csr.rows[pos]].factor;
            }
            average_ranks_into(left, ws.order, ws.left_ranks);
            for (std::size_t label = 0U; label < labels; ++label) {
                const auto& fcol = forwards[label];
                for (std::uint32_t pos = beg; pos < end; ++pos) {
                    right[pos - beg] = fcol[csr.rows[pos]];
                }
                average_ranks_into(right, ws.order, ws.right_ranks);
                table.values[position * labels + label] =
                    pearson(ws.left_ranks, ws.right_ranks);
            }
            continue;
        }
        for (std::size_t label = 0U; label < labels; ++label) {
            const auto& fcol = forwards[label];
            left.clear();
            right.clear();
            for (std::uint32_t pos = beg; pos < end; ++pos) {
                const std::uint32_t r = csr.rows[pos];
                const double fv = factor_data.rows[r].factor;
                const double rv = fcol[r];
                if (std::isfinite(fv) && std::isfinite(rv)) {
                    left.push_back(fv);
                    right.push_back(rv);
                }
            }
            if (left.size() >= 2U) {
                table.values[position * labels + label] =
                    spearman_reuse(left, right, ws);
            }
        }
    }
    return table;
}

namespace detail {

factor_ic_summary summarize_information_coefficient(
    const factor_ic_table& table) {
    factor_ic_summary summary;
    summary.labels = table.labels;
    const std::size_t labels = table.labels.size();
    if (table.groups.empty()) {
        summary.means.assign(labels, nan);
        for (std::size_t label = 0; label < labels; ++label) {
            double total = 0.0;
            std::size_t count = 0U;
            for (std::size_t date = 0; date < table.dates.size(); ++date) {
                const double value = table.values[date * labels + label];
                if (std::isfinite(value)) {
                    total += value;
                    ++count;
                }
            }
            if (count > 0U) {
                summary.means[label] = total / static_cast<double>(count);
            }
        }
        return summary;
    }

    std::unordered_map<std::string_view, std::uint32_t> raw_ids;
    raw_ids.reserve(64U);
    std::vector<std::string_view> group_views;
    std::vector<double> totals;
    std::vector<std::size_t> counts;
    for (std::size_t row = 0; row < table.groups.size(); ++row) {
        const std::string_view g{table.groups[row]};
        auto [it, inserted] = raw_ids.try_emplace(
            g, static_cast<std::uint32_t>(group_views.size()));
        if (inserted) {
            group_views.push_back(g);
            totals.resize(group_views.size() * labels, 0.0);
            counts.resize(group_views.size() * labels, 0U);
        }
        const std::size_t gid = it->second;
        for (std::size_t label = 0; label < labels; ++label) {
            const double value = table.values[row * labels + label];
            if (std::isfinite(value)) {
                totals[gid * labels + label] += value;
                ++counts[gid * labels + label];
            }
        }
    }
    const std::size_t G = group_views.size();
    std::vector<std::size_t> order(G);
    std::iota(order.begin(), order.end(), 0U);
    std::sort(order.begin(), order.end(),
              [&group_views](const std::size_t a, const std::size_t b) {
                  return group_views[a] < group_views[b];
              });
    summary.groups.reserve(G);
    summary.means.assign(G * labels, nan);
    for (std::size_t out_g = 0U; out_g < G; ++out_g) {
        const std::size_t gid = order[out_g];
        summary.groups.emplace_back(group_views[gid]);
        for (std::size_t label = 0; label < labels; ++label) {
            const std::size_t count = counts[gid * labels + label];
            if (count > 0U) {
                summary.means[out_g * labels + label] =
                    totals[gid * labels + label] / static_cast<double>(count);
            }
        }
    }
    return summary;
}

}  // namespace detail

factor_ic_summary mean_information_coefficient(
    const prepared_factor_data& factor_data, const bool group_adjust,
    const bool by_group) {
    return detail::summarize_information_coefficient(
        factor_information_coefficient(factor_data, group_adjust, by_group));
}


double ic_mean(const std::span<const double> values) {
    double total = 0.0;
    std::size_t count = 0U;
    for (const double value : values) {
        if (std::isnan(value)) {
            continue;
        }
        if (!std::isfinite(value)) {
            throw factor_data_error{
                "IC observations must not contain infinite values"};
        }
        total += value;
        ++count;
    }
    return count == 0U ? nan : total / static_cast<double>(count);
}

double ic_t_stat(const std::span<const double> values) {
    std::vector<double> finite;
    for (const double value : values) {
        if (std::isnan(value)) {
            continue;
        }
        if (!std::isfinite(value)) {
            throw factor_data_error{
                "IC observations must not contain infinite values"};
        }
        finite.push_back(value);
    }
    if (finite.size() < 2U) {
        return nan;
    }
    const double mean =
        std::accumulate(finite.begin(), finite.end(), 0.0) /
        static_cast<double>(finite.size());
    double variance = 0.0;
    for (const double value : finite) {
        variance += (value - mean) * (value - mean);
    }
    variance /= static_cast<double>(finite.size() - 1U);
    const double standard_error =
        std::sqrt(variance) / std::sqrt(static_cast<double>(finite.size()));
    if (standard_error < 1e-15) {
        if (mean > 0.0) {
            return std::numeric_limits<double>::infinity();
        }
        if (mean < 0.0) {
            return -std::numeric_limits<double>::infinity();
        }
        return 0.0;
    }
    return mean / standard_error;
}

ic_interval ic_confidence_interval(const std::span<const double> values,
                                   const double z) {
    if (!(z > 0.0) || !std::isfinite(z)) {
        throw factor_data_error{
            "z must be a finite positive multiplier"};
    }
    std::vector<double> finite;
    for (const double value : values) {
        if (std::isnan(value)) {
            continue;
        }
        if (!std::isfinite(value)) {
            throw factor_data_error{
                "IC observations must not contain infinite values"};
        }
        finite.push_back(value);
    }
    if (finite.size() < 2U) {
        return {nan, nan};
    }
    const double mean =
        std::accumulate(finite.begin(), finite.end(), 0.0) /
        static_cast<double>(finite.size());
    double variance = 0.0;
    for (const double value : finite) {
        variance += (value - mean) * (value - mean);
    }
    variance /= static_cast<double>(finite.size() - 1U);
    const double standard_error =
        std::sqrt(variance) / std::sqrt(static_cast<double>(finite.size()));
    return {mean - z * standard_error, mean + z * standard_error};
}

fdr_result benjamini_hochberg(const std::span<const double> p_values,
                              const double alpha) {
    if (!std::isfinite(alpha) || !(alpha > 0.0 && alpha <= 1.0)) {
        throw factor_data_error{
            "alpha must be a finite probability in (0, 1]"};
    }
    fdr_result result;
    result.alpha = alpha;
    result.p_values.assign(p_values.begin(), p_values.end());
    for (const double value : p_values) {
        if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
            throw factor_data_error{
                "p_values must be finite probabilities in [0, 1]"};
        }
    }
    const std::size_t count = p_values.size();
    result.adjusted_p_values.assign(count, nan);
    result.rejected.assign(count, false);
    if (count == 0U) {
        return result;
    }
    std::vector<std::size_t> order(count);
    std::iota(order.begin(), order.end(), 0U);
    std::stable_sort(order.begin(), order.end(),
                     [&p_values](const std::size_t left,
                                 const std::size_t right) {
                         return p_values[left] < p_values[right];
                     });
    std::vector<double> sorted(count, 0.0);
    for (std::size_t index = 0; index < count; ++index) {
        sorted[index] = p_values[order[index]];
    }
    std::vector<double> adjusted(count, 0.0);
    double running = 1.0;
    for (std::size_t position = count; position > 0U; --position) {
        const std::size_t index = position - 1U;
        const double value =
            static_cast<double>(count) * sorted[index] /
            static_cast<double>(position);
        running = std::min(running, value);
        adjusted[index] = std::clamp(running, 0.0, 1.0);
    }
    std::size_t last_rejected = 0U;
    bool any = false;
    for (std::size_t index = 0; index < count; ++index) {
        const double threshold =
            alpha * static_cast<double>(index + 1U) /
            static_cast<double>(count);
        if (sorted[index] <= threshold) {
            last_rejected = index;
            any = true;
        }
    }
    for (std::size_t index = 0; index < count; ++index) {
        result.adjusted_p_values[order[index]] = adjusted[index];
        result.rejected[order[index]] = any && index <= last_rejected;
    }
    return result;
}

ic_inference_result information_coefficient_inference(
    const factor_ic_table& information, const double alpha) {
    if (!std::isfinite(alpha) || !(alpha > 0.0 && alpha <= 1.0)) {
        throw factor_data_error{
            "alpha must be a finite probability in (0, 1]"};
    }
    ic_inference_result result;
    result.alpha = alpha;
    const std::size_t labels = information.labels.size();
    std::vector<double> testable_p;
    std::vector<std::size_t> testable_index;
    for (std::size_t label = 0; label < labels; ++label) {
        std::vector<double> values;
        for (std::size_t date = 0; date < information.dates.size(); ++date) {
            const double value = information.values[date * labels + label];
            if (std::isfinite(value)) {
                values.push_back(value);
            }
        }
        factor_hypothesis hypothesis;
        hypothesis.label = information.labels[label];
        hypothesis.n_observations = values.size();
        hypothesis.testable = values.size() >= 2U;
        if (!hypothesis.testable) {
            hypothesis.mean_ic = ic_mean(values);
            hypothesis.t_stat = nan;
            hypothesis.p_value = nan;
            hypothesis.adjusted_p_value = nan;
            result.hypotheses.push_back(hypothesis);
            continue;
        }
        hypothesis.mean_ic = ic_mean(values);
        hypothesis.t_stat = ic_t_stat(values);
        hypothesis.p_value = student_t_two_sided_p_value(
            hypothesis.t_stat,
            static_cast<double>(values.size() - 1U));
        testable_p.push_back(hypothesis.p_value);
        testable_index.push_back(label);
        result.hypotheses.push_back(hypothesis);
    }
    if (!testable_p.empty()) {
        const auto correction = benjamini_hochberg(testable_p, alpha);
        for (std::size_t index = 0; index < testable_index.size(); ++index) {
            auto& hypothesis = result.hypotheses[testable_index[index]];
            hypothesis.adjusted_p_value =
                correction.adjusted_p_values[index];
            hypothesis.rejected = correction.rejected[index];
        }
    }
    return result;
}

namespace {

std::vector<std::string> asset_columns(const dataframe& frame) {
    std::vector<std::string> names;
    for (const auto& info : frame.get_columns_info<double>()) {
        if (std::get<2>(info) == typeid(double)) {
            names.emplace_back(std::get<0>(info).c_str());
        }
    }
    return names;
}

double sample_standard_error(const std::vector<double>& values) {
    if (values.size() < 2U) {
        return nan;
    }
    const double mean = std::accumulate(values.begin(), values.end(), 0.0) /
                        static_cast<double>(values.size());
    double variance = 0.0;
    for (const double value : values) {
        variance += (value - mean) * (value - mean);
    }
    variance /= static_cast<double>(values.size() - 1U);
    return std::sqrt(variance) / std::sqrt(static_cast<double>(values.size()));
}

double newey_west_standard_error(const std::vector<double>& values,
                                 const std::size_t lags) {
    if (values.size() < 2U) {
        return nan;
    }
    const double mean = std::accumulate(values.begin(), values.end(), 0.0) /
                        static_cast<double>(values.size());
    std::vector<double> centered(values.size(), 0.0);
    for (std::size_t index = 0; index < values.size(); ++index) {
        centered[index] = values[index] - mean;
    }
    double long_run = 0.0;
    for (const double value : centered) {
        long_run += value * value;
    }
    for (std::size_t lag = 1; lag <= lags; ++lag) {
        const double weight =
            1.0 - static_cast<double>(lag) /
                      static_cast<double>(lags + 1U);
        double cross = 0.0;
        for (std::size_t index = lag; index < centered.size(); ++index) {
            cross += centered[index] * centered[index - lag];
        }
        long_run += 2.0 * weight * cross;
    }
    const double variance =
        long_run / static_cast<double>(values.size() *
                                       values.size());
    if (variance < 0.0) {
        if (std::abs(variance) <=
            std::numeric_limits<double>::epsilon()) {
            return 0.0;
        }
        throw factor_data_error{
            "Newey-West variance must not be negative"};
    }
    return std::sqrt(variance);
}

double mean_t_stat(const double mean, const double standard_error) {
    if (!std::isfinite(standard_error)) {
        return nan;
    }
    if (standard_error > 1e-15) {
        return mean / standard_error;
    }
    if (mean > 0.0) {
        return std::numeric_limits<double>::infinity();
    }
    if (mean < 0.0) {
        return -std::numeric_limits<double>::infinity();
    }
    return 0.0;
}

fama_macbeth_estimate make_estimate(const std::vector<double>& values,
                                    const bool newey_west,
                                    const std::size_t lags) {
    fama_macbeth_estimate estimate;
    if (values.empty()) {
        estimate.mean = nan;
        estimate.std_error = nan;
        estimate.t_stat = nan;
        return estimate;
    }
    estimate.mean =
        std::accumulate(values.begin(), values.end(), 0.0) /
        static_cast<double>(values.size());
    estimate.std_error =
        newey_west ? newey_west_standard_error(values, lags)
                   : sample_standard_error(values);
    estimate.t_stat = mean_t_stat(estimate.mean, estimate.std_error);
    return estimate;
}

}  // namespace

fama_macbeth_result fama_macbeth(const dataframe& returns,
                                 const dataframe& exposures,
                                 const fama_macbeth_covariance covariance,
                                 const std::size_t newey_west_lags) {
    const auto assets = asset_columns(returns);
    if (returns.get_index().empty() || assets.size() < 2U) {
        throw factor_data_error{
            "returns must contain at least two asset columns"};
    }
    if (exposures.get_index().empty()) {
        throw factor_data_error{"exposures must contain at least one row"};
    }
    if (std::adjacent_find(returns.get_index().begin(),
                           returns.get_index().end()) !=
        returns.get_index().end()) {
        throw factor_data_error{
            "returns and exposures indices must not contain duplicates"};
    }
    if (exposures.get_index().size() > 1U &&
        std::adjacent_find(exposures.get_index().begin(),
                           exposures.get_index().end()) !=
            exposures.get_index().end()) {
        throw factor_data_error{
            "returns and exposures indices must not contain duplicates"};
    }
    const auto exposure_assets = asset_columns(exposures);
    for (const auto& asset : assets) {
        if (std::find(exposure_assets.begin(), exposure_assets.end(),
                      asset) == exposure_assets.end()) {
            throw factor_data_error{
                "exposures are missing return asset columns"};
        }
    }
    if (covariance == fama_macbeth_covariance::newey_west &&
        !std::is_sorted(returns.get_index().begin(),
                        returns.get_index().end())) {
        throw factor_data_error{
            "newey-west covariance requires chronological returns index"};
    }

    // Hoist column pointers outside the date loop!
    std::vector<const std::vector<double>*> ret_cols;
    std::vector<const std::vector<double>*> exp_cols;
    ret_cols.reserve(assets.size());
    exp_cols.reserve(assets.size());
    for (const auto& asset : assets) {
        ret_cols.push_back(&returns.get_column<double>(asset.c_str()));
        exp_cols.push_back(&exposures.get_column<double>(asset.c_str()));
    }

    std::unordered_map<timestamp, std::size_t> exposure_rows;
    exposure_rows.reserve(exposures.get_index().size());
    for (std::size_t row = 0; row < exposures.get_index().size(); ++row) {
        exposure_rows.emplace(exposures.get_index()[row], row);
    }
    const bool static_exposure = exposures.get_index().size() == 1U;

    std::vector<double> slopes;
    std::vector<double> intercepts;
    const auto& return_index = returns.get_index();
    slopes.reserve(return_index.size());
    intercepts.reserve(return_index.size());
    std::vector<double> y_values;
    std::vector<double> x_values;
    y_values.reserve(assets.size());
    x_values.reserve(assets.size());

    for (std::size_t position = 0; position < return_index.size();
         ++position) {
        const timestamp date = return_index[position];
        std::size_t exposure_row = 0U;
        if (!static_exposure) {
            const auto found = exposure_rows.find(date);
            if (found == exposure_rows.end()) {
                continue;
            }
            exposure_row = found->second;
        }
        y_values.clear();
        x_values.clear();
        for (std::size_t a = 0U; a < assets.size(); ++a) {
            const double y_value = (*ret_cols[a])[position];
            const double x_value = (*exp_cols[a])[exposure_row];
            if (std::isfinite(y_value) && std::isfinite(x_value)) {
                y_values.push_back(y_value);
                x_values.push_back(x_value);
            }
        }
        if (y_values.size() < 2U) {
            continue;
        }
        const double x_mean =
            std::accumulate(x_values.begin(), x_values.end(), 0.0) /
            static_cast<double>(x_values.size());
        const double y_mean =
            std::accumulate(y_values.begin(), y_values.end(), 0.0) /
            static_cast<double>(y_values.size());
        double xx = 0.0;
        double xy = 0.0;
        for (std::size_t index = 0; index < x_values.size(); ++index) {
            const double dx = x_values[index] - x_mean;
            xx += dx * dx;
            xy += dx * (y_values[index] - y_mean);
        }
        if (std::sqrt(xx / static_cast<double>(x_values.size())) < 1e-15) {
            continue;
        }
        const double slope = xy / xx;
        slopes.push_back(slope);
        intercepts.push_back(y_mean - slope * x_mean);
    }

    if (covariance == fama_macbeth_covariance::newey_west &&
        newey_west_lags >= slopes.size()) {
        throw factor_data_error{
            "newey_west_lags must be smaller than the fitted cross-section "
            "count"};
    }
    fama_macbeth_result result;
    result.n_cross_sections = slopes.size();
    result.covariance = covariance;
    result.newey_west_lags = newey_west_lags;
    const bool use_newey_west =
        covariance == fama_macbeth_covariance::newey_west;
    result.intercept =
        make_estimate(intercepts, use_newey_west, newey_west_lags);
    result.exposure = make_estimate(slopes, use_newey_west, newey_west_lags);
    return result;
}


}  // namespace fincore
