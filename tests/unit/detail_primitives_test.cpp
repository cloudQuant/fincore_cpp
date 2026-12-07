#include <fincore/calendar.hpp>
#include <fincore/detail/calendar_math.hpp>
#include <fincore/detail/column_checks.hpp>
#include <fincore/detail/moments.hpp>
#include <fincore/detail/quantiles.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string_view>
#include <vector>

namespace {

TEST(DetailPrimitives, ColumnChecksValidateNamesAndExtractDoubleSpans) {
    EXPECT_FALSE(fincore::detail::has_embedded_nul("returns"));
    EXPECT_TRUE(fincore::detail::has_embedded_nul(
        std::string_view{"ret\0bad", 7U}));
    EXPECT_THROW(fincore::detail::validate_column_name(""),
                 fincore::input_error);
    EXPECT_THROW(fincore::detail::validate_column_name(
                     std::string_view{"a\0b", 3U}),
                 fincore::input_error);

    fincore::dataframe frame;
    frame.load_index(std::vector<fincore::timestamp>{1, 2, 3});
    frame.load_column<double>("alpha", std::vector<double>{1.0, 2.0, 3.0},
                              hmdf::nan_policy::dont_pad_with_nans);
    EXPECT_TRUE(fincore::detail::has_typed_column<double>(frame, "alpha"));
    EXPECT_FALSE(fincore::detail::has_typed_column<double>(frame, "beta"));
    EXPECT_FALSE(fincore::detail::has_typed_column<double>(
        frame, std::string_view{"alpha\0x", 7U}));

    const auto extracted =
        fincore::detail::extract_rectangular_double_columns(frame);
    ASSERT_EQ(extracted.names.size(), 1U);
    EXPECT_EQ(extracted.names[0], "alpha");
    ASSERT_EQ(extracted.values[0].size(), 3U);
    EXPECT_DOUBLE_EQ(extracted.values[0][1], 2.0);
}

TEST(DetailPrimitives, OnlineMomentsMergeMatchesSinglePassMoments) {
    const std::vector<double> sample{
        0.012, -0.025, 0.004, 0.031, -0.011,
        std::numeric_limits<double>::quiet_NaN(), 0.019, -0.007, 0.008};
    const auto full = fincore::detail::summarize_finite_moments(sample);

    fincore::detail::online_moments left;
    fincore::detail::online_moments right;
    for (std::size_t i = 0U; i < 4U; ++i) {
        left.push(sample[i]);
    }
    for (std::size_t i = 4U; i < sample.size(); ++i) {
        right.push(sample[i]);
    }
    const auto merged = fincore::detail::online_moments::merge(left, right);

    EXPECT_EQ(full.count, 8U);
    EXPECT_EQ(merged.count, full.count);
    EXPECT_NEAR(merged.mean, full.mean, 1e-15);
    EXPECT_NEAR(merged.sample_variance(), full.sample_variance(), 1e-15);
    EXPECT_NEAR(merged.population_skewness(), full.population_skewness(), 1e-13);
    EXPECT_NEAR(merged.excess_kurtosis(), full.excess_kurtosis(), 1e-13);
}

TEST(DetailPrimitives, QuantilesAndMedianMatchSortedLinearInterpolation) {
    const std::vector<double> data{9.0, 1.0, 5.0, 3.0, 7.0, 2.0, 8.0, 4.0, 6.0, 10.0};
    std::vector<double> work = data;
    const auto [q05, q95] =
        fincore::detail::linear_quantile_pair_inplace(work, 0.05, 0.95);
    EXPECT_DOUBLE_EQ(q05, fincore::detail::linear_quantile(data, 0.05));
    EXPECT_DOUBLE_EQ(q95, fincore::detail::linear_quantile(data, 0.95));
    EXPECT_DOUBLE_EQ(q05, 1.45);
    EXPECT_DOUBLE_EQ(q95, 9.55);

    work = data;
    EXPECT_DOUBLE_EQ(fincore::detail::median_inplace(work), 5.5);
}

TEST(DetailPrimitives, CalendarMathHandlesNegativeEpochsAndWeekendsInO1) {
    const auto fri = fincore::utc_timestamp(1969, 12, 26);
    const auto tue = fincore::utc_timestamp(1969, 12, 30);
    EXPECT_EQ(fincore::detail::business_days_inclusive(fri, tue), 3U);
    EXPECT_EQ(fincore::detail::business_days_inclusive(tue, fri), 0U);
    EXPECT_DOUBLE_EQ(fincore::detail::elapsed_utc_days(fri, tue), 4.0);

    const auto pre_midnight = fri - 1'000LL;
    EXPECT_LT(fincore::detail::utc_day_floor(pre_midnight), fri);
}

}  // namespace
