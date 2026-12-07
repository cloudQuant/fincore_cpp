# Factor Analysis & PIT API

All cross-sectional factor research headers live under `<fincore/factor/*.hpp>`:

| Header | Key Types & Functions |
| --- | --- |
| `<fincore/factor/pit.hpp>` | `pit_point` (`as_of`, `known_at`, `effective_from`, `value`), `pit_observation`, `validate_pit_alignment`, `materialize_pit_factor`, `prepare_pit_factor_data`. |
| `<fincore/factor/data.hpp>` | `factor_series`, `forward_return_table`, `factor_grouping`, `prepare_factor_config`, `prepared_factor_data`, `compute_forward_returns`, `quantize_factor`, `prepare_factor_data`, `prepare_factor_data_by_horizon`. |
| `<fincore/factor/calendar.hpp>` & `<fincore/factor/timedelta.hpp>` | Trading-calendar offset arithmetic, custom business-day frequency parsing, overflow-safe nanosecond span helpers, and `get_forward_returns_columns`. |
| `<fincore/factor/performance.hpp>` | `factor_information_coefficient` (Pearson & Spearman Rank IC), `mean_information_coefficient`, `factor_returns`, `mean_return_by_quantile`, `compute_mean_returns_spread`, `quantile_turnover`, `factor_rank_autocorrelation`, `factor_cumulative_returns`, `factor_alpha_beta`. |
| `<fincore/factor/analysis.hpp>` | `factor_analysis_config`, `factor_analysis_model` (`result_fingerprint_version = 2`, `to_serializable()`), `analyze_factor` (standard & event-study overloads), `factor_model_inference` (Benjamini-Hochberg FDR). |
| `<fincore/factor/portfolio.hpp>` & `<fincore/factor/costs.hpp>` | Top-quantile / long-short factor portfolio weight construction (`factor_portfolio_inputs`), turnover-adjusted net-of-cost return series, and break-even transaction cost analysis. |
| `<fincore/factor/workflows.hpp>` & `<fincore/factor/research.hpp>` | Multi-factor correlation matrices, linear/IC-weighted factor combinations, regime/sub-period slicing, and `evaluate_factor_research`. |
| `<fincore/factor/research_detailed.hpp>` & `<fincore/factor/research_detailed_export.hpp>` | `research_spec` (`label = "next_open_to_open"` / `"close_to_close"`, `preprocess = "rank"` / `"zscore"` / `"none"`), `evaluate_and_export_factor_research_detailed` emitting manifest-verified artifacts. |
| `<fincore/factor/report.hpp>` & `<fincore/factor/tears.hpp>` | `build_factor_report(model, title)` producing a Schema v2 `report_document`, plus structured tear-sheet view models (`summary`, `returns`, `ic`, `turnover`, `event`). |
| `<fincore/factor/artifacts.hpp>` & `<fincore/factor/serialization.hpp>` | Deterministic JSON/CSV factor model persistence with strict bounds, `uint64` preservation, and schema version validation. |

## Group Views in `factor_analysis_model`

When `factor_analysis_config::by_group == true`, `factor_analysis_model` provides three distinct, clearly separated perspectives:

1. **Top-level fields** (`information_coefficient`, `mean_returns_by_quantile`, etc.): Full-universe aggregate views (matching Python `aggregate_*` attributes).
2. **`model.group_snapshots`**: Full-universe computation partitioned by group after cross-sectional demeaning (matching Python's primary `by_group` views).
3. **`model.grouped_results`**: Independent per-subgroup universe analyses where demeaning and quantile statistics are computed strictly within each group in isolation.
