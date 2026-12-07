#include <fincore/analysis_context.hpp>

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <thread>
#include <vector>

namespace {

TEST(AnalysisContext, CachesAndPublishesCoreSummary) {
    fincore::analysis_context context{
        fincore::make_series({1, 2, 3}, "returns", {0.01, -0.02, 0.03})};

    const auto summary = context.summary();
    const auto repeated_summary = context.summary();

    EXPECT_TRUE(summary.contains("Sharpe ratio"));
    EXPECT_NEAR(summary.at("Max drawdown"), -0.02, 1e-12);
    EXPECT_EQ(summary, repeated_summary);
    // Equal maps would also follow from a second computation; this count is what
    // proves the repeat call was served from the cache.
    EXPECT_EQ(context.computation_count("Max drawdown"), 1U);
}

TEST(AnalysisContext, AddsBenchmarkMetricsOnlyWhenBenchmarkIsProvided) {
    const auto returns =
        fincore::make_series({1, 2, 3}, "returns", {0.01, 0.02, 0.03});
    fincore::analysis_context without_benchmark{returns};
    EXPECT_FALSE(without_benchmark.summary().contains("Beta"));

    fincore::analysis_context with_benchmark{
        returns, fincore::make_series({1, 2, 3}, "benchmark", {0.02, 0.04, 0.06})};
    EXPECT_NEAR(with_benchmark.summary().at("Beta"), 0.5, 1e-12);
}

TEST(AnalysisContext, ConcurrentConstSummaryEvaluationComputesOnceWithoutRaces) {
    std::vector<fincore::timestamp> idx(128);
    std::vector<double> ret(128);
    std::vector<double> bench(128);
    for (std::size_t i = 0; i < 128U; ++i) {
        idx[i] = static_cast<fincore::timestamp>(i + 1U);
        ret[i] = (i % 3U == 0U) ? -0.01 : 0.008;
        bench[i] = (i % 4U == 0U) ? -0.006 : 0.005;
    }
    const fincore::analysis_context context{
        fincore::make_series(idx, "returns", ret),
        fincore::make_series(idx, "benchmark", bench)};

    constexpr std::size_t thread_count = 8U;
    std::vector<std::map<std::string, double>> results(thread_count);
    std::vector<std::thread> workers;
    workers.reserve(thread_count);
    for (std::size_t t = 0; t < thread_count; ++t) {
        workers.emplace_back([&context, &results, t]() {
            results[t] = context.summary();
        });
    }
    for (auto& w : workers) {
        w.join();
    }
    for (std::size_t t = 1U; t < thread_count; ++t) {
        EXPECT_EQ(results[t], results[0]);
    }
    EXPECT_EQ(context.computation_count("Sharpe ratio"), 1U);
    EXPECT_EQ(context.computation_count("Beta"), 1U);

    fincore::analysis_context copied = context;
    EXPECT_EQ(copied.computation_count("Sharpe ratio"), 1U);
    EXPECT_EQ(copied.summary(), results[0]);
}

}  // namespace
