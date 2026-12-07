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

using namespace factor_perf_internal;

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
