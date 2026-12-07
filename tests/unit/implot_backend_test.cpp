#include <fincore/factor/artifacts.hpp>
#include <fincore/viz/implot_backend.hpp>

#include <gtest/gtest.h>
#include <imgui.h>
#include <implot.h>

#include <limits>
#include <vector>

namespace {

class headless_implot_frame {
  public:
    headless_implot_frame() {
        imgui_ = ImGui::CreateContext();
        implot_ = ImPlot::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(1024.0F, 768.0F);
        io.DeltaTime = 1.0F / 60.0F;
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        io.Fonts->SetTexID(static_cast<ImTextureID>(1U));
        ImGui::NewFrame();
        ImGui::Begin("HeadlessImPlotTest");
    }

    ~headless_implot_frame() {
        ImGui::End();
        ImGui::Render();
        ImPlot::DestroyContext(implot_);
        ImGui::DestroyContext(imgui_);
    }

  private:
    ImGuiContext* imgui_{nullptr};
    ImPlotContext* implot_{nullptr};
};

TEST(ImPlotBackend, SafelyIgnoresMalformedAndMismatchedChartInputs) {
    headless_implot_frame frame;

    // 1. Histogram with undersized edges (previously OOB read on edges[i + 1]).
    fincore::histogram_bins short_edges;
    short_edges.counts = {3.0, 5.0, 2.0};
    short_edges.edges = {0.0, 1.0};
    fincore::plot_histogram(short_edges);

    // 2. Monthly heatmap with empty columns or undersized values.
    fincore::heat_grid empty_cols;
    empty_cols.years = {2024};
    empty_cols.values = {0.02};
    fincore::plot_monthly_heatmap(empty_cols);

    fincore::heat_grid short_grid;
    short_grid.years = {2023, 2024};
    short_grid.columns = {"Jan", "Feb", "Mar"};
    short_grid.values = {0.01, 0.02};
    fincore::plot_monthly_heatmap(short_grid);

    // 3. Bar chart with empty labels, undersized values, and single-group case.
    fincore::bar_chart short_bars;
    short_bars.series_labels = {"S1", "S2"};
    short_bars.group_labels = {"G1", "G2"};
    short_bars.values = {1.0, 2.0};
    fincore::plot_bar_chart(short_bars);

    fincore::bar_chart single_group_bars;
    single_group_bars.series_labels = {"Strategy"};
    single_group_bars.group_labels = {"2024"};
    single_group_bars.values = {0.12};
    fincore::plot_bar_chart(single_group_bars);

    // 4. Correlation matrix with undersized values and 1x1 matrix.
    fincore::correlation_matrix short_corr;
    short_corr.labels = {"A", "B", "C"};
    short_corr.values = {1.0, 0.5};
    fincore::plot_correlation_matrix(short_corr);

    fincore::correlation_matrix single_corr;
    single_corr.labels = {"A"};
    single_corr.values = {1.0};
    fincore::plot_correlation_matrix(single_corr);

    // 5. Series, drawdown, and frontier charts with mismatched index/value sizes.
    fincore::series_chart mismatched_series;
    mismatched_series.title = "Series";
    mismatched_series.zero_line = true;
    mismatched_series.series.push_back(
        {"Bad", {86'400'000'000'000LL}, {0.01, 0.02, 0.03}, false});
    fincore::plot_series_chart(mismatched_series);
    fincore::plot_drawdown_chart(mismatched_series);

    fincore::frontier_chart_data mismatched_frontier{};
    mismatched_frontier.volatilities = {0.10, 0.15, 0.20};
    mismatched_frontier.returns = {0.05};
    fincore::plot_frontier_chart(mismatched_frontier);

    SUCCEED();
}

TEST(ImPlotBackend, RendersValidChartsAndExtremeTimestampsWithoutOverflow) {
    headless_implot_frame frame;

    const auto series_df = fincore::make_series(
        {86'400'000'000'000LL, 2 * 86'400'000'000'000LL}, "returns",
        {0.01, -0.02});
    fincore::plot_cumulative_returns(series_df, "returns");
    fincore::plot_drawdown(series_df, "returns");

    fincore::histogram_bins valid_hist;
    valid_hist.counts = {2.0, 4.0};
    valid_hist.edges = {-0.02, 0.0, 0.02};
    fincore::plot_histogram(valid_hist);

    fincore::frontier_chart_data valid_frontier{};
    valid_frontier.x_label = "Vol";
    valid_frontier.y_label = "Ret";
    valid_frontier.volatilities = {0.10, 0.15};
    valid_frontier.returns = {0.06, 0.09};
    fincore::plot_frontier_chart(valid_frontier);

    SUCCEED();
}

}  // namespace
