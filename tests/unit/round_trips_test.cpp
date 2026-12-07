#include <fincore/calendar.hpp>
#include <fincore/portfolio/round_trips.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <map>
#include <span>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>
#include <typeindex>
#include <vector>

namespace {

constexpr fincore::timestamp jan_2_2024_09 = 1704186000000000000LL;
constexpr auto hour = std::chrono::hours{1};
constexpr double nan = std::numeric_limits<double>::quiet_NaN();
constexpr double infinity = std::numeric_limits<double>::infinity();

using namespace std::chrono_literals;

fincore::timestamp at(const std::chrono::nanoseconds offset) {
    return jan_2_2024_09 + offset.count();
}

// An expected NaN or infinity is an assertion about the marker itself, not a value
// to approximate: only finite expectations get the tolerance, so a case that should
// produce "not measurable" cannot pass by producing a large number instead.
void expect_double_values(const std::vector<double>& actual,
                          const std::vector<double>& expected) {
    ASSERT_EQ(actual.size(), expected.size());
    for (std::size_t position = 0U; position < expected.size(); ++position) {
        if (std::isnan(expected[position])) {
            EXPECT_TRUE(std::isnan(actual[position])) << "position " << position;
        } else if (std::isinf(expected[position])) {
            EXPECT_EQ(actual[position], expected[position]) << "position " << position;
        } else {
            EXPECT_NEAR(actual[position], expected[position], 1.0e-12)
                << "position " << position;
        }
    }
}

void expect_schema(
    const fincore::dataframe& frame,
    const std::vector<std::pair<std::string_view, std::type_index>>& expected) {
    const auto columns =
        frame.get_columns_info<double, std::string, bool, fincore::timestamp>();
    ASSERT_EQ(columns.size(), expected.size());
    EXPECT_EQ(frame.shape().second, expected.size());
    for (std::size_t position = 0U; position < expected.size(); ++position) {
        EXPECT_STREQ(std::get<0>(columns[position]).c_str(),
                     std::string{expected[position].first}.c_str());
        EXPECT_EQ(std::get<2>(columns[position]), expected[position].second);
    }
}

fincore::dataframe transactions(
    std::vector<fincore::timestamp> index,
    std::vector<std::string> symbols,
    std::vector<double> amounts,
    std::vector<double> prices) {
    fincore::dataframe result;
    result.load_index(std::move(index));
    result.load_column<std::string>("symbol", std::move(symbols),
                                    hmdf::nan_policy::dont_pad_with_nans);
    result.load_column<double>("amount", std::move(amounts),
                               hmdf::nan_policy::dont_pad_with_nans);
    result.load_column<double>("price", std::move(prices),
                               hmdf::nan_policy::dont_pad_with_nans);
    return result;
}

fincore::dataframe interleaved_transactions() {
    return transactions(
        {at(0ns), at(2 * hour), at(4 * hour), at(6 * hour), at(hour),
         at(3 * hour)},
        {"A", "A", "A", "A", "B", "B"}, {2.0, 2.0, -3.0, -1.0, -2.0, 2.0},
        {10.0, 20.0, 25.0, 5.0, 30.0, 20.0});
}

TEST(RoundTrips, ConsolidatesInterleavedSymbolsIntoTypedBlocks) {
    const auto blocks = fincore::groupby_consecutive_transactions(
        interleaved_transactions());

    EXPECT_EQ(blocks.get_index(),
              (std::vector<fincore::timestamp>{at(0ns), at(4 * hour), at(hour),
                                                at(3 * hour)}));
    expect_schema(blocks, {{"amount", typeid(double)},
                           {"symbol", typeid(std::string)},
                           {"price", typeid(double)}});
    EXPECT_EQ(blocks.get_column<std::string>("symbol"),
              (std::vector<std::string>{"A", "A", "B", "B"}));
    expect_double_values(blocks.get_column<double>("amount"), {4.0, -4.0, -2.0, 2.0});
    expect_double_values(blocks.get_column<double>("price"), {15.0, 20.0, 30.0, 20.0});
}

TEST(RoundTrips, ExtractsFifoRoundTripsWithDocumentedSchema) {
    const auto result = fincore::extract_round_trips(interleaved_transactions());

    EXPECT_EQ(result.get_index(), (std::vector<fincore::timestamp>{0, 1}));
    expect_schema(result, {{"pnl", typeid(double)},
                           {"open_dt", typeid(fincore::timestamp)},
                           {"close_dt", typeid(fincore::timestamp)},
                           {"long", typeid(bool)},
                           {"rt_returns", typeid(double)},
                           {"symbol", typeid(std::string)},
                           {"duration", typeid(fincore::timestamp)}});
    expect_double_values(result.get_column<double>("pnl"), {20.0, 20.0});
    EXPECT_EQ(result.get_column<fincore::timestamp>("open_dt"),
              (std::vector<fincore::timestamp>{at(0ns), at(hour)}));
    EXPECT_EQ(result.get_column<fincore::timestamp>("close_dt"),
              (std::vector<fincore::timestamp>{at(4 * hour), at(3 * hour)}));
    EXPECT_EQ(result.get_column<bool>("long"), (std::vector<bool>{true, false}));
    expect_double_values(result.get_column<double>("rt_returns"),
                         {1.0 / 3.0, 1.0 / 3.0});
    EXPECT_EQ(result.get_column<std::string>("symbol"),
              (std::vector<std::string>{"A", "B"}));
    EXPECT_EQ(result.get_column<fincore::timestamp>("duration"),
              (std::vector<fincore::timestamp>{
                  std::chrono::duration_cast<std::chrono::nanoseconds>(4 * hour).count(),
                  std::chrono::duration_cast<std::chrono::nanoseconds>(2 * hour).count()}));
}

TEST(RoundTrips, HonorsMaxDeltaAndStableTimestampTieOrdering) {
    const auto blocks = fincore::groupby_consecutive_transactions(transactions(
        {at(0ns), at(8 * hour), at(16 * hour + 1ns), at(24 * hour), at(24 * hour)},
        {"A", "A", "A", "B", "B"}, {1.0, 1.0, 1.0, 1.0, -1.0},
        {10.0, 20.0, 30.0, 40.0, 50.0}));

    EXPECT_EQ(blocks.get_index(),
              (std::vector<fincore::timestamp>{at(0ns), at(16 * hour + 1ns),
                                                at(24 * hour), at(24 * hour)}));
    EXPECT_EQ(blocks.get_column<std::string>("symbol"),
              (std::vector<std::string>{"A", "A", "B", "B"}));
    expect_double_values(blocks.get_column<double>("amount"), {2.0, 1.0, 1.0, -1.0});
    expect_double_values(blocks.get_column<double>("price"), {15.0, 30.0, 40.0, 50.0});

    const auto negative_delta = fincore::groupby_consecutive_transactions(
        transactions({at(0ns), at(0ns)}, {"A", "A"}, {1.0, 1.0}, {10.0, 20.0}),
        -1ns);
    EXPECT_EQ(negative_delta.get_index(),
              (std::vector<fincore::timestamp>{at(0ns), at(0ns)}));
    expect_double_values(negative_delta.get_column<double>("price"), {10.0, 20.0});
}

TEST(RoundTrips, HandlesCrossingsAndPartialFillsAsSeparateEvents) {
    const auto crossing = fincore::extract_round_trips(transactions(
        {at(0ns), at(24 * hour), at(48 * hour)}, {"A", "A", "A"},
        {2.0, -4.0, 3.0}, {10.0, 15.0, 20.0}));
    expect_double_values(crossing.get_column<double>("pnl"), {10.0, -10.0});
    EXPECT_EQ(crossing.get_column<bool>("long"), (std::vector<bool>{true, false}));
    expect_double_values(crossing.get_column<double>("rt_returns"), {0.5, -1.0 / 3.0});

    const auto partial = fincore::extract_round_trips(transactions(
        {at(0ns), at(hour), at(10 * hour)}, {"A", "A", "A"}, {3.0, -1.0, -2.0},
        {10.0, 12.0, 12.0}));
    EXPECT_EQ(partial.get_index(), (std::vector<fincore::timestamp>{0, 1}));
    expect_double_values(partial.get_column<double>("pnl"), {2.0, 4.0});
    EXPECT_EQ(partial.get_column<fincore::timestamp>("close_dt"),
              (std::vector<fincore::timestamp>{at(hour), at(10 * hour)}));
}

TEST(RoundTrips, PreservesZeroAndNonfiniteArithmeticAndSkipsNegativePrices) {
    const auto zero_invested = fincore::extract_round_trips(
        transactions({at(0ns), at(hour)}, {"A", "A"}, {1.0, -1.0}, {0.0, 5.0}));
    expect_double_values(zero_invested.get_column<double>("pnl"), {5.0});
    expect_double_values(zero_invested.get_column<double>("rt_returns"), {0.0});

    const auto negative_price = fincore::extract_round_trips(
        transactions({at(0ns), at(hour)}, {"A", "A"}, {1.0, -1.0}, {-1.0, 5.0}));
    EXPECT_TRUE(negative_price.get_index().empty());

    const auto nonfinite = fincore::groupby_consecutive_transactions(transactions(
        {at(0ns), at(hour), at(2 * hour), at(3 * hour)}, {"A", "A", "B", "B"},
        {1.0, 1.0, 1.0, 1.0}, {nan, 1.0, infinity, 1.0}));
    expect_double_values(nonfinite.get_column<double>("price"), {nan, infinity});
}

TEST(RoundTrips, PreservesPythonSignedZeroVwapAndFifoDirection) {
    const auto zero_sell = transactions({at(0ns), at(9 * hour)}, {"A", "A"},
                                        {1.0, -1.0}, {10.0, 0.0});
    const auto sell_blocks = fincore::groupby_consecutive_transactions(zero_sell);
    const auto& sell_prices = sell_blocks.get_column<double>("price");
    ASSERT_EQ(sell_prices.size(), 2U);
    EXPECT_EQ(sell_prices[1], 0.0);
    EXPECT_TRUE(std::signbit(sell_prices[1]));
    const auto sell_events = fincore::extract_round_trips(zero_sell);
    EXPECT_TRUE(sell_events.get_index().empty());
    expect_schema(sell_events, {{"pnl", typeid(double)},
                                {"open_dt", typeid(fincore::timestamp)},
                                {"close_dt", typeid(fincore::timestamp)},
                                {"long", typeid(bool)},
                                {"rt_returns", typeid(double)},
                                {"symbol", typeid(std::string)},
                                {"duration", typeid(fincore::timestamp)}});

    const auto zero_buy = transactions({at(0ns), at(9 * hour)}, {"A", "A"},
                                       {-1.0, 1.0}, {10.0, 0.0});
    const auto buy_blocks = fincore::groupby_consecutive_transactions(zero_buy);
    const auto& buy_prices = buy_blocks.get_column<double>("price");
    ASSERT_EQ(buy_prices.size(), 2U);
    EXPECT_EQ(buy_prices[1], 0.0);
    EXPECT_FALSE(std::signbit(buy_prices[1]));
    const auto buy_events = fincore::extract_round_trips(zero_buy);
    EXPECT_EQ(buy_events.get_index(), (std::vector<fincore::timestamp>{0}));
    expect_double_values(buy_events.get_column<double>("pnl"), {10.0});
    EXPECT_EQ(buy_events.get_column<bool>("long"), (std::vector<bool>{false}));
    expect_double_values(buy_events.get_column<double>("rt_returns"), {1.0});
}

TEST(RoundTrips, RejectsUnrepresentableDuration) {
    const auto earliest = std::numeric_limits<fincore::timestamp>::min() + 1;
    const auto latest = std::numeric_limits<fincore::timestamp>::max();
    EXPECT_THROW(fincore::extract_round_trips(
                     transactions({earliest, latest}, {"A", "A"}, {1.0, -1.0},
                                  {10.0, 20.0})),
                 fincore::input_error);
}

TEST(RoundTrips, PopulatedOneDirectionInputReturnsTypedEmptyEvents) {
    const auto result = fincore::extract_round_trips(transactions(
        {at(0ns), at(hour), at(10 * hour)}, {"A", "A", "A"}, {1.0, 2.0, 3.0},
        {10.0, 20.0, 30.0}));

    EXPECT_TRUE(result.get_index().empty());
    expect_schema(result, {{"pnl", typeid(double)},
                           {"open_dt", typeid(fincore::timestamp)},
                           {"close_dt", typeid(fincore::timestamp)},
                           {"long", typeid(bool)},
                           {"rt_returns", typeid(double)},
                           {"symbol", typeid(std::string)},
                           {"duration", typeid(fincore::timestamp)}});
}

TEST(RoundTrips, SupportsTypedEmptyCustomColumnsAndZeroVwap) {
    const auto empty = transactions({}, {}, {}, {});
    const auto empty_blocks = fincore::groupby_consecutive_transactions(empty);
    EXPECT_TRUE(empty_blocks.get_index().empty());
    expect_schema(empty_blocks, {{"amount", typeid(double)},
                                  {"symbol", typeid(std::string)},
                                  {"price", typeid(double)}});

    const auto empty_events = fincore::extract_round_trips(empty);
    EXPECT_TRUE(empty_events.get_index().empty());
    expect_schema(empty_events, {{"pnl", typeid(double)},
                                  {"open_dt", typeid(fincore::timestamp)},
                                  {"close_dt", typeid(fincore::timestamp)},
                                  {"long", typeid(bool)},
                                  {"rt_returns", typeid(double)},
                                  {"symbol", typeid(std::string)},
                                  {"duration", typeid(fincore::timestamp)}});

    auto custom = transactions({at(0ns), at(hour)}, {"A", "A"}, {1.0, 1.0},
                               {10.0, -10.0});
    custom.load_column<std::string>("ticker", custom.get_column<std::string>("symbol"),
                                    hmdf::nan_policy::dont_pad_with_nans);
    custom.load_column<double>("quantity", custom.get_column<double>("amount"),
                               hmdf::nan_policy::dont_pad_with_nans);
    custom.load_column<double>("execution", custom.get_column<double>("price"),
                               hmdf::nan_policy::dont_pad_with_nans);
    const auto blocks = fincore::groupby_consecutive_transactions(
        custom, fincore::default_round_trip_max_delta, "ticker", "quantity", "execution");
    expect_schema(blocks, {{"quantity", typeid(double)},
                           {"ticker", typeid(std::string)},
                           {"execution", typeid(double)}});
    EXPECT_EQ(blocks.get_column<std::string>("ticker"),
              (std::vector<std::string>{"A"}));
    expect_double_values(blocks.get_column<double>("quantity"), {2.0});
    expect_double_values(blocks.get_column<double>("execution"), {0.0});

    const auto zero_vwap = fincore::groupby_consecutive_transactions(transactions(
        {at(2 * hour), at(3 * hour)}, {"B", "B"}, {0.0, 0.0}, {10.0, 20.0}));
    expect_double_values(zero_vwap.get_column<double>("price"), {nan});
}

TEST(RoundTrips, RejectsInvalidFieldsAndIgnoresUnrelatedMetadata) {
    auto valid = interleaved_transactions();
    valid.load_column<int>("metadata", std::vector<int>{1, 2, 3, 4, 5, 6},
                           hmdf::nan_policy::dont_pad_with_nans);
    EXPECT_NO_THROW(fincore::groupby_consecutive_transactions(valid));
    EXPECT_THROW(fincore::groupby_consecutive_transactions(valid, 8 * hour, "", "amount",
                                                            "price"),
                 fincore::input_error);
    EXPECT_THROW(fincore::groupby_consecutive_transactions(valid, 8 * hour, "symbol", "",
                                                            "price"),
                 fincore::input_error);
    EXPECT_THROW(fincore::groupby_consecutive_transactions(valid, 8 * hour, "symbol", "amount",
                                                            ""),
                 fincore::input_error);
    EXPECT_THROW(fincore::groupby_consecutive_transactions(valid, 8 * hour, "symbol", "symbol",
                                                            "price"),
                 fincore::input_error);
    EXPECT_THROW(fincore::groupby_consecutive_transactions(valid, 8 * hour, "symbol", "amount",
                                                            "symbol"),
                 fincore::input_error);
    EXPECT_THROW(fincore::groupby_consecutive_transactions(valid, 8 * hour, "symbol", "amount",
                                                            "amount"),
                 fincore::input_error);
    EXPECT_THROW(fincore::groupby_consecutive_transactions(valid, 8 * hour, "absent", "amount",
                                                            "price"),
                 fincore::input_error);
    EXPECT_THROW(fincore::groupby_consecutive_transactions(valid, 8 * hour, "symbol", "absent",
                                                            "price"),
                 fincore::input_error);
    EXPECT_THROW(fincore::groupby_consecutive_transactions(valid, 8 * hour, "symbol", "amount",
                                                            "absent"),
                 fincore::input_error);

    auto wrong_symbol = valid;
    wrong_symbol.load_column<int>("ticker", std::vector<int>{1, 2, 3, 4, 5, 6},
                                  hmdf::nan_policy::dont_pad_with_nans);
    EXPECT_THROW(fincore::extract_round_trips(wrong_symbol, 8 * hour, "ticker"),
                 fincore::input_error);

    auto wrong_amount = valid;
    wrong_amount.load_column<int>("quantity", std::vector<int>{1, 2, 3, 4, 5, 6},
                                  hmdf::nan_policy::dont_pad_with_nans);
    EXPECT_THROW(fincore::extract_round_trips(wrong_amount, 8 * hour, "symbol", "quantity"),
                 fincore::input_error);

    auto wrong_price = valid;
    wrong_price.load_column<int>("execution", std::vector<int>{1, 2, 3, 4, 5, 6},
                                 hmdf::nan_policy::dont_pad_with_nans);
    EXPECT_THROW(fincore::extract_round_trips(wrong_price, 8 * hour, "symbol", "amount",
                                              "execution"),
                 fincore::input_error);

    auto malformed = valid;
    malformed.load_column<std::string>("ticker", std::vector<std::string>{"A"},
                                       hmdf::nan_policy::dont_pad_with_nans);
    EXPECT_THROW(fincore::extract_round_trips(malformed, 8 * hour, "ticker"),
                 fincore::input_error);
    malformed.load_column<double>("quantity", std::vector<double>{1.0},
                                  hmdf::nan_policy::dont_pad_with_nans);
    EXPECT_THROW(fincore::extract_round_trips(malformed, 8 * hour, "symbol", "quantity"),
                 fincore::input_error);
    malformed.load_column<double>("execution", std::vector<double>{1.0},
                                  hmdf::nan_policy::dont_pad_with_nans);
    EXPECT_THROW(fincore::extract_round_trips(malformed, 8 * hour, "symbol", "amount",
                                              "execution"),
                 fincore::input_error);
    EXPECT_THROW(fincore::extract_round_trips(valid, 8 * hour, "absent"),
                 fincore::input_error);
}

fincore::dataframe round_trip_stats_fixture() {
    const std::vector<fincore::timestamp> opens{
        fincore::utc_timestamp(2021, 1, 1), fincore::utc_timestamp(2021, 1, 2),
        fincore::utc_timestamp(2021, 1, 3), fincore::utc_timestamp(2021, 1, 4),
        fincore::utc_timestamp(2021, 1, 5), fincore::utc_timestamp(2021, 1, 6)};
    const std::vector<fincore::timestamp> closes{
        fincore::utc_timestamp(2021, 1, 3),  fincore::utc_timestamp(2021, 1, 5),
        fincore::utc_timestamp(2021, 1, 4),  fincore::utc_timestamp(2021, 1, 8),
        fincore::utc_timestamp(2021, 1, 5),  fincore::utc_timestamp(2021, 1, 10)};
    fincore::dataframe frame;
    frame.load_index(std::vector<fincore::timestamp>{1, 2, 3, 4, 5, 6});
    frame.load_column<double>("pnl", {100.0, -40.0, 25.0, -10.0, 0.0, 60.0},
                              hmdf::nan_policy::dont_pad_with_nans);
    frame.load_column<fincore::timestamp>("open_dt", opens,
                                          hmdf::nan_policy::dont_pad_with_nans);
    frame.load_column<fincore::timestamp>("close_dt", closes,
                                          hmdf::nan_policy::dont_pad_with_nans);
    std::vector<bool> long_flags{true, false, true, false, true, false};
    frame.load_column<bool>("long", long_flags,
                            hmdf::nan_policy::dont_pad_with_nans);
    frame.load_column<double>("rt_returns",
                              {0.1, -0.05, 0.02, -0.01, 0.0, 0.06},
                              hmdf::nan_policy::dont_pad_with_nans);
    frame.load_column<std::string>("symbol",
                                   {"AAA", "AAA", "BBB", "BBB", "CCC", "CCC"},
                                   hmdf::nan_policy::dont_pad_with_nans);
    std::vector<fincore::timestamp> durations;
    durations.reserve(6);
    for (std::size_t position = 0; position < 6; ++position) {
        durations.push_back(closes[position] - opens[position]);
    }
    frame.load_column<fincore::timestamp>("duration", durations,
                                          hmdf::nan_policy::dont_pad_with_nans);
    return frame;
}

TEST(RoundTrips, GenerateRoundTripStatsMatchesPythonOracle) {
    const auto stats = fincore::gen_round_trip_stats(round_trip_stats_fixture());

    ASSERT_EQ(stats.pnl.row_labels.size(), 3U);
    EXPECT_EQ(stats.pnl.row_labels[0], "All trades");
    EXPECT_EQ(stats.pnl.row_labels[1], "short");
    EXPECT_EQ(stats.pnl.row_labels[2], "long");
    ASSERT_EQ(stats.pnl.values.size(), 3U);
    EXPECT_DOUBLE_EQ(stats.pnl.values[0][0], 135.0);
    EXPECT_DOUBLE_EQ(stats.pnl.values[0][1], 185.0);
    EXPECT_DOUBLE_EQ(stats.pnl.values[0][2], -50.0);
    EXPECT_NEAR(stats.pnl.values[0][3], 3.7, 1e-15);
    EXPECT_NEAR(stats.pnl.values[0][4], 22.5, 1e-15);
    EXPECT_TRUE(std::isnan(stats.pnl.values[2][3]));
    EXPECT_DOUBLE_EQ(stats.pnl.values[2][8], 100.0);

    EXPECT_DOUBLE_EQ(stats.summary.values[0][0], 6.0);
    EXPECT_DOUBLE_EQ(stats.summary.values[0][1], 0.5);
    EXPECT_DOUBLE_EQ(stats.summary.values[1][1], 1.0 / 3.0);
    EXPECT_DOUBLE_EQ(stats.summary.values[2][1], 2.0 / 3.0);

    EXPECT_NEAR(stats.duration.values[0][0], 2.3333333333333335, 1e-15);
    EXPECT_NEAR(stats.duration.values[0][1], 2.5, 1e-15);
    EXPECT_DOUBLE_EQ(stats.duration.values[0][2], 4.0);
    EXPECT_DOUBLE_EQ(stats.duration.values[0][3], 0.0);
    EXPECT_DOUBLE_EQ(stats.duration.values[0][4], 2.0 / 3.0);
    EXPECT_DOUBLE_EQ(stats.duration.values[0][5], 14.0);
    EXPECT_NEAR(stats.duration.values[1][0], 3.6666666666666665, 1e-15);
    EXPECT_NEAR(stats.duration.values[1][4], 0.375, 1e-15);

    EXPECT_NEAR(stats.returns.values[0][0], 0.02, 1e-15);
    EXPECT_NEAR(stats.returns.values[0][1], 0.06, 1e-15);
    EXPECT_NEAR(stats.returns.values[0][2], -0.030000000000000002, 1e-15);
    EXPECT_NEAR(stats.returns.values[0][3], 0.01, 1e-15);
    EXPECT_DOUBLE_EQ(stats.returns.values[0][6], 0.1);
    EXPECT_DOUBLE_EQ(stats.returns.values[0][7], -0.05);

    ASSERT_EQ(stats.symbol_labels.size(), 3U);
    EXPECT_EQ(stats.symbol_labels[0], "AAA");
    EXPECT_EQ(stats.symbol_labels[1], "BBB");
    EXPECT_EQ(stats.symbol_labels[2], "CCC");
    ASSERT_EQ(stats.symbol_values.size(), 8U);
    EXPECT_NEAR(stats.symbol_values[0][0], 0.025, 1e-15);
    EXPECT_NEAR(stats.symbol_values[0][1], 0.005, 1e-15);
    EXPECT_NEAR(stats.symbol_values[0][2], 0.03, 1e-15);
    EXPECT_DOUBLE_EQ(stats.symbol_values[7][2], 0.0);

    fincore::dataframe empty;
    empty.load_index(std::vector<fincore::timestamp>{});
    const auto empty_stats = fincore::gen_round_trip_stats(empty);
    EXPECT_TRUE(empty_stats.pnl.row_labels.empty());
    EXPECT_TRUE(empty_stats.pnl.column_labels.empty());
}

TEST(RoundTrips, AppliesSectorMappingsToSymbols) {
    fincore::dataframe round_trips;
    round_trips.load_index(std::vector<fincore::timestamp>{1, 2, 3});
    round_trips.load_column<std::string>(
        "symbol", {"A", "B", "C"}, hmdf::nan_policy::dont_pad_with_nans);
    round_trips.load_column<double>(
        "pnl", {1.5, -2.5, 3.5}, hmdf::nan_policy::dont_pad_with_nans);
    const auto mapped = fincore::apply_sector_mappings_to_round_trips(
        round_trips, {{"A", "Technology"}, {"B", "Financials"}});
    const auto& sectors = mapped.get_column<std::string>("sector");
    ASSERT_EQ(sectors.size(), 3U);
    EXPECT_EQ(sectors[0], "Technology");
    EXPECT_EQ(sectors[1], "Financials");
    EXPECT_EQ(sectors[2], "");
    const auto& pnl = mapped.get_column<double>("pnl");
    ASSERT_EQ(pnl.size(), 3U);
    EXPECT_DOUBLE_EQ(pnl[0], 1.5);
    EXPECT_DOUBLE_EQ(pnl[1], -2.5);

    fincore::dataframe no_symbol;
    no_symbol.load_index(std::vector<fincore::timestamp>{1});
    no_symbol.load_column<double>(
        "pnl", {1.0}, hmdf::nan_policy::dont_pad_with_nans);
    const auto unchanged = fincore::apply_sector_mappings_to_round_trips(
        no_symbol, {{"A", "Technology"}});
    EXPECT_THROW(static_cast<void>(unchanged.get_column<std::string>("sector")),
                 hmdf::ColNotFound);
}

TEST(RoundTrips, AddsClosingTransactionsAtFinalTimestamp) {
    const auto day = 86'400'000'000'000LL;
    const auto start = fincore::utc_timestamp(2022, 1, 3);
    fincore::dataframe positions;
    positions.load_index(
        std::vector<fincore::timestamp>{start, start + day});
    positions.load_column<double>(
        "A", {10.0, 100.0}, hmdf::nan_policy::dont_pad_with_nans);
    positions.load_column<double>(
        "B", {-5.0, -50.0}, hmdf::nan_policy::dont_pad_with_nans);
    positions.load_column<double>(
        "C", {0.0, 0.0}, hmdf::nan_policy::dont_pad_with_nans);
    positions.load_column<double>(
        "cash", {95.0, 10.0}, hmdf::nan_policy::dont_pad_with_nans);
    const std::vector<fincore::round_trip_transaction> transactions{
        {start, "A", 10.0, 5.0}, {start, "B", -5.0, 20.0}};
    const auto closed =
        fincore::add_closing_transactions(positions, transactions);
    ASSERT_EQ(closed.size(), 4U);
    EXPECT_EQ(closed[2].symbol, "A");
    EXPECT_EQ(closed[2].date, start + day + 1'000'000'000LL);
    EXPECT_DOUBLE_EQ(closed[2].amount, -10.0);
    EXPECT_DOUBLE_EQ(closed[2].price, 10.0);
    EXPECT_EQ(closed[3].symbol, "B");
    EXPECT_DOUBLE_EQ(closed[3].amount, 5.0);
    EXPECT_DOUBLE_EQ(closed[3].price, 10.0);
    EXPECT_EQ(closed[0].symbol, "A");
    EXPECT_DOUBLE_EQ(closed[0].amount, 10.0);

    // Optional cash column & zero-amount phantom FIFO lot regression (BUG-06).
    fincore::dataframe cashless_positions;
    cashless_positions.load_index(
        std::vector<fincore::timestamp>{start, start + day});
    cashless_positions.load_column<double>(
        "A", {10.0, 100.0}, hmdf::nan_policy::dont_pad_with_nans);
    const auto cashless_closed =
        fincore::add_closing_transactions(cashless_positions, transactions);
    ASSERT_EQ(cashless_closed.size(), 3U);
    EXPECT_EQ(cashless_closed[2].symbol, "A");
    EXPECT_DOUBLE_EQ(cashless_closed[2].amount, -10.0);
    EXPECT_DOUBLE_EQ(cashless_closed[2].price, 10.0);
}

TEST(RoundTrips, SkipsZeroAmountFillsWithoutPhantomShortMerge) {
    const auto zero_fill_short = fincore::extract_round_trips(transactions(
        {at(0ns), at(hour), at(3 * hour)}, {"A", "A", "A"},
        {0.0, -2.0, 2.0}, {15.0, 30.0, 20.0}));
    ASSERT_EQ(zero_fill_short.get_index().size(), 1U);
    EXPECT_EQ(zero_fill_short.get_column<fincore::timestamp>("open_dt")[0],
              at(hour));
    EXPECT_EQ(zero_fill_short.get_column<fincore::timestamp>("close_dt")[0],
              at(3 * hour));
    expect_double_values(zero_fill_short.get_column<double>("pnl"), {20.0});
    EXPECT_EQ(zero_fill_short.get_column<bool>("long")[0], false);
}

TEST(RoundTrips, AggregatesLongShortStatistics) {
    fincore::dataframe round_trips;
    round_trips.load_index(std::vector<fincore::timestamp>{1, 2, 3, 4, 5, 6});
    round_trips.load_column<std::string>(
        "symbol", {"A", "A", "B", "B", "C", "C"},
        hmdf::nan_policy::dont_pad_with_nans);
    round_trips.load_column<bool>(
        "long", {true, true, false, false, true, false},
        hmdf::nan_policy::dont_pad_with_nans);
    round_trips.load_column<double>(
        "pnl", {0.10, -0.04, -0.08, 0.03, 0.05, -0.01},
        hmdf::nan_policy::dont_pad_with_nans);

    const auto count_stat = [](const std::span<const double> values) {
        return static_cast<double>(values.size());
    };
    const auto mean_stat = [](const std::span<const double> values) {
        double total = 0.0;
        for (const double value : values) {
            total += value;
        }
        return total / static_cast<double>(values.size());
    };
    const auto std_stat = [](const std::span<const double> values) {
        double total = 0.0;
        for (const double value : values) {
            total += value;
        }
        const double mean = total / static_cast<double>(values.size());
        double variance = 0.0;
        for (const double value : values) {
            variance += (value - mean) * (value - mean);
        }
        return std::sqrt(variance /
                         static_cast<double>(values.size() - 1U));
    };
    const auto min_stat = [](const std::span<const double> values) {
        return *std::min_element(values.begin(), values.end());
    };
    const auto max_stat = [](const std::span<const double> values) {
        return *std::max_element(values.begin(), values.end());
    };
    const std::vector<fincore::round_trip_statistic> statistics{
        {"count", count_stat}, {"mean", mean_stat}, {"std", std_stat},
        {"min", min_stat},     {"max", max_stat}};
    const auto aggregate = fincore::agg_all_long_short(
        round_trips, "pnl", statistics);
    ASSERT_EQ(aggregate.statistic_names.size(), 5U);
    EXPECT_NEAR(aggregate.all_trades[0], 6.0, 1e-15);
    EXPECT_NEAR(aggregate.all_trades[1], 0.008333333333333333, 1e-15);
    EXPECT_NEAR(aggregate.all_trades[2], 0.0649358657959272, 1e-12);
    EXPECT_NEAR(aggregate.all_trades[3], -0.08, 1e-15);
    EXPECT_NEAR(aggregate.all_trades[4], 0.1, 1e-15);
    EXPECT_NEAR(aggregate.short_trades[0], 3.0, 1e-15);
    EXPECT_NEAR(aggregate.short_trades[1], -0.02, 1e-15);
    EXPECT_NEAR(aggregate.short_trades[2], 0.05567764362830022, 1e-12);
    EXPECT_NEAR(aggregate.short_trades[3], -0.08, 1e-15);
    EXPECT_NEAR(aggregate.short_trades[4], 0.03, 1e-15);
    EXPECT_NEAR(aggregate.long_trades[0], 3.0, 1e-15);
    EXPECT_NEAR(aggregate.long_trades[1], 0.036666666666666674, 1e-15);
    EXPECT_NEAR(aggregate.long_trades[2], 0.07094598884597587, 1e-12);
    EXPECT_NEAR(aggregate.long_trades[3], -0.04, 1e-15);
    EXPECT_NEAR(aggregate.long_trades[4], 0.1, 1e-15);
}

TEST(RoundTrips, GenRoundTripStatsSkipsNanInMedianAndSummaryWithoutSortUb) {
    auto fixture = round_trip_stats_fixture();
    fixture.get_column<double>("pnl")[1] = nan;
    fixture.get_column<double>("rt_returns")[1] = nan;
    fixture.get_column<double>("rt_returns")[3] = nan;

    const auto stats = fincore::gen_round_trip_stats(fixture);
    ASSERT_EQ(stats.pnl.values.size(), 3U);
    // Remaining finite pnls: {100, 25, -10, 0, 60} -> sum=175, mean=35, non-NaN count=5
    EXPECT_DOUBLE_EQ(stats.pnl.values[0][0], 175.0);
    EXPECT_DOUBLE_EQ(stats.pnl.values[0][4], 35.0);
    EXPECT_DOUBLE_EQ(stats.summary.values[0][0], 5.0);
    EXPECT_DOUBLE_EQ(stats.summary.values[0][1], 3.0 / 6.0);
    EXPECT_DOUBLE_EQ(stats.summary.values[0][2], 3.0);
    EXPECT_DOUBLE_EQ(stats.summary.values[0][3], 1.0);
    EXPECT_DOUBLE_EQ(stats.summary.values[0][4], 1.0);

    // Remaining finite rt_returns: {0.1, 0.02, 0.0, 0.06} -> mean=0.045, median=0.04
    EXPECT_NEAR(stats.returns.values[0][0], 0.045, 1.0e-15);
    EXPECT_NEAR(stats.returns.values[0][3], 0.04, 1.0e-15);
    // Short rt_returns: {nan, nan, 0.06} -> median=0.06
    EXPECT_NEAR(stats.returns.values[1][3], 0.06, 1.0e-15);
}

TEST(RoundTrips, StatsAndAggregationsThrowInputErrorOnMissingOrWrongTypedColumns) {
    const auto base = round_trip_stats_fixture();
    EXPECT_THROW(static_cast<void>(fincore::gen_round_trip_stats(
                     base, "pnl", "rt_returns", "missing_long")),
                 fincore::input_error);
    EXPECT_THROW(static_cast<void>(fincore::gen_round_trip_stats(
                     base, "pnl", "rt_returns", "pnl")),
                 fincore::input_error);
    EXPECT_THROW(static_cast<void>(fincore::gen_round_trip_stats(
                     base, "pnl", "rt_returns", "long", "pnl")),
                 fincore::input_error);
    EXPECT_THROW(static_cast<void>(fincore::gen_round_trip_stats(
                     base, "pnl", "rt_returns", "long", "symbol", "pnl")),
                 fincore::input_error);
    EXPECT_THROW(static_cast<void>(fincore::gen_round_trip_stats(
                     base, "")),
                 fincore::input_error);

    fincore::dataframe missing_long;
    missing_long.load_index(std::vector<fincore::timestamp>{1, 2});
    missing_long.load_column<double>("pnl", {10.0, -5.0},
                                     hmdf::nan_policy::dont_pad_with_nans);
    const std::vector<fincore::round_trip_statistic> stats{
        {"count", [](const std::span<const double> v) {
             return static_cast<double>(v.size());
         }}};
    EXPECT_THROW(static_cast<void>(
                     fincore::agg_all_long_short(missing_long, "pnl", stats)),
                 fincore::input_error);

    fincore::dataframe int_long = missing_long;
    int_long.load_column<int>("long", {1, 0},
                              hmdf::nan_policy::dont_pad_with_nans);
    EXPECT_THROW(static_cast<void>(
                     fincore::agg_all_long_short(int_long, "pnl", stats)),
                 fincore::input_error);
}

}  // namespace
