#include <fincore/attribution/fama_french.hpp>
#include <fincore/calendar.hpp>
#include <fincore/error.hpp>

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

namespace {

fincore::dataframe return_frame_8() {
    const auto start = fincore::utc_timestamp(2022, 1, 3);
    const auto day = 86'400'000'000'000LL;
    fincore::dataframe frame;
    frame.load_index(std::vector<fincore::timestamp>{
        start, start + day, start + 2 * day, start + 3 * day,
        start + 4 * day, start + 7 * day, start + 8 * day, start + 9 * day});
    frame.load_column<double>(
        "A", {0.010, 0.020, -0.005, 0.015, 0.004, -0.002, 0.009, -0.004},
        hmdf::nan_policy::dont_pad_with_nans);
    frame.load_column<double>(
        "B", {0.005, 0.011, 0.002, 0.009, -0.003, 0.004, -0.001, 0.007},
        hmdf::nan_policy::dont_pad_with_nans);
    frame.load_column<double>(
        "C", {-0.004, 0.006, 0.012, -0.002, 0.008, 0.001, -0.006, 0.003},
        hmdf::nan_policy::dont_pad_with_nans);
    return frame;
}

fincore::dataframe factor_frame_8() {
    const auto start = fincore::utc_timestamp(2022, 1, 3);
    const auto day = 86'400'000'000'000LL;
    fincore::dataframe frame;
    frame.load_index(std::vector<fincore::timestamp>{
        start, start + day, start + 2 * day, start + 3 * day,
        start + 4 * day, start + 7 * day, start + 8 * day, start + 9 * day});
    frame.load_column<double>(
        "MKT", {0.008, 0.012, -0.006, 0.010, 0.002, 0.000, 0.005, -0.003},
        hmdf::nan_policy::dont_pad_with_nans);
    frame.load_column<double>(
        "SMB", {0.002, -0.001, 0.003, 0.001, -0.002, 0.001, 0.000, -0.002},
        hmdf::nan_policy::dont_pad_with_nans);
    frame.load_column<double>(
        "HML", {-0.001, 0.002, 0.001, -0.003, 0.002, 0.000, -0.002, 0.001},
        hmdf::nan_policy::dont_pad_with_nans);
    frame.load_column<double>(
        "RMW", {0.001, 0.000, -0.002, 0.002, 0.001, -0.001, 0.002, 0.000},
        hmdf::nan_policy::dont_pad_with_nans);
    frame.load_column<double>(
        "CMA", {0.000, 0.001, 0.002, -0.001, 0.000, 0.001, -0.001, 0.002},
        hmdf::nan_policy::dont_pad_with_nans);
    return frame;
}

TEST(AttributionFamaFrench, CalculatesIdiosyncraticRiskWithOracleValues) {
    const auto returns = return_frame_8();
    const auto factors = factor_frame_8();
    const auto result =
        fincore::calculate_idiosyncratic_risk(returns, factors);
    ASSERT_EQ(result.assets.size(), 3U);
    EXPECT_EQ(result.assets[0], "A");
    EXPECT_EQ(result.assets[1], "B");
    EXPECT_EQ(result.assets[2], "C");
    EXPECT_NEAR(result.market_beta, 1.4120082622179069, 1e-10);
    EXPECT_NEAR(result.specific_volatility[0], 0.0016860460138066634, 1e-12);
    EXPECT_NEAR(result.specific_volatility[1], 0.0010635494909029457, 1e-12);
    EXPECT_NEAR(result.specific_volatility[2], 0.002784774308981617, 1e-12);

    // Pre-fitted model overload uses model.predict(factor_data) residuals.
    fincore::FamaFrenchModel fitted_model{"5factor", 0.0};
    static_cast<void>(fitted_model.fit(returns, factors, "A"));
    const auto prefit =
        fincore::calculate_idiosyncratic_risk(returns, factors, fitted_model);
    EXPECT_NEAR(prefit.market_beta, 1.4120082622179069, 1e-10);
    EXPECT_NEAR(prefit.specific_volatility[0], 0.0016860460138066634, 1e-12);
    EXPECT_NEAR(prefit.specific_volatility[1], 0.007572053835879348, 1e-12);
    EXPECT_NEAR(prefit.specific_volatility[2], 0.012188964304317486, 1e-12);

    // Unfitted model overload with non-zero risk_free_rate fits per asset.
    const fincore::FamaFrenchModel unfitted_rf{"5factor", 0.0005};
    const auto rf_result =
        fincore::calculate_idiosyncratic_risk(returns, factors, unfitted_rf);
    EXPECT_NEAR(rf_result.specific_volatility[0], 0.001686046013806663, 1e-12);
    EXPECT_NEAR(rf_result.specific_volatility[1], 0.0010635494909029453, 1e-12);
    EXPECT_NEAR(rf_result.specific_volatility[2], 0.002784774308981617, 1e-12);

    const auto explicit_beta = fincore::calculate_idiosyncratic_risk(
        returns, factors, 0.5);
    EXPECT_DOUBLE_EQ(explicit_beta.market_beta, 0.5);
    EXPECT_NE(explicit_beta.specific_volatility[0],
              result.specific_volatility[0]);

    auto without_cma = fincore::dataframe{};
    for (const auto& info : factors.get_columns_info<double>()) {
        const std::string name{std::get<0>(info).c_str()};
        if (name == "CMA") {
            continue;
        }
        const auto& values = factors.get_column<double>(name.c_str());
        if (without_cma.get_index().empty()) {
            without_cma.load_index(
                std::vector<fincore::timestamp>{factors.get_index()});
        }
        without_cma.load_column<double>(
            name.c_str(), std::vector<double>(values.begin(), values.end()),
            hmdf::nan_policy::dont_pad_with_nans);
    }
    // Only the beta fit demands all five columns; with an explicit beta just MKT
    // is read, so this same CMA-less frame flips from rejection to acceptance.
    EXPECT_THROW(
        static_cast<void>(
            fincore::calculate_idiosyncratic_risk(returns, without_cma)),
        fincore::input_error);
    EXPECT_NO_THROW(static_cast<void>(
        fincore::calculate_idiosyncratic_risk(returns, without_cma, 0.3)));
}

TEST(AttributionFamaFrench, PredictAndExposuresThrowInputErrorOnMissingOrWrongTypedColumns) {
    const auto returns = return_frame_8();
    const auto factors = factor_frame_8();
    fincore::FamaFrenchModel model{"3factor", 0.0};
    static_cast<void>(model.fit(returns, factors, "A"));

    fincore::dataframe missing_hml;
    missing_hml.load_index(
        std::vector<fincore::timestamp>{factors.get_index()});
    missing_hml.load_column<double>(
        "MKT", std::vector<double>(factors.get_column<double>("MKT")),
        hmdf::nan_policy::dont_pad_with_nans);
    missing_hml.load_column<double>(
        "SMB", std::vector<double>(factors.get_column<double>("SMB")),
        hmdf::nan_policy::dont_pad_with_nans);
    EXPECT_THROW(static_cast<void>(model.predict(missing_hml)),
                 fincore::input_error);
    EXPECT_THROW(static_cast<void>(model.get_factor_exposures(
                     returns, missing_hml, std::nullopt, "A")),
                 fincore::input_error);

    fincore::dataframe wrong_type_hml = missing_hml;
    wrong_type_hml.load_column<int>("HML", std::vector<int>(8, 1),
                                    hmdf::nan_policy::dont_pad_with_nans);
    EXPECT_THROW(static_cast<void>(model.predict(wrong_type_hml)),
                 fincore::input_error);

    // Short frame (N <= K) must still validate factor columns before returning NaNs.
    fincore::dataframe short_returns;
    short_returns.load_index(std::vector<fincore::timestamp>{1, 2});
    short_returns.load_column<double>("A", {0.01, -0.01},
                                      hmdf::nan_policy::dont_pad_with_nans);
    fincore::dataframe short_bad_factors;
    short_bad_factors.load_index(std::vector<fincore::timestamp>{1, 2});
    short_bad_factors.load_column<double>("MKT", {0.01, -0.01},
                                          hmdf::nan_policy::dont_pad_with_nans);
    EXPECT_THROW(static_cast<void>(model.get_factor_exposures(
                     short_returns, short_bad_factors, std::nullopt, "A")),
                 fincore::input_error);
}

}  // namespace
