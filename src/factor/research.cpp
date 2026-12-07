#include <fincore/factor/research.hpp>
#include "research_detailed_internal.hpp"

#include "research_export_internal.hpp"

#include <fincore/detail/factor_compute.hpp>
#include <fincore/detail/json.hpp>
#include <fincore/factor/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "research_internal.hpp"

namespace fincore {
namespace {

constexpr double nan = std::numeric_limits<double>::quiet_NaN();

void ranks_into(const std::vector<double>& values,
                std::vector<std::size_t>& order,
                std::vector<double>& result) {
    const std::size_t count = values.size();
    order.resize(count);
    for (std::size_t index = 0; index < count; ++index) {
        order[index] = index;
    }
    std::sort(order.begin(), order.end(),
              [&values](const std::size_t left, const std::size_t right) {
                  const double lv = values[left];
                  const double rv = values[right];
                  return (lv < rv) || (lv == rv && left < right);
              });
    result.assign(count, nan);
    std::size_t position = 0U;
    while (position < count) {
        std::size_t end = position + 1U;
        while (end < count &&
               values[order[end]] == values[order[position]]) {
            ++end;
        }
        const double rank =
            0.5 * (static_cast<double>(position + 1U) +
                   static_cast<double>(end));
        for (std::size_t index = position; index < end; ++index) {
            result[order[index]] = rank;
        }
        position = end;
    }
}

double mean_of(const std::vector<double>& values) {
    double total = 0.0;
    std::size_t count = 0U;
    for (const double value : values) {
        if (std::isfinite(value)) {
            total += value;
            ++count;
        }
    }
    return count == 0U ? nan : total / static_cast<double>(count);
}

double std_of(const std::vector<double>& values) {
    const double mean = mean_of(values);
    if (!std::isfinite(mean)) {
        return nan;
    }
    double total = 0.0;
    std::size_t count = 0U;
    for (const double value : values) {
        if (std::isfinite(value)) {
            total += (value - mean) * (value - mean);
            ++count;
        }
    }
    return count < 2U ? nan
                      : std::sqrt(total / static_cast<double>(count - 1U));
}

// Each cross-section is one calendar day holding only finite values, so a missing
// observation is left untouched rather than ranked; ranks divide by that day's count
// and land in the half-open interval above zero, and a day with no spread becomes a
// day of zeros rather than a day of NaN.
void preprocess(factor_series& factors, const std::string& method) {
    if (method == "none") {
        return;
    }
    if (method != "cross_section_rank" &&
        method != "cross_section_zscore") {
        throw factor_data_error{
            "preprocess must be cross_section_rank, cross_section_zscore or "
            "none"};
    }
    const std::size_t n = factors.dates.size();
    if (n == 0U) {
        return;
    }

    std::unordered_map<timestamp, std::uint32_t> date_ids;
    date_ids.reserve(512U);
    std::vector<std::uint32_t> row_did(n, 0U);
    std::vector<std::uint32_t> counts;
    counts.reserve(512U);
    timestamp prev_d = 0;
    std::uint32_t prev_id = 0U;
    bool has_prev = false;

    for (std::size_t row = 0; row < n; ++row) {
        if (!std::isfinite(factors.values[row])) {
            continue;
        }
        const timestamp d = factors.dates[row];
        if (has_prev && d == prev_d) {
            row_did[row] = prev_id;
            ++counts[prev_id];
            continue;
        }
        auto [it, inserted] = date_ids.try_emplace(
            d, static_cast<std::uint32_t>(counts.size()));
        if (inserted) {
            counts.push_back(0U);
        }
        prev_d = d;
        prev_id = it->second;
        has_prev = true;
        row_did[row] = prev_id;
        ++counts[prev_id];
    }

    const std::size_t B = counts.size();
    std::vector<std::uint32_t> offsets(B + 1U, 0U);
    for (std::size_t b = 0U; b < B; ++b) {
        offsets[b + 1U] = offsets[b] + counts[b];
    }
    std::vector<std::uint32_t> csr_rows(offsets[B]);
    auto cursor = offsets;
    for (std::size_t row = 0; row < n; ++row) {
        if (!std::isfinite(factors.values[row])) {
            continue;
        }
        csr_rows[cursor[row_did[row]]++] = static_cast<std::uint32_t>(row);
    }

    std::vector<double> values;
    std::vector<std::size_t> order_buf;
    std::vector<double> rank_buf;
    const bool use_rank = (method == "cross_section_rank");
    for (std::size_t b = 0U; b < B; ++b) {
        const std::uint32_t beg = offsets[b];
        const std::uint32_t end = offsets[b + 1U];
        const std::size_t m = end - beg;
        if (m == 0U) {
            continue;
        }
        values.resize(m);
        for (std::size_t i = 0U; i < m; ++i) {
            values[i] = factors.values[csr_rows[beg + i]];
        }
        if (use_rank) {
            ranks_into(values, order_buf, rank_buf);
            const double inv_n = 1.0 / static_cast<double>(m);
            for (std::size_t i = 0U; i < m; ++i) {
                factors.values[csr_rows[beg + i]] = rank_buf[i] * inv_n;
            }
        } else {
            const double mean = mean_of(values);
            const double deviation = std_of(values);
            for (std::size_t i = 0U; i < m; ++i) {
                factors.values[csr_rows[beg + i]] =
                    deviation > 0.0 ? (values[i] - mean) / deviation : 0.0;
            }
        }
    }
}

std::string join_names(const std::vector<std::string>& names) {
    std::string result;
    for (std::size_t index = 0; index < names.size(); ++index) {
        if (index != 0U) {
            result += ", ";
        }
        result += names[index];
    }
    return result;
}

std::vector<std::size_t> select_panel_source_rows_impl(
    const factor_series& factors, const research_spec& spec) {
    if (!(spec.max_loss >= 0.0 && spec.max_loss <= 1.0)) {
        throw factor_data_error{
            "max_loss must be a number between 0 and 1"};
    }
    if (spec.quantiles < 2) {
        throw factor_data_error{"quantiles must be at least two"};
    }
    if (spec.periods.empty()) {
        throw factor_data_error{"periods must contain positive integers"};
    }
    for (const int period : spec.periods) {
        if (period <= 0) {
            throw factor_data_error{
                "periods must contain positive integers"};
        }
    }
    for (const int lag : spec.stability_lags) {
        if (lag <= 0) {
            throw factor_data_error{
                "stability_lags must contain positive integers"};
        }
    }
    for (const auto& [name, bounds] : spec.segments) {
        if (name.empty() || bounds.first.empty() || bounds.second.empty()) {
            throw factor_data_error{
                "segments must have non-empty names and bounds"};
        }
    }

    const std::size_t n = factors.dates.size();
    std::unordered_map<std::string_view, std::uint32_t> asset_ids;
    asset_ids.reserve(512U);
    std::vector<std::uint32_t> row_aid(n, 0U);
    std::vector<std::uint32_t> row_did(n, 0U);
    std::unordered_map<timestamp, std::uint32_t> date_ids;
    date_ids.reserve(512U);

    std::vector<unsigned char> full_seen;
    std::vector<unsigned char> window_seen;
    std::vector<std::size_t> window_indices;
    window_indices.reserve(n);

    std::size_t stride = 0U;
    timestamp prev_d = 0;
    std::uint32_t prev_did = 0U;
    bool has_prev_d = false;

    for (std::size_t row = 0; row < n; ++row) {
        const timestamp d = factors.dates[row];
        if (has_prev_d && d == prev_d) {
            row_did[row] = prev_did;
        } else {
            if (has_prev_d && stride == 0U && date_ids.size() == 1U) {
                stride = row;
            }
            auto [dit, _] = date_ids.try_emplace(
                d, static_cast<std::uint32_t>(date_ids.size()));
            prev_d = d;
            prev_did = dit->second;
            has_prev_d = true;
            row_did[row] = prev_did;
        }

        std::uint32_t aid = 0U;
        if (stride > 0U && row >= stride &&
            factors.assets[row] == factors.assets[row - stride]) {
            aid = row_aid[row - stride];
        } else {
            const std::string_view sv{factors.assets[row]};
            auto [entry, inserted] = asset_ids.try_emplace(
                sv, static_cast<std::uint32_t>(asset_ids.size()));
            aid = entry->second;
            if (inserted) {
                full_seen.push_back(0U);
                window_seen.push_back(0U);
            }
        }
        row_aid[row] = aid;
        full_seen[aid] = 1U;
        if (d >= spec.start && d <= spec.end) {
            window_indices.push_back(row);
            window_seen[aid] = 1U;
        }
    }

    const std::size_t D = date_ids.size();
    const std::size_t A = asset_ids.size();
    bool duplicate = false;
    if (A > 0U && D <= 4'000'000U / A) {
        std::vector<std::uint8_t> seen_grid(D * A, 0U);
        for (std::size_t row = 0; row < n; ++row) {
            const std::size_t cell =
                static_cast<std::size_t>(row_did[row]) * A + row_aid[row];
            if (seen_grid[cell] != 0U) {
                duplicate = true;
                break;
            }
            seen_grid[cell] = 1U;
        }
    } else if (n > 1U) {
        std::vector<std::uint64_t> keys(n);
        for (std::size_t row = 0; row < n; ++row) {
            keys[row] = (static_cast<std::uint64_t>(row_did[row]) << 32U) |
                        static_cast<std::uint64_t>(row_aid[row]);
        }
        std::sort(keys.begin(), keys.end());
        duplicate = (std::adjacent_find(keys.begin(), keys.end()) != keys.end());
    }
    if (duplicate) {
        throw factor_data_error{
            "factor panel contains duplicate (date, asset) keys"};
    }

    const auto missing_targets =
        [&](const std::vector<unsigned char>& observed) {
            std::vector<std::string> missing;
            for (const auto& target : spec.targets) {
                const auto found = asset_ids.find(std::string_view{target});
                if (found == asset_ids.end() || observed[found->second] == 0U) {
                    missing.push_back(target);
                }
            }
            return missing;
        };
    if (!spec.targets.empty()) {
        const auto missing = missing_targets(full_seen);
        if (!missing.empty()) {
            throw factor_data_error{
                "factor panel is missing requested target assets: " +
                join_names(missing)};
        }
    }
    if (window_indices.empty()) {
        throw factor_data_error{
            "factors contain no cells inside the requested window"};
    }
    if (!spec.targets.empty()) {
        const auto missing = missing_targets(window_seen);
        if (!missing.empty()) {
            throw factor_data_error{
                "research window is missing requested target assets: " +
                join_names(missing)};
        }
    }
    if (!spec.targets.empty()) {
        std::vector<unsigned char> selected(asset_ids.size(), 0U);
        for (const auto& target : spec.targets) {
            const auto found = asset_ids.find(std::string_view{target});
            if (found != asset_ids.end()) {
                selected[found->second] = 1U;
            }
        }
        const auto selected_end = std::remove_if(
            window_indices.begin(), window_indices.end(),
            [&](const std::size_t row) {
                return selected[row_aid[row]] == 0U;
            });
        window_indices.erase(selected_end, window_indices.end());
    }
    return window_indices;
}

}  // namespace

research_capabilities research_capabilities_report() {
    return {};
}

factor_series research_panel(const factor_series& factors,
                              const research_spec& spec) {
    detail::note_panel_preprocessing();
    const auto selected_rows =
        select_panel_source_rows_impl(factors, spec);
    factor_series panel;
    panel.dates.reserve(selected_rows.size());
    panel.assets.reserve(selected_rows.size());
    panel.values.reserve(selected_rows.size());
    for (const std::size_t row : selected_rows) {
        panel.dates.push_back(factors.dates[row]);
        panel.assets.push_back(factors.assets[row]);
        const double v = factors.values[row];
        panel.values.push_back(std::isfinite(v) ? v : nan);
    }

    if (!spec.direction_overrides.empty()) {
        std::unordered_map<std::string_view, int> ovr_map;
        ovr_map.reserve(spec.direction_overrides.size() * 2U + 4U);
        for (const auto& [k, sgn] : spec.direction_overrides) {
            ovr_map.emplace(std::string_view{k}, sgn);
        }
        for (std::size_t row = 0; row < panel.dates.size(); ++row) {
            const auto it = ovr_map.find(std::string_view{panel.assets[row]});
            if (it != ovr_map.end() && std::isfinite(panel.values[row])) {
                panel.values[row] *= static_cast<double>(it->second);
            }
        }
    }
    for (const auto& [asset, group] : spec.groups) {
        if (asset.empty() || group.empty()) {
            throw factor_data_error{
                "groups must have non-empty asset and group names"};
        }
    }
    if (!spec.groups.empty()) {
        std::unordered_set<std::string_view> group_keys;
        group_keys.reserve(spec.groups.size() * 2U + 4U);
        for (const auto& [asset, _] : spec.groups) {
            group_keys.emplace(asset);
        }
        std::size_t stride = 0U;
        for (std::size_t row = 1U; row < panel.dates.size(); ++row) {
            if (panel.dates[row] != panel.dates[0]) {
                stride = row;
                break;
            }
        }
        for (std::size_t row = 0U; row < panel.assets.size(); ++row) {
            if (stride > 0U && row >= stride &&
                panel.assets[row] == panel.assets[row - stride]) {
                continue;
            }
            if (!group_keys.contains(std::string_view{panel.assets[row]})) {
                throw factor_data_error{
                    "groups do not cover every evaluated asset"};
            }
        }
    }
    preprocess(panel, spec.preprocess);

    return panel;
}

namespace detail {

factor_series research_panel_for_benchmark(
    const factor_series& factors, const research_spec& spec) {
    return research_panel(factors, spec);
}

}  // namespace detail

std::vector<research_signal_row> build_signals(
    const factor_series& factors, const factor_series& panel,
    const research_spec& spec) {
    std::unordered_map<timestamp, std::uint32_t> dates;
    std::unordered_map<std::string_view, std::uint32_t> assets;
    dates.reserve(512U);
    assets.reserve(512U);

    const std::size_t nf = factors.dates.size();
    const std::size_t np = panel.dates.size();
    std::vector<std::uint32_t> f_did(nf, 0U);
    std::vector<std::uint32_t> f_aid(nf, 0U);
    std::vector<std::uint32_t> p_did(np, 0U);
    std::vector<std::uint32_t> p_aid(np, 0U);
    std::vector<std::string_view> unique_assets;
    unique_assets.reserve(256U);

    timestamp prev_d = 0;
    std::uint32_t prev_did = 0U;
    bool has_prev = false;
    std::size_t stride = 0U;

    for (std::size_t row = 0; row < nf; ++row) {
        const timestamp d = factors.dates[row];
        if (has_prev && d == prev_d) {
            f_did[row] = prev_did;
        } else {
            if (has_prev && stride == 0U && dates.size() == 1U) {
                stride = row;
            }
            auto [it, _] =
                dates.try_emplace(d, static_cast<std::uint32_t>(dates.size()));
            prev_d = d;
            prev_did = it->second;
            has_prev = true;
            f_did[row] = prev_did;
        }
        if (stride > 0U && row >= stride &&
            factors.assets[row] == factors.assets[row - stride]) {
            f_aid[row] = f_aid[row - stride];
        } else {
            const std::string_view sv{factors.assets[row]};
            auto [it, ins] = assets.try_emplace(
                sv, static_cast<std::uint32_t>(unique_assets.size()));
            if (ins) {
                unique_assets.push_back(sv);
            }
            f_aid[row] = it->second;
        }
    }

    has_prev = false;
    std::size_t p_stride = 0U;
    for (std::size_t row = 0; row < np; ++row) {
        const timestamp d = panel.dates[row];
        if (has_prev && d == prev_d) {
            p_did[row] = prev_did;
        } else {
            if (has_prev && p_stride == 0U && row > 0U &&
                panel.dates[0] == panel.dates[row - 1U]) {
                p_stride = row;
            }
            auto [it, _] =
                dates.try_emplace(d, static_cast<std::uint32_t>(dates.size()));
            prev_d = d;
            prev_did = it->second;
            has_prev = true;
            p_did[row] = prev_did;
        }
        if (p_stride > 0U && row >= p_stride &&
            panel.assets[row] == panel.assets[row - p_stride]) {
            p_aid[row] = p_aid[row - p_stride];
        } else {
            const std::string_view sv{panel.assets[row]};
            auto [it, ins] = assets.try_emplace(
                sv, static_cast<std::uint32_t>(unique_assets.size()));
            if (ins) {
                unique_assets.push_back(sv);
            }
            p_aid[row] = it->second;
        }
    }

    const std::size_t A = unique_assets.size();
    static const std::string default_group{"default"};
    std::vector<int> asset_sign(A, 1);
    std::vector<const std::string*> asset_group(A, &default_group);
    if (!spec.direction_overrides.empty() || !spec.groups.empty()) {
        for (std::size_t a = 0U; a < A; ++a) {
            const std::string key{unique_assets[a]};
            if (!spec.direction_overrides.empty()) {
                const auto dit = spec.direction_overrides.find(key);
                if (dit != spec.direction_overrides.end()) {
                    asset_sign[a] = dit->second;
                }
            }
            if (!spec.groups.empty()) {
                const auto git = spec.groups.find(key);
                if (git != spec.groups.end()) {
                    asset_group[a] = &git->second;
                }
            }
        }
    }

    const auto width = A;
    std::vector<double> raw(dates.size() * width, nan);
    std::vector<unsigned char> has_raw(dates.size() * width, 0U);
    for (std::size_t row = 0; row < nf; ++row) {
        const auto index =
            static_cast<std::size_t>(f_did[row]) * width + f_aid[row];
        raw[index] = factors.values[row];
        has_raw[index] = 1U;
    }

    std::vector<research_signal_row> signals;
    signals.reserve(np);
    for (std::size_t row = 0; row < np; ++row) {
        const std::uint32_t aid = p_aid[row];
        const int sign = asset_sign[aid];
        const auto index =
            static_cast<std::size_t>(p_did[row]) * width + aid;
        const double value = has_raw[index] != 0U
                                 ? raw[index] * static_cast<double>(sign)
                                 : panel.values[row];
        signals.push_back({panel.dates[row], panel.assets[row], "factor", sign,
                           value, panel.values[row], spec.preprocess,
                           *asset_group[aid]});
    }
    return signals;
}

factor_series apply_universe(const factor_series& panel,
                             const dataframe& universe) {
    if (!universe.get_columns_info<double>().empty()) {
        throw factor_data_error{
            "universe must contain only boolean columns"};
    }
    const auto columns = universe.get_columns_info<bool>();
    if (columns.empty()) {
        throw factor_data_error{
            "universe must contain at least one boolean asset column"};
    }
    if (std::adjacent_find(universe.get_index().begin(),
                           universe.get_index().end()) !=
        universe.get_index().end()) {
        throw factor_data_error{"universe index must be unique"};
    }
    std::map<timestamp, std::size_t> rows;
    for (std::size_t row = 0; row < universe.get_index().size(); ++row) {
        rows[universe.get_index()[row]] = row;
    }
    std::map<std::string, const std::vector<bool>*> flags;
    for (const auto& info : columns) {
        const std::string name{std::get<0>(info).c_str()};
        flags[name] = &universe.get_column<bool>(name.c_str());
    }
    factor_series filtered;
    for (std::size_t row = 0; row < panel.dates.size(); ++row) {
        const auto universe_row = rows.find(panel.dates[row]);
        if (universe_row == rows.end()) {
            continue;
        }
        const auto column = flags.find(panel.assets[row]);
        if (column == flags.end() || !(*column->second)[universe_row->second]) {
            continue;
        }
        filtered.dates.push_back(panel.dates[row]);
        filtered.assets.push_back(panel.assets[row]);
        filtered.values.push_back(panel.values[row]);
    }
    if (filtered.dates.empty()) {
        throw factor_data_error{
            "universe removed every factor cell"};
    }
    return filtered;
}

research_result assemble_research(
    const multi_horizon_prepared_factor_data& prepared,
    const research_spec& spec);

static research_result evaluate_with_table(
    const factor_series& panel,
    const forward_return_table& precomputed_returns,
    const research_spec& spec, const std::string& label,
    bool positional_period_selection);


std::vector<std::size_t>
research_detailed_detail::select_panel_source_rows(
    const factor_series& factors, const research_spec& spec) {
    detail::note_panel_preprocessing();
    return select_panel_source_rows_impl(factors, spec);
}

}  // namespace fincore

namespace fincore::factor_research_internal {
evaluated_research evaluate_factor_research_with_panel(
    const factor_series& factors, const dataframe& prices,
    const research_spec& spec) {
    if (spec.label == "precomputed") {
        throw factor_data_error{
            "precomputed labels require the precomputed evaluator"};
    }
    if (spec.label != "close_to_close" &&
        spec.label != "next_open_to_open") {
        throw factor_data_error{"unsupported research label: " + spec.label};
    }
    factor_series panel = research_panel(factors, spec);
    const auto labels = canonical_period_labels(
        prices, spec, research_study_dates(prices, spec));
    if (spec.label == "next_open_to_open") {
        auto result = evaluate_with_table(
            panel, next_open_table(prices, spec, labels), spec,
            "next_open_to_open", true);
        result.signals = build_signals(factors, panel, spec);
        return {std::move(result), std::move(panel)};
    }

    prepare_factor_config config;
    config.periods = spec.periods;
    config.quantiles = spec.quantiles;
    config.max_loss = spec.max_loss;
    auto prepared =
        prepare_factor_data_by_horizon(panel, prices, config);
    if (prepared.by_horizon.size() != spec.periods.size()) {
        throw factor_data_error{
            "prepared horizons must match the requested periods"};
    }
    for (std::size_t index = 0; index < spec.periods.size(); ++index) {
        const std::string& label = labels[index];
        prepared.by_horizon[index].first = label;
        prepared.by_horizon[index].second.forward_labels = {label};
    }
    auto result = assemble_research(prepared, spec);
    result.signals = build_signals(factors, panel, spec);
    return {std::move(result), std::move(panel)};
}

}  // namespace fincore::factor_research_internal

namespace fincore {
using factor_research_internal::canonical_period_labels;
using factor_research_internal::evaluate_factor_research_with_panel;
using factor_research_internal::next_open_table;
using factor_research_internal::research_study_dates;


research_result evaluate_factor_research(const factor_series& factors,
                                         const dataframe& prices,
                                         const research_spec& spec) {
    return std::move(
        evaluate_factor_research_with_panel(factors, prices, spec).result);
}

research_result assemble_research(
    const multi_horizon_prepared_factor_data& prepared,
    const research_spec& spec) {
    research_result result;
    result.manifest = {
        {"api_version", research_api_version},
        {"schema_version", std::to_string(research_result_schema_version)},
        {"snapshot_id", spec.snapshot_id},
        {"price_basis", spec.price_basis},
        {"calendar_id", spec.calendar_id},
        {"frequency", spec.frequency},
        {"label", spec.label},
        {"preprocess", spec.preprocess},
        {"quantiles", std::to_string(spec.quantiles)},
        {"periods", std::to_string(spec.periods.size())},
        {"groups", std::to_string(spec.groups.size())}};
    for (const auto& [name, bounds] : spec.segments) {
        result.manifest["segment." + name] =
            bounds.first + ".." + bounds.second;
    }
    result.spread.assign(spec.periods.size(), nan);
    result.coverage.assign(spec.periods.size(), 0U);
    if (prepared.by_horizon.empty()) {
        result.status = "UNEVALUABLE";
        result.diagnostics.push_back("no prepared horizons");
        return result;
    }

    // Combine per-horizon ICs into one date x horizon table and summaries.
    std::vector<factor_ic_table> ics(prepared.by_horizon.size());
    for (std::size_t index = 0; index < prepared.by_horizon.size(); ++index) {
        ics[index] = factor_information_coefficient(
            prepared.by_horizon[index].second);
    }
    std::set<timestamp> dates_set;
    for (const auto& ic : ics) {
        for (const auto date : ic.dates) {
            dates_set.insert(date);
        }
    }
    result.information_coefficient.dates.assign(dates_set.begin(),
                                                dates_set.end());
    for (const auto& entry : prepared.by_horizon) {
        result.information_coefficient.labels.push_back(entry.first);
    }
    const std::size_t labels =
        result.information_coefficient.labels.size();
    const std::size_t dates =
        result.information_coefficient.dates.size();
    result.information_coefficient.values.assign(dates * labels, nan);
    result.information_coefficient_summary.labels =
        result.information_coefficient.labels;
    result.information_coefficient_summary.means.assign(labels, nan);
    result.quantile_returns.labels = result.information_coefficient.labels;
    std::set<int> quantiles;
    for (const auto& entry : prepared.by_horizon) {
        for (const auto& row : entry.second.rows) {
            quantiles.insert(row.quantile);
        }
    }
    result.quantile_returns.quantiles.assign(quantiles.begin(),
                                             quantiles.end());
    result.quantile_returns.means.assign(
        result.quantile_returns.quantiles.size() * labels, nan);
    result.quantile_returns.standard_errors.assign(
        result.quantile_returns.quantiles.size() * labels, nan);
    std::vector<quantile_return_table> quantile_tables(
        prepared.by_horizon.size());
    for (std::size_t index = 0; index < prepared.by_horizon.size(); ++index) {
        quantile_tables[index] = mean_return_by_quantile(
            prepared.by_horizon[index].second, false, false, false, false);
    }
    std::unordered_map<timestamp, std::size_t> date_position;
    date_position.reserve(dates);
    for (std::size_t index = 0; index < dates; ++index) {
        date_position.emplace(result.information_coefficient.dates[index],
                              index);
    }
    for (std::size_t label = 0; label < labels; ++label) {
        const auto& prepared_horizon = prepared.by_horizon[label].second;
        const auto& ic = ics[label];
        for (std::size_t index = 0; index < ic.dates.size(); ++index) {
            result.information_coefficient.values
                [date_position.find(ic.dates[index])->second * labels + label] =
                ic.values[index];
        }
        result.coverage[label] = prepared_horizon.rows.size();
        const auto summary =
            detail::summarize_information_coefficient(ic);
        if (!summary.means.empty()) {
            result.information_coefficient_summary.means[label] =
                summary.means.front();
        }
        // Research tables report raw quantile returns; demeaning is an
        // analysis-view option and would make the table incomparable with the
        // Python research contract.
        const auto& quantile_table = quantile_tables[label];
        for (std::size_t quantile = 0;
             quantile < result.quantile_returns.quantiles.size();
             ++quantile) {
            const auto found = std::find(
                quantile_table.quantiles.begin(),
                quantile_table.quantiles.end(),
                result.quantile_returns.quantiles[quantile]);
            if (found == quantile_table.quantiles.end()) {
                continue;
            }
            const std::size_t source =
                static_cast<std::size_t>(found -
                                         quantile_table.quantiles.begin());
            if (!quantile_table.means.empty()) {
                result.quantile_returns.means
                    [quantile * labels + label] =
                    quantile_table.means[source];
                result.quantile_returns.standard_errors
                    [quantile * labels + label] =
                    quantile_table.standard_errors[source];
            }
        }
        if (result.quantile_returns.quantiles.size() >= 2U &&
            !quantile_table.means.empty()) {
            const double top =
                quantile_table.means[result.quantile_returns.quantiles.size() -
                                     1U];
            const double bottom = quantile_table.means[0];
            result.spread[label] = top - bottom;
        }
        if (label == 0U) {
            result.stability =
                detail::factor_rank_autocorrelation_many(
                    prepared_horizon, spec.stability_lags);
            result.turnover = detail::quantile_turnover_many(
                prepared_horizon, result.quantile_returns.quantiles, 1);
        }
    }
    result.stability_lags = spec.stability_lags;
    std::size_t label_row_count = 0U;
    for (const auto& entry : prepared.by_horizon) {
        label_row_count += entry.second.rows.size();
    }
    result.labels.reserve(label_row_count);
    for (const auto& [label, horizon] : prepared.by_horizon) {
        for (const auto& row : horizon.rows) {
            if (!row.forward_returns.empty()) {
                result.labels.push_back(
                    {row.date, row.asset, label, row.forward_returns.front()});
            }
        }
    }
    result.status = result.coverage.empty() ? "UNEVALUABLE" : "OK";
    for (const std::size_t count : result.coverage) {
        if (count == 0U) {
            result.status = "PARTIAL";
            result.diagnostics.push_back("a horizon has no prepared rows");
        }
    }
    return result;
}




research_result evaluate_factor_research(const factor_series& factors,
                                         const dataframe& prices,
                                         const research_spec& spec,
                                         const dataframe& universe) {
    if (spec.label == "precomputed") {
        throw factor_data_error{
            "precomputed labels require the precomputed evaluator"};
    }
    if (spec.label != "close_to_close" &&
        spec.label != "next_open_to_open") {
        throw factor_data_error{"unsupported research label: " + spec.label};
    }
    const factor_series panel =
        apply_universe(research_panel(factors, spec), universe);
    const auto labels = canonical_period_labels(
        prices, spec, research_study_dates(prices, spec));

    if (spec.label == "next_open_to_open") {
        auto result = evaluate_with_table(
            panel, next_open_table(prices, spec, labels), spec,
            "next_open_to_open", true);
        result.signals = build_signals(factors, panel, spec);
        result.manifest["universe"] = "applied";
        return result;
    }

    prepare_factor_config config;
    config.periods = spec.periods;
    config.quantiles = spec.quantiles;
    config.max_loss = spec.max_loss;
    auto prepared =
        prepare_factor_data_by_horizon(panel, prices, config);
    if (prepared.by_horizon.size() != labels.size()) {
        throw factor_data_error{
            "prepared horizons must match the requested periods"};
    }
    for (std::size_t index = 0; index < labels.size(); ++index) {
        prepared.by_horizon[index].first = labels[index];
        prepared.by_horizon[index].second.forward_labels = {labels[index]};
    }
    auto result = assemble_research(prepared, spec);
    result.signals = build_signals(factors, panel, spec);
    result.manifest["universe"] = "applied";
    return result;
}

static research_result evaluate_with_table(
    const factor_series& panel,
    const forward_return_table& precomputed_returns,
    const research_spec& spec, const std::string& label,
    const bool positional_period_selection) {
    const std::size_t asset_count = precomputed_returns.assets.size();
    const std::size_t date_count = precomputed_returns.dates.size();
    const std::size_t label_count = precomputed_returns.labels.size();
    if (date_count == 0U || asset_count == 0U || label_count == 0U) {
        throw factor_data_error{
            "precomputed returns must contain dates, assets and labels"};
    }
    if (precomputed_returns.values.size() != label_count) {
        throw factor_data_error{
            "precomputed returns must be label-major"};
    }
    for (const auto& values : precomputed_returns.values) {
        if (values.size() != date_count * asset_count) {
            throw factor_data_error{
                "precomputed return rows must match dates x assets"};
        }
    }
    std::unordered_map<timestamp, std::size_t> date_index;
    date_index.reserve(date_count);
    for (std::size_t date = 0; date < date_count; ++date) {
        date_index.try_emplace(precomputed_returns.dates[date], date);
    }
    std::unordered_map<std::string, std::size_t> asset_index;
    asset_index.reserve(asset_count);
    for (std::size_t asset = 0; asset < asset_count; ++asset) {
        asset_index.try_emplace(precomputed_returns.assets[asset], asset);
    }
    std::vector<unsigned char> present(date_count * asset_count, 0U);
    for (std::size_t date = 0; date < date_count; ++date) {
        const auto date_position =
            date_index.find(precomputed_returns.dates[date]);
        for (std::size_t asset = 0; asset < asset_count; ++asset) {
            const auto asset_position =
                asset_index.find(precomputed_returns.assets[asset]);
            const auto index =
                date_position->second * asset_count + asset_position->second;
            if (present[index] != 0U) {
                throw factor_data_error{
                    "precomputed returns keys must be unique"};
            }
            present[index] = 1U;
        }
    }
    constexpr std::size_t missing_index =
        std::numeric_limits<std::size_t>::max();
    std::vector<std::size_t> panel_index(panel.dates.size(), missing_index);
    for (std::size_t row = 0; row < panel.dates.size(); ++row) {
        const auto date = date_index.find(panel.dates[row]);
        const auto asset = asset_index.find(panel.assets[row]);
        if (date == date_index.end() || asset == asset_index.end()) {
            continue;
        }
        const auto index = date->second * asset_count + asset->second;
        if (present[index] != 0U) {
            panel_index[row] = index;
        }
    }
    std::vector<std::size_t> label_indices;
    for (std::size_t period_index = 0; period_index < spec.periods.size();
         ++period_index) {
        if (positional_period_selection) {
            if (period_index >= precomputed_returns.labels.size()) {
                throw factor_data_error{
                    "forward-return table is missing requested periods"};
            }
            label_indices.push_back(period_index);
            continue;
        }
        const std::string period_label =
            std::to_string(spec.periods[period_index]) + "D";
        const auto found = std::find(precomputed_returns.labels.begin(),
                                     precomputed_returns.labels.end(),
                                     period_label);
        if (found != precomputed_returns.labels.end()) {
            label_indices.push_back(static_cast<std::size_t>(
                found - precomputed_returns.labels.begin()));
        } else if (precomputed_returns.labels.size() ==
                   spec.periods.size()) {
            label_indices.push_back(period_index);
        } else {
            throw factor_data_error{
                "precomputed returns are missing period " + period_label};
        }
    }
    quantization_config quantile_config;
    quantile_config.quantiles = spec.quantiles;
    quantile_config.no_raise = spec.max_loss != 0.0;
    multi_horizon_prepared_factor_data prepared;
    for (const std::size_t label_index : label_indices) {
        const std::string& horizon_label =
            precomputed_returns.labels[label_index];
        prepared_factor_data horizon;
        horizon.forward_labels = {horizon_label};
        // Quantile buckets are assigned on the cross-section that has a
        // forward return for this horizon, matching the Python research
        // contract. Binning the whole panel would shift edges on dates with
        // missing labels.
        factor_series labeled_panel;
        labeled_panel.dates.reserve(panel.dates.size());
        labeled_panel.assets.reserve(panel.dates.size());
        labeled_panel.values.reserve(panel.dates.size());
        std::vector<std::size_t> labeled_rows;
        labeled_rows.reserve(panel.dates.size());
        for (std::size_t row = 0; row < panel.dates.size(); ++row) {
            const auto index = panel_index[row];
            if (index == missing_index) {
                continue;
            }
            const double value =
                precomputed_returns.values[label_index][index];
            if (!std::isfinite(value)) {
                continue;
            }
            labeled_panel.dates.push_back(panel.dates[row]);
            labeled_panel.assets.push_back(panel.assets[row]);
            labeled_panel.values.push_back(panel.values[row]);
            labeled_rows.push_back(row);
        }
        const auto labeled_quantiles =
            quantize_factor(labeled_panel, quantile_config);
        horizon.rows.reserve(labeled_rows.size());
        for (std::size_t index = 0; index < labeled_rows.size(); ++index) {
            if (!labeled_quantiles[index].has_value()) {
                continue;
            }
            const auto row = labeled_rows[index];
            factor_row factor;
            factor.date = panel.dates[row];
            factor.asset = panel.assets[row];
            factor.factor = panel.values[row];
            factor.quantile = *labeled_quantiles[index];
            factor.has_group = false;
            factor.forward_returns = {
                precomputed_returns.values[label_index][panel_index[row]]};
            horizon.rows.push_back(std::move(factor));
        }
        if (horizon.rows.empty()) {
            throw factor_data_error{
                "precomputed returns produced no prepared rows for " +
                horizon_label};
        }
        prepared.by_horizon.push_back(
            {horizon_label, std::move(horizon)});
    }
    auto result = assemble_research(prepared, spec);
    result.manifest["label"] = label;
    return result;
}

research_result evaluate_factor_research(
    const factor_series& factors,
    const forward_return_table& precomputed_returns,
    const research_spec& spec) {
    if (spec.label == "next_open_to_open") {
        throw factor_data_error{
            "next-open labels require the price-based evaluator"};
    }
    const factor_series panel = research_panel(factors, spec);
    auto result = evaluate_with_table(panel, precomputed_returns, spec,
                                      "precomputed", false);
    result.signals = build_signals(factors, panel, spec);
    return result;
}



}  // namespace fincore
