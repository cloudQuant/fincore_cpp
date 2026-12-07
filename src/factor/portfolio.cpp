#include <fincore/factor/portfolio.hpp>

#include <fincore/detail/factor_compute.hpp>
#include <fincore/factor/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace fincore {
namespace {

constexpr timestamp day_ns = 86'400'000'000'000LL;
constexpr std::string_view cash_asset = "cash";

void ensure_period_present(const prepared_factor_data& data,
                           const std::string_view period_label) {
    for (const auto& label : data.forward_labels) {
        if (label == period_label) {
            return;
        }
    }
    throw factor_data_error{
        "Period '" + std::string(period_label) + "' not found"};
}

prepared_factor_data filter_rows(const prepared_factor_data& data,
                                 const std::vector<int>& quantiles,
                                 const std::vector<std::string>& groups,
                                 const std::string_view period_label) {
    ensure_period_present(data, period_label);
    prepared_factor_data filtered;
    filtered.forward_labels = data.forward_labels;
    for (const auto& row : data.rows) {
        if (!quantiles.empty() &&
            std::find(quantiles.begin(), quantiles.end(), row.quantile) ==
                quantiles.end()) {
            continue;
        }
        if (!groups.empty() &&
            (!row.has_group ||
             std::find(groups.begin(), groups.end(), row.group) ==
                 groups.end())) {
            continue;
        }
        filtered.rows.push_back(row);
    }
    if (filtered.rows.empty()) {
        throw factor_data_error{"factor portfolio selection is empty"};
    }
    return filtered;
}

int period_days(const std::string_view label) {
    int total = 0;
    std::size_t index = 0;
    while (index < label.size()) {
        const std::size_t begin = index;
        int component = 0;
        while (index < label.size() && label[index] >= '0' &&
               label[index] <= '9') {
            const int digit = label[index] - '0';
            if (component > (std::numeric_limits<int>::max() - digit) / 10) {
                throw factor_data_error{
                    "period label must fit in a positive day count"};
            }
            component = component * 10 + digit;
            ++index;
        }
        if (index == begin || index == label.size() || label[index] != 'D') {
            throw factor_data_error{
                "period label must contain only positive day components"};
            }
        ++index;
        if (component <= 0) {
            throw factor_data_error{
                "period label must contain only positive day components"};
        }
        if (total > std::numeric_limits<int>::max() - component) {
            throw factor_data_error{
                "period label must fit in a positive day count"};
        }
        total += component;
    }
    if (total <= 0) {
        throw factor_data_error{
            "period label must contain only positive day components"};
    }
    return total;
}

std::size_t period_column(const prepared_factor_data& data,
                          const std::string_view label) {
    for (std::size_t index = 0; index < data.forward_labels.size();
         ++index) {
        if (data.forward_labels[index] == label) {
            return index;
        }
    }
    throw factor_data_error{"period label is absent"};
}

// Floored rather than truncated: a pre-epoch timestamp carrying a time of day
// belongs to the day before the one integer division reports.
timestamp normalize_day(const timestamp value) {
    timestamp day = value / day_ns;
    if (value % day_ns < 0) {
        --day;
    }
    return day * day_ns;
}

// Sunday-first: day zero is a Thursday, so it lands on index four and indices
// zero and six form the weekend. trading_calendar reads the same epoch position
// as a Monday-first mask, which is why the two offsets differ.
bool business_day(const timestamp day) {
    timestamp weekday = (day / day_ns + 4) % 7;
    if (weekday < 0) {
        weekday += 7;
    }
    return weekday != 0 && weekday != 6;
}

timestamp add_business_days(const timestamp start, const int days) {
    const timestamp normalized = normalize_day(start);
    timestamp day = normalized;
    int remaining = days;
    if (!business_day(day)) {
        while (!business_day(day)) {
            day += day_ns;
        }
        remaining = days > 0 ? days - 1 : 0;
    }
    while (remaining > 0) {
        day += day_ns;
        if (business_day(day)) {
            --remaining;
        }
    }
    return day + (start - normalized);
}

// A non-finite cell adds no growth instead of breaking the chain, so the curve
// stays continuous through a gap, and the first row is the state after one
// period rather than the unit starting value.
factor_series_result cumulative_from_table(const factor_return_table& table,
                                           const std::size_t label) {
    factor_series_result result;
    result.dates = table.dates;
    result.values.assign(table.dates.size(), 1.0);
    double growth = 1.0;
    for (std::size_t date = 0; date < table.dates.size(); ++date) {
        const double value =
            table.values[date * table.labels.size() + label];
        growth *= 1.0 + (std::isfinite(value) ? value : 0.0);
        result.values[date] = growth;
    }
    return result;
}

factor_series_result daily_returns_from_cumulative(
    const factor_series_result& cumulative) {
    factor_series_result result;
    if (cumulative.dates.empty()) {
        return result;
    }
    std::map<timestamp, double> last_by_day;
    for (std::size_t index = 0; index < cumulative.dates.size(); ++index) {
        last_by_day[normalize_day(cumulative.dates[index])] =
            cumulative.values[index];
    }
    const timestamp first_day = last_by_day.begin()->first;
    const timestamp last_day = last_by_day.rbegin()->first;
    const auto span_days = static_cast<std::size_t>((last_day - first_day) / day_ns) + 1U;
    result.dates.reserve(span_days);
    result.values.reserve(span_days);
    double previous = 0.0;
    bool first = true;
    auto it = last_by_day.begin();
    for (timestamp day = first_day; day <= last_day; day += day_ns) {
        double value = previous;
        if (it != last_by_day.end() && it->first == day) {
            value = it->second;
            ++it;
        }
        result.dates.push_back(day);
        result.values.push_back(first ? 0.0 : value / previous - 1.0);
        previous = value;
        first = false;
    }
    return result;
}

std::vector<factor_weight_row> daily_positions(
    const std::span<const factor_weight_row> raw) {
    std::vector<factor_weight_row> result;
    if (raw.empty()) {
        return result;
    }

    // Collect unique asset names in sorted lexicographical order (single hash pass).
    std::unordered_map<std::string_view, std::uint32_t> raw_asset_ids;
    raw_asset_ids.reserve(256U);
    std::vector<std::string_view> unique_views;
    std::vector<std::uint32_t> row_raw_aid(raw.size());
    timestamp first_day = normalize_day(raw.front().date);
    timestamp last_day = first_day;

    for (std::size_t i = 0U; i < raw.size(); ++i) {
        const auto& row = raw[i];
        const timestamp day = normalize_day(row.date);
        first_day = std::min(first_day, day);
        last_day = std::max(last_day, day);
        if (i >= unique_views.size() && !unique_views.empty() &&
            row.asset == raw[i - unique_views.size()].asset) {
            row_raw_aid[i] = row_raw_aid[i - unique_views.size()];
            continue;
        }
        auto [it, inserted] = raw_asset_ids.try_emplace(
            std::string_view{row.asset},
            static_cast<std::uint32_t>(unique_views.size()));
        if (inserted) {
            unique_views.push_back(std::string_view{row.asset});
        }
        row_raw_aid[i] = it->second;
    }

    const std::size_t asset_count = unique_views.size();
    std::vector<std::size_t> order(asset_count);
    std::iota(order.begin(), order.end(), 0U);
    std::sort(order.begin(), order.end(),
              [&unique_views](const std::size_t a, const std::size_t b) {
                  return unique_views[a] < unique_views[b];
              });
    std::vector<std::string> assets;
    assets.reserve(asset_count);
    std::vector<std::uint32_t> raw_to_sorted(asset_count);
    for (std::size_t idx = 0U; idx < asset_count; ++idx) {
        assets.emplace_back(unique_views[order[idx]]);
        raw_to_sorted[order[idx]] = static_cast<std::uint32_t>(idx);
    }

    const auto num_days =
        static_cast<std::size_t>((last_day - first_day) / day_ns) + 1U;
    result.reserve(num_days * (asset_count + 1U));

    if (asset_count > 0U && num_days <= 4'000'000U / asset_count) {
        std::vector<double> day_weights(num_days * asset_count, 0.0);
        std::vector<unsigned char> has_day(num_days, 0U);
        for (std::size_t i = 0U; i < raw.size(); ++i) {
            const auto& row = raw[i];
            const auto d_idx = static_cast<std::size_t>(
                (normalize_day(row.date) - first_day) / day_ns);
            has_day[d_idx] = 1U;
            const auto aid = raw_to_sorted[row_raw_aid[i]];
            day_weights[d_idx * asset_count + aid] += row.weight;
        }
        std::vector<double> carried(asset_count, 0.0);
        const std::string cash_str{cash_asset};
        for (std::size_t d_idx = 0U; d_idx < num_days; ++d_idx) {
            const timestamp day =
                first_day + static_cast<timestamp>(d_idx) * day_ns;
            if (has_day[d_idx] != 0U) {
                const double* src = day_weights.data() + d_idx * asset_count;
                std::copy(src, src + asset_count, carried.begin());
            }
            double gross = 0.0;
            for (std::size_t a = 0U; a < asset_count; ++a) {
                gross += std::abs(carried[a]);
            }
            double asset_total = 0.0;
            const double inv_gross = gross > 0.0 ? (1.0 / gross) : 0.0;
            for (std::size_t a = 0U; a < asset_count; ++a) {
                const double weight =
                    gross > 0.0 ? (carried[a] * inv_gross) : 0.0;
                asset_total += weight;
                result.push_back({day, assets[a], weight});
            }
            result.push_back({day, cash_str, 1.0 - asset_total});
        }
        return result;
    }

    struct day_bucket {
        std::vector<double> weights;
    };
    std::map<timestamp, day_bucket> totals_by_day;
    timestamp cached_day = 0;
    day_bucket* cached_bucket = nullptr;
    bool has_cache = false;

    for (std::size_t i = 0U; i < raw.size(); ++i) {
        const auto& row = raw[i];
        const timestamp day = normalize_day(row.date);
        if (!has_cache || day != cached_day) {
            auto& bucket = totals_by_day[day];
            if (bucket.weights.empty()) {
                bucket.weights.assign(asset_count, 0.0);
            }
            cached_day = day;
            cached_bucket = &bucket;
            has_cache = true;
        }
        const auto aid = raw_to_sorted[row_raw_aid[i]];
        cached_bucket->weights[aid] += row.weight;
    }

    std::vector<double> carried(asset_count, 0.0);
    const std::string cash_str{cash_asset};
    auto map_it = totals_by_day.begin();
    for (timestamp day = first_day; day <= last_day; day += day_ns) {
        if (map_it != totals_by_day.end() && map_it->first == day) {
            carried = map_it->second.weights;
            ++map_it;
        }
        double gross = 0.0;
        for (std::size_t a = 0U; a < asset_count; ++a) {
            gross += std::abs(carried[a]);
        }
        double asset_total = 0.0;
        const double inv_gross = gross > 0.0 ? (1.0 / gross) : 0.0;
        for (std::size_t a = 0U; a < asset_count; ++a) {
            const double weight = gross > 0.0 ? (carried[a] * inv_gross) : 0.0;
            asset_total += weight;
            result.push_back({day, assets[a], weight});
        }
        result.push_back({day, cash_str, 1.0 - asset_total});
    }
    return result;
}

std::optional<factor_series_result> compute_benchmark_daily_returns(
    const prepared_factor_data& benchmark_source_data,
    const std::string_view period_label) {
    const auto benchmark_label =
        std::find(benchmark_source_data.forward_labels.begin(),
                  benchmark_source_data.forward_labels.end(), period_label);
    if (benchmark_label == benchmark_source_data.forward_labels.end()) {
        return std::nullopt;
    }
    const std::size_t benchmark_column =
        static_cast<std::size_t>(benchmark_label -
                                 benchmark_source_data.forward_labels.begin());

    detail::note_weight_kernel_call();
    const std::size_t n = benchmark_source_data.rows.size();
    factor_return_table benchmark_table;
    benchmark_table.labels = {std::string{period_label}};
    if (n == 0U) {
        return daily_returns_from_cumulative(
            cumulative_from_table(benchmark_table, 0U));
    }

    bool monotonic = true;
    for (std::size_t i = 1U; i < n; ++i) {
        if (benchmark_source_data.rows[i].date <
            benchmark_source_data.rows[i - 1U].date) {
            monotonic = false;
            break;
        }
    }
    std::vector<std::uint32_t> row_date_id(n);
    if (monotonic) {
        benchmark_table.dates.reserve(256U);
        timestamp prev = benchmark_source_data.rows[0].date;
        benchmark_table.dates.push_back(prev);
        std::uint32_t cur = 0U;
        row_date_id[0] = 0U;
        for (std::size_t i = 1U; i < n; ++i) {
            const timestamp d = benchmark_source_data.rows[i].date;
            if (d != prev) {
                prev = d;
                benchmark_table.dates.push_back(d);
                ++cur;
            }
            row_date_id[i] = cur;
        }
    } else {
        benchmark_table.dates.reserve(n);
        for (const auto& row : benchmark_source_data.rows) {
            benchmark_table.dates.push_back(row.date);
        }
        std::sort(benchmark_table.dates.begin(), benchmark_table.dates.end());
        benchmark_table.dates.erase(
            std::unique(benchmark_table.dates.begin(),
                        benchmark_table.dates.end()),
            benchmark_table.dates.end());
        std::unordered_map<timestamp, std::uint32_t> lookup;
        lookup.reserve(benchmark_table.dates.size());
        for (std::size_t i = 0U; i < benchmark_table.dates.size(); ++i) {
            lookup.emplace(benchmark_table.dates[i],
                           static_cast<std::uint32_t>(i));
        }
        for (std::size_t i = 0U; i < n; ++i) {
            row_date_id[i] =
                lookup.find(benchmark_source_data.rows[i].date)->second;
        }
    }

    const std::size_t D = benchmark_table.dates.size();
    std::vector<double> pos_counts(D, 0.0);
    std::vector<double> pos_ret_sums(D, 0.0);
    for (std::size_t i = 0U; i < n; ++i) {
        const auto& src = benchmark_source_data.rows[i];
        const double abs_f = std::abs(src.factor);
        if (abs_f > 0.0 && std::isfinite(abs_f)) {
            const std::size_t d = row_date_id[i];
            pos_counts[d] += 1.0;
            const double rv = src.forward_returns[benchmark_column];
            if (std::isfinite(rv)) {
                pos_ret_sums[d] += rv;
            }
        }
    }
    benchmark_table.values.assign(D, 0.0);
    for (std::size_t d = 0U; d < D; ++d) {
        if (pos_counts[d] > 0.0) {
            benchmark_table.values[d] = pos_ret_sums[d] / pos_counts[d];
        }
    }
    return daily_returns_from_cumulative(
        cumulative_from_table(benchmark_table, 0U));
}

}  // namespace

namespace detail {

factor_series_result factor_cumulative_returns_from_table(
    const factor_return_table& returns,
    const std::string_view period_label) {
    const auto period =
        std::find(returns.labels.begin(), returns.labels.end(), period_label);
    if (period == returns.labels.end()) {
        throw factor_data_error{"period label is absent"};
    }
    const std::size_t label =
        static_cast<std::size_t>(period - returns.labels.begin());
    return cumulative_from_table(returns, label);
}

factor_portfolio_inputs build_factor_portfolio_inputs_from_tables(
    const prepared_factor_data& filtered_factor_data,
    const prepared_factor_data& benchmark_source_data,
    const std::string_view period_label, const bool long_short,
    const bool group_neutral, const bool equal_weight,
    const factor_return_table& returns,
    const std::span<const factor_weight_row> weights) {
    if (weights.size() != filtered_factor_data.rows.size()) {
        throw factor_data_error{
            "factor weights must match the prepared row count"};
    }
    factor_portfolio_inputs inputs;
    const std::size_t label = period_column(filtered_factor_data, period_label);
    inputs.returns = daily_returns_from_cumulative(
        cumulative_from_table(returns, label));

    const auto raw_pos =
        factor_positions_from_weights(filtered_factor_data, period_label, weights);
    static_cast<void>(long_short);
    static_cast<void>(group_neutral);
    static_cast<void>(equal_weight);
    inputs.positions =
        daily_positions(std::span<const factor_weight_row>{raw_pos});
    inputs.benchmark_returns =
        compute_benchmark_daily_returns(benchmark_source_data, period_label);
    return inputs;
}

factor_portfolio_inputs build_factor_portfolio_inputs_from_outputs(
    const prepared_factor_data& filtered_factor_data,
    const prepared_factor_data& benchmark_source_data,
    const std::string_view period_label,
    const factor_return_table& returns,
    const std::span<const factor_weight_row> positions) {
    note_portfolio_input_build();
    factor_portfolio_inputs inputs;
    const std::size_t label = period_column(filtered_factor_data, period_label);
    inputs.returns = daily_returns_from_cumulative(
        cumulative_from_table(returns, label));
    inputs.positions = daily_positions(positions);
    inputs.benchmark_returns =
        compute_benchmark_daily_returns(benchmark_source_data, period_label);
    return inputs;
}

}  // namespace detail

namespace detail {

std::vector<factor_weight_row> factor_positions_from_weights(
    const prepared_factor_data& factor_data,
    const std::string_view period_label,
    const std::span<const factor_weight_row> weights) {
    ensure_period_present(factor_data, period_label);
    if (factor_data.rows.empty()) {
        throw factor_data_error{"factor portfolio selection is empty"};
    }
    const auto days = period_days(period_label);
    note_position_build();
    if (weights.empty()) {
        return {};
    }

    std::unordered_map<std::string_view, std::uint32_t> seen_assets;
    seen_assets.reserve(256U);
    std::vector<std::string_view> unique_views;
    std::vector<std::uint32_t> row_raw_aid(weights.size());
    for (std::size_t i = 0U; i < weights.size(); ++i) {
        const auto& row = weights[i];
        if (i >= unique_views.size() && !unique_views.empty() &&
            row.asset == weights[i - unique_views.size()].asset) {
            row_raw_aid[i] = row_raw_aid[i - unique_views.size()];
            continue;
        }
        auto [it, inserted] = seen_assets.try_emplace(
            std::string_view{row.asset},
            static_cast<std::uint32_t>(unique_views.size()));
        if (inserted) {
            unique_views.push_back(std::string_view{row.asset});
        }
        row_raw_aid[i] = it->second;
    }
    const std::size_t asset_count = unique_views.size();
    std::vector<std::size_t> order(asset_count);
    std::iota(order.begin(), order.end(), 0U);
    std::sort(order.begin(), order.end(),
              [&unique_views](const std::size_t a, const std::size_t b) {
                  return unique_views[a] < unique_views[b];
              });
    std::vector<std::string> assets;
    assets.reserve(asset_count);
    std::vector<std::uint32_t> raw_to_sorted(asset_count);
    for (std::size_t index = 0U; index < asset_count; ++index) {
        assets.emplace_back(unique_views[order[index]]);
        raw_to_sorted[order[index]] = static_cast<std::uint32_t>(index);
    }

    struct compact_weight {
        std::uint32_t asset_id;
        double weight;
    };

    std::vector<timestamp> trade_dates;
    trade_dates.reserve(256U);
    bool monotonic = true;
    for (std::size_t i = 1U; i < weights.size(); ++i) {
        if (weights[i].date < weights[i - 1U].date) {
            monotonic = false;
            break;
        }
    }
    std::vector<std::uint32_t> row_trade_id(weights.size());
    if (monotonic) {
        timestamp prev = weights[0].date;
        trade_dates.push_back(prev);
        std::uint32_t cur = 0U;
        row_trade_id[0] = 0U;
        for (std::size_t i = 1U; i < weights.size(); ++i) {
            if (weights[i].date != prev) {
                prev = weights[i].date;
                trade_dates.push_back(prev);
                ++cur;
            }
            row_trade_id[i] = cur;
        }
    } else {
        for (const auto& row : weights) {
            trade_dates.push_back(row.date);
        }
        std::sort(trade_dates.begin(), trade_dates.end());
        trade_dates.erase(std::unique(trade_dates.begin(), trade_dates.end()),
                          trade_dates.end());
        std::unordered_map<timestamp, std::uint32_t> lookup;
        lookup.reserve(trade_dates.size());
        for (std::size_t i = 0U; i < trade_dates.size(); ++i) {
            lookup.emplace(trade_dates[i], static_cast<std::uint32_t>(i));
        }
        for (std::size_t i = 0U; i < weights.size(); ++i) {
            row_trade_id[i] = lookup.find(weights[i].date)->second;
        }
    }

    const std::size_t T = trade_dates.size();
    std::vector<std::uint32_t> trade_offsets(T + 1U, 0U);
    for (const auto tid : row_trade_id) {
        ++trade_offsets[tid + 1U];
    }
    for (std::size_t t = 0U; t < T; ++t) {
        trade_offsets[t + 1U] += trade_offsets[t];
    }
    std::vector<compact_weight> trade_items(weights.size());
    auto cursor = trade_offsets;
    for (std::size_t i = 0U; i < weights.size(); ++i) {
        const auto aid = raw_to_sorted[row_raw_aid[i]];
        trade_items[cursor[row_trade_id[i]]++] = {aid, weights[i].weight};
    }

    struct active_trade {
        timestamp expires;
        std::uint32_t beg;
        std::uint32_t end;
    };
    std::vector<active_trade> active;
    std::vector<timestamp> all_dates;
    all_dates.reserve(T * 2U);
    for (const timestamp td : trade_dates) {
        all_dates.push_back(td);
        all_dates.push_back(add_business_days(td, days));
    }
    std::sort(all_dates.begin(), all_dates.end());
    all_dates.erase(std::unique(all_dates.begin(), all_dates.end()),
                    all_dates.end());

    std::vector<factor_weight_row> positions;
    if (!assets.empty() &&
        all_dates.size() <=
            std::numeric_limits<std::size_t>::max() / assets.size()) {
        positions.reserve(all_dates.size() * assets.size());
    }
    std::vector<double> totals(assets.size());
    std::size_t trade_pos = 0U;
    for (const timestamp date : all_dates) {
        if (trade_pos < T && trade_dates[trade_pos] == date) {
            active.push_back({add_business_days(date, days),
                              trade_offsets[trade_pos],
                              trade_offsets[trade_pos + 1U]});
            ++trade_pos;
        }
        active.erase(std::remove_if(active.begin(), active.end(),
                                    [date](const active_trade& entry) {
                                        return entry.expires <= date;
                                    }),
                     active.end());
        std::fill(totals.begin(), totals.end(), 0.0);
        for (const auto& entry : active) {
            for (std::uint32_t pos = entry.beg; pos < entry.end; ++pos) {
                totals[trade_items[pos].asset_id] += trade_items[pos].weight;
            }
        }
        double gross = 0.0;
        for (const double value : totals) {
            gross += std::abs(value);
        }
        const double inv_gross = gross > 0.0 ? (1.0 / gross) : 0.0;
        for (std::size_t index = 0U; index < assets.size(); ++index) {
            const double value = gross > 0.0 ? (totals[index] * inv_gross) : 0.0;
            positions.push_back({date, assets[index], value});
        }
    }
    return positions;
}

}  // namespace detail

std::vector<factor_weight_row> factor_positions(
    const prepared_factor_data& factor_data,
    const std::string_view period_label, const bool long_short,
    const bool group_neutral, const bool equal_weight,
    const std::vector<int>& quantiles,
    const std::vector<std::string>& groups,
    std::optional<std::vector<factor_weight_row>> weights) {
    if (quantiles.empty() && groups.empty()) {
        ensure_period_present(factor_data, period_label);
        if (factor_data.rows.empty()) {
            throw factor_data_error{"factor portfolio selection is empty"};
        }
        if (weights.has_value()) {
            return detail::factor_positions_from_weights(
                factor_data, period_label,
                std::span<const factor_weight_row>{*weights});
        }
        const auto computed =
            factor_weights(factor_data, long_short, group_neutral, equal_weight);
        return detail::factor_positions_from_weights(
            factor_data, period_label,
            std::span<const factor_weight_row>{computed});
    }
    auto filtered = filter_rows(factor_data, quantiles, groups, period_label);
    if (!weights.has_value()) {
        weights = factor_weights(filtered, long_short, group_neutral,
                                 equal_weight);
    }
    return detail::factor_positions_from_weights(
        filtered, period_label,
        std::span<const factor_weight_row>{*weights});
}

factor_series_result factor_cumulative_returns(
    const prepared_factor_data& factor_data,
    const std::string_view period_label, const bool long_short,
    const bool group_neutral, const bool equal_weight,
    const std::vector<int>& quantiles,
    const std::vector<std::string>& groups) {
    if (quantiles.empty() && groups.empty()) {
        ensure_period_present(factor_data, period_label);
        if (factor_data.rows.empty()) {
            throw factor_data_error{"factor portfolio selection is empty"};
        }
        const auto table = factor_returns(factor_data, long_short, group_neutral,
                                          equal_weight);
        return detail::factor_cumulative_returns_from_table(table, period_label);
    }
    auto filtered = filter_rows(factor_data, quantiles, groups, period_label);
    const auto table = factor_returns(filtered, long_short, group_neutral,
                                      equal_weight);
    return detail::factor_cumulative_returns_from_table(table, period_label);
}

factor_portfolio_inputs build_factor_portfolio_inputs(
    const prepared_factor_data& factor_data,
    const std::string_view period_label, const bool long_short,
    const bool group_neutral, const bool equal_weight,
    const std::vector<int>& quantiles,
    const std::vector<std::string>& groups) {
    if (quantiles.empty() && groups.empty()) {
        ensure_period_present(factor_data, period_label);
        if (factor_data.rows.empty()) {
            throw factor_data_error{"factor portfolio selection is empty"};
        }
        const auto weights = factor_weights(factor_data, long_short,
                                            group_neutral, equal_weight);
        const auto table = detail::factor_returns_from_weights(
            factor_data, std::span<const factor_weight_row>{weights});
        return detail::build_factor_portfolio_inputs_from_tables(
            factor_data, factor_data, period_label, long_short, group_neutral,
            equal_weight, table, std::span<const factor_weight_row>{weights});
    }
    auto filtered = filter_rows(factor_data, quantiles, groups, period_label);
    const auto weights = factor_weights(filtered, long_short, group_neutral,
                                        equal_weight);
    const auto table = detail::factor_returns_from_weights(
        filtered, std::span<const factor_weight_row>{weights});
    return detail::build_factor_portfolio_inputs_from_tables(
        filtered, factor_data, period_label, long_short, group_neutral,
        equal_weight, table, std::span<const factor_weight_row>{weights});
}

}  // namespace fincore
