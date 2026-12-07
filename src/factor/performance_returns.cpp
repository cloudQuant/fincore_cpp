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
namespace {
thread_local detail::factor_compute_diagnostics compute_diagnostics;
}  // namespace

namespace factor_perf_internal {

detail::factor_compute_diagnostics& diagnostics_state() noexcept {
    return compute_diagnostics;
}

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


}  // namespace factor_perf_internal

using namespace factor_perf_internal;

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


}  // namespace fincore
