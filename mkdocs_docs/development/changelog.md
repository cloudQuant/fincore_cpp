# Changelog & Release Notes

`fincore_cpp` uses Semantic Versioning and aligns its native C++23 CMake package & ABI version (`0.5.2`, `fincore::version_string`) 1-to-1 with its pinned upstream Python oracle release (`fincore v0.5.2` @ `3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`, `fincore::version()`).

## `v0.5.2` (`2026-12-07`) — Official C++23 Release Aligned with `fincore v0.5.2`

### Release Summary

- **Full 10-Domain `fincore v0.5.2` Architecture**:
  - **117** public C++23 headers, **122** modular `.cpp` translation units (all `<= 46.6 KB`), **273** canonical operation descriptors, and **48** runtime session operations.
  - Covers `metrics`, `performance`, `portfolio`, `attribution`, `risk`, `optimization`, `factor_analysis` (including causal `PIT` materialization & Fama-MacBeth), `simulation`, `report` (HTML `inline_svg` / offline ECharts 5.5.0 in `en`/`zh`, OpenXML `.xlsx`, native PDF 1.4), `viz` (Plotly/Bokeh projections + optional `fincore::implot`), `data` snapshots, `extensions`, and `runtime`.
- **Single-Thread Performance Highlights vs. Vectorized Python `fincore v0.5.2`**:
  - **39.88x** on Alpha003 500-stock CSV-to-HTML research (`29.85x` wall / `31.21x` research stage on all **5,471** A-share stocks, `1.86 s` total).
  - **33.55x** on full multi-period attribution (`Brinson` + `Style` + `Fama-French 5F` + `PerfAttrib`).
  - **32.15x** on 20-asset `risk_parity` via Spinu (2013) convex log-barrier cyclic coordinate descent.
  - **20.92x** on 6-metric rolling window suite (`257.63x` longitudinal native speedup via $O(N)$ prefix/suffix two-stack scans).
  - **15.73x** on 20-asset, 25-point mean-variance `efficient_frontier` (`136.26x` longitudinal speedup via 2nd-order Active-Set QP).
  - **14.27x** on 50,400-row, 10-sector factor preparation, grouped IC/quantile evaluation, and HTML report rendering (`21.60x` in preparation, `29.17x` in HTML rendering).
  - **13.79x** on 20,000-fill FIFO round-trip pairing and statistics.
- **Verification & Security Hardening (Iterations 10–12)**:
  - **Iteration 10 (`da52f18..c36fa3c`)**: Re-anchored all numerical/SHA-256 parity checks (`52/52`) to `fincore v0.5.2`, split mega translation units below `50 KB`, and enforced zero-warning `-Werror` / `/WX` compilation.
  - **Iteration 11 (`dcc04f5..2e69f2b`, `P140–P150`)**: Hardened RFC 3629 UTF-8 & bounded JSON depth, XLSX formula escaping (`CWE-1236`) & ZIP32 bounds, HTML/script Unicode escaping, data-snapshot URI credential redaction, `analysis_context` mutex thread safety, and Spinu CCD `risk_parity`.
  - **Iteration 12 (`49a23a8..868f4cc`, `P151–P158`)**: Completed **100% file-coverage (`479/479` files, `149,797` LOC) Open Code Review**, eliminating `NaN` comparator UB, hardening `implot_backend` bounds, escaping Plotly SVG `color_stops` (`CWE-79`), unifying `fincore::input_error` on missing DataFrame columns, making `bokeh_backend` / `plotly_backend` status slots `std::atomic`, rejecting boolean `int`-subclass benchmark payloads, isolating unit-test temp directories with PID + RAII cleanup, and SHA-pinning CI workflows.
