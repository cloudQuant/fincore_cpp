# Architecture & Data Contracts

`fincore_cpp` is engineered around deterministic, value-owning C++23 domain models, zero hidden global state, and strict separation between numerical computation and serialization/rendering.

## Core Data Model (`<fincore/dataframe.hpp>` & `<fincore/calendar.hpp>`)

- **Timestamp Representation**: `fincore::timestamp` is `std::int64_t` representing **UTC nanoseconds since the Unix epoch** (`1970-01-01T00:00:00Z`). Construct timestamps deterministically with `fincore::utc_timestamp(year, month, day, hour, minute, second, nanosecond)` without host-timezone drift.
- **Tabular Storage**: `fincore::dataframe` aliases `hmdf::StdDataFrame<fincore::timestamp>`.
  - Single-series APIs read `double` columns (defaulting to `fincore::returns_column` = `"returns"`).
  - Multi-asset panels store sorted unique UTC `timestamp` values in the index and one `double` column per asset symbol (plus `"cash"` for position tables where applicable).
  - `fincore::align_on_common_index` performs deterministic inner-index alignment while preserving column types and ordering.
- **NaN & Non-Finite Policies**:
  - `NaN` values follow each domain's documented skip/drop contract (e.g., `calc_distribution_stats` propagates `NaN` matching `np.percentile`, while round-trip medians skip `NaN` matching `pandas.Series.median(skipna=True)`).
  - Sorting and quantile selection use total/NaN-partitioned comparators (`include/fincore/detail/stable_double_order.hpp`) to guarantee strict weak ordering and zero undefined behavior on arbitrary IEEE-754 inputs.

## Thread Safety & Concurrency Guarantees

- **Stateless Kernels**: All free functions across `metrics`, `performance`, `portfolio`, `attribution`, `risk`, `optimization`, `factor`, `simulation`, and `report` operate solely on caller-supplied inputs and local stack/heap workspaces, making concurrent execution across independent inputs completely lock-free.
- **Shared `const` Readers**:
  - `fincore::analysis_context` guards its lazy scalar cache (`scalar_cache_` and `computation_counts_`) with an internal `mutable std::mutex`, ensuring concurrent calls to `ctx.summary()` on a shared `const analysis_context` are data-race-free.
  - `fincore::bokeh_backend` and `fincore::plotly_backend` store `last_show_status()` in lock-free `std::atomic<std::uint8_t>` slots, remaining safely copyable, movable, and concurrently callable across threads.
  - HTML/SVG/CSV number formatting uses locale-independent `std::to_chars` instead of `std::ostringstream`, avoiding global C++ `std::locale` mutex contention under multi-threaded report generation.

## Independent Version Domains

`fincore_cpp` avoids conflating library ABI versioning with serialized artifact schemas:

| Version Constant | Header | Current Value | Scope |
| --- | --- | --- | --- |
| `fincore::version_string` | `<fincore/version.hpp>` | `"0.5.2"` | Native C++23 CMake package & ABI version (`find_package(fincore 0.5)`), aligned with `fincore v0.5.2`. |
| `fincore::version()` / `pinned_version_string` | `<fincore/version.hpp>` | `"0.5.2"` | Pinned upstream Python `fincore` oracle release (`3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`). |
| `report_document_schema_version` | `<fincore/report/models.hpp>` | `2` | Portable report document model (`sections`, `metrics`, `tables`, `series`, `units`). |
| `factor_analysis_fingerprint_version` | `<fincore/factor/analysis.hpp>` | `2` | Deterministic SHA-256 `result_fingerprint` on `factor_analysis_model`. |
| `runtime_result_schema_version` | `<fincore/runtime/serialization.hpp>` | `1` | Native JSON transport envelope (`fincore.runtime_result`) with exact IEEE-754 hex tags. |
| `risk_validation_report_schema_version` | `<fincore/risk/report.hpp>` | `1` | Structured walk-forward / backtest validation dictionary & JSON schema. |
| Artifact Bundle Manifest | `<fincore/runtime/utilities.hpp>` | `2` | `.fincore-manifest.json` per-file byte count, media type, provenance, and SHA-256 digest. |

## Security & Input Hardening Baseline

Audited across Iteration 11 (`security-audit-skill`) and Iteration 12 (100%-coverage Open Code Review):

- **Strict RFC 3629 UTF-8 & Bounded JSON Parsing**: Native JSON deserializers reject overlong UTF-8 sequences, surrogate halves, out-of-range code points, and deeply nested payloads exceeding the recursion ceiling.
- **HTML / SVG / Script Injection Prevention (`CWE-79`)**: HTML titles, table cells, SVG attributes (including Plotly heatmap `color_stops`), and inline `<script>` JSON payloads escape `<`, `>`, `&`, `"`, `'`, `</script>`, and `<!--` tokens.
- **Spreadsheet Formula & Archive Safety (`CWE-1236`)**: `render_xlsx` escapes leading formula triggers (`=`, `+`, `-`, `@`, tab/CR), deduplicates 31-character worksheet titles safely, and enforces ZIP32 size ceilings.
- **Snapshot Credential Redaction**: Data provider descriptors and snapshot manifests automatically redact URI userinfo (`user:pass@host`) and sensitive authentication headers (`Authorization`, `Cookie`, API keys/tokens) before persistence.
- **Atomic Safe Artifact Persistence**: `write_artifact_bundle` rejects path traversal (`..`), symlinks, and non-empty pre-existing target directories, cleaning up partial outputs if an I/O failure occurs.
