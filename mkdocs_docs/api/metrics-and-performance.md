# Metrics & Performance API

## Return, Drawdown & Ratio Metrics (`<fincore/metrics.hpp>`)

Including `<fincore/metrics.hpp>` pulls in all 15 leaf headers under `<fincore/metrics/*.hpp>`:

| Leaf Header | Key Functions & Types |
| --- | --- |
| `<fincore/metrics/returns.hpp>` | `returns_column` (`"returns"`), `daily_annualization` (`252.0`), `simple_returns`, `log_returns`, `cum_returns`, `cumulative_return`, `annual_return`, `aggregate_returns` |
| `<fincore/metrics/drawdown.hpp>` | `max_drawdown`, `drawdown_series`, `top_drawdowns`, `max_drawdown_days`, `max_drawdown_recovery_days`, `second_max_drawdown`, `ulcer_index` |
| `<fincore/metrics/ratios.hpp>` | `sharpe_ratio`, `sortino_ratio`, `calmar_ratio`, `omega_ratio`, `information_ratio`, `tail_ratio`, `stability_of_timeseries`, `stutzer_index`, `deflated_sharpe_ratio`, `mar_ratio`, `sterling_ratio`, `burke_ratio`, `kappa_three_ratio` |
| `<fincore/metrics/risk.hpp>` | `annual_volatility`, `downside_risk`, `value_at_risk`, `conditional_value_at_risk`, `tracking_error`, `var_excess_return`, `residual_risk` |
| `<fincore/metrics/alpha_beta.hpp>` | `alpha`, `beta`, `alpha_beta`, `annual_alpha`, `up_alpha_beta`, `down_alpha_beta` |
| `<fincore/metrics/timing.hpp>` | `up_capture`, `down_capture`, `up_down_capture`, `batting_average`, `treynor_mazuy_timing`, `henriksson_merton_timing`, `market_timing_return` |
| `<fincore/metrics/stats.hpp>` | `skewness`, `kurtosis`, `hurst_exponent`, `autocorrelation`, `serial_correlation`, `jarque_bera` |
| `<fincore/metrics/consecutive.hpp>` | `max_consecutive_up_days`, `max_consecutive_down_days`, `max_consecutive_gain`, `max_consecutive_loss`, `win_rate`, `loss_rate`, `profit_factor` |
| `<fincore/metrics/yearly.hpp>` | `annual_return_by_year`, `annual_volatility_by_year`, `sharpe_ratio_by_year`, `max_drawdown_by_year` |
| `<fincore/metrics/rolling.hpp>` | $O(N)$ rolling window functions: `roll_mean_return`, `roll_volatility`, `roll_sharpe_ratio`, `roll_sortino_ratio`, `roll_max_drawdown`, `roll_alpha`, `roll_beta`, `roll_alpha_beta`, `roll_up_capture`, `roll_down_capture` |
| `<fincore/metrics/perf_stats.hpp>` | `perf_stats`, `perf_stats_bootstrap`, `calc_distribution_stats` |
| `<fincore/metrics/perf_attrib.hpp>` | `perf_attrib` summary helpers |
| `<fincore/metrics/bayesian.hpp>` | Analytic Normal-Inverse-Gamma conjugate posterior summaries, credible intervals, and probabilistic Sharpe utilities |
| `<fincore/metrics/frequencies.hpp>` | Period constants & annualization factor resolvers (`daily`, `weekly`, `monthly`, `quarterly`, `yearly`) |

## Fused Rolling Engine (`<fincore/rolling_engine.hpp>`)

`fincore::rolling_engine` validates and aligns `returns` and optional `benchmark` once, then computes multiple $O(N)$ rolling series in a single pass:

```cpp
enum class rolling_metric { mean_return, volatility, sharpe, max_drawdown, beta };

class rolling_engine {
public:
    rolling_engine(dataframe returns,
                   std::optional<dataframe> benchmark = std::nullopt,
                   std::size_t window = 252U,
                   double annualization = 252.0);

    [[nodiscard]] std::map<std::string, dataframe> compute(
        std::span<const rolling_metric> metrics) const;
};
```

## Thread-Safe Lazy Summary Context (`<fincore/analysis_context.hpp>`)

`fincore::analysis_context` owns a return series (and optional benchmark), computing summary metrics lazily on demand and synchronizing cache population with an internal `std::mutex`:

```cpp
class analysis_context {
public:
    explicit analysis_context(dataframe returns,
                              std::optional<dataframe> benchmark = std::nullopt,
                              double annualization = daily_annualization);

    [[nodiscard]] std::map<std::string, double> summary() const;
    [[nodiscard]] std::size_t computation_count(std::string_view key) const;
};
```

## Cash-Flow-Aware Performance (`<fincore/performance/*.hpp>`)

| Header | Functions & Capabilities |
| --- | --- |
| `<fincore/performance/returns.hpp>` | Time-weighted return (`twr`) and sub-period chaining |
| `<fincore/performance/cashflows.hpp>` | Money-weighted return (`mwr` / `irr` with strict `1e-10` residual guard), UTC-day `xirr` (`/365`), `modified_dietz`, and `cashflow_adjusted_twr` |
| `<fincore/performance/inference.hpp>` | IID & block-bootstrap confidence intervals, p-values, and standard errors for Sharpe and return estimators |
| `<fincore/performance/disclosures.hpp>` | Standardized performance disclosure records and benchmark metadata validation |
