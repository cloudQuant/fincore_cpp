# fincore_cpp — C++23 Quantitative Performance, Risk & Factor Analytics

**fincore_cpp** (`v0.1.0`) is the native **C++23** implementation of [**fincore v0.5.2**](https://github.com/cloudQuant/fincore) (`3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`), built on [`DataFrame`](https://github.com/cloudQuant/DataFrame) (`hmdf::StdDataFrame<std::int64_t>`). It brings institutional-grade return/drawdown analytics, multi-period attribution, GARCH/EVT tail-risk modeling, Active-Set QP & Spinu CCD portfolio optimization, causal Point-in-Time (`PIT`) cross-sectional factor research, and offline HTML/XLSX/PDF reporting directly to C++23 applications with **zero Python runtime dependency**.

```cpp
#include <fincore/calendar.hpp>
#include <fincore/dataframe.hpp>
#include <fincore/metrics.hpp>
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

    std::cout << "Sharpe: " << fincore::sharpe_ratio(returns) << '\n'
              << "MaxDD:  " << fincore::max_drawdown(returns) << '\n';
}
```

## Why `fincore_cpp`?

1. **1-to-1 Domain Parity with Python `fincore v0.5.2`**: Covers **273** canonical operation descriptors across 10 analytical domains (`metrics`, `performance`, `portfolio`, `attribution`, `risk`, `optimization`, `factor_analysis`, `simulation`, `report`, `data`) plus `viz`, `extensions`, and `runtime`, verified by **52** cross-language IEEE-754 and SHA-256 digest checks.
2. **2.1x–41.1x Single-Thread Speedups Over Vectorized Python `v0.5.2`**: Uses $O(N)$ prefix/suffix rolling scans, 2nd-order Active-Set QP, Spinu (2013) log-barrier CCD `risk_parity`, integer asset/group encoding with flat CSR cross-sections, zero-allocation MLE closures, and locale-free `std::to_chars` report formatting.
3. **Relocatable CMake Packaging & Headless Core**: Ships `fincoreConfig.cmake` with `COMPONENTS core` (100% headless) and `OPTIONAL_COMPONENTS implot` (Dear ImGui + ImPlot desktop charts).
4. **Hardened Quality Baseline**: Zero compiler warnings under `-Werror` / `/WX`, all `122` source files under `50 KB`, **1,122** Release + ImPlot + Oracle CTest checks, **1,118** ASan/UBSan checks, and a **100%-coverage (`479/479` files) Open Code Review** audit.

## Documentation Map

- **Getting Started**:
  - [Installation & CMake Packaging](getting-started/installation.md): Toolchain requirements, submodule checkout, relocatable prefix installation, and offline package verification.
  - [Quick Start](getting-started/quickstart.md): Complete downstream CMake project computing scalar metrics, fused rolling windows, and offline HTML/XLSX/PDF reports.
  - [Migrating from Python `fincore`](getting-started/migration-from-python.md): Mapping pandas objects, UTC nanosecond timestamps, missing-data semantics, and structured `fincore_error` diagnostics.
- **User Guide**:
  - [Architecture & Data Contracts](guide/architecture-and-contracts.md): DataFrame layout, concurrency guarantees, version domains, and security hardening.
  - [Factor Research & PIT Pipeline](guide/factor-research.md): Causal Point-in-Time materialization, IC/FDR inference, quantile portfolios, Fama-MacBeth regressions, and Alpha003 single-file HTML tear sheets.
  - [Performance Benchmarks](guide/benchmarks.md): Controlled single-thread AB/BA methodology, 12-row performance matrix vs. Python `fincore v0.5.2`, and reproduction commands.
- **API Reference**:
  - [Overview & Header Map](api/index.md) · [Metrics & Performance](api/metrics-and-performance.md) · [Portfolio & Attribution](api/portfolio-and-attribution.md) · [Risk & Optimization](api/risk-and-optimization.md) · [Factor Analysis & PIT](api/factor-analysis.md) · [Simulation, Data & Runtime](api/simulation-and-runtime.md) · [Reports & Visualization](api/reports-and-visualization.md)
- **Development**:
  - [Quality Gates & CI/CD](development/quality-and-ci.md) · [Changelog & Release Notes](development/changelog.md) · [Ecosystem](ecosystem.md)

## Community & WeChat Official Account（微信公众号）

扫码关注微信公众号，获取 `fincore`、`fincore_cpp` 与 `backtrader` 量化研究、C++23 / 纯 Python 性能优化实战与版本更新动态：

![WeChat Official Account QR Code](assets/wechat-qrcode.jpeg)
