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
using factor_research_internal::evaluate_factor_research_with_panel;
using factor_research_internal::nan;

namespace {

void validate_combinations(
    const research_spec& spec,
    const std::set<std::string>& factor_names) {
    for (const auto& [name, weights] : spec.combinations) {
        if (name.empty() || factor_names.contains(name)) {
            throw factor_data_error{
                "combination names must be non-empty and distinct from factors"};
        }
        bool used = false;
        for (const auto& [factor, weight] : weights) {
            if (!factor_names.contains(factor)) {
                throw factor_data_error{
                    "combination references an unknown factor"};
            }
            if (!std::isfinite(weight)) {
                throw factor_data_error{
                    "combination weights must be finite"};
            }
            if (weight != 0.0) {
                used = true;
            }
        }
        if (!used) {
            throw factor_data_error{
                "combination has no non-zero weights"};
        }
    }
}

factor_series blend_combination(
    const std::string& name,
    const std::map<std::string, double>& weights,
    const std::map<std::string, factor_series>& processed) {
    std::vector<std::pair<const factor_series*, double>> active;
    active.reserve(weights.size());
    for (const auto& [factor, weight] : weights) {
        if (weight != 0.0) {
            active.emplace_back(&processed.at(factor), weight);
        }
    }
    if (active.empty()) {
        throw factor_data_error{
            "combination " + name + " has no shared factor cells"};
    }

    const factor_series& first_panel = *active.front().first;
    const std::size_t n0 = first_panel.dates.size();
    if (n0 == 0U) {
        throw factor_data_error{
            "combination " + name + " has no shared factor cells"};
    }

    std::vector<timestamp> sorted_dates;
    sorted_dates.reserve(512U);
    timestamp prev_d = 0;
    bool has_prev_d = false;
    std::size_t stride0 = 0U;
    std::unordered_map<std::string_view, std::uint32_t> raw_aids;
    raw_aids.reserve(512U);
    std::vector<std::string_view> raw_assets;
    raw_assets.reserve(256U);
    std::vector<std::uint32_t> p0_raw_aid(n0, 0U);

    for (std::size_t r = 0U; r < n0; ++r) {
        const timestamp d = first_panel.dates[r];
        if (!has_prev_d || d != prev_d) {
            if (has_prev_d && stride0 == 0U && sorted_dates.size() == 1U) {
                stride0 = r;
            }
            sorted_dates.push_back(d);
            prev_d = d;
            has_prev_d = true;
        }
        if (stride0 > 0U && r >= stride0 &&
            first_panel.assets[r] == first_panel.assets[r - stride0]) {
            p0_raw_aid[r] = p0_raw_aid[r - stride0];
        } else {
            const std::string_view sv{first_panel.assets[r]};
            auto [it, ins] = raw_aids.try_emplace(
                sv, static_cast<std::uint32_t>(raw_assets.size()));
            if (ins) {
                raw_assets.push_back(sv);
            }
            p0_raw_aid[r] = it->second;
        }
    }

    std::sort(sorted_dates.begin(), sorted_dates.end());
    sorted_dates.erase(std::unique(sorted_dates.begin(), sorted_dates.end()),
                       sorted_dates.end());
    const std::size_t D = sorted_dates.size();
    std::unordered_map<timestamp, std::uint32_t> date_to_id;
    date_to_id.reserve(D * 2U + 4U);
    for (std::size_t d = 0U; d < D; ++d) {
        date_to_id.emplace(sorted_dates[d], static_cast<std::uint32_t>(d));
    }

    const std::size_t A = raw_assets.size();
    std::vector<std::size_t> a_order(A);
    for (std::size_t i = 0U; i < A; ++i) {
        a_order[i] = i;
    }
    std::sort(a_order.begin(), a_order.end(),
              [&raw_assets](const std::size_t lhs, const std::size_t rhs) {
                  return raw_assets[lhs] < raw_assets[rhs];
              });
    std::vector<std::string_view> sorted_assets(A);
    std::vector<std::uint32_t> raw_to_sorted_aid(A);
    std::unordered_map<std::string_view, std::uint32_t> asset_to_id;
    asset_to_id.reserve(A * 2U + 4U);
    for (std::size_t idx = 0U; idx < A; ++idx) {
        const std::string_view sv = raw_assets[a_order[idx]];
        sorted_assets[idx] = sv;
        raw_to_sorted_aid[a_order[idx]] = static_cast<std::uint32_t>(idx);
        asset_to_id.emplace(sv, static_cast<std::uint32_t>(idx));
    }

    if (A > 0U && D <= 8'000'000U / A) {
        const std::size_t cells = D * A;
        std::vector<double> totals(cells, 0.0);
        std::vector<std::uint16_t> stage(cells, 0U);
        const double w0 = active.front().second;
        prev_d = 0;
        has_prev_d = false;
        std::uint32_t prev_did = 0U;
        for (std::size_t r = 0U; r < n0; ++r) {
            const timestamp d = first_panel.dates[r];
            if (!has_prev_d || d != prev_d) {
                prev_d = d;
                prev_did = date_to_id.find(d)->second;
                has_prev_d = true;
            }
            const std::uint32_t aid = raw_to_sorted_aid[p0_raw_aid[r]];
            const std::size_t cell =
                static_cast<std::size_t>(prev_did) * A + aid;
            totals[cell] = w0 * first_panel.values[r];
            stage[cell] = 1U;
        }

        std::vector<double> cur_panel(cells, 0.0);
        std::vector<std::size_t> touched;
        touched.reserve(n0);
        for (std::size_t k = 1U; k < active.size(); ++k) {
            const factor_series& panel = *active[k].first;
            const double wk = active[k].second;
            const auto want_stage = static_cast<std::uint16_t>(k);
            const auto next_stage = static_cast<std::uint16_t>(k + 1U);
            touched.clear();

            has_prev_d = false;
            bool prev_d_valid = false;
            std::size_t stride_k = 0U;
            std::size_t d_transitions = 0U;
            const std::size_t nk = panel.dates.size();
            static constexpr std::uint32_t invalid_aid =
                std::numeric_limits<std::uint32_t>::max();
            std::vector<std::uint32_t> pk_aid(nk, invalid_aid);

            for (std::size_t r = 0U; r < nk; ++r) {
                const timestamp d = panel.dates[r];
                if (!has_prev_d || d != prev_d) {
                    if (has_prev_d && stride_k == 0U && d_transitions == 1U) {
                        stride_k = r;
                    }
                    ++d_transitions;
                    prev_d = d;
                    has_prev_d = true;
                    const auto dit = date_to_id.find(d);
                    prev_d_valid = (dit != date_to_id.end());
                    if (prev_d_valid) {
                        prev_did = dit->second;
                    }
                }
                std::uint32_t aid = invalid_aid;
                if (stride_k > 0U && r >= stride_k &&
                    panel.assets[r] == panel.assets[r - stride_k]) {
                    aid = pk_aid[r - stride_k];
                } else {
                    const auto ait =
                        asset_to_id.find(std::string_view{panel.assets[r]});
                    if (ait != asset_to_id.end()) {
                        aid = ait->second;
                    }
                }
                pk_aid[r] = aid;
                if (!prev_d_valid || aid == invalid_aid) {
                    continue;
                }
                const std::size_t cell =
                    static_cast<std::size_t>(prev_did) * A + aid;
                if (stage[cell] == want_stage) {
                    stage[cell] = next_stage;
                    cur_panel[cell] = panel.values[r];
                    touched.push_back(cell);
                } else if (stage[cell] == next_stage) {
                    cur_panel[cell] = panel.values[r];
                }
            }
            for (const std::size_t cell : touched) {
                totals[cell] += wk * cur_panel[cell];
            }
        }

        const auto final_stage = static_cast<std::uint16_t>(active.size());
        factor_series blended;
        blended.dates.reserve(n0);
        blended.assets.reserve(n0);
        blended.values.reserve(n0);
        std::vector<std::string> sorted_asset_strings;
        sorted_asset_strings.reserve(A);
        for (const auto sv : sorted_assets) {
            sorted_asset_strings.emplace_back(sv);
        }
        for (std::size_t d = 0U; d < D; ++d) {
            const timestamp ts = sorted_dates[d];
            const std::size_t base = d * A;
            for (std::size_t a = 0U; a < A; ++a) {
                if (stage[base + a] == final_stage) {
                    blended.dates.push_back(ts);
                    blended.assets.push_back(sorted_asset_strings[a]);
                    blended.values.push_back(totals[base + a]);
                }
            }
        }
        if (blended.dates.empty()) {
            throw factor_data_error{
                "combination " + name + " has no shared factor cells"};
        }
        return blended;
    }

    std::map<std::pair<timestamp, std::string>, double> totals;
    bool first = true;
    for (const auto& [panel_ptr, weight] : active) {
        const auto& panel = *panel_ptr;
        std::map<std::pair<timestamp, std::string>, double> values;
        for (std::size_t row = 0; row < panel.dates.size(); ++row) {
            values[{panel.dates[row], panel.assets[row]}] =
                panel.values[row];
        }
        if (first) {
            for (const auto& [key, value] : values) {
                totals[key] = weight * value;
            }
            first = false;
        } else {
            for (auto entry = totals.begin(); entry != totals.end();) {
                const auto found = values.find(entry->first);
                if (found == values.end()) {
                    entry = totals.erase(entry);
                } else {
                    entry->second += weight * found->second;
                    ++entry;
                }
            }
        }
    }
    factor_series blended;
    for (const auto& [key, value] : totals) {
        blended.dates.push_back(key.first);
        blended.assets.push_back(key.second);
        blended.values.push_back(value);
    }
    if (blended.dates.empty()) {
        throw factor_data_error{
            "combination " + name + " has no shared factor cells"};
    }
    return blended;
}

}  // namespace

research_panel_result evaluate_factor_research_panel(
    const std::span<const named_factor_panel> factors,
    const dataframe& prices, const research_spec& spec) {
    if (factors.empty()) {
        throw factor_data_error{
            "factor panels must contain at least one factor"};
    }
    std::set<std::string> names;
    for (const auto& factor : factors) {
        if (factor.name.empty() || !names.insert(factor.name).second) {
            throw factor_data_error{
                "factor names must be non-empty and unique"};
        }
    }
    validate_combinations(spec, names);
    std::set<std::string> evaluated_names = names;
    for (const auto& [name, weights] : spec.combinations) {
        static_cast<void>(weights);
        evaluated_names.insert(name);
    }
    for (const auto& [name, pair] : spec.comparisons) {
        static_cast<void>(name);
        if (!evaluated_names.contains(pair.first) ||
            !evaluated_names.contains(pair.second)) {
            throw factor_data_error{
                "comparison references an unknown factor"};
        }
    }
    research_panel_result result;
    std::size_t ok_count = 0U;
    std::size_t unevaluable_count = 0U;
    std::map<std::string, factor_series> processed;
    for (const auto& factor : factors) {
        auto evaluated = evaluate_factor_research_with_panel(
            factor.values, prices, spec);
        named_research_result named;
        named.name = factor.name;
        named.result = std::move(evaluated.result);
        if (named.result.status == "OK") {
            ++ok_count;
        } else if (named.result.status == "UNEVALUABLE") {
            ++unevaluable_count;
        }
        for (auto& signal : named.result.signals) {
            signal.factor = factor.name;
            result.signals.push_back(signal);
        }
        processed[factor.name] = std::move(evaluated.panel);
        result.factors.push_back(std::move(named));
    }
    std::vector<research_factor_panel> panels;
    panels.reserve(factors.size() + spec.combinations.size());
    for (const auto& factor : factors) {
        panels.push_back({factor.name, processed.at(factor.name)});
    }
    for (const auto& [name, weights] : spec.combinations) {
        factor_series blended =
            blend_combination(name, weights, processed);
        research_spec combination_spec = spec;
        combination_spec.preprocess = "none";
        combination_spec.direction_overrides.clear();
        combination_spec.combinations.clear();
        named_research_result named;
        named.name = name;
        named.result = evaluate_factor_research(blended, prices,
                                                combination_spec);
        for (auto& signal : named.result.signals) {
            signal.factor = name;
            result.signals.push_back(signal);
        }
        if (named.result.status == "OK") {
            ++ok_count;
        } else if (named.result.status == "UNEVALUABLE") {
            ++unevaluable_count;
        }
        result.factors.push_back(named);
        panels.push_back({name, blended});
    }
    if (ok_count == result.factors.size()) {
        result.status = "OK";
    } else if (unevaluable_count == result.factors.size()) {
        result.status = "UNEVALUABLE";
    } else {
        result.status = "PARTIAL";
    }
    result.correlations =
        research_factor_correlations(panels, spec.min_assets);
    if (!spec.comparisons.empty()) {
        result.comparisons = research_factor_comparisons(
            result.factors, spec.comparisons);
    }
    result.manifest = {
        {"api_version", research_api_version},
        {"schema_version", std::to_string(research_result_schema_version)},
        {"factor_count", std::to_string(result.factors.size())},
        {"combination_count", std::to_string(spec.combinations.size())},
        {"correlation_rows", std::to_string(result.correlations.size())},
        {"comparison_rows", std::to_string(result.comparisons.size())}};
    return result;
}


std::vector<research_correlation_row> research_factor_correlations(
    const std::span<const research_factor_panel> factors,
    const int min_assets) {
    if (min_assets < 1) {
        throw factor_data_error{
            "min_assets must be a positive integer"};
    }
    if (factors.empty()) {
        return {};
    }
    std::set<std::string> names;
    std::vector<timestamp> all_dates;
    all_dates.reserve(512U);
    std::unordered_map<std::string_view, std::uint32_t> raw_assets;
    raw_assets.reserve(512U);
    std::vector<std::string_view> unique_asset_views;
    unique_asset_views.reserve(256U);
    std::vector<std::vector<std::uint32_t>> factor_row_raw_aid(factors.size());
    static constexpr std::uint32_t invalid_raw_aid =
        std::numeric_limits<std::uint32_t>::max();

    for (std::size_t f = 0U; f < factors.size(); ++f) {
        const auto& factor = factors[f];
        if (factor.name.empty() || !names.insert(factor.name).second) {
            throw factor_data_error{
                "factor names must be non-empty and unique"};
        }
        const std::size_t nf = factor.values.dates.size();
        auto& row_aid = factor_row_raw_aid[f];
        row_aid.assign(nf, invalid_raw_aid);
        timestamp prev_d = 0;
        bool has_prev_d = false;
        std::size_t stride = 0U;
        std::size_t d_transitions = 0U;
        for (std::size_t row = 0; row < nf; ++row) {
            const timestamp d = factor.values.dates[row];
            if (!has_prev_d || d != prev_d) {
                if (has_prev_d && stride == 0U && d_transitions == 1U) {
                    stride = row;
                }
                ++d_transitions;
                prev_d = d;
                has_prev_d = true;
            }
            if (!std::isfinite(factor.values.values[row])) {
                continue;
            }
            if (all_dates.empty() || all_dates.back() != d) {
                all_dates.push_back(d);
            }
            if (stride > 0U && row >= stride &&
                row_aid[row - stride] != invalid_raw_aid &&
                factor.values.assets[row] == factor.values.assets[row - stride]) {
                row_aid[row] = row_aid[row - stride];
                continue;
            }
            auto [it, inserted] = raw_assets.try_emplace(
                std::string_view{factor.values.assets[row]},
                static_cast<std::uint32_t>(unique_asset_views.size()));
            if (inserted) {
                unique_asset_views.push_back(
                    std::string_view{factor.values.assets[row]});
            }
            row_aid[row] = it->second;
        }
    }
    std::sort(all_dates.begin(), all_dates.end());
    all_dates.erase(std::unique(all_dates.begin(), all_dates.end()),
                    all_dates.end());
    std::unordered_map<timestamp, std::size_t> date_to_id;
    date_to_id.reserve(all_dates.size() * 2U + 4U);
    for (std::size_t i = 0U; i < all_dates.size(); ++i) {
        date_to_id.emplace(all_dates[i], i);
    }

    const std::size_t A = unique_asset_views.size();
    std::vector<std::size_t> a_order(A);
    for (std::size_t i = 0U; i < A; ++i) {
        a_order[i] = i;
    }
    std::sort(a_order.begin(), a_order.end(),
              [&unique_asset_views](const std::size_t lhs,
                                    const std::size_t rhs) {
                  return unique_asset_views[lhs] < unique_asset_views[rhs];
              });
    std::vector<std::size_t> raw_to_sorted_aid(A, 0U);
    for (std::size_t pos = 0U; pos < A; ++pos) {
        raw_to_sorted_aid[a_order[pos]] = pos;
    }

    const std::size_t D = all_dates.size();
    const std::size_t grid_cells = D * A;
    std::vector<std::vector<double>> grids(
        factors.size(), std::vector<double>(grid_cells, nan));
    std::vector<std::vector<unsigned char>> has_date(
        factors.size(), std::vector<unsigned char>(D, 0U));

    for (std::size_t f = 0U; f < factors.size(); ++f) {
        const auto& fv = factors[f].values;
        const auto& row_aid = factor_row_raw_aid[f];
        auto& grid = grids[f];
        auto& d_mask = has_date[f];
        timestamp prev_d = 0;
        std::size_t prev_did = 0U;
        bool has_prev_d = false;
        for (std::size_t row = 0U; row < fv.dates.size(); ++row) {
            if (row_aid[row] == invalid_raw_aid) {
                continue;
            }
            const timestamp d_ts = fv.dates[row];
            if (!has_prev_d || d_ts != prev_d) {
                prev_d = d_ts;
                prev_did = date_to_id.find(d_ts)->second;
                has_prev_d = true;
                d_mask[prev_did] = 1U;
            }
            const std::size_t a = raw_to_sorted_aid[row_aid[row]];
            grid[prev_did * A + a] = fv.values[row];
        }
    }

    std::vector<research_correlation_row> result;
    std::vector<double> x_values;
    std::vector<double> y_values;
    x_values.reserve(A);
    y_values.reserve(A);
    std::vector<double> correlations;
    correlations.reserve(D);

    for (std::size_t left = 0; left < factors.size(); ++left) {
        for (std::size_t right = left + 1U; right < factors.size(); ++right) {
            correlations.clear();
            const auto& g_left = grids[left];
            const auto& g_right = grids[right];
            const auto& m_left = has_date[left];
            const auto& m_right = has_date[right];
            for (std::size_t d = 0U; d < D; ++d) {
                if (m_left[d] == 0U || m_right[d] == 0U) {
                    continue;
                }
                x_values.clear();
                y_values.clear();
                const std::size_t row_off = d * A;
                for (std::size_t a = 0U; a < A; ++a) {
                    const double xv = g_left[row_off + a];
                    const double yv = g_right[row_off + a];
                    if (std::isfinite(xv) && std::isfinite(yv)) {
                        x_values.push_back(xv);
                        y_values.push_back(yv);
                    }
                }
                if (x_values.size() <
                    static_cast<std::size_t>(min_assets)) {
                    continue;
                }
                const double x_mean =
                    std::accumulate(x_values.begin(), x_values.end(), 0.0) /
                    static_cast<double>(x_values.size());
                const double y_mean =
                    std::accumulate(y_values.begin(), y_values.end(), 0.0) /
                    static_cast<double>(y_values.size());
                double xx = 0.0;
                double yy = 0.0;
                double xy = 0.0;
                for (std::size_t index = 0; index < x_values.size();
                     ++index) {
                    const double dx = x_values[index] - x_mean;
                    const double dy = y_values[index] - y_mean;
                    xx += dx * dx;
                    yy += dy * dy;
                    xy += dx * dy;
                }
                if (xx <= 0.0 || yy <= 0.0) {
                    continue;
                }
                const double value = xy / std::sqrt(xx * yy);
                if (std::isfinite(value)) {
                    correlations.push_back(value);
                }
            }
            research_correlation_row row;
            row.left = factors[left].name;
            row.right = factors[right].name;
            row.n_dates = correlations.size();
            if (!correlations.empty()) {
                const double mean =
                    std::accumulate(correlations.begin(),
                                    correlations.end(), 0.0) /
                    static_cast<double>(correlations.size());
                row.mean_correlation = mean;
                if (correlations.size() > 1U) {
                    double variance = 0.0;
                    for (const double value : correlations) {
                        variance += (value - mean) * (value - mean);
                    }
                    row.std_correlation =
                        std::sqrt(variance /
                                  static_cast<double>(correlations.size() -
                                                      1U));
                } else {
                    row.std_correlation = nan;
                }
            } else {
                row.mean_correlation = nan;
                row.std_correlation = nan;
            }
            result.push_back(std::move(row));
        }
    }
    return result;
}

namespace {

struct ic_statistics {
    double mean = nan;
    double icir = nan;
    std::size_t n_dates = 0U;
};

ic_statistics label_statistics(const research_result& result,
                               const std::string& label) {
    ic_statistics statistics;
    const auto found =
        std::find(result.information_coefficient.labels.begin(),
                  result.information_coefficient.labels.end(), label);
    if (found == result.information_coefficient.labels.end()) {
        return statistics;
    }
    const std::size_t column = static_cast<std::size_t>(
        found - result.information_coefficient.labels.begin());
    const std::size_t labels = result.information_coefficient.labels.size();
    std::vector<double> values;
    for (std::size_t date = 0;
         date < result.information_coefficient.dates.size(); ++date) {
        const double value =
            result.information_coefficient.values[date * labels + column];
        if (std::isfinite(value)) {
            values.push_back(value);
        }
    }
    statistics.n_dates = values.size();
    if (values.empty()) {
        return statistics;
    }
    statistics.mean =
        std::accumulate(values.begin(), values.end(), 0.0) /
        static_cast<double>(values.size());
    if (values.size() > 1U) {
        double variance = 0.0;
        for (const double value : values) {
            variance += (value - statistics.mean) *
                        (value - statistics.mean);
        }
        const double deviation = std::sqrt(
            variance / static_cast<double>(values.size() - 1U));
        if (deviation > 1e-15) {
            statistics.icir = statistics.mean / deviation;
        }
    }
    return statistics;
}

}  // namespace

std::vector<research_comparison_row> research_factor_comparisons(
    const std::span<const named_research_result> results,
    const std::map<std::string, std::pair<std::string, std::string>>&
        comparisons) {
    std::map<std::string, const research_result*> by_name;
    for (const auto& entry : results) {
        if (entry.name.empty() ||
            !by_name.emplace(entry.name, &entry.result).second) {
            throw factor_data_error{
                "research result names must be non-empty and unique"};
        }
    }
    std::vector<research_comparison_row> rows;
    for (const auto& [name, pair] : comparisons) {
        const auto left = by_name.find(pair.first);
        const auto right = by_name.find(pair.second);
        if (left == by_name.end() || right == by_name.end()) {
            throw factor_data_error{
                "comparison references an unknown factor"};
        }
        std::vector<std::string> labels =
            left->second->information_coefficient.labels;
        for (const auto& label : right->second->information_coefficient.labels) {
            if (std::find(labels.begin(), labels.end(), label) ==
                labels.end()) {
                labels.push_back(label);
            }
        }
        for (const auto& label : labels) {
            const auto left_stats = label_statistics(*left->second, label);
            const auto right_stats = label_statistics(*right->second, label);
            research_comparison_row row;
            row.comparison = name;
            row.left = pair.first;
            row.right = pair.second;
            row.period = label;
            row.mean_ic_left = left_stats.mean;
            row.mean_ic_right = right_stats.mean;
            row.icir_left = left_stats.icir;
            row.icir_right = right_stats.icir;
            row.n_dates_left = left_stats.n_dates;
            row.n_dates_right = right_stats.n_dates;
            row.mean_ic = std::isfinite(left_stats.mean) &&
                                  std::isfinite(right_stats.mean)
                              ? left_stats.mean - right_stats.mean
                              : nan;
            row.icir = std::isfinite(left_stats.icir) &&
                               std::isfinite(right_stats.icir)
                           ? left_stats.icir - right_stats.icir
                           : nan;
            rows.push_back(std::move(row));
        }
    }
    return rows;
}

}  // namespace fincore
