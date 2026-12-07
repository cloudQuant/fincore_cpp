#include <fincore/factor/data.hpp>

#include <fincore/detail/numeric.hpp>
#include <fincore/factor/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <set>
#include <string>
#include <string_view>
#include <typeinfo>
#include <unordered_map>
#include <utility>
#include <vector>

namespace fincore {
namespace {

constexpr double nan = std::numeric_limits<double>::quiet_NaN();
constexpr int k_null_quantile = std::numeric_limits<int>::min();

struct indexed_factor_panel {
    std::vector<timestamp> unique_dates;
    std::vector<std::string_view> unique_assets;
    std::vector<std::uint32_t> row_date_id;
    std::vector<std::uint32_t> row_asset_id;
};

indexed_factor_panel index_and_validate_factor_series(
    const factor_series& factor) {
    if (factor.dates.size() != factor.assets.size() ||
        factor.dates.size() != factor.values.size()) {
        throw factor_data_error{
            "factor dates, assets and values must have equal lengths"};
    }
    indexed_factor_panel panel;
    const std::size_t n = factor.dates.size();
    if (n == 0U) {
        return panel;
    }

    panel.row_date_id.resize(n);
    panel.row_asset_id.resize(n);
    panel.unique_assets.reserve(256U);
    std::unordered_map<std::string_view, std::uint32_t> asset_map;
    asset_map.reserve(512U);

    bool dates_monotonic = true;
    for (std::size_t r = 1U; r < n; ++r) {
        if (factor.dates[r] < factor.dates[r - 1U]) {
            dates_monotonic = false;
            break;
        }
    }

    if (dates_monotonic) {
        panel.unique_dates.reserve(256U);
        timestamp prev_d = factor.dates[0];
        panel.unique_dates.push_back(prev_d);
        std::uint32_t cur_did = 0U;
        panel.row_date_id[0] = 0U;
        std::size_t stride = 0U;
        for (std::size_t r = 1U; r < n; ++r) {
            const timestamp d = factor.dates[r];
            if (d != prev_d) {
                if (cur_did == 0U) {
                    stride = r;
                }
                prev_d = d;
                panel.unique_dates.push_back(d);
                ++cur_did;
            }
            panel.row_date_id[r] = cur_did;
        }

        for (std::size_t r = 0U; r < n; ++r) {
            if (stride > 0U && r >= stride &&
                factor.assets[r] == factor.assets[r - stride]) {
                panel.row_asset_id[r] = panel.row_asset_id[r - stride];
                continue;
            }
            const std::string_view sv{factor.assets[r]};
            auto [it, inserted] = asset_map.try_emplace(
                sv, static_cast<std::uint32_t>(panel.unique_assets.size()));
            if (inserted) {
                panel.unique_assets.push_back(sv);
            }
            panel.row_asset_id[r] = it->second;
        }
    } else {
        panel.unique_dates.reserve(256U);
        timestamp prev_d = factor.dates[0];
        panel.unique_dates.push_back(prev_d);
        for (std::size_t r = 1U; r < n; ++r) {
            if (factor.dates[r] != prev_d) {
                prev_d = factor.dates[r];
                panel.unique_dates.push_back(prev_d);
            }
        }
        std::sort(panel.unique_dates.begin(), panel.unique_dates.end());
        panel.unique_dates.erase(
            std::unique(panel.unique_dates.begin(), panel.unique_dates.end()),
            panel.unique_dates.end());
        std::unordered_map<timestamp, std::uint32_t> date_map;
        date_map.reserve(panel.unique_dates.size() * 2U);
        for (std::size_t d = 0U; d < panel.unique_dates.size(); ++d) {
            date_map.emplace(panel.unique_dates[d],
                             static_cast<std::uint32_t>(d));
        }

        for (std::size_t r = 0U; r < n; ++r) {
            panel.row_date_id[r] = date_map.find(factor.dates[r])->second;
            const std::string_view sv{factor.assets[r]};
            auto [it, inserted] = asset_map.try_emplace(
                sv, static_cast<std::uint32_t>(panel.unique_assets.size()));
            if (inserted) {
                panel.unique_assets.push_back(sv);
            }
            panel.row_asset_id[r] = it->second;
        }
    }

    const std::size_t D = panel.unique_dates.size();
    const std::size_t A = panel.unique_assets.size();
    if (A > 0U && D <= 4'000'000U / A) {
        std::vector<std::uint8_t> seen(D * A, 0U);
        for (std::size_t r = 0U; r < n; ++r) {
            const std::size_t cell =
                static_cast<std::size_t>(panel.row_date_id[r]) * A +
                panel.row_asset_id[r];
            if (seen[cell] != 0U) {
                throw factor_data_error{"factor index must be unique"};
            }
            seen[cell] = 1U;
        }
    } else {
        std::vector<std::uint64_t> keys(n);
        for (std::size_t r = 0U; r < n; ++r) {
            keys[r] = (static_cast<std::uint64_t>(panel.row_date_id[r]) << 32U) |
                      static_cast<std::uint64_t>(panel.row_asset_id[r]);
        }
        std::sort(keys.begin(), keys.end());
        if (std::adjacent_find(keys.begin(), keys.end()) != keys.end()) {
            throw factor_data_error{"factor index must be unique"};
        }
    }

    return panel;
}

struct resolved_groups {
    bool has_groups = false;
    std::vector<std::string> group_names;
    std::vector<std::int32_t> row_gid;
};

resolved_groups resolve_groups_indexed(const indexed_factor_panel& panel,
                                       const factor_series& factor,
                                       const factor_grouping& grouping) {
    resolved_groups out;
    if (grouping.group_by_asset.empty()) {
        return out;
    }
    out.has_groups = true;
    const std::size_t n = factor.dates.size();
    const std::size_t A = panel.unique_assets.size();
    out.row_gid.assign(n, -1);

    std::vector<std::int32_t> asset_raw_gid(A, -1);
    std::unordered_map<std::string_view, std::uint32_t> raw_gmap;
    raw_gmap.reserve(64U);
    std::vector<std::string> raw_gnames;
    raw_gnames.reserve(64U);

    // Reserve stable storage before taking string_views into raw_gnames:
    // use string keys in raw_gmap to avoid dangling views on reallocation.
    std::unordered_map<std::string, std::uint32_t> raw_gmap_owned;
    raw_gmap_owned.reserve(64U);

    for (std::size_t a = 0U; a < A; ++a) {
        const std::string asset_str{panel.unique_assets[a]};
        const auto found = grouping.group_by_asset.find(asset_str);
        if (found == grouping.group_by_asset.end()) {
            continue;
        }
        std::string gname = found->second;
        const auto lbl = grouping.group_labels.find(gname);
        if (lbl != grouping.group_labels.end()) {
            gname = lbl->second;
        }
        auto [it, inserted] = raw_gmap_owned.try_emplace(
            gname, static_cast<std::uint32_t>(raw_gnames.size()));
        if (inserted) {
            raw_gnames.push_back(std::move(gname));
        }
        asset_raw_gid[a] = static_cast<std::int32_t>(it->second);
    }

    const std::size_t G = raw_gnames.size();
    std::vector<std::size_t> order(G);
    std::iota(order.begin(), order.end(), 0U);
    std::sort(order.begin(), order.end(),
              [&raw_gnames](const std::size_t a, const std::size_t b) {
                  return raw_gnames[a] < raw_gnames[b];
              });
    out.group_names.reserve(G);
    std::vector<std::int32_t> remap(G, 0);
    for (std::size_t pos = 0U; pos < G; ++pos) {
        out.group_names.push_back(raw_gnames[order[pos]]);
        remap[order[pos]] = static_cast<std::int32_t>(pos);
    }
    for (std::size_t a = 0U; a < A; ++a) {
        if (asset_raw_gid[a] >= 0) {
            asset_raw_gid[a] = remap[static_cast<std::size_t>(asset_raw_gid[a])];
        }
    }

    for (std::size_t r = 0U; r < n; ++r) {
        if (!std::isfinite(factor.values[r])) {
            continue;
        }
        const std::int32_t gid = asset_raw_gid[panel.row_asset_id[r]];
        if (gid < 0) {
            throw factor_data_error{"Assets ['" + factor.assets[r] +
                                    "'] not in group mapping"};
        }
        out.row_gid[r] = gid;
    }
    return out;
}

void compute_quantile_edges_sorted(const std::vector<double>& sorted,
                                   const int quantiles,
                                   std::vector<double>& edges) {
    if (quantiles < 1) {
        throw factor_data_error{"quantiles must be at least one"};
    }
    if (sorted.empty()) {
        throw factor_data_error{"cannot quantize an empty group"};
    }
    edges.resize(static_cast<std::size_t>(quantiles) + 1U);
    const double inv_q = 1.0 / static_cast<double>(quantiles);
    for (int index = 0; index <= quantiles; ++index) {
        edges[static_cast<std::size_t>(index)] = detail::linear_percentile(
            sorted, static_cast<double>(index) * inv_q);
    }
    for (std::size_t index = 1U; index < edges.size(); ++index) {
        if (!(edges[index] > edges[index - 1U])) {
            throw factor_data_error{"Bin edges must be unique"};
        }
    }
}

void compute_cut_edges_sorted(const std::vector<double>& sorted,
                              const int bins,
                              std::vector<double>& edges) {
    if (bins < 1) {
        throw factor_data_error{"bins must be at least one"};
    }
    if (sorted.empty()) {
        throw factor_data_error{"cannot cut an empty group"};
    }
    const double minimum = sorted.front();
    const double maximum = sorted.back();
    edges.resize(static_cast<std::size_t>(bins) + 1U);
    const double span = maximum - minimum;
    const double inv_b = 1.0 / static_cast<double>(bins);
    for (int index = 0; index <= bins; ++index) {
        edges[static_cast<std::size_t>(index)] =
            minimum + span * static_cast<double>(index) * inv_b;
    }
    const double adjustment = span * 0.001;
    if (adjustment > 0.0) {
        // Push the outer edges outwards so the minimum and maximum observed
        // values fall inside a bin instead of landing exactly on a boundary.
        edges.front() -= adjustment;
        edges.back() += adjustment;
    }
    for (std::size_t index = 1U; index < edges.size(); ++index) {
        if (!(edges[index] > edges[index - 1U])) {
            throw factor_data_error{"Bin edges must be unique"};
        }
    }
}

inline int assign_bin(const double value, const std::vector<double>& edges) {
    if (value <= edges.front()) {
        return 0;
    }
    if (edges.size() <= 12U) {
        // Branch-predictable tiny scan for typical quantiles <= 10.
        const std::size_t last = edges.size() - 1U;
        for (std::size_t i = 1U; i <= last; ++i) {
            if (value <= edges[i]) {
                return static_cast<int>(i - 1U);
            }
        }
        return static_cast<int>(edges.size()) - 2;
    }
    const auto upper = std::lower_bound(edges.begin() + 1, edges.end(), value);
    if (upper == edges.end()) {
        return static_cast<int>(edges.size()) - 2;
    }
    return std::max(0, static_cast<int>(upper - edges.begin()) - 1);
}

struct quantize_workspace {
    std::vector<double> vals;
    std::vector<double> neg_vals;
    std::vector<double> pos_vals;
    std::vector<std::uint32_t> neg_rows;
    std::vector<std::uint32_t> pos_rows;
    std::vector<double> edges;
    std::vector<double> pos_edges;
};

void quantize_bucket_inplace(const std::uint32_t* bucket_rows,
                             const std::size_t count,
                             const std::vector<double>& factor_vals,
                             const quantization_config& config,
                             quantize_workspace& ws,
                             std::vector<int>& out_quantiles) {
    if (count == 0U) {
        return;
    }
    const int bucket_count =
        config.use_bins
            ? (config.bins.empty()
                   ? config.quantiles
                   : static_cast<int>(config.bins.size()) - 1)
            : config.quantiles;
    try {
        if (config.zero_aware) {
            const int split = bucket_count / 2;
            if (split < 1) {
                throw factor_data_error{
                    "zero_aware requires at least two quantiles or bins"};
            }
            ws.neg_rows.clear();
            ws.pos_rows.clear();
            ws.neg_vals.clear();
            ws.pos_vals.clear();
            for (std::size_t pos = 0U; pos < count; ++pos) {
                const std::uint32_t r = bucket_rows[pos];
                const double v = factor_vals[r];
                if (v >= 0.0) {
                    ws.pos_rows.push_back(r);
                    ws.pos_vals.push_back(v);
                } else {
                    ws.neg_rows.push_back(r);
                    ws.neg_vals.push_back(v);
                }
            }
            if (ws.neg_rows.empty() || ws.pos_rows.empty()) {
                throw factor_data_error{"Bin edges must be unique"};
            }
            const auto build_subset_edges = [&](std::vector<double>& svals,
                                                std::vector<double>& dst_edges) {
                if (config.use_bins && !config.bins.empty()) {
                    dst_edges = config.bins;
                    for (std::size_t i = 1U; i < dst_edges.size(); ++i) {
                        if (!(dst_edges[i] > dst_edges[i - 1U])) {
                            throw factor_data_error{
                                "bins must increase monotonically"};
                        }
                    }
                    return;
                }
                std::sort(svals.begin(), svals.end());
                if (config.use_bins) {
                    compute_cut_edges_sorted(svals, split, dst_edges);
                } else {
                    compute_quantile_edges_sorted(svals, split, dst_edges);
                }
            };
            build_subset_edges(ws.neg_vals, ws.edges);
            build_subset_edges(ws.pos_vals, ws.pos_edges);
            for (const std::uint32_t r : ws.neg_rows) {
                out_quantiles[r] = assign_bin(factor_vals[r], ws.edges) + 1;
            }
            for (const std::uint32_t r : ws.pos_rows) {
                out_quantiles[r] =
                    assign_bin(factor_vals[r], ws.pos_edges) + 1 + split;
            }
            return;
        }

        if (config.use_bins && !config.bins.empty()) {
            for (std::size_t i = 1U; i < config.bins.size(); ++i) {
                if (!(config.bins[i] > config.bins[i - 1U])) {
                    throw factor_data_error{
                        "bins must increase monotonically"};
                }
            }
            for (std::size_t pos = 0U; pos < count; ++pos) {
                const std::uint32_t r = bucket_rows[pos];
                out_quantiles[r] = assign_bin(factor_vals[r], config.bins) + 1;
            }
            return;
        }

        ws.vals.resize(count);
        for (std::size_t pos = 0U; pos < count; ++pos) {
            ws.vals[pos] = factor_vals[bucket_rows[pos]];
        }
        std::sort(ws.vals.begin(), ws.vals.end());
        if (config.use_bins) {
            compute_cut_edges_sorted(ws.vals, bucket_count, ws.edges);
        } else {
            compute_quantile_edges_sorted(ws.vals, bucket_count, ws.edges);
        }
        for (std::size_t pos = 0U; pos < count; ++pos) {
            const std::uint32_t r = bucket_rows[pos];
            out_quantiles[r] = assign_bin(factor_vals[r], ws.edges) + 1;
        }
    } catch (const factor_data_error&) {
        if (!config.no_raise) {
            throw;
        }
        for (std::size_t pos = 0U; pos < count; ++pos) {
            out_quantiles[bucket_rows[pos]] = k_null_quantile;
        }
    }
}

std::vector<int> quantize_series_indexed(const indexed_factor_panel& panel,
                                         const factor_series& factor,
                                         const resolved_groups& groups,
                                         const quantization_config& config,
                                         const std::uint8_t* include_mask) {
    const std::size_t n = factor.dates.size();
    if (config.by_group && !groups.has_groups) {
        throw factor_data_error{
            "factor_data must contain a 'group' column when by_group=True"};
    }
    std::vector<int> labels(n, k_null_quantile);
    if (n == 0U) {
        return labels;
    }

    const std::size_t D = panel.unique_dates.size();
    const std::size_t G = config.by_group ? groups.group_names.size() : 1U;
    const std::size_t num_buckets = D * std::max<std::size_t>(1U, G);
    std::vector<std::uint32_t> offsets(num_buckets + 1U, 0U);

    for (std::size_t r = 0U; r < n; ++r) {
        if (include_mask != nullptr && include_mask[r] == 0U) {
            continue;
        }
        if (!std::isfinite(factor.values[r])) {
            continue;
        }
        std::size_t b = panel.row_date_id[r];
        if (config.by_group) {
            if (groups.row_gid[r] < 0) {
                throw factor_data_error{
                    "factor_data must contain a group when by_group=True"};
            }
            b = b * G + static_cast<std::size_t>(groups.row_gid[r]);
        }
        ++offsets[b + 1U];
    }

    for (std::size_t b = 0U; b < num_buckets; ++b) {
        offsets[b + 1U] += offsets[b];
    }
    std::vector<std::uint32_t> csr_rows(offsets[num_buckets]);
    auto cursor = offsets;
    for (std::size_t r = 0U; r < n; ++r) {
        if (include_mask != nullptr && include_mask[r] == 0U) {
            continue;
        }
        if (!std::isfinite(factor.values[r])) {
            continue;
        }
        std::size_t b = panel.row_date_id[r];
        if (config.by_group) {
            b = b * G + static_cast<std::size_t>(groups.row_gid[r]);
        }
        csr_rows[cursor[b]++] = static_cast<std::uint32_t>(r);
    }

    quantize_workspace ws;
    for (std::size_t b = 0U; b < num_buckets; ++b) {
        const std::uint32_t beg = offsets[b];
        const std::uint32_t end = offsets[b + 1U];
        if (beg < end) {
            quantize_bucket_inplace(csr_rows.data() + beg, end - beg,
                                    factor.values, config, ws, labels);
        }
    }
    return labels;
}

void compute_forward_values_indexed(
    const indexed_factor_panel& panel, const factor_series& factor,
    const dataframe& prices, const std::vector<int>& periods,
    const std::optional<double> filter_zscore, const bool cumulative_returns,
    std::vector<std::string>& out_labels,
    std::vector<std::vector<double>>& out_values) {
    if (periods.empty()) {
        throw factor_data_error{"periods must contain positive integers"};
    }

    const auto& raw_index = prices.get_index();
    const std::size_t P_dates = raw_index.size();
    bool sorted_strict = true;
    for (std::size_t i = 1U; i < P_dates; ++i) {
        if (!(raw_index[i] > raw_index[i - 1U])) {
            sorted_strict = false;
            break;
        }
    }

    std::vector<timestamp> sorted_price_dates;
    std::vector<std::size_t> price_order;
    if (!sorted_strict) {
        price_order.resize(P_dates);
        std::iota(price_order.begin(), price_order.end(), 0U);
        std::stable_sort(price_order.begin(), price_order.end(),
                         [&raw_index](const std::size_t a,
                                      const std::size_t b) {
                             return raw_index[a] < raw_index[b];
                         });
        sorted_price_dates.reserve(P_dates);
        for (const std::size_t pos : price_order) {
            if (!sorted_price_dates.empty() &&
                sorted_price_dates.back() == raw_index[pos]) {
                throw factor_data_error{"prices index must be unique"};
            }
            sorted_price_dates.push_back(raw_index[pos]);
        }
    }
    const std::vector<timestamp>& price_dates =
        sorted_strict ? raw_index : sorted_price_dates;

    const auto col_infos = prices.get_columns_info<double>();
    std::unordered_map<std::string_view, const std::vector<double>*> col_map;
    col_map.reserve(col_infos.size() * 2U + 8U);
    for (const auto& info : col_infos) {
        if (std::get<2>(info) != typeid(double)) {
            continue;
        }
        const auto& cname = std::get<0>(info);
        col_map.try_emplace(std::string_view{cname.c_str()},
                            &prices.get_column<double>(cname.c_str()));
    }

    const std::size_t A = panel.unique_assets.size();
    std::vector<const double*> asset_col_ptrs(A, nullptr);
    std::vector<std::vector<double>> reordered_cols;
    if (!sorted_strict) {
        reordered_cols.resize(A);
    }

    std::string_view missing_min{};
    bool any_missing = false;
    for (std::size_t a = 0U; a < A; ++a) {
        const auto sv = panel.unique_assets[a];
        const auto it = col_map.find(sv);
        if (it == col_map.end()) {
            if (!any_missing || sv < missing_min) {
                missing_min = sv;
                any_missing = true;
            }
            continue;
        }
        if (sorted_strict) {
            asset_col_ptrs[a] = it->second->data();
        } else {
            const auto& raw_col = *it->second;
            auto& dst = reordered_cols[a];
            dst.resize(P_dates);
            for (std::size_t i = 0U; i < P_dates; ++i) {
                dst[i] = raw_col[price_order[i]];
            }
            asset_col_ptrs[a] = dst.data();
        }
    }
    if (any_missing) {
        throw factor_data_error{"prices do not contain factor asset '" +
                                std::string{missing_min} + "'"};
    }

    const std::size_t D = panel.unique_dates.size();
    std::vector<std::uint32_t> date_price_pos(
        D, static_cast<std::uint32_t>(P_dates));
    bool any_shared = false;
    for (std::size_t d = 0U; d < D; ++d) {
        const timestamp ts = panel.unique_dates[d];
        const auto found =
            std::lower_bound(price_dates.begin(), price_dates.end(), ts);
        if (found != price_dates.end() && *found == ts) {
            date_price_pos[d] =
                static_cast<std::uint32_t>(found - price_dates.begin());
            any_shared = true;
        }
    }
    if (!any_shared) {
        throw factor_data_error{"Factor and prices indices don't match"};
    }
    if (filter_zscore.has_value() && !std::isfinite(*filter_zscore)) {
        throw factor_data_error{
            "filter_zscore must be a finite number or None"};
    }

    const std::size_t n = factor.dates.size();
    std::vector<std::uint32_t> row_ppos(n);
    for (std::size_t r = 0U; r < n; ++r) {
        row_ppos[r] = date_price_pos[panel.row_date_id[r]];
    }

    out_labels.clear();
    out_labels.reserve(periods.size());
    out_values.assign(periods.size(), std::vector<double>(n, nan));

    std::vector<std::size_t> z_counts;
    std::vector<double> z_sums;
    std::vector<double> z_vars;
    if (filter_zscore.has_value()) {
        z_counts.resize(A);
        z_sums.resize(A);
        z_vars.resize(A);
    }

    for (std::size_t label = 0U; label < periods.size(); ++label) {
        const int period = periods[label];
        if (period <= 0) {
            throw factor_data_error{"periods must contain positive integers"};
        }
        out_labels.push_back(std::to_string(period) + "D");

        const auto p = static_cast<std::size_t>(period);
        double* dst = out_values[label].data();
        if (p < P_dates) {
            const auto max_pos = static_cast<std::uint32_t>(P_dates - p);
            for (std::size_t r = 0U; r < n; ++r) {
                const std::uint32_t pos = row_ppos[r];
                if (pos >= max_pos) {
                    continue;
                }
                const double* col = asset_col_ptrs[panel.row_asset_id[r]];
                const std::size_t base =
                    cumulative_returns
                        ? static_cast<std::size_t>(pos)
                        : (static_cast<std::size_t>(pos) + p - 1U);
                const double denom = col[base];
                if (denom != 0.0) {
                    dst[r] = col[static_cast<std::size_t>(pos) + p] / denom - 1.0;
                }
            }
        }

        if (filter_zscore.has_value()) {
            std::fill(z_counts.begin(), z_counts.end(), 0U);
            std::fill(z_sums.begin(), z_sums.end(), 0.0);
            std::fill(z_vars.begin(), z_vars.end(), 0.0);
            for (std::size_t r = 0U; r < n; ++r) {
                const double v = dst[r];
                if (std::isfinite(v)) {
                    const std::uint32_t a = panel.row_asset_id[r];
                    ++z_counts[a];
                    z_sums[a] += v;
                }
            }
            for (std::size_t a = 0U; a < A; ++a) {
                if (z_counts[a] >= 2U) {
                    z_sums[a] /= static_cast<double>(z_counts[a]);
                }
            }
            for (std::size_t r = 0U; r < n; ++r) {
                const double v = dst[r];
                if (std::isfinite(v)) {
                    const std::uint32_t a = panel.row_asset_id[r];
                    if (z_counts[a] >= 2U) {
                        const double dev = v - z_sums[a];
                        z_vars[a] += dev * dev;
                    }
                }
            }
            for (std::size_t a = 0U; a < A; ++a) {
                if (z_counts[a] >= 2U) {
                    z_vars[a] = *filter_zscore *
                                std::sqrt(z_vars[a] /
                                          static_cast<double>(z_counts[a] - 1U));
                }
            }
            for (std::size_t r = 0U; r < n; ++r) {
                const double v = dst[r];
                if (!std::isfinite(v)) {
                    continue;
                }
                const std::uint32_t a = panel.row_asset_id[r];
                if (z_counts[a] >= 2U &&
                    std::abs(v - z_sums[a]) > z_vars[a]) {
                    dst[r] = nan;
                }
            }
        }
    }
}

factor_loss_report make_loss_report(const std::size_t input_count,
                                    const std::size_t finite_count,
                                    const std::size_t forward_count,
                                    const std::size_t binning_count) {
    if (input_count == 0U) {
        throw factor_data_error{
            "factor must contain at least one observation"};
    }
    factor_loss_report report;
    report.input_count = input_count;
    report.finite_factor_count = finite_count;
    report.forward_returns_count = forward_count;
    report.binning_count = binning_count;
    const double total = static_cast<double>(input_count);
    report.factor_input_loss =
        static_cast<double>(input_count - finite_count) / total;
    report.forward_returns_loss =
        static_cast<double>(finite_count - forward_count) / total;
    report.binning_loss =
        static_cast<double>(forward_count - binning_count) / total;
    report.total_loss = report.factor_input_loss +
                        report.forward_returns_loss +
                        report.binning_loss;
    return report;
}

void require_unique_labels(const std::vector<std::string>& labels_in) {
    for (std::size_t i = 0U; i < labels_in.size(); ++i) {
        for (std::size_t j = 0U; j < i; ++j) {
            if (labels_in[i] == labels_in[j]) {
                throw factor_data_error{
                    "forward return labels must be unique"};
            }
        }
    }
}

prepared_factor_data build_prepared_from_aligned_or_mapped(
    const indexed_factor_panel& panel, const factor_series& factor,
    const std::vector<std::string>& fwd_labels,
    const std::vector<std::vector<double>>& fwd_values,
    const std::int64_t* fwd_row_for_factor_row,
    const prepare_factor_config& config) {
    require_unique_labels(fwd_labels);

    const std::size_t n = factor.dates.size();
    const std::size_t L = fwd_labels.size();
    const auto groups = resolve_groups_indexed(panel, factor, config.grouping);

    std::vector<std::uint8_t> merged(n, 0U);
    std::size_t finite_count = 0U;
    std::size_t forward_count = 0U;

    for (std::size_t row = 0U; row < n; ++row) {
        if (!std::isfinite(factor.values[row])) {
            continue;
        }
        ++finite_count;
        if (groups.has_groups && groups.row_gid[row] < 0) {
            continue;
        }
        const std::size_t f_row =
            fwd_row_for_factor_row == nullptr
                ? row
                : static_cast<std::size_t>(fwd_row_for_factor_row[row]);
        if (fwd_row_for_factor_row != nullptr &&
            fwd_row_for_factor_row[row] < 0) {
            continue;
        }
        bool available = true;
        for (std::size_t label = 0U; label < L; ++label) {
            if (!std::isfinite(fwd_values[label][f_row])) {
                available = false;
                break;
            }
        }
        if (available) {
            merged[row] = 1U;
            ++forward_count;
        }
    }

    quantization_config quantize_config;
    quantize_config.quantiles = config.quantiles;
    quantize_config.use_bins = config.use_bins;
    quantize_config.bins = config.bins;
    quantize_config.by_group = config.binning_by_group;
    quantize_config.no_raise = config.max_loss != 0.0;
    quantize_config.zero_aware = config.zero_aware;

    const auto quantiles = quantize_series_indexed(
        panel, factor, groups, quantize_config, merged.data());

    std::size_t valid_rows = 0U;
    for (std::size_t row = 0U; row < n; ++row) {
        if (merged[row] != 0U && quantiles[row] != k_null_quantile) {
            ++valid_rows;
        }
    }

    prepared_factor_data prepared;
    prepared.forward_labels = fwd_labels;
    prepared.rows.reserve(valid_rows);

    for (std::size_t row = 0U; row < n; ++row) {
        if (merged[row] == 0U || quantiles[row] == k_null_quantile) {
            continue;
        }
        const std::size_t f_row =
            fwd_row_for_factor_row == nullptr
                ? row
                : static_cast<std::size_t>(fwd_row_for_factor_row[row]);
        auto& record = prepared.rows.emplace_back();
        record.date = factor.dates[row];
        record.asset = factor.assets[row];
        record.factor = factor.values[row];
        record.quantile = quantiles[row];
        record.has_group = groups.has_groups && groups.row_gid[row] >= 0;
        if (record.has_group) {
            record.group =
                groups.group_names[static_cast<std::size_t>(groups.row_gid[row])];
        }
        record.forward_returns.resize(L);
        for (std::size_t label = 0U; label < L; ++label) {
            record.forward_returns[label] = fwd_values[label][f_row];
        }
    }

    prepared.loss_report =
        make_loss_report(n, finite_count, forward_count, prepared.rows.size());
    if (prepared.loss_report.total_loss > config.max_loss) {
        throw factor_loss_exceeded{
            "max_loss exceeded for factor preparation", prepared.loss_report};
    }
    return prepared;
}

}  // namespace

forward_return_table compute_forward_returns(
    const factor_series& factor, const dataframe& prices,
    const std::vector<int>& periods, const std::optional<double> filter_zscore,
    const bool cumulative_returns) {
    const auto panel = index_and_validate_factor_series(factor);
    forward_return_table table;
    compute_forward_values_indexed(panel, factor, prices, periods,
                                   filter_zscore, cumulative_returns,
                                   table.labels, table.values);
    table.dates = factor.dates;
    table.assets = factor.assets;
    return table;
}

std::vector<std::optional<int>> quantize_factor(
    const factor_series& factor, const quantization_config& config,
    const factor_grouping& grouping) {
    const auto panel = index_and_validate_factor_series(factor);
    if (config.use_bins) {
        if (config.quantiles < 1 && config.bins.empty()) {
            throw factor_data_error{
                "Either quantiles or bins should be provided"};
        }
    } else if (config.quantiles < 1) {
        throw factor_data_error{
            "Either quantiles or bins should be provided"};
    }
    if (config.by_group && grouping.group_by_asset.empty()) {
        throw factor_data_error{
            "factor_data must contain a 'group' column when by_group=True"};
    }
    const auto groups = resolve_groups_indexed(panel, factor, grouping);
    const auto raw =
        quantize_series_indexed(panel, factor, groups, config, nullptr);
    std::vector<std::optional<int>> result(raw.size(), std::nullopt);
    for (std::size_t i = 0U; i < raw.size(); ++i) {
        if (raw[i] != k_null_quantile) {
            result[i] = raw[i];
        }
    }
    return result;
}

prepared_factor_data prepare_factor_data(const factor_series& factor,
                                         const dataframe& prices,
                                         const prepare_factor_config& config) {
    const auto panel = index_and_validate_factor_series(factor);
    std::vector<std::string> fwd_labels;
    std::vector<std::vector<double>> fwd_values;
    compute_forward_values_indexed(panel, factor, prices, config.periods,
                                   config.filter_zscore,
                                   config.cumulative_returns, fwd_labels,
                                   fwd_values);
    if (!(config.max_loss >= 0.0 && config.max_loss <= 1.0)) {
        throw factor_data_error{
            "max_loss must be a number between 0 and 1"};
    }
    return build_prepared_from_aligned_or_mapped(
        panel, factor, fwd_labels, fwd_values, nullptr, config);
}

prepared_factor_data prepare_factor_data_from_forward_returns(
    const factor_series& factor, const forward_return_table& forward,
    const prepare_factor_config& config) {
    if (!(config.max_loss >= 0.0 && config.max_loss <= 1.0)) {
        throw factor_data_error{
            "max_loss must be a number between 0 and 1"};
    }
    const auto panel = index_and_validate_factor_series(factor);

    if (forward.dates.size() != forward.assets.size()) {
        throw factor_data_error{
            "forward-return dates and assets must have equal lengths"};
    }
    for (const auto& values : forward.values) {
        if (values.size() != forward.dates.size()) {
            throw factor_data_error{
                "forward-return values must match the row count"};
        }
    }
    if (forward.values.size() != forward.labels.size()) {
        throw factor_data_error{
            "forward-return labels and values must have equal lengths"};
    }

    // Fast 1-to-1 aligned check when forward was built directly from factor.
    const std::size_t fn = forward.dates.size();
    bool aligned = (fn == factor.dates.size());
    if (aligned) {
        for (std::size_t r = 0U; r < fn; ++r) {
            if (forward.dates[r] != factor.dates[r] ||
                forward.assets[r] != factor.assets[r]) {
                aligned = false;
                break;
            }
        }
    }
    if (aligned) {
        return build_prepared_from_aligned_or_mapped(
            panel, factor, forward.labels, forward.values, nullptr, config);
    }

    // General path: validate forward uniqueness & map (date, asset) -> fwd_row.
    factor_series fwd_dummy;
    fwd_dummy.dates = forward.dates;
    fwd_dummy.assets = forward.assets;
    fwd_dummy.values.assign(fn, 0.0);
    try {
        static_cast<void>(index_and_validate_factor_series(fwd_dummy));
    } catch (const factor_data_error&) {
        throw factor_data_error{"forward-return index must be unique"};
    }

    std::unordered_map<timestamp, std::uint32_t> date_lookup;
    date_lookup.reserve(panel.unique_dates.size() * 2U + 4U);
    for (std::size_t d = 0U; d < panel.unique_dates.size(); ++d) {
        date_lookup.emplace(panel.unique_dates[d],
                            static_cast<std::uint32_t>(d));
    }
    std::unordered_map<std::string_view, std::uint32_t> asset_lookup;
    asset_lookup.reserve(panel.unique_assets.size() * 2U + 4U);
    for (std::size_t a = 0U; a < panel.unique_assets.size(); ++a) {
        asset_lookup.emplace(panel.unique_assets[a],
                             static_cast<std::uint32_t>(a));
    }

    const std::size_t D = panel.unique_dates.size();
    const std::size_t A = panel.unique_assets.size();
    std::vector<std::int64_t> fwd_row_map(factor.dates.size(), -1);

    if (A > 0U && D <= 4'000'000U / A) {
        std::vector<std::int64_t> grid(D * A, -1);
        for (std::size_t fr = 0U; fr < fn; ++fr) {
            const auto dit = date_lookup.find(forward.dates[fr]);
            if (dit == date_lookup.end()) {
                continue;
            }
            const auto ait =
                asset_lookup.find(std::string_view{forward.assets[fr]});
            if (ait == asset_lookup.end()) {
                continue;
            }
            grid[static_cast<std::size_t>(dit->second) * A + ait->second] =
                static_cast<std::int64_t>(fr);
        }
        for (std::size_t r = 0U; r < factor.dates.size(); ++r) {
            fwd_row_map[r] =
                grid[static_cast<std::size_t>(panel.row_date_id[r]) * A +
                     panel.row_asset_id[r]];
        }
    } else {
        std::unordered_map<std::uint64_t, std::int64_t> cell_map;
        cell_map.reserve(fn * 2U + 4U);
        for (std::size_t fr = 0U; fr < fn; ++fr) {
            const auto dit = date_lookup.find(forward.dates[fr]);
            if (dit == date_lookup.end()) {
                continue;
            }
            const auto ait =
                asset_lookup.find(std::string_view{forward.assets[fr]});
            if (ait == asset_lookup.end()) {
                continue;
            }
            const std::uint64_t key =
                (static_cast<std::uint64_t>(dit->second) << 32U) |
                static_cast<std::uint64_t>(ait->second);
            cell_map.emplace(key, static_cast<std::int64_t>(fr));
        }
        for (std::size_t r = 0U; r < factor.dates.size(); ++r) {
            const std::uint64_t key =
                (static_cast<std::uint64_t>(panel.row_date_id[r]) << 32U) |
                static_cast<std::uint64_t>(panel.row_asset_id[r]);
            const auto it = cell_map.find(key);
            if (it != cell_map.end()) {
                fwd_row_map[r] = it->second;
            }
        }
    }

    return build_prepared_from_aligned_or_mapped(
        panel, factor, forward.labels, forward.values, fwd_row_map.data(),
        config);
}

multi_horizon_prepared_factor_data prepare_factor_data_by_horizon(
    const factor_series& factor, const dataframe& prices,
    const prepare_factor_config& config) {
    if (!(config.max_loss >= 0.0 && config.max_loss <= 1.0)) {
        throw factor_data_error{
            "max_loss must be a number between 0 and 1"};
    }
    if (config.filter_zscore.has_value()) {
        throw factor_data_error{
            "per-horizon factor preparation does not allow full-sample "
            "filter_zscore"};
    }
    const auto panel = index_and_validate_factor_series(factor);
    std::vector<std::string> fwd_labels;
    std::vector<std::vector<double>> fwd_values;
    compute_forward_values_indexed(panel, factor, prices, config.periods,
                                   std::nullopt, config.cumulative_returns,
                                   fwd_labels, fwd_values);
    require_unique_labels(fwd_labels);

    const std::size_t n = factor.dates.size();
    const auto groups = resolve_groups_indexed(panel, factor, config.grouping);

    std::vector<std::uint8_t> finite(n, 0U);
    std::size_t finite_count = 0U;
    for (std::size_t row = 0U; row < n; ++row) {
        if (std::isfinite(factor.values[row])) {
            finite[row] = 1U;
            ++finite_count;
        }
    }
    if (finite_count == 0U) {
        throw factor_data_error{
            "factor must contain at least one finite observation"};
    }

    quantization_config quantize_config;
    quantize_config.quantiles = config.quantiles;
    quantize_config.use_bins = config.use_bins;
    quantize_config.bins = config.bins;
    quantize_config.by_group = config.binning_by_group;
    quantize_config.no_raise = config.max_loss != 0.0;
    quantize_config.zero_aware = config.zero_aware;

    multi_horizon_prepared_factor_data result;
    result.by_horizon.reserve(fwd_labels.size());
    std::vector<std::uint8_t> horizon_include(n, 0U);

    for (std::size_t label = 0U; label < fwd_labels.size(); ++label) {
        prepared_factor_data prepared;
        prepared.forward_labels = {fwd_labels[label]};
        std::size_t forward_count = 0U;
        std::fill(horizon_include.begin(), horizon_include.end(), 0U);
        const auto& h_vals = fwd_values[label];

        for (std::size_t row = 0U; row < n; ++row) {
            if (finite[row] == 0U || !std::isfinite(h_vals[row])) {
                continue;
            }
            ++forward_count;
            if (groups.has_groups && groups.row_gid[row] < 0) {
                continue;
            }
            horizon_include[row] = 1U;
        }

        const auto quantiles = quantize_series_indexed(
            panel, factor, groups, quantize_config, horizon_include.data());

        std::size_t valid_rows = 0U;
        for (std::size_t row = 0U; row < n; ++row) {
            if (horizon_include[row] != 0U &&
                quantiles[row] != k_null_quantile) {
                ++valid_rows;
            }
        }
        prepared.rows.reserve(valid_rows);

        for (std::size_t row = 0U; row < n; ++row) {
            if (horizon_include[row] == 0U ||
                quantiles[row] == k_null_quantile) {
                continue;
            }
            auto& record = prepared.rows.emplace_back();
            record.date = factor.dates[row];
            record.asset = factor.assets[row];
            record.factor = factor.values[row];
            record.quantile = quantiles[row];
            record.has_group = groups.has_groups && groups.row_gid[row] >= 0;
            if (record.has_group) {
                record.group = groups.group_names[static_cast<std::size_t>(
                    groups.row_gid[row])];
            }
            record.forward_returns = {h_vals[row]};
        }

        prepared.loss_report = make_loss_report(
            n, finite_count, forward_count, prepared.rows.size());
        if (prepared.loss_report.total_loss > config.max_loss) {
            throw factor_loss_exceeded{"max_loss exceeded for horizon " +
                                           fwd_labels[label],
                                       prepared.loss_report};
        }
        result.by_horizon.emplace_back(fwd_labels[label], std::move(prepared));
    }
    return result;
}

}  // namespace fincore
