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
using factor_research_internal::nan;

namespace {

constexpr timestamp nanoseconds_per_day = 86'400'000'000'000LL;

timestamp utc_day(const timestamp value) {
    timestamp day = value / nanoseconds_per_day;
    if (value % nanoseconds_per_day < 0) {
        --day;
    }
    return day;
}

void append_duration_component(std::string& result,
                               const std::int64_t value,
                               const char* suffix) {
    if (value > 0) {
        result += std::to_string(value);
        result += suffix;
    }
}

std::string timedelta_label(const std::int64_t days,
                            timestamp remainder) {
    constexpr timestamp nanoseconds_per_hour = 3'600'000'000'000LL;
    constexpr timestamp nanoseconds_per_minute = 60'000'000'000LL;
    constexpr timestamp nanoseconds_per_second = 1'000'000'000LL;
    constexpr timestamp nanoseconds_per_millisecond = 1'000'000LL;
    constexpr timestamp nanoseconds_per_microsecond = 1'000LL;

    const auto hours = remainder / nanoseconds_per_hour;
    remainder %= nanoseconds_per_hour;
    const auto minutes = remainder / nanoseconds_per_minute;
    remainder %= nanoseconds_per_minute;
    const auto seconds = remainder / nanoseconds_per_second;
    remainder %= nanoseconds_per_second;
    const auto milliseconds = remainder / nanoseconds_per_millisecond;
    remainder %= nanoseconds_per_millisecond;
    const auto microseconds = remainder / nanoseconds_per_microsecond;
    remainder %= nanoseconds_per_microsecond;

    std::string result;
    append_duration_component(result, days, "D");
    append_duration_component(result, hours, "h");
    append_duration_component(result, minutes, "m");
    append_duration_component(result, seconds, "s");
    append_duration_component(result, milliseconds, "ms");
    append_duration_component(result, microseconds, "us");
    append_duration_component(result, remainder, "ns");
    return result;
}

timestamp utc_day_remainder(const timestamp value) {
    timestamp remainder = value % nanoseconds_per_day;
    if (remainder < 0) {
        remainder += nanoseconds_per_day;
    }
    return remainder;
}

std::string canonical_period_label(
    const dataframe& prices,
    const std::vector<timestamp>& study_dates,
    const int period) {
    const auto& index = prices.get_index();
    std::set<timestamp> observed_days;
    for (const timestamp date : index) {
        observed_days.insert(utc_day(date));
    }
    for (const timestamp date : study_dates) {
        observed_days.insert(utc_day(date));
    }

    const auto period_size = static_cast<std::size_t>(period);
    for (const timestamp date : study_dates) {
        const auto found = std::find(index.begin(), index.end(), date);
        if (found == index.end()) {
            continue;
        }
        const auto row = static_cast<std::size_t>(found - index.begin());
        if (period_size >= index.size() - row) {
            continue;
        }

        const timestamp start = index[row];
        const timestamp end = index[row + period_size];
        if (end <= start) {
            continue;
        }

        const timestamp start_day = utc_day(start);
        const timestamp end_day = utc_day(end);
        const auto first_session = observed_days.lower_bound(start_day);
        const auto last_session = observed_days.lower_bound(end_day);
        const auto trading_days = static_cast<std::int64_t>(
            std::distance(first_session, last_session));

        // The inferred custom calendar treats each observed weekday as active
        // and every missing date within the grid span as a holiday. Thus its
        // sessions between these endpoints are the distinct observed dates
        // in the half-open [start, end) range.
        timestamp wall_clock_remainder =
            utc_day_remainder(end) - utc_day_remainder(start);
        if (wall_clock_remainder < 0) {
            wall_clock_remainder += nanoseconds_per_day;
        }
        return timedelta_label(trading_days, wall_clock_remainder);
    }
    return std::to_string(period) + "D";
}

}  // namespace

namespace factor_research_internal {
std::vector<timestamp> research_study_dates(const dataframe& prices,
                                            const research_spec& spec) {
    std::vector<timestamp> dates;
    for (const timestamp date : prices.get_index()) {
        if (date >= spec.start && date <= spec.end) {
            dates.push_back(date);
        }
    }
    return dates;
}

std::vector<std::string> canonical_period_labels(
    const dataframe& prices,
    const research_spec& spec,
    const std::vector<timestamp>& study_dates) {
    std::vector<std::string> labels;
    labels.reserve(spec.periods.size());
    std::set<std::string> unique_labels;
    for (const int period : spec.periods) {
        const auto label = canonical_period_label(prices, study_dates, period);
        if (!unique_labels.insert(label).second) {
            throw factor_data_error{
                "requested periods map to duplicate forward-return labels"};
        }
        labels.push_back(label);
    }
    return labels;
}

forward_return_table next_open_table(const dataframe& prices,
                                     const research_spec& spec,
                                     const std::vector<std::string>& labels) {
    std::vector<std::string> assets;
    for (const auto& info : prices.get_columns_info<double>()) {
        if (std::get<2>(info) == typeid(double)) {
            assets.emplace_back(std::get<0>(info).c_str());
        }
    }
    if (assets.empty() || prices.get_index().size() < 2U) {
        throw factor_data_error{
            "next-open labels require prices with assets and at least two rows"};
    }
    if (!std::is_sorted(prices.get_index().begin(), prices.get_index().end()) ||
        std::adjacent_find(prices.get_index().begin(),
                           prices.get_index().end()) !=
            prices.get_index().end()) {
        throw factor_data_error{
            "next-open price index must be sorted and duplicate-free"};
    }
    forward_return_table table;
    table.dates = prices.get_index();
    table.assets = assets;
    table.labels = labels;
    std::vector<const std::vector<double>*> columns;
    columns.reserve(assets.size());
    for (const auto& asset : assets) {
        columns.push_back(&prices.get_column<double>(asset.c_str()));
    }
    for (const int period : spec.periods) {
        std::vector<double> values(table.dates.size() * assets.size(), nan);
        for (std::size_t row = 0; row < table.dates.size(); ++row) {
            const std::size_t numerator_row = row +
                                              static_cast<std::size_t>(period) +
                                              1U;
            if (numerator_row >= table.dates.size()) {
                continue;
            }
            for (std::size_t asset = 0; asset < assets.size(); ++asset) {
                const auto& column = *columns[asset];
                const double numerator = column[numerator_row];
                const double denominator = column[row + 1U];
                const double value = numerator / denominator - 1.0;
                values[row * assets.size() + asset] =
                    std::isfinite(value) ? value : nan;
            }
        }
        table.values.push_back(std::move(values));
    }
    return table;
}

}  // namespace factor_research_internal

namespace {
void append_detailed_next_open_horizons(
    const factor_series& panel, const dataframe& prices,
    const research_spec& spec, const std::vector<std::string>& periods,
    research_detailed_detail::label_input& result) {
    const auto& price_dates = prices.get_index();
    const auto price_columns = prices.get_columns_info<double>();
    std::size_t double_column_count = 0U;
    for (const auto& info : price_columns) {
        if (std::get<2>(info) == typeid(double)) {
            ++double_column_count;
        }
    }
    if (double_column_count == 0U || price_dates.size() < 2U) {
        throw factor_data_error{
            "next-open labels require prices with assets and at least two rows"};
    }
    if (!std::is_sorted(price_dates.begin(), price_dates.end()) ||
        std::adjacent_find(price_dates.begin(), price_dates.end()) !=
            price_dates.end()) {
        throw factor_data_error{
            "next-open price index must be sorted and duplicate-free"};
    }

    // Prefer a direct non-owning lookup over all double columns when there
    // are more panel rows than available columns. The alternative keeps only
    // selected assets in the map, which bounds temporary storage for wide
    // price tables with small panels.
    std::unordered_map<std::string_view, const std::vector<double>*>
        price_columns_by_asset;
    if (panel.dates.size() > double_column_count) {
        // The string views point into names owned by price_columns, which
        // stays alive and unchanged until this function returns. Use c_str()
        // for DataFrame's existing lookup semantics; assigning in info order
        // preserves the previous last-match behavior.
        price_columns_by_asset.reserve(double_column_count);
        for (const auto& info : price_columns) {
            if (std::get<2>(info) != typeid(double)) {
                continue;
            }
            const auto& name = std::get<0>(info);
            price_columns_by_asset.insert_or_assign(
                std::string_view{name.c_str()},
                &prices.get_column<double>(name.c_str()));
        }
    } else {
        // These keys refer to strings owned by panel, which remains unchanged
        // for this call. Column-name lookup keeps the same C-string semantics
        // as DataFrame::get_column.
        price_columns_by_asset.reserve(
            std::min(panel.assets.size(), price_columns.size()));
        for (const auto& asset : panel.assets) {
            price_columns_by_asset.try_emplace(std::string_view{asset},
                                               nullptr);
        }
        for (const auto& info : price_columns) {
            if (std::get<2>(info) != typeid(double)) {
                continue;
            }
            const auto& name = std::get<0>(info);
            const auto found = price_columns_by_asset.find(
                std::string_view{name.c_str()});
            if (found != price_columns_by_asset.end()) {
                found->second = &prices.get_column<double>(name.c_str());
            }
        }
    }

    // The input panel need not be sorted. Map grid dates once, then resolve
    // each panel row's date and selected price column before its horizon loop.
    std::unordered_map<timestamp, std::size_t> date_positions;
    date_positions.reserve(price_dates.size());
    for (std::size_t row = 0; row < price_dates.size(); ++row) {
        date_positions.emplace(price_dates[row], row);
    }

    const std::size_t first_output_horizon = result.horizons.size();
    for (std::size_t horizon = 0; horizon < periods.size(); ++horizon) {
        result.horizons.push_back(
            {periods[horizon], std::vector<double>(panel.dates.size(), nan)});
    }

    bool has_cached_date = false;
    timestamp cached_date = 0;
    auto cached_date_position = date_positions.end();
    for (std::size_t row = 0; row < panel.dates.size(); ++row) {
        if (!has_cached_date || panel.dates[row] != cached_date) {
            cached_date = panel.dates[row];
            cached_date_position = date_positions.find(cached_date);
            has_cached_date = true;
        }
        const auto asset = price_columns_by_asset.find(
            std::string_view{panel.assets[row]});
        if (cached_date_position == date_positions.end() ||
            asset == price_columns_by_asset.end() || asset->second == nullptr) {
            continue;
        }
        const std::size_t price_row = cached_date_position->second;
        const auto& column = *asset->second;
        for (std::size_t horizon = 0; horizon < periods.size(); ++horizon) {
            const auto period =
                static_cast<std::size_t>(spec.periods[horizon]);
            const std::size_t numerator_row = price_row + period + 1U;
            if (numerator_row >= price_dates.size()) {
                continue;
            }
            const double value =
                column[numerator_row] / column[price_row + 1U] - 1.0;
            result.horizons[first_output_horizon + horizon].label_values[row] =
                std::isfinite(value) ? value : nan;
        }
    }
}

}  // namespace

using factor_research_internal::canonical_period_labels;
using factor_research_internal::research_study_dates;

research_detailed_detail::label_input
research_detailed_detail::build_detailed_label_input(
    const factor_series& panel, const dataframe& prices,
    const research_spec& spec) {
    if (spec.label != "close_to_close" &&
        spec.label != "next_open_to_open") {
        throw factor_data_error{"unsupported research label: " + spec.label};
    }
    const auto periods = canonical_period_labels(
        prices, spec, research_study_dates(prices, spec));
    research_detailed_detail::label_input result;
    result.periods = periods;
    result.horizons.reserve(periods.size());
    if (spec.label == "close_to_close") {
        auto forward = compute_forward_returns(panel, prices, spec.periods,
                                               std::nullopt, true);
        if (forward.values.size() != periods.size()) {
            throw factor_data_error{
                "price-derived labels must match the requested periods"};
        }
        for (std::size_t horizon = 0; horizon < periods.size(); ++horizon) {
            auto values = std::move(forward.values[horizon]);
            for (double& value : values) {
                if (!std::isfinite(value)) {
                    value = nan;
                }
            }
            result.horizons.push_back(
                {periods[horizon], std::move(values)});
        }
        return result;
    }

    append_detailed_next_open_horizons(panel, prices, spec, periods, result);
    return result;
}


}  // namespace fincore
