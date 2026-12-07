# Reports & Visualization API

## Portable Report Models (`<fincore/report/models.hpp>`)

`fincore::report_document` (`report_document_schema_version == 2`) is an immutable-by-convention value tree composed of:

- `report_section`: Section key, localized/custom title, notes, `std::vector<report_metric>`, `std::vector<report_table>`, and `std::vector<report_series>`.
- `report_metric`: Key, label, numeric/text value, and explicit unit (`"fraction"`, `"ratio"`, `"currency"`, `"days"`, etc.).
- `report_table`: Column headers and typed `report_cell` rows (numbers, strings, missing/non-finite markers).
- `report_series`: Prepared `x` / `y` coordinate vectors, series label, axis titles, and unit metadata so renderers never recompute analytics.

Domain builders producing `report_document`:

- `fincore::build_portfolio_report` (`<fincore/report/portfolio.hpp>`)
- `fincore::build_risk_report` (`<fincore/report/risk.hpp>`)
- `fincore::build_factor_report` (`<fincore/factor/report.hpp>`)

## Offline File Renderers

| Header | Function | Output Format & Details |
| --- | --- | --- |
| `<fincore/report/html.hpp>` | `render_html(doc, options)` | Deterministic single-file HTML5 (`<!doctype html>`). Supports `options.language` (`"en"` or `"zh"`) and `options.chart_backend` (`report_chart_backend::inline_svg` or `report_chart_backend::echarts` embedding offline Apache ECharts 5.5.0). |
| `<fincore/report/xlsx.hpp>` | `render_xlsx(doc, options)` | Dependency-free OpenXML `.xlsx` binary string with 31-char worksheet title deduplication, CWE-1236 formula injection escaping, and ZIP32 bounds enforcement. |
| `<fincore/report/renderers.hpp>` | `render_pdf_bytes(doc)` / `write_pdf(doc, path)` | Deterministic native PDF 1.4 writer using base-14 Helvetica fonts, formatted tables, and vector line-chart paths. |
| `<fincore/report/renderers.hpp>` | `render_plotly(doc)` / `render_bokeh(doc)` / `render_matplotlib(doc)` | Projects prepared `report_series` into `report_artifact_bundle` structures carrying `plotly_document`, `bokeh_document`, or `report_static_axes` along with `report_digest()`. |

## Visualization & Optional Desktop `fincore::implot` (`<fincore/viz/*.hpp>`)

| Header | Component | Purpose |
| --- | --- | --- |
| `<fincore/viz/chart_data.hpp>` & `<fincore/viz/render_model.hpp>` | `core` | Headless chart data models (line, bar, histogram, heatmap, drawdown underwater, rolling bands, quantile bars). |
| `<fincore/viz/html_builder.hpp>` | `core` | Standalone offline HTML chart composer with strict XML/script escaping. |
| `<fincore/viz/plotly_document.hpp>` & `<fincore/viz/bokeh_document.hpp>` | `core` | Declarative JSON/HTML interactive chart documents and thread-safe `plotly_backend` / `bokeh_backend` adapters. |
| `<fincore/viz/implot_backend.hpp>` | `implot` | Native Dear ImGui + ImPlot rendering routines for live C++23 desktop research dashboards (see `examples/implot_dashboard.cpp`), hardened against empty/malformed dimensions, non-finite coordinates, and single-group axis tick bounds. |
