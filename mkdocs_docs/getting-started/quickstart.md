# Quick Start

Once `DataFrame` and `fincore_cpp` are installed into `$PREFIX` (see [Installation & CMake Packaging](installation.md)), any C++23 project can link `fincore::fincore` via `find_package(fincore 0.1 CONFIG REQUIRED)`.

## 1. Downstream `CMakeLists.txt`

```cmake
cmake_minimum_required(VERSION 3.25)
project(quant_app LANGUAGES CXX)

find_package(fincore 0.1 CONFIG REQUIRED COMPONENTS core OPTIONAL_COMPONENTS implot)

add_executable(quant_app main.cpp)
target_link_libraries(quant_app PRIVATE fincore::fincore)

if(fincore_implot_FOUND)
    target_link_libraries(quant_app PRIVATE fincore::implot)
    target_compile_definitions(quant_app PRIVATE QUANT_APP_HAS_IMPLOT=1)
endif()
```

Note that `fincore::fincore` propagates `cxx_std_23` and `DataFrame::DataFrame` automatically via `PUBLIC` CMake target properties.

## 2. Computing Return, Risk & Rolling Metrics

```cpp
#include <fincore/analysis_context.hpp>
#include <fincore/calendar.hpp>
#include <fincore/dataframe.hpp>
#include <fincore/metrics.hpp>
#include <fincore/rolling_engine.hpp>

#include <array>
#include <iostream>

int main() {
    const std::vector<fincore::timestamp> dates{
        fincore::utc_timestamp(2025, 1, 6),
        fincore::utc_timestamp(2025, 1, 7),
        fincore::utc_timestamp(2025, 1, 8),
        fincore::utc_timestamp(2025, 1, 9),
        fincore::utc_timestamp(2025, 1, 10),
        fincore::utc_timestamp(2025, 1, 13),
    };

    const auto strategy = fincore::make_series(
        dates, fincore::returns_column,
        {0.012, -0.004, 0.018, -0.007, 0.009, 0.005});
    const auto benchmark = fincore::make_series(
        dates, fincore::returns_column,
        {0.008, -0.006, 0.011, -0.005, 0.004, 0.003});

    // Direct stateless scalar kernels
    std::cout << "Cumulative return: " << fincore::cumulative_return(strategy) << '\n'
              << "Annualized Sharpe: " << fincore::sharpe_ratio(strategy) << '\n'
              << "Sortino ratio:     " << fincore::sortino_ratio(strategy) << '\n'
              << "Max drawdown:      " << fincore::max_drawdown(strategy) << '\n';

    // Thread-safe lazy cached summary container
    const fincore::analysis_context ctx{strategy, benchmark};
    for (const auto& [name, value] : ctx.summary()) {
        std::cout << "  " << name << ": " << value << '\n';
    }

    // Fused O(N) rolling engine
    const fincore::rolling_engine engine{strategy, benchmark, 3U};
    constexpr std::array requested{
        fincore::rolling_metric::sharpe,
        fincore::rolling_metric::volatility,
        fincore::rolling_metric::max_drawdown,
        fincore::rolling_metric::beta};
    const auto rolling = engine.compute(requested);
    std::cout << "Computed " << rolling.size() << " rolling series\n";
}
```

## 3. Generating Offline HTML, XLSX & PDF Reports

`fincore_cpp` separates analytical computation from output rendering. Build an immutable `report_document` (`schema_version == 2`) once, then project it to HTML (`inline_svg` or embedded offline **ECharts 5.5.0**), OpenXML `.xlsx`, or native PDF 1.4 without repeating numerical work:

```cpp
#include <fincore/calendar.hpp>
#include <fincore/dataframe.hpp>
#include <fincore/report/html.hpp>
#include <fincore/report/portfolio.hpp>
#include <fincore/report/renderers.hpp>
#include <fincore/report/xlsx.hpp>

#include <fstream>

void export_reports(const fincore::dataframe& returns,
                    const fincore::dataframe& benchmark) {
    const auto document = fincore::build_portfolio_report(
        returns, &benchmark, "Multi-Asset Strategy Tear Sheet",
        /*positions=*/nullptr, /*rolling_window=*/3U);

    // 1) Self-contained HTML with embedded ECharts 5.5.0 (supports "en" or "zh")
    fincore::report_html_options html_opts;
    html_opts.language = "zh";
    html_opts.chart_backend = fincore::report_chart_backend::echarts;
    std::ofstream{"report_zh.html", std::ios::binary}
        << fincore::render_html(document, html_opts);

    // 2) OpenXML spreadsheet (.xlsx)
    std::ofstream{"report.xlsx", std::ios::binary}
        << fincore::render_xlsx(document);

    // 3) Deterministic native PDF 1.4
    fincore::write_pdf(document, "report.pdf");
}
```

## 4. Portfolio Optimization (Active-Set QP & Spinu Risk Parity)

```cpp
#include <fincore/calendar.hpp>
#include <fincore/dataframe.hpp>
#include <fincore/optimization/frontier.hpp>
#include <fincore/optimization/risk_parity.hpp>

#include <iostream>

void run_optimization() {
    fincore::dataframe asset_returns;
    asset_returns.load_index({
        fincore::utc_timestamp(2025, 1, 6),
        fincore::utc_timestamp(2025, 1, 7),
        fincore::utc_timestamp(2025, 1, 8),
        fincore::utc_timestamp(2025, 1, 9),
        fincore::utc_timestamp(2025, 1, 10)});
    asset_returns.load_column<double>("EQ", {0.012, -0.008, 0.015, -0.004, 0.010});
    asset_returns.load_column<double>("FI", {0.002,  0.003, -0.001, 0.002, 0.001});
    asset_returns.load_column<double>("CM", {0.007,  0.004, 0.006, -0.009, 0.008});

    fincore::frontier_config cfg;
    cfg.n_points = 25U;
    cfg.short_allowed = false;
    cfg.max_weight = 0.70;
    const auto frontier = fincore::efficient_frontier(asset_returns, cfg);
    std::cout << "Max Sharpe on frontier: " << frontier.max_sharpe_ratio << '\n';

    const auto rp = fincore::risk_parity(asset_returns);
    std::cout << "Risk-parity portfolio vol: " << rp.volatility << '\n';
}
```

## 5. Build and Run Your Consumer

```bash
cmake -S . -B build-app -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$PREFIX"
cmake --build build-app -j 4
./build-app/quant_app
```
