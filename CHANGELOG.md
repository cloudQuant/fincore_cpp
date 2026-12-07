# Changelog

All notable changes to `fincore_cpp` are documented in this file.

The project uses [Semantic Versioning](https://semver.org/) and aligns its native C++23 CMake package & ABI version (`0.5.2`, `fincore::version_string`) 1-to-1 with its pinned upstream Python oracle release (`fincore v0.5.2` @ `3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`, `fincore::version()`).

## [0.5.2] - 2026-12-07

Official `v0.5.2` C++23 native release of `fincore_cpp`, aligned 1-to-1 in version, domain architecture, and numerical parity with upstream Python **`fincore v0.5.2`** across all 10 analytical domains (`273` canonical operation descriptors, `117` public headers, `122` modular translation units).

### Added

- **Core DataFrame, Calendar & Structured Error Layer**:
  - UTC nanosecond `fincore::dataframe` (`hmdf::StdDataFrame<std::int64_t>`), `make_series`, `require_double_column`, `align_on_common_index`, and `utc_timestamp` / `utc_year` helpers.
  - Structured `fincore::fincore_error` and `error_info` diagnostics preserving upstream category codes, parameter context, and JSON serialization.
- **Metrics, Rolling Engine & Performance Analytics**:
  - Full return, drawdown, ratio (Sharpe, Sortino, Calmar, Omega, Stutzer, Information, Tail, Stability), alpha/beta, capture/timing, consecutive streak, Bayesian helper, and yearly metric suites.
  - $O(N)$ prefix/suffix two-stack rolling kernels (`rolling.hpp`) and multi-metric fused `rolling_engine`.
  - Thread-safe lazy `analysis_context` container and single-pass `perf_stats_bootstrap`.
  - Cash-flow-aware TWR, MWR / IRR (with strict `1e-10` residual verification), UTC-day XIRR (`/365`), bootstrap performance inference, and disclosure summaries.
- **Portfolio, Capacity & Multi-Period Attribution**:
  - Value-owning `portfolio_inputs`, long/short exposure, gross leverage, concentration, turnover, slippage deduction, liquidity/capacity models, and FIFO `extract_round_trips` + round-trip attribution.
  - Multi-period Brinson-Fachler attribution with Carino smoothing, style tilts & style performance, Fama-French 3/5-factor regressions (with non-zero risk-free deduction and multi-asset idiosyncratic risk), orthogonal Givens QR rolling factor exposures, and `perf_attrib`.
- **Risk Models, Optimization & Simulation**:
  - Historical, parametric, and Cornish-Fisher VaR/ES; zero-allocation GARCH(1,1), EGARCH, and GJR-GARCH MLE & multi-step volatility/VaR/ES forecasts; EVT tail estimators (Hill, GPD MLE/PWM, GEV); Kupiec, Christoffersen, and Acerbi-Szekely backtests; `walk_forward_var`.
  - 2nd-order Active-Set box-and-equality QP `efficient_frontier`, constrained `optimize_portfolio` (`min_variance`, `max_sharpe`, target return/volatility, sector bounds), and Spinu (2013) convex log-barrier CCD `risk_parity` solver.
  - GBM & Cholesky correlated multi-asset path generators, Monte Carlo VaR/CVaR, block & IID `bootstrap_distribution` / `bootstrap_summary`, and historical/parametric stress scenarios.
- **Cross-Sectional Factor Analysis & Causal PIT Research**:
  - Single-pass causal Point-in-Time (`materialize_pit_factor`, `prepare_pit_factor_data`), integer-encoded `prepare_factor_data`, Pearson/Rank IC, ICIR, Benjamini-Hochberg FDR inference (`factor_model_inference`), quantile returns & spreads, turnover, lag autocorrelation, event study, and Fama-MacBeth regressions (IID & Newey-West).
  - Full `evaluate_factor_research`, `evaluate_and_export_factor_research_detailed`, and single-file offline HTML research report generation (`fincore_alpha003_research`).
- **Offline Multi-Format Reports, Desktop ImPlot & Runtime Catalog**:
  - Schema v2 `report_document` with deterministic HTML (`inline_svg` and embedded offline Apache ECharts 5.5.0, localized in `en` / `zh`), OpenXML `.xlsx` (`render_xlsx`), native PDF 1.4 (`render_pdf_bytes` / `write_pdf`), Plotly/Bokeh JSON projections, and SHA-256 `artifact_bundle` v2 manifests.
  - Optional `fincore::implot` desktop visualization component (`FINCORE_BUILD_IMPLOT=ON`) and interactive OpenGL/GLFW demo (`FINCORE_BUILD_IMPLOT_DEMO=ON`).
  - Content-addressed data snapshots, 48-operation `builtin_catalog()` runtime sessions with deterministic caching, and JSON serialization envelope v1.
- ** Packaging, Online Documentation & CI/CD**:
  - Relocatable CMake package config (`fincoreConfig.cmake`, `fincoreConfigVersion.cmake`) supporting `COMPONENTS core` and `OPTIONAL_COMPONENTS implot`, verified offline by `tools/verify_installed_package.py`.
  - Material for MkDocs online documentation site (`mkdocs.yml`, `.readthedocs.yaml`, `mkdocs_docs/`) and GitHub Actions workflows for cross-platform CI (`ci.yml`), GitHub Pages documentation deployment (`docs.yml`), and automated cross-platform release packaging (`release.yml`).

### Performance & Quality Hardening (Iterations 10–12)

- **Iteration 10 (`da52f18..c36fa3c`) — `fincore v0.5.2` Alignment & Architecture Upgrade**:
  - Re-anchored cross-language parity to Python `fincore v0.5.2` (`3a47321`), achieving **52/52** numerical/digest parity checks and **2.14x–41.07x** single-thread speedups across `bench_01`–`bench_10` (`257.63x` longitudinal speedup on rolling metrics, `136.26x` on Active-Set QP frontier, `109.48x` on GARCH/EVT risk, `40.50x` on PIT + Fama-MacBeth, and `29.85x–39.88x` on Alpha003 A-share research).
  - Modularized all mega translation units so every `.cpp` file under `src/` is `<= 50,000 B` (max `46,605 B`) with zero compiler warnings under `-Werror` / `/WX`.
- **Iteration 11 (`dcc04f5..2e69f2b`) — BugHunter, Security Audit & Spinu CCD Optimization (`P140–P150`)**:
  - Enforced strict RFC 3629 UTF-8 & bounded recursion depth in JSON parsing, XLSX CWE-1236 formula escaping & ZIP32 bounds, PDF overlong UTF-8 validation, Bokeh/Plotly script-tag Unicode escaping, and URI userinfo/header credential redaction in data snapshots.
  - Synchronized `analysis_context` lazy cache with `std::mutex` for concurrent `const` readers and accelerated `risk_parity` by **20.90x–33.51x** over Python `v0.5.2` via Spinu convex CCD.
- **Iteration 12 (`49a23a8..868f4cc`) — 100%-Coverage Open Code Review Hardening (`P151–P158`)**:
  - Audited `479/479` (`100.00%`, `149,797` LOC) code, build, CI, script, and test files.
  - Eliminated `NaN` strict-weak-ordering UB in `calc_distribution_stats` and `rt_median`, hardened `implot_backend` dimension/tick bounds, escaped Plotly heatmap boundary `color_stops` (`CWE-79`), unified `fincore::input_error` on missing/mistyped DataFrame columns, made `bokeh_backend` / `plotly_backend` `last_show_status` lock-free `std::atomic`, rejected Python `bool` (`int` subclass) payloads in benchmark validators, isolated unit test temporary directories with PID + RAII cleanup, and SHA-pinned CI workflows.
