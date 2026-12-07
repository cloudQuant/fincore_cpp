# API Reference Overview & Header Map

`fincore_cpp` ships **117** headers under `include/fincore/` inside the `fincore` C++ namespace. Public headers are strictly layered: applications can either include domain umbrella headers (such as `<fincore/metrics.hpp>`, `<fincore/portfolio.hpp>`, `<fincore/attribution.hpp>`, `<fincore/simulation.hpp>`, `<fincore/runtime.hpp>`, `<fincore/viz.hpp>`) or include fine-grained leaf headers for minimal compile times.

!!! warning "Internal Detail Headers"
    Headers under `<fincore/detail/*.hpp>` are internal implementation primitives installed solely to support public inline/template utilities. Application code must not depend on `fincore::detail::*` directly.

## CMake Targets & Components

| CMake Component | Exported Target | Required Flag | Description |
| --- | --- | --- | --- |
| `core` (alias `fincore`) | `fincore::fincore` | Always installed | Headless C++23 analytics, DataFrame integration, offline HTML/XLSX/PDF report renderers, runtime catalog |
| `implot` | `fincore::implot` | `-DFINCORE_BUILD_IMPLOT=ON` | Desktop visualization adapter + `fincore::imgui` and `fincore::implot_vendor` |

## Canonical Operation Descriptor Inventory (`<fincore/operations.hpp>`)

`fincore::all_operations()` exposes a `constexpr`-backed static catalog of **273** unique canonical operation descriptors partitioned across 10 analytical domains:

| Domain | Accessor Function | Descriptor Count | Representative Operation ID |
| --- | --- | ---: | --- |
| `metrics` | `fincore::metrics_operations()` | `131` | `metrics.ratios.sharpe_ratio` |
| `factor_analysis` | `fincore::factor_analysis_operations()` | `41` | `factor_analysis.analysis.analyze_factor` |
| `portfolio` | `fincore::portfolio_operations()` | `30` | `portfolio.round_trips.extract_round_trips` |
| `risk` | `fincore::risk_operations()` | `20` | `risk.garch.fit_garch11` |
| `attribution` | `fincore::attribution_operations()` | `17` | `attribution.brinson.brinson_attribution` |
| `simulation` | `fincore::simulation_operations()` | `15` | `simulation.bootstrap.bootstrap_summary` |
| `performance` | `fincore::performance_operations()` | `9` | `performance.cashflows.cashflow_adjusted_twr` |
| `data` | `fincore::data_operations()` | `4` | `data.snapshots.create_snapshot` |
| `optimization` | `fincore::optimization_operations()` | `3` | `optimization.frontier.efficient_frontier` |
| `report` | `fincore::report_operations()` | `3` | `report.portfolio.build_portfolio_report` |
| **Total** | `fincore::all_operations()` | **`273`** | — |

## Domain Reference Pages

- [Metrics & Performance](metrics-and-performance.md): Scalar/rolling return, drawdown, ratio, alpha/beta, Bayesian, cashflow TWR/MWR/XIRR, and `analysis_context`.
- [Portfolio & Attribution](portfolio-and-attribution.md): Positions, transactions, capacity, FIFO round trips, Brinson-Fachler, style tilts, Fama-French, and `perf_attrib`.
- [Risk & Optimization](risk-and-optimization.md): VaR/ES, GARCH family, Extreme Value Theory (Hill/GPD/GEV), backtests, Active-Set QP `efficient_frontier`, and Spinu CCD `risk_parity`.
- [Factor Analysis & PIT](factor-analysis.md): Causal Point-in-Time materialization, quantile preparation, IC/FDR inference, Fama-MacBeth, and research report export.
- [Simulation, Data & Runtime](simulation-and-runtime.md): GBM/correlated paths, Monte Carlo, bootstrap, data snapshots, 48-operation runtime sessions, and structured `fincore_error`.
- [Reports & Visualization](reports-and-visualization.md): Schema v2 `report_document`, HTML (`inline_svg` / `echarts`), XLSX, native PDF 1.4, Plotly/Bokeh projections, and `fincore::implot`.
