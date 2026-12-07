# Risk & Optimization API

## Risk Models, GARCH, EVT & Backtesting (`<fincore/risk/*.hpp>`)

| Header | Key Functions & Structures |
| --- | --- |
| `<fincore/risk/models.hpp>` | Historical, Gaussian parametric, and Cornish-Fisher Value-at-Risk (`VaR`) and Expected Shortfall (`ES` / `CVaR`). |
| `<fincore/risk/garch.hpp>` | Zero-allocation MLE fits and multi-step forecasts for **GARCH(1,1)** (`fit_garch11`, `forecast_garch11`), **EGARCH** (`fit_egarch`, `forecast_egarch`), and **GJR-GARCH** (`fit_gjr_garch`, `forecast_gjr_garch`), plus `forecast_volatility`, `conditional_var`, and `conditional_es`. Rejects non-finite (`±inf`) or zero-variance post-cleaning series cleanly. |
| `<fincore/risk/evt.hpp>` | Extreme Value Theory tail modeling: `hill_estimator`, Peaks-Over-Threshold Generalized Pareto (`gpd_fit` via MLE or PWM), Block-Maxima Generalized Extreme Value (`gev_fit`), `evt_var`, `evt_cvar`, and unified `extreme_risk`. |
| `<fincore/risk/backtesting.hpp>` | `kupiec_pof_test` (unconditional coverage), `christoffersen_independence_test` & conditional coverage, `acerbi_szekely_es_test` (with deterministic bootstrap p-values), and Basel traffic-light zone classification. |
| `<fincore/risk/walk_forward.hpp>` | Expanding and rolling `walk_forward_var` / `walk_forward_es` out-of-sample risk evaluation with breach diagnostics. |
| `<fincore/risk/specs.hpp>` & `<fincore/risk/report.hpp>` | Declarative risk model specifications and `build_risk_validation_report` (`schema_version == 1`). |

### Example: GJR-GARCH Conditional VaR & GPD Tail Risk

```cpp
#include <fincore/risk/evt.hpp>
#include <fincore/risk/garch.hpp>
#include <iostream>

void evaluate_tail_risk(const fincore::dataframe& returns) {
    const auto cvar_est = fincore::conditional_es(
        returns, fincore::garch_model::gjr_garch, /*alpha=*/0.05, /*horizon=*/1U);
    const auto tail = fincore::extreme_risk(
        returns, /*alpha=*/0.01, fincore::evt_tail::lower, fincore::evt_model::gpd);

    std::cout << "1-day 95% GJR-GARCH ES: " << cvar_est.value << '\n'
              << "99% EVT GPD VaR / CVaR: " << tail.var << " / " << tail.cvar << '\n';
}
```

## Portfolio Optimization (`<fincore/optimization/*.hpp>`)

| Header | Key Functions & Solvers |
| --- | --- |
| `<fincore/optimization/frontier.hpp>` | `efficient_frontier(returns, frontier_config)`: Traces `n_points` mean-variance portfolios using a **2nd-order Active-Set box-and-equality QP solver** (`136.3x` faster than first-order projected gradient, `15.7x` faster than Python `fincore v0.5.2`), returning `min_variance`, `max_sharpe`, weights, and per-point KKT residual diagnostics (`frontier_point_diagnostics`). |
| `<fincore/optimization/objectives.hpp>` | `optimize_portfolio`: Constrained optimization supporting `min_variance`, `max_sharpe`, target return, target volatility, per-asset box bounds, and sector weight constraints (validating empty/unknown sector memberships). |
| `<fincore/optimization/risk_parity.hpp>` | `risk_parity(returns, risk_budget, max_iter)`: **Spinu (2013) convex log-barrier cyclic coordinate descent (CCD)** solver with analytical-gradient fallback (**32.2x** faster than Python `v0.5.2`, matching equal/custom risk budgets to `5.4e-09`). |
