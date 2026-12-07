# fincore_cpp | C++23 Quantitative Performance, Risk & Factor Analytics

**Version:** `0.5.2` · **Oracle Parity:** `fincore v0.5.2` (`3a47321`) · **Standard:** `C++23` · **Build:** `CMake 3.25+` · **License:** [MIT](LICENSE)

[Online Documentation](https://cloudquant.github.io/fincore_cpp/) · [中文文档](README_zh.md) · [Native Usage & Packaging](docs/guides/native-usage.md) · [Benchmarks](benchmarks/README.md) · [Changelog](CHANGELOG.md)

**fincore_cpp** is a native **C++23** quantitative performance, portfolio, attribution, risk, optimization, simulation, and cross-sectional factor research library built on [`DataFrame`](https://github.com/cloudQuant/DataFrame). It implements the canonical domain architecture of Python [**fincore v0.5.2**](https://github.com/cloudQuant/fincore) (`3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`) with zero Python runtime dependency, deterministic SHA-256 provenance digests, relocatable CMake package exports, and **2.1x–41.1x single-thread speedups** over the already vectorized `fincore v0.5.2` engine.

## Highlights

- **1-to-1 Domain Parity with `fincore v0.5.2`**: Exposes **273** canonical operation descriptors across 10 analytical domains (`metrics`, `performance`, `portfolio`, `attribution`, `risk`, `optimization`, `factor_analysis`, `simulation`, `report`, `data`) plus `viz`, `extensions`, and `runtime` execution sessions.
- **High-Throughput Native Kernels**:
  - $O(N)$ prefix/suffix two-stack rolling scans across 6 rolling metrics and the fused `rolling_engine` (**20.9x** faster than Python `v0.5.2`, **257.6x** faster than pre-Iteration-10 C++).
  - 2nd-order Active-Set box-and-equality QP solver for mean-variance `efficient_frontier` (**15.7x–23.8x** vs. `v0.5.2`) and Spinu (2013) log-barrier cyclic coordinate descent `risk_parity` (**20.9x–33.5x** vs. `v0.5.2`).
  - Integer asset/sector dictionary encoding, flat CSR cross-sectional views, single-pass causal Point-in-Time (`PIT`) cursor materialization, and orthogonal Givens QR rolling factor exposures.
  - Zero-allocation GARCH / EGARCH / GJR-GARCH maximum-likelihood workspaces and fused single-pass `perf_stats_bootstrap` / `bootstrap_summary`.
- **Self-Contained Offline Reporting & Optional Desktop GUI**:
  - Schema v2 `report_document` separated from renderers: deterministic HTML (`inline_svg` or embedded offline **Apache ECharts 5.5.0**, localized in `en` / `zh`), native XLSX (OpenXML with CWE-1236 formula escaping), native PDF 1.4, and Plotly/Bokeh JSON projections.
  - Optional `fincore::implot` desktop visualization component backed by Dear ImGui and ImPlot (`FINCORE_BUILD_IMPLOT=ON`); core analytics stay 100% headless.
- **Audited Production Hygiene**:
  - Zero warnings under `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror` (Clang/GCC) and `/W4 /WX` (MSVC).
  - Every translation unit under `src/` capped below `50 KB` (`122` `.cpp` files, max `46.6 KB`).
  - Verified across **1,122** Release + ImPlot + Oracle CTest cases, **1,118** ASan/UBSan sanitizer checks, **86** Python toolchain tests, **52** cross-language IEEE-754/SHA-256 parity checks, and **100% file-coverage Open Code Review** (`479/479` code/build/CI/test files).

## Domain Architecture

| Domain | Primary Headers | Core Capabilities |
| --- | --- | --- |
| **Metrics & Rolling** | `<fincore/metrics.hpp>`, `<fincore/rolling_engine.hpp>`, `<fincore/analysis_context.hpp>` | Cumulative/annual returns, volatility, Sharpe, Sortino, Calmar, Omega, Stutzer, max drawdown, alpha/beta, capture/timing ratios, yearly tables, $O(N)$ rolling metrics, `perf_stats_bootstrap`, thread-safe `analysis_context` |
| **Performance** | `<fincore/performance/returns.hpp>`, `<fincore/performance/cashflows.hpp>`, `<fincore/performance/inference.hpp>` | TWR, MWR / IRR / UTC-day XIRR (`/365`), cash-flow-adjusted TWR, block & IID bootstrap confidence intervals, disclosure summaries |
| **Portfolio** | `<fincore/portfolio.hpp>` | Immutable `portfolio_inputs`, long/short exposure, gross leverage, concentration, turnover, slippage adjustment, liquidity/capacity estimation, FIFO `extract_round_trips` & round-trip attribution |
| **Attribution** | `<fincore/attribution.hpp>`, `<fincore/attribution/fama_french.hpp>` | Multi-period Brinson-Fachler + Carino linking, style tilts & style performance, Fama-French 3/5-factor regression with risk-free deduction, rolling Givens QR exposures, `perf_attrib` |
| **Risk** | `<fincore/risk/models.hpp>`, `<fincore/risk/garch.hpp>`, `<fincore/risk/evt.hpp>`, `<fincore/risk/backtesting.hpp>` | Historical/parametric/Cornish-Fisher VaR & ES, GARCH(1,1) / EGARCH / GJR-GARCH MLE & multi-step forecasts, EVT (Hill, GPD MLE/PWM, GEV), Kupiec / Christoffersen / Acerbi-Szekely backtests, `walk_forward_var` |
| **Optimization** | `<fincore/optimization/objectives.hpp>`, `<fincore/optimization/frontier.hpp>`, `<fincore/optimization/risk_parity.hpp>` | Active-Set QP `efficient_frontier`, constrained `optimize_portfolio` (`min_variance`, `max_sharpe`, target return/risk, sector & weight bounds), Spinu convex CCD `risk_parity` |
| **Factor Analysis** | `<fincore/factor/data.hpp>`, `<fincore/factor/pit.hpp>`, `<fincore/factor/analysis.hpp>`, `<fincore/factor/research_detailed_export.hpp>` | Causal PIT materialization, `prepare_factor_data`, Pearson/Rank IC, ICIR, FDR inference, quantile returns & spreads, turnover, autocorrelation, event study, Fama-MacBeth IID/Newey-West, single-file HTML research reports |
| **Simulation** | `<fincore/simulation.hpp>` | Geometric Brownian Motion, Cholesky correlated multi-asset paths, Monte Carlo VaR/CVaR, `bootstrap_distribution` & `bootstrap_summary`, historical and parametric stress scenarios |
| **Report & Viz** | `<fincore/report/portfolio.hpp>`, `<fincore/report/html.hpp>`, `<fincore/report/xlsx.hpp>`, `<fincore/report/renderers.hpp>`, `<fincore/viz.hpp>` | Schema v2 `report_document`, offline HTML (`inline_svg` / `echarts`, `en` / `zh`), XLSX, native PDF 1.4, `artifact_bundle` v2 with SHA-256 manifests, Plotly/Bokeh projections, optional `fincore::implot` |
| **Data & Runtime** | `<fincore/dataframe.hpp>`, `<fincore/calendar.hpp>`, `<fincore/data.hpp>`, `<fincore/runtime.hpp>`, `<fincore/errors.hpp>` | UTC nanosecond `StdDataFrame<timestamp>`, content-addressed data snapshots with credential redaction, 48-op `builtin_catalog()` runtime sessions, deterministic JSON envelope v1, structured `fincore_error` |

## Single-Thread Performance vs. Python `fincore v0.5.2`

Measured on Apple Silicon (`arm64`), strictly locked to 1 thread (`OMP_NUM_THREADS=1`, `OPENBLAS_NUM_THREADS=1`, `VECLIB_MAXIMUM_THREADS=1`, `MKL_NUM_THREADS=1`), comparing AppleClang 17 `-O3 -DNDEBUG` against Python 3.12.11 (`numpy 2.5.5`, `pandas 3.1.2`, vectorized `fincore v0.5.2 @ 3a47321`) over 2 warmup pairs + 10 AB/BA interleaved pairs with 100% numerical parity:

| Workload | Pre-I10 C++ (`8a1174f`) | Python `v0.5.2` (`3a47321`) | `fincore_cpp` C++23 | Native Longitudinal Speedup | Speedup vs. Python `v0.5.2` |
| --- | ---: | ---: | ---: | ---: | ---: |
| `bench_01` Rolling 6-metric suite (`2,520d`, `window=252`) | `162.81 ms` | `9.20 ms` | **`0.44 ms`** | **`257.63x`** | **`20.92x`** |
| `bench_02` `perf_stats_bootstrap` (`13` metrics × `1,000` draws) | `424.93 ms` | `212.44 ms` | **`31.77 ms`** | **`12.75x`** | **`6.69x`** |
| `bench_03` `simulation::bootstrap_summary` (`10,000` draws) | `1,666.76 ms` | `255.93 ms` | **`104.88 ms`** | **`14.28x`** | **`2.44x`** |
| `bench_04` Round-trip FIFO pairing & stats (`20,000` fills) | `8.08 ms` | `63.42 ms` | **`4.60 ms`** | **`1.64x`** | **`13.79x`** |
| `bench_05` Attribution suite (`Brinson` + `Style` + `FF5` + `PerfAttrib`) | `248.37 ms` | `1,128.41 ms` | **`33.63 ms`** | **`7.10x`** | **`33.55x`** |
| `bench_06` Risk suite (`GARCH` + `GJR-GARCH` + `EVT GPD/GEV`, `2,520d`) | `1,626.85 ms` | `85.42 ms` | **`14.14 ms`** | **`109.48x`** | **`6.04x`** |
| `bench_07` Efficient frontier (`20` assets, `25` QP points) | `143.36 ms` | `17.34 ms` | **`1.05 ms`** | **`136.26x`** | **`15.73x`** |
| `bench_07b` `risk_parity` (`20` assets, Spinu convex CCD) | `12.40 ms` | `4.18 ms` | **`0.13 ms`** | **`95.38x`** | **`32.15x`** |
| `bench_08` Causal PIT materialization (`10k` obs) + Fama-MacBeth | `153.40 ms` | `16.61 ms` | **`3.70 ms`** | **`40.50x`** | **`4.49x`** |
| `bench_09` Factor prepare + 10-group IC/quantile + HTML (`50,400` rows) | `433.01 ms` | `1,400.93 ms` | **`98.18 ms`** | **`4.30x`** | **`14.27x`** |
| `bench_10` Alpha003 A-share E2E (`500` stocks CSV → single-file HTML) | `298.20 ms` | `7,095.67 ms` | **`177.94 ms`** | **`1.04x`** | **`39.88x`** |
| `bench_10` Alpha003 A-share E2E (`5,471` full market CSV → HTML) | `1,441.11 ms` | `55,432.38 ms` | **`1,857.06 ms`** | **`1.18x` (research)** | **`29.85x` (`31.21x` research)** |

See [`benchmarks/README.md`](benchmarks/README.md) for sub-stage breakdowns, memory footprints (`58.4 MiB` on 500 stocks, `575.1 MiB` on 5,471 stocks), and full reproduction commands.

## Requirements & Pinned Dependencies

- **CMake**: `3.25+`
- **C++23 Compiler**: AppleClang `16+` / LLVM Clang `17+`, GCC `13+`, or MSVC `19.40+` (Visual Studio 2022 17.10+)
- **Pinned Git Submodules** (`third_party/`):

| Dependency | Component | Submodule Path | Pinned Commit / Version | License |
| --- | --- | --- | --- | --- |
| [`cloudQuant/DataFrame`](https://github.com/cloudQuant/DataFrame) | Required (`core`) | `third_party/DataFrame` | `90aa4acf6437d5a34f7ab8dfb6e9250c3d53d230` | BSD-3-Clause |
| [`cloudQuant/imgui`](https://github.com/cloudQuant/imgui) | Optional (`implot`) | `third_party/imgui` | `4e99c0ab1a28c2b3d1f250ec0266dbf1e455ef58` | MIT |
| [`cloudQuant/implot`](https://github.com/cloudQuant/implot) | Optional (`implot`) | `third_party/implot` | `7eeb9168d2e5e6b14e266d8782ecf7e649dfc3a4` | MIT |
| Apache ECharts (vendored) | Embedded (`core`) | `assets/report/echarts.min.js` | `5.5.0` (`sha256: 42f8329d...`) | Apache-2.0 |

## Build & Install

### 1. Clone with Submodules

```bash
git clone --recurse-submodules https://github.com/cloudQuant/fincore_cpp.git
cd fincore_cpp
```

If you already cloned without `--recurse-submodules`:

```bash
git submodule update --init --recursive
```

### 2. Build & Run Tests (macOS / Linux)

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DFINCORE_BUILD_IMPLOT=ON \
  -DFINCORE_ENABLE_STRICT_WARNINGS=ON \
  -DFINCORE_WARNINGS_AS_ERRORS=ON

cmake --build build -j 8
ctest --test-dir build --output-on-failure -j 8
```

### 3. Install Relocatable CMake Package (`DataFrame` + `fincore`)

`fincoreConfig.cmake` resolves `DataFrame::DataFrame` via `find_dependency(DataFrame CONFIG REQUIRED)`. Install `DataFrame` and `fincore` into the same target prefix:

```bash
PREFIX="$PWD/stage"

# 1) Install pinned DataFrame into $PREFIX
cmake -S third_party/DataFrame -B build-df \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DHMDF_TESTING=OFF -DHMDF_EXAMPLES=OFF -DHMDF_BENCHMARKS=OFF
cmake --build build-df -j 8
cmake --install build-df --prefix "$PREFIX"

# 2) Build and install fincore (core + optional implot component)
cmake -S . -B build-pkg \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$PREFIX" \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DFINCORE_DATAFRAME_SOURCE_DIR="" \
  -DFINCORE_BUILD_TESTING=OFF \
  -DFINCORE_BUILD_IMPLOT=ON
cmake --build build-pkg -j 8
cmake --install build-pkg --prefix "$PREFIX" --component fincore
cmake --install build-pkg --prefix "$PREFIX" --component implot
```

On **Windows (Visual Studio 2022 Developer PowerShell + Ninja)**:

```powershell
$prefix = Join-Path $PWD.Path "stage"
cmake -S third_party/DataFrame -B build-df -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_INSTALL_PREFIX="$prefix" -DHMDF_TESTING=OFF -DHMDF_EXAMPLES=OFF -DHMDF_BENCHMARKS=OFF
cmake --build build-df --parallel 4
cmake --install build-df --prefix "$prefix"

cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="$prefix" -DCMAKE_INSTALL_PREFIX="$prefix" `
  -DFINCORE_DATAFRAME_SOURCE_DIR="" -DFINCORE_BUILD_TESTING=OFF -DFINCORE_BUILD_IMPLOT=OFF
cmake --build build-win --parallel 4
cmake --install build-win --prefix "$prefix" --component fincore
```

## Quick Start (Downstream CMake Consumer)

### `CMakeLists.txt`

```cmake
cmake_minimum_required(VERSION 3.25)
project(fincore_demo LANGUAGES CXX)

# Request 'core' (headless) and optionally 'implot'
find_package(fincore 0.5 CONFIG REQUIRED COMPONENTS core OPTIONAL_COMPONENTS implot)

add_executable(fincore_demo main.cpp)
target_link_libraries(fincore_demo PRIVATE fincore::fincore)
```

### `main.cpp`: Metrics, Rolling Engine & Offline HTML/XLSX Portfolio Report

```cpp
#include <fincore/analysis_context.hpp>
#include <fincore/calendar.hpp>
#include <fincore/dataframe.hpp>
#include <fincore/metrics.hpp>
#include <fincore/report/html.hpp>
#include <fincore/report/portfolio.hpp>
#include <fincore/report/xlsx.hpp>
#include <fincore/rolling_engine.hpp>
#include <fincore/version.hpp>

#include <array>
#include <fstream>
#include <iostream>

int main() {
    const auto returns = fincore::make_series(
        {fincore::utc_timestamp(2025, 1, 6),
         fincore::utc_timestamp(2025, 1, 7),
         fincore::utc_timestamp(2025, 1, 8),
         fincore::utc_timestamp(2025, 1, 9),
         fincore::utc_timestamp(2025, 1, 10)},
        fincore::returns_column,
        {0.012, -0.004, 0.018, -0.007, 0.009});

    std::cout << "native_abi=" << fincore::version_string
              << " oracle_parity=" << fincore::version() << '\n'
              << "cumulative_return=" << fincore::cumulative_return(returns) << '\n'
              << "max_drawdown=" << fincore::max_drawdown(returns) << '\n'
              << "sharpe_ratio=" << fincore::sharpe_ratio(returns) << '\n';

    // Fused O(N) rolling engine
    const fincore::rolling_engine engine{returns, std::nullopt, 3U};
    constexpr std::array metrics{
        fincore::rolling_metric::sharpe,
        fincore::rolling_metric::volatility,
        fincore::rolling_metric::max_drawdown};
    const auto rolling_frames = engine.compute(metrics);
    std::cout << "rolling_series_count=" << rolling_frames.size() << '\n';

    // Compute immutable schema-v2 report document once, render to HTML & XLSX
    const auto doc = fincore::build_portfolio_report(
        returns, nullptr, "Demo Strategy Report", nullptr, 3U);

    fincore::report_html_options html_opts;
    html_opts.language = "en";
    html_opts.chart_backend = fincore::report_chart_backend::inline_svg;

    std::ofstream{"portfolio_report.html", std::ios::binary}
        << fincore::render_html(doc, html_opts);
    std::ofstream{"portfolio_report.xlsx", std::ios::binary}
        << fincore::render_xlsx(doc);
    return 0;
}
```

Configure and run against your installed `$PREFIX`:

```bash
cmake -S . -B build-demo -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$PREFIX"
cmake --build build-demo -j 4
./build-demo/fincore_demo
```

## Version Contract

`fincore_cpp` maintains explicit, independent version domains (defined in `<fincore/version.hpp>` and domain model headers):

- **Native C++ Package / ABI Version (`0.5.2`)**: `fincore::version_string` (`"0.5.2"`), unified with the corresponding Python `fincore` release line and matched by `find_package(fincore 0.5 CONFIG REQUIRED)`.
- **Pinned Python Oracle Parity (`0.5.2`)**: `fincore::version()` and `fincore::pinned_version_string` (`"0.5.2"`), anchored to `cloudQuant/fincore` commit `3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`.
- **Serialization & Artifact Schemas**: `report_document_schema_version = 2`, `artifact_bundle` manifest `schema_version = 2`, `runtime_result_schema_version = 1`, `factor_analysis_fingerprint_version = 2`.

## CMake Options

| Option | Default | Description |
| --- | --- | --- |
| `FINCORE_BUILD_TESTING` | `ON` | Build unit, consumer, and regression test suites (GoogleTest) |
| `FINCORE_BUILD_IMPLOT` | `OFF` | Build the optional `fincore::implot` desktop visualization component |
| `FINCORE_BUILD_IMPLOT_DEMO` | `OFF` | Build the interactive OpenGL/GLFW ImPlot dashboard demo (`examples/implot_dashboard.cpp`) |
| `FINCORE_ENABLE_STRICT_WARNINGS` | `ON` | Enable `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow` (`/W4`) |
| `FINCORE_WARNINGS_AS_ERRORS` | `OFF` | Treat all compiler warnings on `fincore` targets as errors (`-Werror` / `/WX`) |
| `FINCORE_ENABLE_ASAN` | `OFF` | Instrument `fincore` targets with AddressSanitizer |
| `FINCORE_ENABLE_UBSAN` | `OFF` | Instrument `fincore` targets with UndefinedBehaviorSanitizer |
| `FINCORE_ENABLE_ORACLE_CTEST` | `OFF` | Register cross-language Python `fincore v0.5.2` oracle probe checks in CTest |

## Repository Layout

```text
fincore_cpp/
├── include/fincore/        # 117 public C++23 headers organized by canonical domain
├── src/                    # 122 modular C++23 translation units (all <= 50 KB)
├── assets/report/          # Embedded offline Apache ECharts 5.5.0 report bundle
├── licenses/               # Third-party notices and license texts (ECharts, ImGui, ImPlot)
├── cmake/                  # Dependency resolution, warnings, sanitizers, CMake package export
├── tests/                  # Unit suites, Python oracle probes, and relocated CMake consumers
├── benchmarks/             # v0.5.2 E2E parity/speedup worker & Alpha003 5,471-stock harness
├── examples/               # Standalone report renderers and ImPlot dashboard example
├── tools/                  # Paired benchmark orchestrators, package verifier & Python unit tests
├── mkdocs_docs/            # MkDocs online documentation source (https://cloudquant.github.io/fincore_cpp/)
└── docs/                   # Native usage guides, architecture articles, iteration plans & acceptance records
```

Historical phase-by-phase engineering and acceptance records (Phase 2A through Iteration 12) are preserved under [`docs/acceptance/historical-phase-log.md`](docs/acceptance/historical-phase-log.md) and [`docs/iterations/`](docs/iterations/).

## Quality & Verification Commands

```bash
# 1. Strict zero-warning Release + ImPlot build & CTest
cmake -S . -B build-rel -DCMAKE_BUILD_TYPE=Release \
  -DFINCORE_BUILD_IMPLOT=ON -DFINCORE_WARNINGS_AS_ERRORS=ON
cmake --build build-rel -j 8
ctest --test-dir build-rel --output-on-failure -j 8

# 2. ASan + UBSan sanitizer gate
cmake -S . -B build-san -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DFINCORE_BUILD_IMPLOT=ON -DFINCORE_WARNINGS_AS_ERRORS=ON \
  -DFINCORE_ENABLE_ASAN=ON -DFINCORE_ENABLE_UBSAN=ON
cmake --build build-san -j 8
ctest --test-dir build-san --output-on-failure -j 8

# 3. Python benchmark/oracle toolchain unit tests (86 tests)
python3 -m unittest discover -s tools/tests -v

# 4. Offline relocatable CMake installed-package verification
python3 tools/verify_installed_package.py \
  --dataframe-source third_party/DataFrame \
  --imgui-source third_party/imgui \
  --imgui-head 4e99c0ab1a28c2b3d1f250ec0266dbf1e455ef58 \
  --implot-source third_party/implot

# 5. Strict online documentation build
mkdocs build --strict
```

## Related `cloudQuant` Ecosystem Projects

| Project | Description |
| --- | --- |
| [**fincore**](https://github.com/cloudQuant/fincore) | Unified pure-Python quantitative performance, risk, attribution, optimization, and factor analytics platform (`v0.5.2`). |
| [**fincore_cpp**](https://github.com/cloudQuant/fincore_cpp) | This repository: C++23 native implementation of `fincore v0.5.2` built on `DataFrame` with 2.1x–41.1x single-thread speedups. |
| [**backtrader**](https://github.com/cloudQuant/backtrader) | Python algorithmic-trading framework for backtesting and live trading, actively maintained by cloudQuant. |
| [**backtrader-skills**](https://github.com/cloudQuant/backtrader-skills) | Offline strategy authoring, static review, and isolated subprocess testing toolkit for `backtrader`. |
| [**backtrader-mcp**](https://github.com/cloudQuant/backtrader-mcp) | Local-first MCP server for reproducible `backtrader` datasets, strategy drafts, and bounded backtest runs. |
| [**backtrader_web**](https://github.com/cloudQuant/backtrader_web) | "AI for Investor": Vue 3 + FastAPI full-cycle quantitative research, backtesting, paper trading, and live execution platform. |
| [**backtrader-agent**](https://github.com/cloudQuant/backtrader-agent) | Offline-first strategy-authoring agent runtime with content-addressed storage and hash-bound execution provenance. |

## Community & WeChat Official Account（微信公众号）

Follow our WeChat Official Account for `fincore` / `fincore_cpp` quantitative factor research, C++23 & pure-Python performance engineering deep dives, and release announcements:

![WeChat Official Account QR Code](docs/images/wechat-qrcode.jpeg)

## License & Third-Party Notices

`fincore_cpp` is released under the [MIT License](LICENSE). Pinned and embedded third-party components (`DataFrame`, `Dear ImGui`, `ImPlot`, and vendored `Apache ECharts 5.5.0`) retain their respective licenses and attributions under [`licenses/`](licenses/) and installed `share/licenses/fincore/`.
