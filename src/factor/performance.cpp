#include <fincore/factor/performance.hpp>

#include <fincore/detail/factor_compute.hpp>
#include <fincore/factor/exceptions.hpp>

#include "research_detailed_internal.hpp"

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
#include <unordered_map>
#include <utility>
#include <vector>

namespace fincore {
namespace {

constexpr double nan = std::numeric_limits<double>::quiet_NaN();

thread_local detail::factor_compute_diagnostics compute_diagnostics;

struct date_panel_index {
    std::vector<timestamp> dates;
    std::vector<std::uint32_t> row_date_id;
};

date_panel_index build_date_index(const prepared_factor_data& data) {
    date_panel_index result;
    const std::size_t n = data.rows.size();
    result.row_date_id.resize(n);
    if (n == 0U) {
        return result;
    }

    bool monotonic = true;
    for (std::size_t i = 1U; i < n; ++i) {
        if (data.rows[i].date < data.rows[i - 1U].date) {
            monotonic = false;
            break;
        }
    }

    if (monotonic) {
        result.dates.reserve(256U);
        timestamp prev = data.rows[0].date;
        result.dates.push_back(prev);
        std::uint32_t cur_id = 0U;
        result.row_date_id[0] = 0U;
        for (std::size_t i = 1U; i < n; ++i) {
            const timestamp d = data.rows[i].date;
            if (d != prev) {
                prev = d;
                result.dates.push_back(d);
                ++cur_id;
            }
            result.row_date_id[i] = cur_id;
        }
        return result;
    }

    result.dates.reserve(n);
    for (const auto& row : data.rows) {
        result.dates.push_back(row.date);
    }
    std::sort(result.dates.begin(), result.dates.end());
    result.dates.erase(std::unique(result.dates.begin(), result.dates.end()),
                       result.dates.end());
    std::unordered_map<timestamp, std::uint32_t> lookup;
    lookup.reserve(result.dates.size());
    for (std::size_t i = 0U; i < result.dates.size(); ++i) {
        lookup.emplace(result.dates[i], static_cast<std::uint32_t>(i));
    }
    for (std::size_t i = 0U; i < n; ++i) {
        result.row_date_id[i] = lookup.find(data.rows[i].date)->second;
    }
    return result;
}

struct group_panel_index {
    std::vector<std::string> groups;
    std::vector<std::uint32_t> row_group_id;
};

group_panel_index build_group_index(const prepared_factor_data& data,
                                    const char* missing_error) {
    group_panel_index result;
    const std::size_t n = data.rows.size();
    result.row_group_id.resize(n);
    if (n == 0U) {
        return result;
    }

    std::unordered_map<std::string_view, std::uint32_t> raw_ids;
    raw_ids.reserve(64U);
    std::vector<std::string_view> raw_names;
    std::vector<std::uint32_t> row_raw(n);

    for (std::size_t i = 0U; i < n; ++i) {
        if (!data.rows[i].has_group) {
            throw factor_data_error{missing_error};
        }
        const std::string_view g{data.rows[i].group};
        auto [it, inserted] = raw_ids.try_emplace(
            g, static_cast<std::uint32_t>(raw_names.size()));
        if (inserted) {
            raw_names.push_back(g);
        }
        row_raw[i] = it->second;
    }

    const std::size_t g_count = raw_names.size();
    std::vector<std::size_t> order(g_count);
    std::iota(order.begin(), order.end(), 0U);
    std::sort(order.begin(), order.end(),
              [&raw_names](const std::size_t a, const std::size_t b) {
                  return raw_names[a] < raw_names[b];
              });

    result.groups.reserve(g_count);
    std::vector<std::uint32_t> remap(g_count);
    for (std::size_t sorted_pos = 0U; sorted_pos < g_count; ++sorted_pos) {
        result.groups.emplace_back(raw_names[order[sorted_pos]]);
        remap[order[sorted_pos]] = static_cast<std::uint32_t>(sorted_pos);
    }
    for (std::size_t i = 0U; i < n; ++i) {
        result.row_group_id[i] = remap[row_raw[i]];
    }
    return result;
}

struct csr_buckets {
    std::vector<std::uint32_t> offsets;
    std::vector<std::uint32_t> rows;
};

csr_buckets build_csr_buckets(const std::size_t bucket_count,
                              const std::span<const std::size_t> row_bucket) {
    csr_buckets csr;
    csr.offsets.assign(bucket_count + 1U, 0U);
    for (const std::size_t b : row_bucket) {
        ++csr.offsets[b + 1U];
    }
    for (std::size_t b = 0U; b < bucket_count; ++b) {
        csr.offsets[b + 1U] += csr.offsets[b];
    }
    csr.rows.resize(row_bucket.size());
    auto cursor = csr.offsets;
    for (std::size_t r = 0U; r < row_bucket.size(); ++r) {
        csr.rows[cursor[row_bucket[r]]++] = static_cast<std::uint32_t>(r);
    }
    return csr;
}

std::vector<timestamp> unique_dates(const prepared_factor_data& data) {
    return build_date_index(data).dates;
}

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

std::vector<double> average_ranks(const std::span<const double> values) {
    std::vector<std::size_t> order;
    std::vector<double> ranks;
    average_ranks_into(values, order, ranks);
    return ranks;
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

struct spearman_workspace {
    std::vector<std::size_t> order;
    std::vector<double> left_ranks;
    std::vector<double> right_ranks;
};

double spearman_reuse(const std::span<const double> left,
                      const std::span<const double> right,
                      spearman_workspace& ws) {
    average_ranks_into(left, ws.order, ws.left_ranks);
    average_ranks_into(right, ws.order, ws.right_ranks);
    return pearson(ws.left_ranks, ws.right_ranks);
}

struct demeaning {
    std::vector<std::vector<double>> values;  // labels x rows
};

demeaning demean_returns(const prepared_factor_data& data,
                         const bool by_group) {
    const std::size_t count = data.rows.size();
    const std::size_t labels = data.forward_labels.size();
    demeaning result;
    result.values.assign(labels, std::vector<double>(count, nan));
    for (std::size_t row = 0; row < count; ++row) {
        const auto& fr = data.rows[row].forward_returns;
        for (std::size_t label = 0; label < labels; ++label) {
            result.values[label][row] = fr[label];
        }
    }
    if (count == 0U || labels == 0U) {
        return result;
    }

    const auto d_idx = build_date_index(data);
    std::size_t bucket_count = d_idx.dates.size();
    std::vector<std::size_t> row_bucket(count);
    if (by_group) {
        const auto g_idx = build_group_index(
            data,
            "factor_data must contain a group column when group_adjust=True");
        const std::size_t g_count = g_idx.groups.size();
        bucket_count = d_idx.dates.size() * g_count;
        for (std::size_t r = 0U; r < count; ++r) {
            row_bucket[r] =
                static_cast<std::size_t>(d_idx.row_date_id[r]) * g_count +
                g_idx.row_group_id[r];
        }
    } else {
        for (std::size_t r = 0U; r < count; ++r) {
            row_bucket[r] = d_idx.row_date_id[r];
        }
    }

    const auto csr = build_csr_buckets(bucket_count, row_bucket);
    for (std::size_t b = 0U; b < bucket_count; ++b) {
        const std::uint32_t beg = csr.offsets[b];
        const std::uint32_t end = csr.offsets[b + 1U];
        if (beg == end) {
            continue;
        }
        for (std::size_t label = 0U; label < labels; ++label) {
            auto& col = result.values[label];
            double total = 0.0;
            std::size_t finite = 0U;
            for (std::uint32_t pos = beg; pos < end; ++pos) {
                const double v = col[csr.rows[pos]];
                if (std::isfinite(v)) {
                    total += v;
                    ++finite;
                }
            }
            if (finite == 0U) {
                continue;
            }
            const double mean = total / static_cast<double>(finite);
            for (std::uint32_t pos = beg; pos < end; ++pos) {
                const std::uint32_t r = csr.rows[pos];
                if (std::isfinite(col[r])) {
                    col[r] -= mean;
                }
            }
        }
    }
    return result;
}

std::vector<std::vector<double>> forward_matrix(
    const prepared_factor_data& data) {
    const std::size_t count = data.rows.size();
    const std::size_t labels = data.forward_labels.size();
    std::vector<std::vector<double>> values(
        labels, std::vector<double>(count, nan));
    for (std::size_t row = 0; row < count; ++row) {
        const auto& fr = data.rows[row].forward_returns;
        for (std::size_t label = 0; label < labels; ++label) {
            values[label][row] = fr[label];
        }
    }
    return values;
}

void to_weights_inplace(std::vector<double>& values,
                        std::vector<double>& scratch,
                        const bool demeaned,
                        const bool equal_weight) {
    if (equal_weight) {
        if (demeaned) {
            scratch.clear();
            for (const double value : values) {
                if (std::isfinite(value)) {
                    scratch.push_back(value);
                }
            }
            if (!scratch.empty()) {
                const std::size_t count = scratch.size();
                const std::size_t mid = count / 2U;
                std::nth_element(
                    scratch.begin(),
                    scratch.begin() + static_cast<std::ptrdiff_t>(mid),
                    scratch.end());
                double median = scratch[mid];
                if (count % 2U == 0U) {
                    const double lo = *std::max_element(
                        scratch.begin(),
                        scratch.begin() + static_cast<std::ptrdiff_t>(mid));
                    median = 0.5 * (lo + median);
                }
                for (double& value : values) {
                    value -= median;
                }
            }
        }
        double negative_count = 0.0;
        double positive_count = 0.0;
        for (const double value : values) {
            if (value < 0.0) {
                negative_count += 1.0;
            } else if (value > 0.0) {
                positive_count += 1.0;
            }
        }
        for (double& value : values) {
            if (value < 0.0) {
                value = -1.0 / negative_count;
            } else if (value > 0.0) {
                value = 1.0 / positive_count;
            }
        }
    } else if (demeaned) {
        double total = 0.0;
        std::size_t count = 0U;
        for (const double value : values) {
            if (std::isfinite(value)) {
                total += value;
                ++count;
            }
        }
        if (count > 0U) {
            const double mean = total / static_cast<double>(count);
            for (double& value : values) {
                value -= mean;
            }
        }
    }
    double gross = 0.0;
    for (const double value : values) {
        if (std::isfinite(value)) {
            gross += std::abs(value);
        }
    }
    if (!(gross > 0.0) || !std::isfinite(gross)) {
        std::fill(values.begin(), values.end(), nan);
        return;
    }
    for (double& value : values) {
        value /= gross;
    }
}

std::vector<double> compute_weights(const prepared_factor_data& data,
                                    const bool demeaned,
                                    const bool group_adjust,
                                    const bool equal_weight) {
    ++compute_diagnostics.weight_kernel_calls;
    const std::size_t count = data.rows.size();
    std::vector<double> weights(count, nan);
    if (count == 0U) {
        return weights;
    }

    const auto d_idx = build_date_index(data);
    std::size_t bucket_count = d_idx.dates.size();
    std::vector<std::size_t> row_bucket(count);
    if (group_adjust) {
        const auto g_idx = build_group_index(
            data,
            "factor_data must contain a group column when group_adjust=True");
        const std::size_t g_count = g_idx.groups.size();
        bucket_count = d_idx.dates.size() * g_count;
        for (std::size_t r = 0U; r < count; ++r) {
            row_bucket[r] =
                static_cast<std::size_t>(d_idx.row_date_id[r]) * g_count +
                g_idx.row_group_id[r];
        }
    } else {
        for (std::size_t r = 0U; r < count; ++r) {
            row_bucket[r] = d_idx.row_date_id[r];
        }
    }

    const auto csr = build_csr_buckets(bucket_count, row_bucket);
    std::vector<double> values;
    std::vector<double> scratch;
    for (std::size_t b = 0U; b < bucket_count; ++b) {
        const std::uint32_t beg = csr.offsets[b];
        const std::uint32_t end = csr.offsets[b + 1U];
        if (beg == end) {
            continue;
        }
        values.resize(end - beg);
        for (std::uint32_t pos = beg; pos < end; ++pos) {
            values[pos - beg] = data.rows[csr.rows[pos]].factor;
        }
        to_weights_inplace(values, scratch, demeaned, equal_weight);
        for (std::uint32_t pos = beg; pos < end; ++pos) {
            weights[csr.rows[pos]] = values[pos - beg];
        }
    }

    if (group_adjust) {
        std::vector<std::size_t> date_bucket(count);
        for (std::size_t r = 0U; r < count; ++r) {
            date_bucket[r] = d_idx.row_date_id[r];
        }
        const auto date_csr =
            build_csr_buckets(d_idx.dates.size(), date_bucket);
        for (std::size_t d = 0U; d < d_idx.dates.size(); ++d) {
            const std::uint32_t beg = date_csr.offsets[d];
            const std::uint32_t end = date_csr.offsets[d + 1U];
            if (beg == end) {
                continue;
            }
            values.resize(end - beg);
            for (std::uint32_t pos = beg; pos < end; ++pos) {
                values[pos - beg] = weights[date_csr.rows[pos]];
            }
            to_weights_inplace(values, scratch, false, false);
            for (std::uint32_t pos = beg; pos < end; ++pos) {
                weights[date_csr.rows[pos]] = values[pos - beg];
            }
        }
    }
    return weights;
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

struct quantile_panel_index {
    std::vector<int> quantiles;
    std::vector<std::uint32_t> row_quantile_id;
};

quantile_panel_index build_quantile_index(const prepared_factor_data& data) {
    quantile_panel_index result;
    const std::size_t n = data.rows.size();
    result.row_quantile_id.resize(n);
    if (n == 0U) {
        return result;
    }
    int min_q = data.rows[0].quantile;
    int max_q = data.rows[0].quantile;
    for (const auto& row : data.rows) {
        min_q = std::min(min_q, row.quantile);
        max_q = std::max(max_q, row.quantile);
    }
    if (static_cast<long long>(max_q) - static_cast<long long>(min_q) <= 64LL) {
        const auto span =
            static_cast<std::size_t>(static_cast<long long>(max_q) -
                                     static_cast<long long>(min_q) + 1LL);
        std::vector<unsigned char> seen(span, 0U);
        for (const auto& row : data.rows) {
            seen[static_cast<std::size_t>(static_cast<long long>(row.quantile) -
                                          static_cast<long long>(min_q))] = 1U;
        }
        std::vector<std::uint32_t> remap(span, 0U);
        for (std::size_t idx = 0U; idx < span; ++idx) {
            if (seen[idx] != 0U) {
                remap[idx] = static_cast<std::uint32_t>(result.quantiles.size());
                result.quantiles.push_back(
                    static_cast<int>(static_cast<long long>(min_q) +
                                     static_cast<long long>(idx)));
            }
        }
        for (std::size_t r = 0U; r < n; ++r) {
            result.row_quantile_id[r] =
                remap[static_cast<std::size_t>(
                    static_cast<long long>(data.rows[r].quantile) -
                    static_cast<long long>(min_q))];
        }
        return result;
    }

    std::set<int> qs;
    for (const auto& row : data.rows) {
        qs.insert(row.quantile);
    }
    result.quantiles.assign(qs.begin(), qs.end());
    std::unordered_map<int, std::uint32_t> lookup;
    lookup.reserve(result.quantiles.size());
    for (std::size_t i = 0U; i < result.quantiles.size(); ++i) {
        lookup.emplace(result.quantiles[i], static_cast<std::uint32_t>(i));
    }
    for (std::size_t r = 0U; r < n; ++r) {
        result.row_quantile_id[r] = lookup.find(data.rows[r].quantile)->second;
    }
    return result;
}

}  // namespace

namespace detail {

void reset_factor_compute_diagnostics() noexcept {
    compute_diagnostics = {};
}

factor_compute_diagnostics get_factor_compute_diagnostics() noexcept {
    return compute_diagnostics;
}

void set_factor_compute_diagnostics(
    const factor_compute_diagnostics& diagnostics) noexcept {
    compute_diagnostics = diagnostics;
}

void note_weight_kernel_call() noexcept {
    ++compute_diagnostics.weight_kernel_calls;
}

void note_quantile_view_build() noexcept {
    ++compute_diagnostics.quantile_view_builds;
}

void note_panel_preprocessing() noexcept {
    ++compute_diagnostics.panel_preprocessings;
}

void note_position_build() noexcept {
    ++compute_diagnostics.position_builds;
}

void note_portfolio_input_build() noexcept {
    ++compute_diagnostics.portfolio_input_builds;
}

quantile_return_views build_quantile_return_views(
    const prepared_factor_data& factor_data, const bool by_group,
    const bool demeaned, const bool group_adjust, const bool need_aggregate,
    const bool need_by_date) {
    if (!need_aggregate && !need_by_date) {
        throw factor_data_error{
            "at least one quantile view must be requested"};
    }
    note_quantile_view_build();

    const std::size_t n = factor_data.rows.size();
    const std::size_t labels = factor_data.forward_labels.size();
    auto forwards = group_adjust
                        ? demean_returns(factor_data, true).values
                        : (demeaned ? demean_returns(factor_data, false).values
                                    : forward_matrix(factor_data));

    quantile_return_views views;
    if (n == 0U) {
        if (need_by_date) {
            views.by_date.labels = factor_data.forward_labels;
        }
        if (need_aggregate) {
            views.aggregate.labels = factor_data.forward_labels;
        }
        return views;
    }

    const auto d_idx = build_date_index(factor_data);
    const auto q_idx = build_quantile_index(factor_data);
    group_panel_index g_idx;
    if (by_group) {
        g_idx = build_group_index(
            factor_data,
            "factor_data must contain a group column when by_group=True");
    }

    const std::size_t D = d_idx.dates.size();
    const std::size_t G = by_group ? g_idx.groups.size() : 1U;
    const std::size_t Q = q_idx.quantiles.size();
    const std::size_t num_dg = D * G;
    const std::size_t num_qg = Q * G;
    const std::size_t num_cells = num_dg * Q;

    std::vector<unsigned char> has_dg(num_dg, 0U);
    std::vector<unsigned char> has_qg(num_qg, 0U);
    std::vector<std::size_t> row_cell(n);

    for (std::size_t r = 0U; r < n; ++r) {
        const std::size_t d = d_idx.row_date_id[r];
        const std::size_t g = by_group ? g_idx.row_group_id[r] : 0U;
        const std::size_t q = q_idx.row_quantile_id[r];
        const std::size_t dg = d * G + g;
        has_dg[dg] = 1U;
        has_qg[q * G + g] = 1U;
        row_cell[r] = dg * Q + q;
    }

    const auto cell_csr = build_csr_buckets(num_cells, row_cell);

    std::vector<std::size_t> dg_to_out(num_dg, 0U);
    std::size_t out_dg_count = 0U;
    if (need_by_date) {
        auto& table = views.by_date;
        table.labels = factor_data.forward_labels;
        table.quantiles = q_idx.quantiles;
        for (std::size_t d = 0U; d < D; ++d) {
            for (std::size_t g = 0U; g < G; ++g) {
                const std::size_t dg = d * G + g;
                if (has_dg[dg] == 0U) {
                    continue;
                }
                dg_to_out[dg] = out_dg_count++;
                table.dates.push_back(d_idx.dates[d]);
                if (by_group) {
                    table.groups.push_back(g_idx.groups[g]);
                }
            }
        }
        table.means.assign(out_dg_count * Q * labels, nan);
        table.standard_errors.assign(out_dg_count * Q * labels, nan);
    }

    // For aggregate view, store daily means per (q, g, label).
    std::vector<std::vector<double>> agg_daily_means;
    if (need_aggregate) {
        agg_daily_means.resize(num_qg * labels);
        for (auto& vec : agg_daily_means) {
            vec.reserve(D);
        }
    }

    for (std::size_t d = 0U; d < D; ++d) {
        for (std::size_t g = 0U; g < G; ++g) {
            const std::size_t dg = d * G + g;
            if (has_dg[dg] == 0U) {
                continue;
            }
            const std::size_t out_dg = need_by_date ? dg_to_out[dg] : 0U;
            for (std::size_t q = 0U; q < Q; ++q) {
                const std::size_t cell = dg * Q + q;
                const std::uint32_t beg = cell_csr.offsets[cell];
                const std::uint32_t end = cell_csr.offsets[cell + 1U];
                if (beg == end) {
                    continue;
                }
                for (std::size_t label = 0U; label < labels; ++label) {
                    const auto& fcol = forwards[label];
                    double sum = 0.0;
                    std::size_t cnt = 0U;
                    for (std::uint32_t pos = beg; pos < end; ++pos) {
                        const double v = fcol[cell_csr.rows[pos]];
                        if (std::isfinite(v)) {
                            sum += v;
                            ++cnt;
                        }
                    }
                    if (cnt == 0U) {
                        continue;
                    }
                    const double mean = sum / static_cast<double>(cnt);
                    if (need_by_date) {
                        const std::size_t out_pos =
                            (out_dg * Q + q) * labels + label;
                        views.by_date.means[out_pos] = mean;
                        if (cnt > 1U) {
                            double var = 0.0;
                            for (std::uint32_t pos = beg; pos < end; ++pos) {
                                const double v = fcol[cell_csr.rows[pos]];
                                if (std::isfinite(v)) {
                                    const double dev = v - mean;
                                    var += dev * dev;
                                }
                            }
                            var /= static_cast<double>(cnt - 1U);
                            views.by_date.standard_errors[out_pos] =
                                std::sqrt(var) /
                                std::sqrt(static_cast<double>(cnt));
                        }
                    }
                    if (need_aggregate) {
                        agg_daily_means[(q * G + g) * labels + label].push_back(
                            mean);
                    }
                }
            }
        }
    }

    if (need_aggregate) {
        auto& table = views.aggregate;
        table.labels = factor_data.forward_labels;
        std::vector<std::size_t> out_qg_ids;
        out_qg_ids.reserve(num_qg);
        for (std::size_t q = 0U; q < Q; ++q) {
            for (std::size_t g = 0U; g < G; ++g) {
                const std::size_t qg = q * G + g;
                if (has_qg[qg] == 0U) {
                    continue;
                }
                out_qg_ids.push_back(qg);
                table.quantiles.push_back(q_idx.quantiles[q]);
                if (by_group) {
                    table.groups.push_back(g_idx.groups[g]);
                }
            }
        }
        const std::size_t row_count = out_qg_ids.size();
        table.means.assign(row_count * labels, nan);
        table.standard_errors.assign(row_count * labels, nan);
        for (std::size_t row_idx = 0U; row_idx < row_count; ++row_idx) {
            const std::size_t qg = out_qg_ids[row_idx];
            for (std::size_t label = 0U; label < labels; ++label) {
                const auto& date_means = agg_daily_means[qg * labels + label];
                if (date_means.empty()) {
                    continue;
                }
                const double mean =
                    std::accumulate(date_means.begin(), date_means.end(), 0.0) /
                    static_cast<double>(date_means.size());
                table.means[row_idx * labels + label] = mean;
                if (date_means.size() > 1U) {
                    double var = 0.0;
                    for (const double v : date_means) {
                        const double dev = v - mean;
                        var += dev * dev;
                    }
                    var /= static_cast<double>(date_means.size() - 1U);
                    table.standard_errors[row_idx * labels + label] =
                        std::sqrt(var) /
                        std::sqrt(static_cast<double>(date_means.size()));
                }
            }
        }
    }

    return views;
}

}  // namespace detail

double student_t_two_sided_p(const double statistic, const double df) {
    return student_t_two_sided_p_value(statistic, df);
}

factor_ic_table factor_information_coefficient(
    const prepared_factor_data& factor_data, const bool group_adjust,
    const bool by_group) {
    ++compute_diagnostics.information_coefficient_kernel_calls;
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

std::vector<factor_weight_row> factor_weights(
    const prepared_factor_data& factor_data, const bool demeaned,
    const bool group_adjust, const bool equal_weight) {
    const auto weights = compute_weights(factor_data, demeaned, group_adjust,
                                         equal_weight);
    std::vector<factor_weight_row> rows;
    rows.reserve(factor_data.rows.size());
    for (std::size_t row = 0; row < factor_data.rows.size(); ++row) {
        rows.push_back({factor_data.rows[row].date,
                        factor_data.rows[row].asset, weights[row]});
    }
    return rows;
}

namespace detail {

factor_return_table factor_returns_from_weights(
    const prepared_factor_data& factor_data,
    const std::span<const double> weights) {
    if (weights.size() != factor_data.rows.size()) {
        throw factor_data_error{
            "factor weights must match the prepared row count"};
    }
    const auto d_idx = build_date_index(factor_data);
    const std::size_t labels = factor_data.forward_labels.size();
    factor_return_table table;
    table.dates = d_idx.dates;
    table.labels = factor_data.forward_labels;
    table.values.assign(d_idx.dates.size() * labels, 0.0);
    for (std::size_t row = 0; row < factor_data.rows.size(); ++row) {
        const double w = weights[row];
        if (!std::isfinite(w)) {
            continue;
        }
        const std::size_t position = d_idx.row_date_id[row];
        const auto& fr = factor_data.rows[row].forward_returns;
        for (std::size_t label = 0; label < labels; ++label) {
            const double value = fr[label];
            if (std::isfinite(value)) {
                table.values[position * labels + label] += value * w;
            }
        }
    }
    return table;
}

factor_return_table factor_returns_from_weights(
    const prepared_factor_data& factor_data,
    const std::span<const factor_weight_row> weights) {
    if (weights.size() != factor_data.rows.size()) {
        throw factor_data_error{
            "factor weights must match the prepared row count"};
    }
    std::vector<double> values(weights.size());
    for (std::size_t i = 0U; i < weights.size(); ++i) {
        values[i] = weights[i].weight;
    }
    return factor_returns_from_weights(factor_data,
                                      std::span<const double>{values});
}

}  // namespace detail

factor_return_table factor_returns(
    const prepared_factor_data& factor_data, const bool demeaned,
    const bool group_adjust, const bool equal_weight) {
    const auto weights = compute_weights(factor_data, demeaned, group_adjust,
                                         equal_weight);
    return detail::factor_returns_from_weights(
        factor_data, std::span<const double>{weights});
}

namespace detail {

std::vector<factor_alpha_beta_row> factor_alpha_beta_from_returns(
    const prepared_factor_data& factor_data,
    const factor_return_table& portfolio) {
    const auto d_idx = build_date_index(factor_data);
    const std::size_t D = d_idx.dates.size();
    const std::size_t labels = factor_data.forward_labels.size();
    std::vector<double> totals(D * labels, 0.0);
    std::vector<std::size_t> counts(D * labels, 0U);
    for (std::size_t r = 0U; r < factor_data.rows.size(); ++r) {
        const std::size_t pos = d_idx.row_date_id[r];
        const auto& fr = factor_data.rows[r].forward_returns;
        for (std::size_t label = 0U; label < labels; ++label) {
            const double v = fr[label];
            if (std::isfinite(v)) {
                totals[pos * labels + label] += v;
                ++counts[pos * labels + label];
            }
        }
    }
    std::vector<double> universe(D * labels, nan);
    for (std::size_t i = 0U; i < D * labels; ++i) {
        if (counts[i] > 0U) {
            universe[i] = totals[i] / static_cast<double>(counts[i]);
        }
    }

    std::vector<factor_alpha_beta_row> results;
    results.reserve(labels);
    std::vector<double> market;
    std::vector<double> values;
    market.reserve(D);
    values.reserve(D);

    for (std::size_t label = 0; label < labels; ++label) {
        market.clear();
        values.clear();
        for (std::size_t date = 0; date < D; ++date) {
            const double x = universe[date * labels + label];
            const double y = portfolio.values[date * labels + label];
            if (std::isfinite(x) && std::isfinite(y)) {
                market.push_back(x);
                values.push_back(y);
            }
        }
        factor_alpha_beta_row row{factor_data.forward_labels[label], nan, nan};
        if (market.size() >= 2U) {
            const double mean_x =
                std::accumulate(market.begin(), market.end(), 0.0) /
                static_cast<double>(market.size());
            const double mean_y =
                std::accumulate(values.begin(), values.end(), 0.0) /
                static_cast<double>(values.size());
            double covariance = 0.0;
            double variance = 0.0;
            for (std::size_t index = 0; index < market.size(); ++index) {
                const double x = market[index] - mean_x;
                covariance += x * (values[index] - mean_y);
                variance += x * x;
            }
            if (variance > 0.0) {
                row.beta = covariance / variance;
                const double intercept = mean_y - row.beta * mean_x;
                int period = 0;
                for (const char character :
                     factor_data.forward_labels[label]) {
                    if (character >= '0' && character <= '9') {
                        period = period * 10 + (character - '0');
                    } else {
                        break;
                    }
                }
                if (period > 0) {
                    const double annualization =
                        252.0 / static_cast<double>(period);
                    row.annual_alpha =
                        std::pow(1.0 + intercept, annualization) - 1.0;
                }
            }
        }
        results.push_back(std::move(row));
    }
    return results;
}

}  // namespace detail

std::vector<factor_alpha_beta_row> factor_alpha_beta(
    const prepared_factor_data& factor_data, const bool demeaned,
    const bool group_adjust, const bool equal_weight) {
    return detail::factor_alpha_beta_from_returns(
        factor_data,
        factor_returns(factor_data, demeaned, group_adjust, equal_weight));
}

quantile_return_table mean_return_by_quantile(
    const prepared_factor_data& factor_data, const bool by_date,
    const bool by_group, const bool demeaned, const bool group_adjust) {
    if (by_date) {
        throw factor_data_error{
            "by_date=true is not available in the native quantile table"};
    }
    // Save/restore quantile_view_builds so standalone mean_return_by_quantile
    // calls inside subgroup loops preserve exact diagnostics counts.
    const auto saved_diag = compute_diagnostics;
    auto views = detail::build_quantile_return_views(
        factor_data, by_group, demeaned, group_adjust, true, false);
    compute_diagnostics = saved_diag;
    return std::move(views.aggregate);
}

quantile_date_return_table mean_return_by_quantile_by_date(
    const prepared_factor_data& factor_data, const bool demeaned,
    const bool group_adjust, const bool by_group) {
    const auto saved_diag = compute_diagnostics;
    auto views = detail::build_quantile_return_views(
        factor_data, by_group, demeaned, group_adjust, false, true);
    compute_diagnostics = saved_diag;
    return std::move(views.by_date);
}

quantile_spread_result mean_return_spread(
    const quantile_return_table& table, const int upper_quantile,
    const int lower_quantile) {
    const std::size_t labels = table.labels.size();
    quantile_spread_result result;
    const auto append_spread = [&](const std::size_t output_row,
                                   const std::size_t upper_index,
                                   const std::size_t lower_index) {
        for (std::size_t label = 0; label < labels; ++label) {
            const double upper_mean = table.means[upper_index * labels + label];
            const double lower_mean = table.means[lower_index * labels + label];
            result.spreads[output_row * labels + label] = upper_mean - lower_mean;
            const double upper_error =
                table.standard_errors[upper_index * labels + label];
            const double lower_error =
                table.standard_errors[lower_index * labels + label];
            if (std::isfinite(upper_error) && std::isfinite(lower_error)) {
                result.standard_errors[output_row * labels + label] =
                    std::sqrt(upper_error * upper_error +
                              lower_error * lower_error);
            }
        }
    };

    if (table.groups.empty()) {
        const auto upper = std::find(table.quantiles.begin(),
                                     table.quantiles.end(), upper_quantile);
        const auto lower = std::find(table.quantiles.begin(),
                                     table.quantiles.end(), lower_quantile);
        if (upper == table.quantiles.end() || lower == table.quantiles.end()) {
            throw factor_data_error{
                "spread quantiles must both be present in the quantile table"};
        }
        const std::size_t upper_index =
            static_cast<std::size_t>(upper - table.quantiles.begin());
        const std::size_t lower_index =
            static_cast<std::size_t>(lower - table.quantiles.begin());
        result.labels = table.labels;
        result.spreads.assign(labels, nan);
        result.standard_errors.assign(labels, nan);
        append_spread(0U, upper_index, lower_index);
        return result;
    }

    if (table.groups.size() != table.quantiles.size()) {
        throw factor_data_error{
            "quantile groups must be parallel to quantile rows"};
    }
    std::set<std::string> groups(table.groups.begin(), table.groups.end());
    result.labels.reserve(groups.size() * labels);
    result.groups.reserve(groups.size() * labels);
    result.spreads.assign(groups.size() * labels, nan);
    result.standard_errors.assign(groups.size() * labels, nan);
    std::size_t group_row = 0U;
    for (const auto& group : groups) {
        std::optional<std::size_t> upper_index;
        std::optional<std::size_t> lower_index;
        for (std::size_t row = 0; row < table.quantiles.size(); ++row) {
            if (table.groups[row] != group) {
                continue;
            }
            if (table.quantiles[row] == upper_quantile) {
                upper_index = row;
            }
            if (table.quantiles[row] == lower_quantile) {
                lower_index = row;
            }
        }
        for (std::size_t label = 0; label < labels; ++label) {
            result.labels.push_back(table.labels[label]);
            result.groups.push_back(group);
        }
        if (upper_index && lower_index) {
            append_spread(group_row, *upper_index, *lower_index);
        }
        ++group_row;
    }
    return result;
}

factor_series_result quantile_turnover(
    const prepared_factor_data& factor_data, const int quantile,
    const int period) {
    if (period <= 0) {
        throw factor_data_error{"period must be a positive integer"};
    }
    const auto d_idx = build_date_index(factor_data);
    const auto& dates = d_idx.dates;
    std::unordered_map<std::string_view, std::uint32_t> asset_ids;
    asset_ids.reserve(256U);
    std::vector<std::vector<std::uint32_t>> names(dates.size());
    for (std::size_t r = 0U; r < factor_data.rows.size(); ++r) {
        const auto& row = factor_data.rows[r];
        if (row.quantile != quantile) {
            continue;
        }
        const auto [entry, inserted] = asset_ids.try_emplace(
            std::string_view{row.asset},
            static_cast<std::uint32_t>(asset_ids.size()));
        static_cast<void>(inserted);
        names[d_idx.row_date_id[r]].push_back(entry->second);
    }
    for (auto& date_names : names) {
        std::sort(date_names.begin(), date_names.end());
    }
    factor_series_result result;
    result.dates = dates;
    result.values.assign(dates.size(), nan);
    for (std::size_t position = static_cast<std::size_t>(period);
         position < dates.size(); ++position) {
        const auto& current = names[position];
        if (current.empty()) {
            continue;
        }
        const auto& previous =
            names[position - static_cast<std::size_t>(period)];
        std::size_t left = 0U;
        std::size_t right = 0U;
        std::size_t common = 0U;
        while (left < current.size() && right < previous.size()) {
            if (current[left] < previous[right]) {
                ++left;
            } else if (previous[right] < current[left]) {
                ++right;
            } else {
                ++common;
                ++left;
                ++right;
            }
        }
        result.values[position] =
            static_cast<double>(current.size() - common) /
            static_cast<double>(current.size());
    }
    return result;
}

factor_series_result factor_rank_autocorrelation(
    const prepared_factor_data& factor_data, const int period) {
    auto many = detail::factor_rank_autocorrelation_many(factor_data, {period});
    return std::move(many.front());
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

namespace {

std::vector<std::string> factor_assets_at(const factor_series& factor,
                                          const timestamp date) {
    std::vector<std::string> assets;
    for (std::size_t row = 0; row < factor.dates.size(); ++row) {
        if (factor.dates[row] != date) {
            continue;
        }
        if (std::find(assets.begin(), assets.end(), factor.assets[row]) ==
            assets.end()) {
            assets.push_back(factor.assets[row]);
        }
    }
    return assets;
}

std::vector<double> wealth_series(const std::vector<double>& returns) {
    std::vector<double> wealth(returns.size(), 1.0);
    double growth = 1.0;
    for (std::size_t row = 0; row < returns.size(); ++row) {
        growth *= 1.0 + (std::isfinite(returns[row]) ? returns[row] : 0.0);
        wealth[row] = growth;
    }
    return wealth;
}

}  // namespace

event_window_result common_start_returns(
    const factor_series& factor, const dataframe& returns, const int before,
    const int after, const bool cumulative, const bool mean_by_date,
    const factor_series* demean_by) {
    if (before < 0 || after < 0) {
        throw factor_data_error{
            "before and after must be non-negative integers"};
    }
    const auto& index = returns.get_index();
    if (std::adjacent_find(index.begin(), index.end()) != index.end()) {
        throw factor_data_error{"returns index must be unique"};
    }
    const auto assets = asset_columns(returns);
    std::map<std::string, std::vector<double>> values;
    for (const auto& asset : assets) {
        const auto& column = returns.get_column<double>(asset.c_str());
        values[asset] =
            cumulative
                ? std::vector<double>(column.begin(), column.end())
                : wealth_series(std::vector<double>(column.begin(),
                                                    column.end()));
    }
    std::map<timestamp, std::size_t> positions;
    for (std::size_t row = 0; row < index.size(); ++row) {
        positions[index[row]] = row;
    }
    std::set<timestamp> event_dates_set;
    for (const auto date : factor.dates) {
        if (positions.contains(date)) {
            event_dates_set.insert(date);
        }
    }

    event_window_result result;
    result.before = before;
    result.after = after;
    result.event_dates.assign(event_dates_set.begin(), event_dates_set.end());
    std::set<int> offsets;
    std::set<std::string> labels;
    for (const timestamp date : result.event_dates) {
        const auto position = positions[date];
        const auto event_assets = factor_assets_at(factor, date);
        const auto demean_assets =
            demean_by != nullptr ? factor_assets_at(*demean_by, date)
                                 : std::vector<std::string>{};
        if (demean_by != nullptr && demean_assets.empty()) {
            throw factor_data_error{
                "demean_by has no assets at a factor event date"};
        }
        for (const auto& asset : event_assets) {
            if (!values.contains(asset)) {
                throw factor_data_error{
                    "returns do not contain factor assets"};
            }
            labels.insert(asset);
        }
        const std::size_t start =
            position > static_cast<std::size_t>(before)
                ? position - static_cast<std::size_t>(before)
                : 0U;
        const std::size_t stop = std::min(
            index.size(),
            position + static_cast<std::size_t>(after) + 1U);
        for (std::size_t row = start; row < stop; ++row) {
            const int offset =
                static_cast<int>(row) - static_cast<int>(position);
            offsets.insert(offset);
            double demean_mean = 0.0;
            std::size_t demean_count = 0U;
            if (demean_by != nullptr) {
                for (const auto& asset : demean_assets) {
                    const double value = values[asset][row];
                    if (std::isfinite(value)) {
                        demean_mean += value;
                        ++demean_count;
                    }
                }
                demean_mean /= static_cast<double>(demean_count);
            }
            if (mean_by_date) {
                double total = 0.0;
                std::size_t count = 0U;
                for (const auto& asset : event_assets) {
                    const double value = values[asset][row];
                    if (std::isfinite(value)) {
                        total += value;
                        ++count;
                    }
                }
                if (count > 0U) {
                    double mean = total / static_cast<double>(count);
                    if (demean_by != nullptr) {
                        mean -= demean_mean;
                    }
                    result.cells.push_back(
                        {offset, date, std::string{}, mean});
                }
            } else {
                for (const auto& asset : event_assets) {
                    const double value = values[asset][row];
                    if (std::isfinite(value)) {
                        result.cells.push_back(
                            {offset, date, asset,
                             demean_by != nullptr ? value - demean_mean
                                                  : value});
                    }
                }
            }
        }
    }
    result.offsets.assign(offsets.begin(), offsets.end());
    result.asset_labels.assign(labels.begin(), labels.end());
    return result;
}

std::vector<quantile_event_statistics>
average_cumulative_return_by_quantile(
    const prepared_factor_data& factor_data, const dataframe& returns,
    const int before, const int after, const bool demeaned) {
    if (before < 0 || after < 0) {
        throw factor_data_error{
            "before and after must be non-negative integers"};
    }
    std::set<int> quantiles;
    for (const auto& row : factor_data.rows) {
        quantiles.insert(row.quantile);
    }
    factor_series demean_source;
    for (const auto& row : factor_data.rows) {
        demean_source.dates.push_back(row.date);
        demean_source.assets.push_back(row.asset);
        demean_source.values.push_back(static_cast<double>(row.quantile));
    }
    std::vector<quantile_event_statistics> result;
    for (const int quantile : quantiles) {
        factor_series events;
        for (const auto& row : factor_data.rows) {
            if (row.quantile != quantile) {
                continue;
            }
            events.dates.push_back(row.date);
            events.assets.push_back(row.asset);
            events.values.push_back(static_cast<double>(quantile));
        }
        const auto window = common_start_returns(
            events, returns, before, after, true, true,
            demeaned ? &demean_source : nullptr);
        std::map<int, std::vector<double>> by_offset;
        for (const auto& cell : window.cells) {
            by_offset[cell.offset].push_back(cell.value);
        }
        quantile_event_statistics statistics;
        statistics.quantile = quantile;
        if (!by_offset.empty()) {
            const int first = by_offset.begin()->first;
            const int last = by_offset.rbegin()->first;
            for (int offset = first; offset <= last; ++offset) {
                statistics.offsets.push_back(offset);
                const auto found = by_offset.find(offset);
                if (found == by_offset.end() || found->second.empty()) {
                    statistics.means.push_back(nan);
                    statistics.standard_deviations.push_back(nan);
                    continue;
                }
                const auto& entries = found->second;
                const double mean =
                    std::accumulate(entries.begin(), entries.end(), 0.0) /
                    static_cast<double>(entries.size());
                statistics.means.push_back(mean);
                if (entries.size() > 1U) {
                    double variance = 0.0;
                    for (const double value : entries) {
                        variance += (value - mean) * (value - mean);
                    }
                    variance /= static_cast<double>(entries.size() - 1U);
                    statistics.standard_deviations.push_back(
                        std::sqrt(variance));
                } else {
                    statistics.standard_deviations.push_back(nan);
                }
            }
        }
        result.push_back(std::move(statistics));
    }
    return result;
}

namespace detail {

std::vector<factor_series_result> factor_rank_autocorrelation_many(
    const prepared_factor_data& factor_data, const std::vector<int>& lags) {
    for (const int lag : lags) {
        if (lag <= 0) {
            throw factor_data_error{"period must be a positive integer"};
        }
    }
    const auto d_idx = build_date_index(factor_data);
    const auto& dates = d_idx.dates;
    std::vector<factor_series_result> results;
    results.reserve(lags.size());
    for (const int lag : lags) {
        static_cast<void>(lag);
        factor_series_result result;
        result.dates = dates;
        result.values.assign(dates.size(), nan);
        results.push_back(std::move(result));
    }
    if (dates.empty() || factor_data.rows.empty()) {
        return results;
    }

    const std::size_t D = dates.size();
    std::unordered_map<std::string_view, std::uint32_t> asset_ids;
    asset_ids.reserve(256U);
    std::vector<std::uint32_t> date_offsets(D + 1U, 0U);
    std::vector<std::uint32_t> row_aid(factor_data.rows.size(), 0U);
    for (std::size_t r = 0U; r < factor_data.rows.size(); ++r) {
        const auto& row = factor_data.rows[r];
        if (!std::isfinite(row.factor)) {
            continue;
        }
        const auto [it, inserted] = asset_ids.try_emplace(
            std::string_view{row.asset},
            static_cast<std::uint32_t>(asset_ids.size()));
        static_cast<void>(inserted);
        row_aid[r] = it->second;
        ++date_offsets[d_idx.row_date_id[r] + 1U];
    }
    for (std::size_t d = 0U; d < D; ++d) {
        date_offsets[d + 1U] += date_offsets[d];
    }
    const std::size_t total_finite = date_offsets[D];
    std::vector<std::uint32_t> csr_aids(total_finite);
    std::vector<double> csr_vals(total_finite);
    auto cursor = date_offsets;
    for (std::size_t r = 0U; r < factor_data.rows.size(); ++r) {
        const auto& row = factor_data.rows[r];
        if (!std::isfinite(row.factor)) {
            continue;
        }
        const std::uint32_t pos = cursor[d_idx.row_date_id[r]]++;
        csr_aids[pos] = row_aid[r];
        csr_vals[pos] = row.factor;
    }

    const auto width = asset_ids.size();
    std::vector<double> ranks(D * width, nan);
    std::vector<std::size_t> order_buf;
    std::vector<double> rank_buf;

    for (std::size_t date = 0U; date < D; ++date) {
        const std::uint32_t beg = date_offsets[date];
        const std::uint32_t end = date_offsets[date + 1U];
        if (beg == end) {
            continue;
        }
        average_ranks_into(
            std::span<const double>{csr_vals.data() + beg, end - beg},
            order_buf, rank_buf);
        for (std::uint32_t pos = beg; pos < end; ++pos) {
            ranks[date * width + csr_aids[pos]] = rank_buf[pos - beg];
        }
    }
    std::vector<double> left;
    std::vector<double> right;
    for (std::size_t lag_index = 0; lag_index < lags.size(); ++lag_index) {
        const auto lag = static_cast<std::size_t>(lags[lag_index]);
        auto& result = results[lag_index];
        for (std::size_t position = lag; position < D; ++position) {
            left.clear();
            right.clear();
            const auto previous = position - lag;
            const std::uint32_t beg = date_offsets[position];
            const std::uint32_t end = date_offsets[position + 1U];
            for (std::uint32_t pos = beg; pos < end; ++pos) {
                const auto id = csr_aids[pos];
                const auto previous_rank = ranks[previous * width + id];
                if (!std::isfinite(previous_rank)) {
                    continue;
                }
                left.push_back(ranks[position * width + id]);
                right.push_back(previous_rank);
            }
            result.values[position] = pearson(left, right);
        }
    }
    return results;
}

std::vector<factor_series_result> quantile_turnover_all_lags(
    const prepared_factor_data& factor_data, const std::vector<int>& quantiles,
    const std::vector<int>& lags) {
    for (const int period : lags) {
        if (period <= 0) {
            throw factor_data_error{"period must be a positive integer"};
        }
    }
    const auto d_idx = build_date_index(factor_data);
    const auto& dates = d_idx.dates;
    const std::size_t D = dates.size();
    const std::size_t Q = quantiles.size();
    const std::size_t L = lags.size();
    std::vector<factor_series_result> results;
    results.reserve(L * Q);
    for (std::size_t l = 0U; l < L; ++l) {
        for (std::size_t q = 0U; q < Q; ++q) {
            factor_series_result result;
            result.dates = dates;
            result.values.assign(D, nan);
            results.push_back(std::move(result));
        }
    }
    if (D == 0U || Q == 0U || L == 0U || factor_data.rows.empty()) {
        return results;
    }

    int min_q = quantiles.front();
    int max_q = quantiles.front();
    for (const int q : quantiles) {
        min_q = std::min(min_q, q);
        max_q = std::max(max_q, q);
    }
    const bool dense_q =
        static_cast<long long>(max_q) - static_cast<long long>(min_q) <= 64LL;
    std::vector<int> q_lut;
    std::unordered_map<int, std::size_t> quantile_index;
    if (dense_q) {
        q_lut.assign(static_cast<std::size_t>(static_cast<long long>(max_q) -
                                              static_cast<long long>(min_q) +
                                              1LL),
                     -1);
        for (std::size_t idx = 0U; idx < Q; ++idx) {
            q_lut[static_cast<std::size_t>(
                static_cast<long long>(quantiles[idx]) -
                static_cast<long long>(min_q))] = static_cast<int>(idx);
        }
    } else {
        quantile_index.reserve(Q);
        for (std::size_t index = 0; index < Q; ++index) {
            quantile_index.emplace(quantiles[index], index);
        }
    }

    const std::size_t cells = Q * D;
    std::vector<std::uint32_t> offsets(cells + 1U, 0U);
    std::unordered_map<std::string_view, std::uint32_t> asset_ids;
    asset_ids.reserve(256U);
    std::vector<std::uint32_t> row_aid(factor_data.rows.size(), 0U);
    std::vector<std::int32_t> row_cell(factor_data.rows.size(), -1);

    for (std::size_t r = 0U; r < factor_data.rows.size(); ++r) {
        const auto& row = factor_data.rows[r];
        int q_slot = -1;
        if (dense_q) {
            if (row.quantile >= min_q && row.quantile <= max_q) {
                q_slot = q_lut[static_cast<std::size_t>(
                    static_cast<long long>(row.quantile) -
                    static_cast<long long>(min_q))];
            }
        } else {
            const auto it = quantile_index.find(row.quantile);
            if (it != quantile_index.end()) {
                q_slot = static_cast<int>(it->second);
            }
        }
        if (q_slot < 0) {
            continue;
        }
        const auto [asset, inserted] = asset_ids.try_emplace(
            std::string_view{row.asset},
            static_cast<std::uint32_t>(asset_ids.size()));
        static_cast<void>(inserted);
        row_aid[r] = asset->second;
        const std::size_t cell =
            static_cast<std::size_t>(q_slot) * D + d_idx.row_date_id[r];
        row_cell[r] = static_cast<std::int32_t>(cell);
        ++offsets[cell + 1U];
    }
    for (std::size_t c = 0U; c < cells; ++c) {
        offsets[c + 1U] += offsets[c];
    }
    std::vector<std::uint32_t> names_flat(offsets[cells]);
    auto cursor = offsets;
    for (std::size_t r = 0U; r < factor_data.rows.size(); ++r) {
        if (row_cell[r] < 0) {
            continue;
        }
        names_flat[cursor[static_cast<std::size_t>(row_cell[r])]++] =
            row_aid[r];
    }
    for (std::size_t c = 0U; c < cells; ++c) {
        std::sort(names_flat.begin() + static_cast<std::ptrdiff_t>(offsets[c]),
                  names_flat.begin() +
                      static_cast<std::ptrdiff_t>(offsets[c + 1U]));
    }

    for (std::size_t l_idx = 0U; l_idx < L; ++l_idx) {
        const auto period = static_cast<std::size_t>(lags[l_idx]);
        for (std::size_t q = 0U; q < Q; ++q) {
            auto& values = results[l_idx * Q + q].values;
            const std::size_t q_base = q * D;
            for (std::size_t position = period; position < D; ++position) {
                const std::uint32_t cur_beg = offsets[q_base + position];
                const std::uint32_t cur_end = offsets[q_base + position + 1U];
                const std::size_t cur_len = cur_end - cur_beg;
                if (cur_len == 0U) {
                    continue;
                }
                const std::uint32_t prv_beg =
                    offsets[q_base + position - period];
                const std::uint32_t prv_end =
                    offsets[q_base + position - period + 1U];
                std::uint32_t left = cur_beg;
                std::uint32_t right = prv_beg;
                std::size_t common = 0U;
                while (left < cur_end && right < prv_end) {
                    const auto lv = names_flat[left];
                    const auto rv = names_flat[right];
                    if (lv < rv) {
                        ++left;
                    } else if (rv < lv) {
                        ++right;
                    } else {
                        ++common;
                        ++left;
                        ++right;
                    }
                }
                values[position] = static_cast<double>(cur_len - common) /
                                   static_cast<double>(cur_len);
            }
        }
    }
    return results;
}

std::vector<factor_series_result> quantile_turnover_many(
    const prepared_factor_data& factor_data, const std::vector<int>& quantiles,
    const int period) {
    return quantile_turnover_all_lags(factor_data, quantiles, {period});
}

}  // namespace detail

namespace research_detailed_detail {

std::vector<factor_series_result> factor_rank_autocorrelation_ranked_panel(
    const factor_series& panel, const std::span<const double> ranks,
    const std::span<const std::size_t> date_offsets,
    const std::vector<int>& lags) {
    if (panel.dates.size() != panel.assets.size() ||
        panel.dates.size() != ranks.size()) {
        throw factor_data_error{
            "ranked panel dates, assets and ranks must have equal lengths"};
    }
    if (date_offsets.empty() || date_offsets.front() != 0U ||
        date_offsets.back() != panel.dates.size()) {
        throw factor_data_error{
            "ranked panel date offsets must span all panel rows"};
    }
    for (std::size_t date = 0U; date + 1U < date_offsets.size(); ++date) {
        if (date_offsets[date] >= date_offsets[date + 1U] ||
            date_offsets[date + 1U] > panel.dates.size()) {
            throw factor_data_error{
                "ranked panel date offsets must describe non-empty runs"};
        }
    }
    for (const int lag : lags) {
        if (lag <= 0) {
            throw factor_data_error{"period must be a positive integer"};
        }
    }

    const std::size_t date_count = date_offsets.size() - 1U;
    std::vector<factor_series_result> results;
    results.reserve(lags.size());
    for (const int lag : lags) {
        static_cast<void>(lag);
        factor_series_result result;
        result.dates.reserve(date_count);
        for (std::size_t date = 0U; date < date_count; ++date) {
            result.dates.push_back(panel.dates[date_offsets[date]]);
        }
        result.values.assign(date_count, nan);
        results.push_back(std::move(result));
    }
    if (date_count == 0U || panel.dates.empty()) {
        return results;
    }

    std::vector<double> left;
    std::vector<double> right;
    for (std::size_t lag_index = 0U; lag_index < lags.size(); ++lag_index) {
        const auto lag = static_cast<std::size_t>(lags[lag_index]);
        auto& result = results[lag_index];
        for (std::size_t position = lag; position < date_count; ++position) {
            left.clear();
            right.clear();
            std::size_t current_row = date_offsets[position];
            const std::size_t current_end = date_offsets[position + 1U];
            std::size_t previous_row = date_offsets[position - lag];
            const std::size_t previous_end =
                date_offsets[position - lag + 1U];
            while (current_row < current_end &&
                   previous_row < previous_end) {
                if (!std::isfinite(ranks[current_row])) {
                    ++current_row;
                    continue;
                }
                if (!std::isfinite(ranks[previous_row])) {
                    ++previous_row;
                    continue;
                }
                const auto& current_asset = panel.assets[current_row];
                const auto& previous_asset = panel.assets[previous_row];
                if (current_asset < previous_asset) {
                    ++current_row;
                } else if (previous_asset < current_asset) {
                    ++previous_row;
                } else {
                    left.push_back(ranks[current_row]);
                    right.push_back(ranks[previous_row]);
                    ++current_row;
                    ++previous_row;
                }
            }
            result.values[position] = pearson(left, right);
        }
    }
    return results;
}

}  // namespace research_detailed_detail

}  // namespace fincore
