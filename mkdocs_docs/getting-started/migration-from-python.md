# Migrating from Python `fincore`

`fincore_cpp` mirrors the domain organization and mathematical contracts of Python [**fincore v0.5.2**](https://github.com/cloudQuant/fincore) (`3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`), but exposes idiomatic, value-owning **C++23** types rather than Python bindings or pandas wrappers.

## Conceptual Mapping

| Python `fincore v0.5.2` | C++23 `fincore_cpp` | Notes |
| --- | --- | --- |
| `pd.DatetimeIndex` (UTC) | `std::vector<fincore::timestamp>` | Signed 64-bit UTC nanoseconds since `1970-01-01T00:00:00Z`, built with `fincore::utc_timestamp(...)`. |
| `pd.Series(values, index=idx)` | `fincore::make_series(idx, col, values)` | Stored as a 1-column `fincore::dataframe` (`hmdf::StdDataFrame<timestamp>`). Default return column name is `fincore::returns_column` (`"returns"`). |
| `pd.DataFrame` (multi-asset) | `fincore::dataframe` | Load sorted unique `timestamp` index via `load_index(...)` and `double` columns via `load_column<double>(name, vec, hmdf::nan_policy::dont_pad_with_nans)`. |
| `MultiIndex(date, asset)` factor series | `fincore::factor_series` | Parallel `dates`, `assets`, and `values` vectors (`<fincore/factor/data.hpp>`). |
| `fincore.errors.FincoreError` hierarchy | `fincore::fincore_error` | Single `std::runtime_error` subclass carrying structured `error_info` (`category`, `code`, `message`, `fields`, `report`). |
| `fincore.report.portfolio.compute.build_portfolio_report` | `fincore::build_portfolio_report` | Emits immutable `fincore::report_document` (`schema_version == 2`). |
| `write_html` / `write_xlsx` / `write_pdf` | `render_html` / `render_xlsx` / `write_pdf` | Offline renderers with deterministic SHA-256 `artifact_bundle` support. |
| `fincore.__version__` (`"0.5.2"`) | `fincore::version()` / `fincore::version_string` (`"0.5.2"`) | Native CMake package version (`0.5.2`) and pinned Python oracle identity are aligned 1-to-1. |

## Module-to-Header Reference

| Python Module (`fincore.*`) | C++23 Header (`<fincore/...>`) |
| --- | --- |
| `fincore.metrics.*` | `<fincore/metrics.hpp>` (or granular `<fincore/metrics/ratios.hpp>`, `<fincore/metrics/rolling.hpp>`, etc.) |
| `fincore.performance.*` | `<fincore/performance/returns.hpp>`, `<fincore/performance/cashflows.hpp>`, `<fincore/performance/inference.hpp>`, `<fincore/performance/disclosures.hpp>` |
| `fincore.portfolio.*` | `<fincore/portfolio.hpp>` (`positions.hpp`, `transactions.hpp`, `round_trips.hpp`, `capacity.hpp`, `models.hpp`) |
| `fincore.attribution.*` | `<fincore/attribution.hpp>` and `<fincore/attribution/fama_french.hpp>`, `<fincore/attribution/performance.hpp>` |
| `fincore.risk.*` | `<fincore/risk/models.hpp>`, `<fincore/risk/garch.hpp>`, `<fincore/risk/evt.hpp>`, `<fincore/risk/backtesting.hpp>`, `<fincore/risk/walk_forward.hpp>` |
| `fincore.optimization.*` | `<fincore/optimization/objectives.hpp>`, `<fincore/optimization/frontier.hpp>`, `<fincore/optimization/risk_parity.hpp>` |
| `fincore.factor_analysis.*` | `<fincore/factor/data.hpp>`, `<fincore/factor/pit.hpp>`, `<fincore/factor/analysis.hpp>`, `<fincore/factor/research.hpp>`, `<fincore/factor/report.hpp>` |
| `fincore.simulation.*` | `<fincore/simulation.hpp>` |
| `fincore.report.*` | `<fincore/report/models.hpp>`, `<fincore/report/portfolio.hpp>`, `<fincore/report/risk.hpp>`, `<fincore/report/html.hpp>`, `<fincore/report/xlsx.hpp>`, `<fincore/report/renderers.hpp>` |
| `fincore.viz.*` | `<fincore/viz.hpp>`, `<fincore/viz/plotly_document.hpp>`, `<fincore/viz/bokeh_document.hpp>`, `<fincore/viz/implot_backend.hpp>` |
| `fincore.data.*` / `fincore.runtime.*` | `<fincore/data.hpp>`, `<fincore/extensions.hpp>`, `<fincore/runtime.hpp>` |

## Handling Structured Errors

In Python `fincore`, domain validation failures raise subclasses such as `ValidationError`, `InsufficientDataError`, `DataAlignmentError`, or `NumericalError`. In C++23, catch `const fincore::fincore_error&` and inspect `error.category()`, `error.code()`, and `error.fields()`:

```cpp
#include <fincore/dataframe.hpp>
#include <fincore/errors.hpp>
#include <fincore/metrics.hpp>
#include <iostream>

void safe_compute(const fincore::dataframe& frame) {
    try {
        const double sr = fincore::sharpe_ratio(frame);
        std::cout << "Sharpe=" << sr << '\n';
    } catch (const fincore::fincore_error& err) {
        std::cerr << "[" << err.category() << " / " << err.code() << "] "
                  << err.what() << '\n';
    }
}
```

Missing or wrong-typed `DataFrame` columns never leak raw `hmdf::ColNotFound` exceptions through public `fincore` APIs; they are translated deterministically into `fincore::input_error` / `fincore::fincore_error`.

## Documented Native Scope & Edge-Policy Differences

While all 52 cross-language parity benchmarks match Python `fincore v0.5.2` within IEEE-754 tolerances, be aware of intentional native boundaries when migrating workflows:

1. **No Live Network Data SDKs or Python Object Graphs**: Online market-data fetchers (`Yahoo`, `AlphaVantage`, `Tushare`/`AkShare`), Python dynamic plugin entry-point discovery, PyMC MCMC posterior objects, and live Matplotlib/Bokeh Python artist objects are excluded. Use `fincore::data` snapshots or load market data from your native C++ feed/storage layer.
2. **Strict Non-Finite & Degenerate Guards**:
   - Native GARCH/EGARCH/GJR-GARCH fits reject non-finite (`±inf`) or zero-variance series after `NaN` cleaning rather than returning silent degenerate parameter tuples.
   - Native `irr` / `mwr` rejects candidate roots whose normalized net-present-value residual exceeds `1e-10`.
3. **Report Byte Representation**: Native HTML (`inline_svg` / `echarts`), XLSX, and PDF renderers share Schema v2 semantics and SHA-256 provenance manifests, while using native C++ serializers (`std::to_chars`, base-14 Helvetica PDF 1.4 writer) rather than Chromium or openpyxl byte streams.
