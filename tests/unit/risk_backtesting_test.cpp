#include <fincore/calendar.hpp>
#include <fincore/risk/backtesting.hpp>

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

namespace {

std::vector<fincore::timestamp> backtest_index(int count) {
    std::vector<fincore::timestamp> index;
    index.reserve(static_cast<std::size_t>(count));
    for (int position = 0; position < count; ++position) {
        index.push_back(fincore::utc_timestamp(2021, 1, 1) +
                        position * 86'400'000'000'000LL);
    }
    return index;
}

fincore::dataframe backtest_realized(int count) {
    std::vector<double> values;
    values.reserve(static_cast<std::size_t>(count));
    for (int position = 0; position < count; ++position) {
        values.push_back(0.01 * std::sin(static_cast<double>(position) * 0.7));
    }
    return fincore::make_series(backtest_index(count), "realized", values);
}

fincore::dataframe backtest_forecast(int count, double threshold) {
    return fincore::make_series(backtest_index(count), "forecast",
                                std::vector<double>(static_cast<std::size_t>(count),
                                                    threshold));
}

TEST(RiskBacktesting, KupiecAndChristoffersenMatchPythonOracle) {
    EXPECT_NEAR(fincore::kupiec_lr(250, 0, 0.99), 5.025167926750753, 1e-12);
    EXPECT_NEAR(fincore::kupiec_lr(250, 3, 0.99), 0.09494012266442442,
                1e-12);
    EXPECT_NEAR(fincore::kupiec_lr(10, 10, 0.99), 92.10340371976181, 1e-12);
    EXPECT_DOUBLE_EQ(fincore::kupiec_lr(0, 0, 0.99), 0.0);

    const std::vector<int> exceptions{0, 1, 0, 0, 0, 1, 1, 0, 0, 0,
                                      0, 0, 1, 0, 0, 0, 0, 0, 0, 1};
    EXPECT_NEAR(fincore::christoffersen_lr(exceptions),
                0.004560555262997923, 1e-12);
    const std::vector<int> single{1};
    EXPECT_DOUBLE_EQ(fincore::christoffersen_lr(single), 0.0);
}

TEST(RiskBacktesting, VarBacktestMatchesPythonOracleAndStatuses) {
    const auto result = fincore::backtest_var(
        backtest_forecast(250, -0.012), backtest_realized(250), 0.99, 0.05);
    EXPECT_EQ(result.method, fincore::risk_backtest_method::var);
    EXPECT_EQ(result.observations, 250U);
    EXPECT_EQ(result.exceptions, 0U);
    EXPECT_NEAR(result.expected_exceptions, 2.500000000000002, 1e-12);
    EXPECT_DOUBLE_EQ(result.exception_rate, 0.0);
    EXPECT_NEAR(result.kupiec_lr, 5.025167926750753, 1e-12);
    EXPECT_NEAR(result.kupiec_pvalue, 0.02498150305344931, 1e-12);
    EXPECT_DOUBLE_EQ(result.christoffersen_lr, 0.0);
    EXPECT_DOUBLE_EQ(result.christoffersen_pvalue, 1.0);
    // Zero exceptions is inconclusive here but a failure at the 90% level below:
    // the 250-day sample is flagged small, so the verdict withholds a pass.
    EXPECT_EQ(result.status, fincore::risk_backtest_status::inconclusive);
    EXPECT_DOUBLE_EQ(result.diagnostics.at("small_sample"), 1.0);
    EXPECT_EQ(result.inputs_digest.size(), 64U);

    const auto second = fincore::backtest_var(
        backtest_forecast(250, -0.012), backtest_realized(250), 0.99, 0.05);
    EXPECT_EQ(result.inputs_digest, second.inputs_digest);

    const auto failing = fincore::backtest_var(
        backtest_forecast(250, -0.012), backtest_realized(250), 0.9, 0.05);
    EXPECT_EQ(failing.status, fincore::risk_backtest_status::fail);
    EXPECT_EQ(failing.exceptions, 0U);
    EXPECT_NEAR(failing.kupiec_lr, 52.68025782891318, 1e-12);
    EXPECT_NEAR(failing.kupiec_pvalue, 3.925168885725146e-13, 1e-20);

    const auto short_result = fincore::backtest_var(
        backtest_forecast(2, -0.012), backtest_realized(2), 0.99, 0.05);
    EXPECT_EQ(short_result.status,
              fincore::risk_backtest_status::inconclusive);

    EXPECT_THROW(static_cast<void>(fincore::backtest_var(
                     backtest_forecast(10, -0.012), backtest_realized(10),
                     1.0)),
                 fincore::input_error);
}

TEST(RiskBacktesting, EsBacktestMatchesDeterministicOracleFields) {
    // The ES backtest reports itself experimental and its z-score comes from a
    // seeded resampler, which is why the case fixes 100 resamples and seed 42 and
    // then compares two runs exactly rather than using a tolerance.
    const auto result = fincore::backtest_es(
        backtest_forecast(250, -0.012), backtest_realized(250), 0.975, 100U,
        42U);
    EXPECT_EQ(result.method, fincore::risk_backtest_method::es);
    EXPECT_EQ(result.status, fincore::risk_backtest_status::experimental);
    EXPECT_EQ(result.exceptions, 7U);
    EXPECT_NEAR(result.diagnostics.at("realized_es"),
                -0.009935211388974519, 1e-12);
    EXPECT_NEAR(result.diagnostics.at("forecast_es"), -0.012, 1e-12);
    EXPECT_TRUE(std::isfinite(result.diagnostics.at("z_score")));

    const auto second = fincore::backtest_es(
        backtest_forecast(250, -0.012), backtest_realized(250), 0.975, 100U,
        42U);
    EXPECT_DOUBLE_EQ(result.diagnostics.at("z_score"),
                     second.diagnostics.at("z_score"));
    EXPECT_EQ(result.inputs_digest, second.inputs_digest);
}

TEST(RiskBacktesting, CalibrationHelpersMatchPythonOracle) {
    EXPECT_NEAR(fincore::expected_exception_count(250, 0.99),
                2.500000000000002, 1e-15);
    EXPECT_NEAR(fincore::expected_exception_count(1000, 0.95),
                50.00000000000004, 1e-13);
    EXPECT_DOUBLE_EQ(fincore::expected_exception_count(0, 0.99), 0.0);

    // The bands depend on both the sample size and the level, so one count can be
    // green in one configuration and red in another (10 is red at 250/99% and
    // green at 250/97.5%), and a zero-observation sample always reads green.
    EXPECT_EQ(fincore::basel_traffic_light(4, 250, 0.99), "green");
    EXPECT_EQ(fincore::basel_traffic_light(5, 250, 0.99), "yellow");
    EXPECT_EQ(fincore::basel_traffic_light(9, 250, 0.99), "yellow");
    EXPECT_EQ(fincore::basel_traffic_light(10, 250, 0.99), "red");
    EXPECT_EQ(fincore::basel_traffic_light(0, 1, 0.99), "yellow");
    EXPECT_EQ(fincore::basel_traffic_light(1, 1, 0.99), "red");
    EXPECT_EQ(fincore::basel_traffic_light(0, 10, 0.99), "green");
    EXPECT_EQ(fincore::basel_traffic_light(1, 10, 0.99), "yellow");
    EXPECT_EQ(fincore::basel_traffic_light(2, 10, 0.99), "yellow");
    EXPECT_EQ(fincore::basel_traffic_light(3, 10, 0.99), "red");
    EXPECT_EQ(fincore::basel_traffic_light(10, 250, 0.975), "green");
    EXPECT_EQ(fincore::basel_traffic_light(11, 250, 0.975), "yellow");
    EXPECT_EQ(fincore::basel_traffic_light(16, 250, 0.975), "yellow");
    EXPECT_EQ(fincore::basel_traffic_light(17, 250, 0.975), "red");
    EXPECT_EQ(fincore::basel_traffic_light(61, 1000, 0.95), "green");
    EXPECT_EQ(fincore::basel_traffic_light(62, 1000, 0.95), "yellow");
    EXPECT_EQ(fincore::basel_traffic_light(76, 1000, 0.95), "yellow");
    EXPECT_EQ(fincore::basel_traffic_light(77, 1000, 0.95), "red");
    EXPECT_EQ(fincore::basel_traffic_light(3, 0, 0.99), "green");
    EXPECT_THROW(static_cast<void>(fincore::basel_traffic_light(1, 10, 1.0)),
                 fincore::input_error);

    const std::vector<double> realized{0.01, -0.03, -0.02, 0.005,
                                       -0.04, 0.0, -0.01, -0.05};
    EXPECT_NEAR(fincore::es_calibration_score(-0.03, realized, 0.75), -0.5,
                1e-12);
    EXPECT_TRUE(
        std::isnan(fincore::es_calibration_score(0.0, realized, 0.75)));
    const std::vector<double> tails{0.1, 0.2};
    EXPECT_NEAR(fincore::es_calibration_score(-0.03, tails, 0.975),
                4.333333333333334, 1e-12);
}

TEST(RiskBacktesting, RejectsDuplicateTimestampsInfinitiesInvalidDomainsAndZeroBootstrap) {
    // 1. Duplicate timestamps must throw input_error (matching Python fincore).
    const auto ts0 = fincore::utc_timestamp(2021, 1, 1);
    const auto ts1 = fincore::utc_timestamp(2021, 1, 2);
    const auto dup_forecast =
        fincore::make_series({ts0, ts0, ts1}, "forecast", {-0.02, -0.02, -0.02});
    const auto clean_realized =
        fincore::make_series({ts0, ts1}, "realized", {-0.01, -0.03});
    EXPECT_THROW(static_cast<void>(fincore::backtest_var(
                     dup_forecast, clean_realized, 0.99, 0.05)),
                 fincore::input_error);

    // 2. Infinite values must throw input_error rather than distorting ES means.
    const auto inf_realized = fincore::make_series(
        {ts0, ts1}, "realized",
        {-0.01, std::numeric_limits<double>::infinity()});
    const auto clean_forecast =
        fincore::make_series({ts0, ts1}, "forecast", {-0.02, -0.02});
    EXPECT_THROW(static_cast<void>(fincore::backtest_es(
                     clean_forecast, inf_realized, 0.975, 10U, 42U)),
                 fincore::input_error);

    // 3. kupiec_lr and backtest_var significance domain validation.
    EXPECT_THROW(static_cast<void>(fincore::kupiec_lr(10, 11, 0.99)),
                 fincore::input_error);
    EXPECT_THROW(static_cast<void>(fincore::kupiec_lr(10, 1, 1.0)),
                 fincore::input_error);
    EXPECT_THROW(static_cast<void>(fincore::backtest_var(
                     backtest_forecast(10, -0.012), backtest_realized(10), 0.99,
                     0.0)),
                 fincore::input_error);
    EXPECT_THROW(static_cast<void>(fincore::backtest_var(
                     backtest_forecast(10, -0.012), backtest_realized(10), 0.99,
                     1.0)),
                 fincore::input_error);

    // 4. backtest_es with n_bootstrap == 0 yields finite z_score == 0.0 (no 0/0 NaN).
    const auto zero_boot = fincore::backtest_es(
        backtest_forecast(50, -0.012), backtest_realized(50), 0.95, 0U, 42U);
    EXPECT_DOUBLE_EQ(zero_boot.diagnostics.at("z_score"), 0.0);

    // 5. es_calibration_score safely handles NaN without std::sort UB and rejects invalid confidence_level.
    const std::vector<double> with_nan{
        -0.05, std::numeric_limits<double>::quiet_NaN(), 0.01, -0.02};
    EXPECT_TRUE(std::isnan(fincore::es_calibration_score(-0.03, with_nan, 0.95)));
    const std::vector<double> empty_realized{};
    EXPECT_TRUE(
        std::isnan(fincore::es_calibration_score(-0.03, empty_realized, 0.95)));
    const std::vector<double> sample{-0.05, -0.02, 0.01};
    EXPECT_THROW(
        static_cast<void>(fincore::es_calibration_score(-0.03, sample, 1.2)),
        fincore::input_error);
}

}  // namespace
