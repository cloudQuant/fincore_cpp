# Portfolio & Attribution API

## Portfolio Analytics (`<fincore/portfolio.hpp>`)

`<fincore/portfolio.hpp>` aggregates five domain headers covering holdings, execution logs, liquidity capacity, and FIFO round-trip trade lifecycle analytics:

| Header | Core Types & Operations |
| --- | --- |
| `<fincore/portfolio/models.hpp>` | `portfolio_inputs`: immutable value-owning snapshot distinguishing absent (`std::nullopt`) vs. supplied-empty optional tables (`positions`, `transactions`, `benchmark`), with copy-on-materialize isolation (`inputs.materialize()`). |
| `<fincore/portfolio/positions.hpp>` | `get_percent_alloc`, `get_top_long_short_abs`, `gross_lev`, `long_short_exposure`, `max_median_position_concentration`, sector exposure aggregation. Missing or non-`double` columns raise `fincore::input_error`. |
| `<fincore/portfolio/transactions.hpp>` | `get_turnover`, `make_transaction_frame`, `adjust_returns_for_slippage`, daily traded volume and execution drift summaries. |
| `<fincore/portfolio/round_trips.hpp>` | FIFO lot matching (`extract_round_trips`, handling optional `"cash"` columns and skipping zero-quantity fills), `gen_round_trip_stats` (PnL, return quantiles, NaN-safe medians, holding duration, win/profit ratios), and symbol/sector attribution (`apply_sector_mappings_to_round_trips`). |
| `<fincore/portfolio/capacity.hpp>` | `days_to_liquidate_positions` ($O(N)$ rolling ADV window scan), `get_low_liquidity_transactions`, `apply_slippage_penalty`, and capital capacity curves. |

## Multi-Period & Factor Attribution (`<fincore/attribution.hpp>`)

| Header | Core Types & Operations |
| --- | --- |
| `<fincore/attribution/brinson.hpp>` | Single-period and multi-period Brinson-Fachler attribution (`allocation`, `selection`, `interaction`, `total_active_return`) with **Carino logarithmic linking** across periods and deterministic sector alignment. |
| `<fincore/attribution/style.hpp>` | Style tilt matrices, rolling style drift, and style benchmark performance decomposition. |
| `<fincore/attribution/fama_french.hpp>` | Fama-French 3-factor and 5-factor OLS regressions with explicit non-zero risk-free rate deduction, $t$-statistics, $R^2$ / adjusted $R^2$, and multi-asset idiosyncratic volatility. |
| `<fincore/attribution/factor_regression.hpp>` | Cross-sectional & time-series multi-factor regressions with IID and **Newey-West HAC** covariance estimators. |
| `<fincore/attribution/factor_exposures.hpp>` | Rolling multi-factor exposure estimation accelerated via orthogonal **Givens QR** downdate/update steps. |
| `<fincore/attribution/factor_attribution.hpp>` & `<fincore/attribution/performance.hpp>` | Daily factor return decomposition (`common_returns`, `specific_returns`, `tilt_returns`, `timing_returns`) and `perf_attrib` summary tables. |
| `<fincore/attribution/factor_prediction.hpp>` | Out-of-sample factor return and covariance projection utilities. |
