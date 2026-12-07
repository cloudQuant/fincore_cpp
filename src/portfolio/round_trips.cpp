#include <fincore/portfolio/round_trips.hpp>

#include <fincore/error.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace fincore {
namespace {

struct transaction_fields {
    std::span<const std::string> symbols;
    std::span<const double> amounts;
    std::span<const double> prices;
};

struct compact_block {
    std::uint32_t sid;
    double amount;
    double price;
    timestamp datetime;
};

struct consolidated_panel {
    std::vector<std::string> symbols;
    std::vector<compact_block> blocks;
};

struct queued_lot {
    double signed_price;
    double quantity;
    timestamp open_datetime;
};

struct round_trip {
    double pnl;
    timestamp open_datetime;
    timestamp close_datetime;
    bool is_long;
    double returns;
    std::string symbol;
    timestamp duration;
};

std::array<std::string, 3U> checked_field_names(
    const std::string_view symbol_column_name,
    const std::string_view amount_column_name,
    const std::string_view price_column_name) {
    std::array<std::string, 3U> names{std::string{symbol_column_name},
                                      std::string{amount_column_name},
                                      std::string{price_column_name}};
    for (const auto& name : names) {
        if (name.empty()) {
            throw input_error{"round-trip field names must not be empty"};
        }
    }
    if (names[0] == names[1] || names[0] == names[2] || names[1] == names[2]) {
        throw input_error{"round-trip field names must be distinct"};
    }
    return names;
}

std::span<const std::string> require_string_column(const dataframe& frame,
                                                    const std::string& name) {
    if (!frame.has_column(name.c_str())) {
        throw input_error{"required string column is absent"};
    }
    const auto columns = frame.get_columns_info<std::string>();
    const auto column = std::ranges::find_if(
        columns, [&name](const auto& info) {
            return std::get<0>(info) == name.c_str() &&
                   std::get<2>(info) == typeid(std::string);
        });
    if (column == columns.end()) {
        throw input_error{"required column is not a string column"};
    }
    const auto& values = frame.get_column<std::string>(name.c_str());
    if (values.size() != frame.get_index().size()) {
        throw input_error{"required string column must match the frame index length"};
    }
    return values;
}

transaction_fields required_transaction_fields(
    const dataframe& transactions,
    const std::string_view symbol_column_name,
    const std::string_view amount_column_name,
    const std::string_view price_column_name) {
    const auto names = checked_field_names(symbol_column_name, amount_column_name,
                                           price_column_name);
    return {require_string_column(transactions, names[0]),
            require_double_column(transactions, names[1]),
            require_double_column(transactions, names[2])};
}

int direction_sign(const double value) {
    if (std::isnan(value)) {
        return 2;
    }
    return (value > 0.0) - (value < 0.0);
}

bool same_direction(const double left, const double right) {
    if (std::isnan(left) || std::isnan(right)) {
        return false;
    }
    return direction_sign(left) == direction_sign(right);
}

bool gap_exceeds(const timestamp earlier,
                 const timestamp later,
                 const std::chrono::nanoseconds max_delta) {
    if (max_delta.count() < 0) {
        return true;
    }
    const auto gap = static_cast<std::uint64_t>(later) -
                     static_cast<std::uint64_t>(earlier);
    return gap > static_cast<std::uint64_t>(max_delta.count());
}

consolidated_panel consolidated_blocks(
    const dataframe& transactions,
    const std::string_view symbol_column_name,
    const std::string_view amount_column_name,
    const std::string_view price_column_name,
    const std::chrono::nanoseconds max_delta) {
    const auto fields = required_transaction_fields(
        transactions, symbol_column_name, amount_column_name, price_column_name);
    const auto& index = transactions.get_index();
    const std::size_t n = index.size();
    consolidated_panel panel;
    if (n == 0U) {
        return panel;
    }

    std::unordered_map<std::string_view, std::uint32_t> raw_sym_map;
    raw_sym_map.reserve(128U);
    std::vector<std::string_view> sym_views;
    std::vector<std::uint32_t> row_raw_sid(n);
    for (std::size_t i = 0U; i < n; ++i) {
        const std::string_view sv{fields.symbols[i]};
        auto [it, ins] = raw_sym_map.try_emplace(
            sv, static_cast<std::uint32_t>(sym_views.size()));
        if (ins) {
            sym_views.push_back(sv);
        }
        row_raw_sid[i] = it->second;
    }
    const std::size_t S = sym_views.size();
    std::vector<std::size_t> sym_order(S);
    std::iota(sym_order.begin(), sym_order.end(), 0U);
    std::sort(sym_order.begin(), sym_order.end(),
              [&sym_views](const std::size_t a, const std::size_t b) {
                  return sym_views[a] < sym_views[b];
              });
    panel.symbols.reserve(S);
    std::vector<std::uint32_t> raw_to_sorted(S);
    for (std::size_t s = 0U; s < S; ++s) {
        panel.symbols.emplace_back(sym_views[sym_order[s]]);
        raw_to_sorted[sym_order[s]] = static_cast<std::uint32_t>(s);
    }

    std::vector<std::uint32_t> row_sid(n);
    for (std::size_t i = 0U; i < n; ++i) {
        row_sid[i] = raw_to_sorted[row_raw_sid[i]];
    }

    std::vector<std::uint32_t> order(n);
    std::iota(order.begin(), order.end(), 0U);
    bool already_sorted = true;
    for (std::size_t i = 1U; i < n; ++i) {
        if (row_sid[i] < row_sid[i - 1U] ||
            (row_sid[i] == row_sid[i - 1U] && index[i] < index[i - 1U])) {
            already_sorted = false;
            break;
        }
    }
    if (!already_sorted) {
        std::sort(order.begin(), order.end(),
                  [&row_sid, &index](const std::uint32_t a,
                                     const std::uint32_t b) {
                      const auto sa = row_sid[a];
                      const auto sb = row_sid[b];
                      if (sa != sb) {
                          return sa < sb;
                      }
                      const auto da = index[a];
                      const auto db = index[b];
                      return (da < db) || (da == db && a < b);
                  });
    }

    panel.blocks.reserve(n);
    for (std::size_t pos = 0U; pos < n;) {
        const std::uint32_t first_idx = order[pos];
        const std::uint32_t first_sid = row_sid[first_idx];
        const timestamp first_dt = index[first_idx];
        double amount = 0.0;
        double notional = 0.0;
        std::size_t end = pos;
        std::uint32_t prev_idx = first_idx;
        do {
            const std::uint32_t cur_idx = order[end];
            const double cur_amt = fields.amounts[cur_idx];
            amount += cur_amt;
            notional += cur_amt * fields.prices[cur_idx];
            prev_idx = cur_idx;
            ++end;
        } while (end < n && row_sid[order[end]] == first_sid &&
                 same_direction(fields.amounts[prev_idx],
                                fields.amounts[order[end]]) &&
                 !gap_exceeds(index[prev_idx], index[order[end]], max_delta));
        const double vwap = amount == 0.0
                                ? std::numeric_limits<double>::quiet_NaN()
                                : notional / amount;
        panel.blocks.push_back({first_sid, amount, vwap, first_dt});
        pos = end;
    }
    return panel;
}

dataframe make_block_frame(const consolidated_panel& panel,
                           const std::string_view amount_column_name,
                           const std::string_view symbol_column_name,
                           const std::string_view price_column_name) {
    const auto& blocks = panel.blocks;
    std::vector<timestamp> index;
    std::vector<std::string> symbols;
    std::vector<double> amounts;
    std::vector<double> prices;
    index.reserve(blocks.size());
    symbols.reserve(blocks.size());
    amounts.reserve(blocks.size());
    prices.reserve(blocks.size());
    for (const auto& block : blocks) {
        index.push_back(block.datetime);
        symbols.push_back(panel.symbols[block.sid]);
        amounts.push_back(block.amount);
        prices.push_back(block.price);
    }

    dataframe result;
    result.load_index(std::move(index));
    const std::string amount_name{amount_column_name};
    const std::string symbol_name{symbol_column_name};
    const std::string price_name{price_column_name};
    result.load_column<double>(amount_name.c_str(), std::move(amounts),
                               hmdf::nan_policy::dont_pad_with_nans);
    result.load_column<std::string>(symbol_name.c_str(), std::move(symbols),
                                    hmdf::nan_policy::dont_pad_with_nans);
    result.load_column<double>(price_name.c_str(), std::move(prices),
                               hmdf::nan_policy::dont_pad_with_nans);
    return result;
}

double amount_sign(const double amount) {
    if (amount > 0.0) {
        return 1.0;
    }
    if (amount < 0.0) {
        return -1.0;
    }
    return amount;
}

bool same_lot_direction(const double signed_price, const double amount) {
    return std::signbit(signed_price) == std::signbit(amount);
}

timestamp checked_duration(const timestamp earlier, const timestamp later) {
    const auto difference = static_cast<std::uint64_t>(later) -
                            static_cast<std::uint64_t>(earlier);
    if (difference >
        static_cast<std::uint64_t>(std::numeric_limits<timestamp>::max())) {
        throw input_error{"round-trip duration cannot be represented by timestamp"};
    }
    return static_cast<timestamp>(difference);
}

std::vector<round_trip> fifo_round_trips(const consolidated_panel& panel) {
    std::vector<round_trip> result;
    result.reserve(panel.blocks.size() / 2U + 1U);
    std::vector<queued_lot> lots;
    lots.reserve(64U);
    std::size_t head = 0U;
    std::uint32_t current_sid = 0U;
    bool has_symbol = false;

    for (const auto& block : panel.blocks) {
        if (!has_symbol || block.sid != current_sid) {
            lots.clear();
            head = 0U;
            current_sid = block.sid;
            has_symbol = true;
        }
        if (std::isnan(block.amount) || block.amount == 0.0 ||
            std::isnan(block.price) || block.price < 0.0) {
            continue;
        }

        const double signed_price = block.price * amount_sign(block.amount);
        double remaining = std::abs(block.amount);
        if (head == lots.size() ||
            same_lot_direction(lots.back().signed_price, block.amount)) {
            lots.push_back({signed_price, remaining, block.datetime});
            continue;
        }

        double pnl = 0.0;
        double invested = 0.0;
        timestamp first_open_datetime{};
        bool matched_any = false;
        while (remaining > 0.0 && head < lots.size() &&
               !same_lot_direction(lots[head].signed_price, signed_price)) {
            queued_lot& previous = lots[head];
            if (!matched_any) {
                first_open_datetime = previous.open_datetime;
                matched_any = true;
            }
            const double matched = std::min(remaining, previous.quantity);
            // Prices carry trade direction, so one formula covers a long closed
            // by a sell and a short closed by a buy.
            pnl += -(signed_price + previous.signed_price) * matched;
            invested += std::abs(previous.signed_price) * matched;

            if (matched == previous.quantity) {
                ++head;
            } else {
                previous.quantity -= matched;
            }
            remaining -= matched;
        }
        if (head == lots.size()) {
            lots.clear();
            head = 0U;
        }
        if (matched_any) {
            result.push_back({pnl,
                              first_open_datetime,
                              block.datetime,
                              signed_price < 0.0,
                              invested != 0.0 ? pnl / invested : 0.0,
                              panel.symbols[block.sid],
                              checked_duration(first_open_datetime, block.datetime)});
        }
        // An over-sized closing block both finishes the old lots and starts a
        // reversed position from the quantity left over.
        if (remaining > 0.0) {
            lots.push_back({signed_price, remaining, block.datetime});
        }
    }
    return result;
}

dataframe make_round_trip_frame(const std::vector<round_trip>& round_trips) {
    std::vector<timestamp> index;
    std::vector<double> pnls;
    std::vector<timestamp> open_datetimes;
    std::vector<timestamp> close_datetimes;
    std::vector<bool> longs;
    std::vector<double> returns;
    std::vector<std::string> symbols;
    std::vector<timestamp> durations;
    index.reserve(round_trips.size());
    pnls.reserve(round_trips.size());
    open_datetimes.reserve(round_trips.size());
    close_datetimes.reserve(round_trips.size());
    longs.reserve(round_trips.size());
    returns.reserve(round_trips.size());
    symbols.reserve(round_trips.size());
    durations.reserve(round_trips.size());
    for (std::size_t position = 0U; position < round_trips.size(); ++position) {
        const auto& value = round_trips[position];
        index.push_back(static_cast<timestamp>(position));
        pnls.push_back(value.pnl);
        open_datetimes.push_back(value.open_datetime);
        close_datetimes.push_back(value.close_datetime);
        longs.push_back(value.is_long);
        returns.push_back(value.returns);
        symbols.push_back(value.symbol);
        durations.push_back(value.duration);
    }

    dataframe result;
    result.load_index(std::move(index));
    result.load_column<double>(round_trip_pnl_column.data(), std::move(pnls),
                               hmdf::nan_policy::dont_pad_with_nans);
    result.load_column<timestamp>(round_trip_open_datetime_column.data(),
                                  std::move(open_datetimes),
                                  hmdf::nan_policy::dont_pad_with_nans);
    result.load_column<timestamp>(round_trip_close_datetime_column.data(),
                                  std::move(close_datetimes),
                                  hmdf::nan_policy::dont_pad_with_nans);
    result.load_column<bool>(round_trip_long_column.data(), std::move(longs),
                             hmdf::nan_policy::dont_pad_with_nans);
    result.load_column<double>(round_trip_return_column.data(), std::move(returns),
                               hmdf::nan_policy::dont_pad_with_nans);
    result.load_column<std::string>(transaction_symbol_column.data(), std::move(symbols),
                                    hmdf::nan_policy::dont_pad_with_nans);
    result.load_column<timestamp>(round_trip_duration_column.data(), std::move(durations),
                                  hmdf::nan_policy::dont_pad_with_nans);
    return result;
}

}  // namespace

dataframe groupby_consecutive_transactions(
    const dataframe& transactions,
    const std::chrono::nanoseconds max_delta,
    const std::string_view symbol_column_name,
    const std::string_view amount_column_name,
    const std::string_view price_column_name) {
    return make_block_frame(consolidated_blocks(transactions, symbol_column_name,
                                                amount_column_name, price_column_name,
                                                max_delta),
                            amount_column_name, symbol_column_name, price_column_name);
}

dataframe extract_round_trips(
    const dataframe& transactions,
    const std::chrono::nanoseconds max_delta,
    const std::string_view symbol_column_name,
    const std::string_view amount_column_name,
    const std::string_view price_column_name) {
    const auto blocks = consolidated_blocks(transactions, symbol_column_name,
                                            amount_column_name, price_column_name,
                                            max_delta);
    return make_round_trip_frame(fifo_round_trips(blocks));
}

namespace {

constexpr double rt_nan = std::numeric_limits<double>::quiet_NaN();
constexpr double nanoseconds_per_day_double = 86'400'000'000'000.0;

double rt_mean(const std::vector<double>& values) {
    double total = 0.0;
    std::size_t valid_count = 0U;
    for (const double value : values) {
        if (!std::isnan(value)) {
            total += value;
            ++valid_count;
        }
    }
    return valid_count == 0U
               ? rt_nan
               : total / static_cast<double>(valid_count);
}

double rt_median(std::vector<double> values) {
    std::erase_if(values, [](const double value) { return std::isnan(value); });
    if (values.empty()) {
        return rt_nan;
    }
    const std::size_t middle = values.size() / 2U;
    std::nth_element(values.begin(),
                     values.begin() + static_cast<std::ptrdiff_t>(middle),
                     values.end());
    if (values.size() % 2U != 0U) {
        return values[middle];
    }
    const double lower = *std::max_element(
        values.begin(), values.begin() + static_cast<std::ptrdiff_t>(middle));
    return (lower + values[middle]) / 2.0;
}

double rt_sum(const std::vector<double>& values) {
    double total = 0.0;
    for (const double value : values) {
        if (!std::isnan(value)) {
            total += value;
        }
    }
    return total;
}

std::vector<double> rt_filter(const std::vector<double>& values,
                              const bool positive) {
    std::vector<double> result;
    for (const double value : values) {
        if (positive ? value > 0.0 : value < 0.0) {
            result.push_back(value);
        }
    }
    return result;
}

std::vector<double> pnl_stats(const std::vector<double>& values,
                              const std::vector<double>& durations) {
    static_cast<void>(durations);
    const auto positive = rt_filter(values, true);
    const auto negative = rt_filter(values, false);
    const double gross_profit = rt_sum(positive);
    const double gross_loss = rt_sum(negative);
    const double profit_factor =
        gross_loss != 0.0 ? gross_profit / std::fabs(gross_loss) : rt_nan;
    const double average_winning = rt_mean(positive);
    const double average_losing = rt_mean(negative);
    const double ratio =
        !std::isnan(average_losing) && std::fabs(average_losing) != 0.0
            ? average_winning / std::fabs(average_losing)
            : rt_nan;
    double maximum = rt_nan;
    double minimum = rt_nan;
    for (const double value : values) {
        if (std::isnan(value)) {
            continue;
        }
        maximum = std::isnan(maximum) ? value : std::max(maximum, value);
        minimum = std::isnan(minimum) ? value : std::min(minimum, value);
    }
    return {rt_sum(values), gross_profit, gross_loss, profit_factor,
            rt_mean(values), average_winning, average_losing, ratio, maximum,
            minimum};
}

std::vector<double> summary_stats(const std::vector<double>& values,
                                 const std::vector<double>& durations) {
    static_cast<void>(durations);
    double non_nan_count = 0.0;
    double winners = 0.0;
    double losers = 0.0;
    double even = 0.0;
    for (const double value : values) {
        if (std::isnan(value)) {
            continue;
        }
        ++non_nan_count;
        if (value > 0.0) {
            ++winners;
        } else if (value < 0.0) {
            ++losers;
        } else {
            ++even;
        }
    }
    const double row_count = static_cast<double>(values.size());
    return {non_nan_count, row_count > 0.0 ? winners / row_count : rt_nan,
            winners, losers, even};
}

std::vector<double> duration_stats(const std::vector<double>& values,
                                   const std::vector<double>& durations) {
    static_cast<void>(values);
    double sum = 0.0;
    std::size_t valid_count = 0U;
    double maximum = rt_nan;
    double minimum = rt_nan;
    for (const double value : durations) {
        if (std::isnan(value)) {
            continue;
        }
        sum += value;
        ++valid_count;
        maximum = std::isnan(maximum) ? value : std::max(maximum, value);
        minimum = std::isnan(minimum) ? value : std::min(minimum, value);
    }
    const double average = valid_count == 0U
                               ? rt_nan
                               : sum / static_cast<double>(valid_count);
    return {average, rt_median(durations), maximum, minimum};
}

std::vector<double> return_stats(const std::vector<double>& values,
                                 const std::vector<double>& durations) {
    static_cast<void>(durations);
    const auto positive = rt_filter(values, true);
    const auto negative = rt_filter(values, false);
    double maximum = rt_nan;
    double minimum = rt_nan;
    for (const double value : values) {
        if (std::isnan(value)) {
            continue;
        }
        maximum = std::isnan(maximum) ? value : std::max(maximum, value);
        minimum = std::isnan(minimum) ? value : std::min(minimum, value);
    }
    return {rt_mean(values), rt_mean(positive), rt_mean(negative),
            rt_median(values), rt_median(positive), rt_median(negative),
            maximum, minimum};
}

struct rt_row_data {
    std::vector<double> values;
    std::vector<double> return_values;
    std::vector<double> durations;
    double group_span_days{0.0};
};

template <typename T>
const std::vector<T>& require_typed_vector_column(
    const dataframe& frame, const std::string_view raw_name,
    const std::string_view type_label) {
    if (raw_name.empty()) {
        throw input_error{"round-trip column name must not be empty"};
    }
    if (raw_name.find('\0') != std::string_view::npos) {
        throw input_error{"column name must not contain an embedded NUL"};
    }
    const std::string name{raw_name};
    if (!frame.has_column(name.c_str())) {
        throw input_error{"required " + std::string{type_label} +
                          " column is absent: " + name};
    }
    const auto columns = frame.get_columns_info<T>();
    const auto column = std::ranges::find_if(
        columns, [&name](const auto& info) {
            return std::get<0>(info) == name.c_str() &&
                   std::get<2>(info) == typeid(T);
        });
    if (column == columns.end()) {
        throw input_error{"required column is not a " +
                          std::string{type_label} + " column: " + name};
    }
    const auto& values = frame.get_column<T>(name.c_str());
    if (values.size() != frame.get_index().size()) {
        throw input_error{
            "round-trip columns must match the frame index length"};
    }
    return values;
}

}  // namespace

round_trip_stats gen_round_trip_stats(
    const dataframe& round_trips, const std::string_view pnl_column_name,
    const std::string_view returns_column_name,
    const std::string_view long_column_name,
    const std::string_view symbol_column_name,
    const std::string_view open_column_name,
    const std::string_view close_column_name) {
    if (pnl_column_name.empty() || returns_column_name.empty() ||
        long_column_name.empty() || symbol_column_name.empty() ||
        open_column_name.empty() || close_column_name.empty()) {
        throw input_error{"round-trip column name must not be empty"};
    }
    if (pnl_column_name.find('\0') != std::string_view::npos ||
        returns_column_name.find('\0') != std::string_view::npos ||
        long_column_name.find('\0') != std::string_view::npos ||
        symbol_column_name.find('\0') != std::string_view::npos ||
        open_column_name.find('\0') != std::string_view::npos ||
        close_column_name.find('\0') != std::string_view::npos) {
        throw input_error{"column name must not contain an embedded NUL"};
    }
    if (round_trips.get_index().empty()) {
        return round_trip_stats{};
    }
    const auto pnls = require_double_column(round_trips, pnl_column_name);
    const auto returns =
        require_double_column(round_trips, returns_column_name);
    const auto& longs =
        require_typed_vector_column<bool>(round_trips, long_column_name, "bool");
    const auto& symbols = require_typed_vector_column<std::string>(
        round_trips, symbol_column_name, "string");
    const auto& opens = require_typed_vector_column<timestamp>(
        round_trips, open_column_name, "timestamp");
    const auto& closes = require_typed_vector_column<timestamp>(
        round_trips, close_column_name, "timestamp");

    round_trip_stats result;
    if (pnls.empty()) {
        return result;
    }

    std::vector<double> durations(opens.size());
    for (std::size_t position = 0; position < opens.size(); ++position) {
        durations[position] =
            static_cast<double>(closes[position] - opens[position]) /
            nanoseconds_per_day_double;
    }

    auto group_values = [&](const int group) {
        rt_row_data data;
        timestamp minimum_open = std::numeric_limits<timestamp>::max();
        timestamp maximum_close = std::numeric_limits<timestamp>::min();
        for (std::size_t position = 0; position < pnls.size(); ++position) {
            const bool is_long = longs[position];
            if (group == 0 || (group == 1 && !is_long) ||
                (group == 2 && is_long)) {
                data.values.push_back(pnls[position]);
                data.return_values.push_back(returns[position]);
                data.durations.push_back(durations[position]);
                minimum_open = std::min(minimum_open, opens[position]);
                maximum_close = std::max(maximum_close, closes[position]);
            }
        }
        if (!data.values.empty()) {
            data.group_span_days =
                static_cast<double>(maximum_close - minimum_open) /
                nanoseconds_per_day_double;
        }
        return data;
    };

    std::vector<std::pair<std::string, rt_row_data>> groups{
        {"All trades", group_values(0)}, {"short", group_values(1)},
        {"long", group_values(2)}};

    auto fill_table = [&](round_trip_stat_table& table,
                          const std::vector<std::string>& columns,
                          const int family) {
        table.column_labels = columns;
        for (const auto& [label, data] : groups) {
            if (data.values.empty()) {
                continue;
            }
            std::vector<double> row;
            if (family == 0) {
                row = pnl_stats(data.values, data.durations);
            } else if (family == 1) {
                row = summary_stats(data.values, data.durations);
            } else if (family == 2) {
                row = duration_stats(data.values, data.durations);
                const double count = static_cast<double>(data.values.size());
                const double per_day = data.group_span_days > 0.0
                                           ? count / data.group_span_days
                                           : rt_nan;
                const double per_month =
                    data.group_span_days > 0.0
                        ? count / (data.group_span_days / 21.0)
                        : rt_nan;
                row.push_back(per_day);
                row.push_back(per_month);
            } else {
                row = return_stats(data.return_values, data.durations);
            }
            table.row_labels.push_back(label);
            table.values.push_back(std::move(row));
        }
    };

    fill_table(result.pnl, {"Total profit", "Gross profit", "Gross loss",
                            "Profit factor", "Avg. trade net profit",
                            "Avg. winning trade", "Avg. losing trade",
                            "Ratio Avg. Win:Avg. Loss", "Largest winning trade",
                            "Largest losing trade"},
               0);
    fill_table(result.summary, {"Total number of round_trips",
                                "Percent profitable", "Winning round_trips",
                                "Losing round_trips", "Even round_trips"},
               1);
    fill_table(result.duration, {"Avg duration", "Median duration",
                                 "Longest duration", "Shortest duration",
                                 "Avg # round_trips per day",
                                 "Avg # round_trips per month"},
               2);
    fill_table(result.returns, {"Avg returns all round_trips",
                                "Avg returns winning", "Avg returns losing",
                                "Median returns all round_trips",
                                "Median returns winning",
                                "Median returns losing",
                                "Largest winning trade",
                                "Largest losing trade"},
               3);

    std::unordered_map<std::string_view, std::uint32_t> sym_ids;
    sym_ids.reserve(128U);
    std::vector<std::string_view> sym_views;
    std::vector<std::vector<double>> sym_buckets;
    for (std::size_t position = 0; position < returns.size(); ++position) {
        const std::string_view sv{symbols[position]};
        auto [it, ins] = sym_ids.try_emplace(
            sv, static_cast<std::uint32_t>(sym_views.size()));
        if (ins) {
            sym_views.push_back(sv);
            sym_buckets.emplace_back();
        }
        sym_buckets[it->second].push_back(returns[position]);
    }
    std::vector<std::size_t> sym_order(sym_views.size());
    std::iota(sym_order.begin(), sym_order.end(), 0U);
    std::sort(sym_order.begin(), sym_order.end(),
              [&sym_views](const std::size_t a, const std::size_t b) {
                  return sym_views[a] < sym_views[b];
              });
    const std::array<const char*, 8> symbol_stats{
        "Avg returns all round_trips", "Avg returns winning",
        "Avg returns losing", "Median returns all round_trips",
        "Median returns winning", "Median returns losing", "max", "min"};
    result.symbol_stat_labels.assign(symbol_stats.begin(), symbol_stats.end());
    result.symbol_values.assign(8U, {});
    result.symbol_labels.reserve(sym_order.size());
    for (auto& col : result.symbol_values) {
        col.reserve(sym_order.size());
    }
    for (const std::size_t sid : sym_order) {
        result.symbol_labels.emplace_back(sym_views[sid]);
        const auto stats = return_stats(sym_buckets[sid], {});
        for (std::size_t index = 0; index < 8U; ++index) {
            result.symbol_values[index].push_back(stats[index]);
        }
    }
    return result;
}

dataframe apply_sector_mappings_to_round_trips(
    const dataframe& round_trips,
    const std::map<std::string, std::string>& sector_mappings) {
    dataframe result;
    std::vector<timestamp> index = round_trips.get_index();
    result.load_index(std::move(index));
    for (const auto& info : round_trips.get_columns_info<double>()) {
        if (std::get<2>(info) != typeid(double)) {
            continue;
        }
        const std::string name{std::get<0>(info).c_str()};
        const auto& values = round_trips.get_column<double>(name.c_str());
        result.load_column<double>(name.c_str(),
                                   std::vector<double>(values.begin(),
                                                       values.end()),
                                   hmdf::nan_policy::dont_pad_with_nans);
    }
    bool has_symbol = false;
    for (const auto& info : round_trips.get_columns_info<std::string>()) {
        if (std::get<2>(info) != typeid(std::string)) {
            continue;
        }
        const std::string name{std::get<0>(info).c_str()};
        if (name == "sector") {
            continue;
        }
        const auto& values = round_trips.get_column<std::string>(name.c_str());
        if (name == "symbol") {
            has_symbol = true;
        }
        result.load_column<std::string>(name.c_str(),
                                        std::vector<std::string>(values.begin(),
                                                                 values.end()),
                                        hmdf::nan_policy::dont_pad_with_nans);
    }
    if (has_symbol) {
        const auto& symbols =
            round_trips.get_column<std::string>("symbol");
        std::vector<std::string> sectors;
        sectors.reserve(symbols.size());
        for (const auto& symbol : symbols) {
            const auto found = sector_mappings.find(symbol);
            sectors.push_back(found != sector_mappings.end() ? found->second
                                                             : std::string{});
        }
        result.load_column<std::string>("sector", std::move(sectors),
                                        hmdf::nan_policy::dont_pad_with_nans);
    }
    return result;
}

std::vector<round_trip_transaction> add_closing_transactions(
    const dataframe& positions,
    const std::span<const round_trip_transaction> transactions) {
    std::vector<round_trip_transaction> result(transactions.begin(),
                                               transactions.end());
    if (positions.get_index().empty()) {
        std::erase_if(result, [](const round_trip_transaction& transaction) {
            return transaction.amount == 0.0;
        });
        return result;
    }
    const std::string cash_name{cash_column};
    if (positions.has_column(cash_name.c_str())) {
        static_cast<void>(require_double_column(positions, cash_column));
    }
    std::map<std::string, double> ending_amounts;
    for (const auto& transaction : transactions) {
        ending_amounts[transaction.symbol] += transaction.amount;
    }
    const timestamp end_date =
        positions.get_index().back() + 1'000'000'000LL;
    for (const auto& info : positions.get_columns_info<double>()) {
        if (std::get<2>(info) != typeid(double)) {
            continue;
        }
        const std::string name{std::get<0>(info).c_str()};
        if (name == cash_column) {
            continue;
        }
        const auto& values = positions.get_column<double>(name.c_str());
        if (values.size() != positions.get_index().size()) {
            throw input_error{
                "numeric position columns must match the frame index length"};
        }
        const double ending_value = values.back();
        if (std::isnan(ending_value) || ending_value == 0.0) {
            continue;
        }
        const double ending_amount = ending_amounts[name];
        if (std::abs(ending_amount) < 1e-6) {
            continue;
        }
        result.push_back({end_date, name, -ending_amount,
                          ending_value / ending_amount});
    }
    std::erase_if(result, [](const round_trip_transaction& transaction) {
        return transaction.amount == 0.0;
    });
    return result;
}

long_short_aggregate agg_all_long_short(
    const dataframe& round_trips, const std::string_view column,
    const std::span<const round_trip_statistic> statistics) {
    const auto values = require_double_column(round_trips, column);
    const auto& long_flags =
        require_typed_vector_column<bool>(round_trips, round_trip_long_column,
                                          "bool");
    std::vector<double> all;
    std::vector<double> long_trades;
    std::vector<double> short_trades;
    for (std::size_t row = 0; row < values.size(); ++row) {
        all.push_back(values[row]);
        (long_flags[row] ? long_trades : short_trades).push_back(values[row]);
    }
    long_short_aggregate result;
    for (const auto& statistic : statistics) {
        if (!statistic.compute) {
            throw input_error{"round_trip statistic must be callable"};
        }
        result.statistic_names.push_back(statistic.name);
        result.all_trades.push_back(statistic.compute(all));
        result.long_trades.push_back(
            long_trades.empty()
                ? std::nan("")
                : statistic.compute(long_trades));
        result.short_trades.push_back(
            short_trades.empty()
                ? std::nan("")
                : statistic.compute(short_trades));
    }
    return result;
}

}  // namespace fincore
