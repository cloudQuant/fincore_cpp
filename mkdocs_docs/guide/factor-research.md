# Factor Research & Causal PIT Pipeline

Cross-sectional factor research is a primary workload of `fincore_cpp`. The `fincore::factor` domain implements a complete, leak-free research pipeline from Point-in-Time (`PIT`) fundamental/alternative observations to IC inference, quantile portfolios, Fama-MacBeth regressions, and single-file offline HTML tear sheets.

## Pipeline Overview

1. **Causal PIT Materialization (`<fincore/factor/pit.hpp>`)**:
   - `validate_pit_alignment` verifies `as_of <= known_at <= effective_from` so look-ahead bias is rejected at ingestion.
   - `materialize_pit_factor` runs a single-pass causal cursor scan over `(asset, evaluation_date)` pairs, emitting only values already known and effective at each evaluation timestamp.
2. **Factor Preparation (`<fincore/factor/data.hpp>`)**:
   - `compute_forward_returns` computes multi-horizon forward returns (e.g., `1D`, `5D`, `20D`) from price panels with optional outlier `filter_zscore`.
   - `prepare_factor_data` aligns factor values, forward returns, and optional sector/group mappings (`factor_grouping`), assigns cross-sectional quantiles or explicit bins (globally or `binning_by_group`), and enforces `max_loss` data-drop thresholds.
   - Internally uses integer dictionary encoding for asset/group strings and flat Compressed Sparse Row (`CSR`) cross-sectional slices (**21.6x** faster than Python `fincore v0.5.2`).
3. **Factor Model Evaluation & FDR Inference (`<fincore/factor/analysis.hpp>`)**:
   - `analyze_factor` produces an owning `factor_analysis_model` containing Pearson & Rank IC series, `mean_information_coefficient` (IC mean, std, t-stat, p-value, skew, kurtosis, ICIR), quantile return tables, long-short spreads, quantile turnover, rank autocorrelation, cumulative curves, optional `group_snapshots` / `grouped_results`, optional event-study windows, and a deterministic SHA-256 `result_fingerprint`.
   - `factor_model_inference` computes Benjamini-Hochberg FDR-adjusted p-values across horizons.
4. **Report & Detailed Artifact Export (`<fincore/factor/report.hpp>`, `<fincore/factor/research_detailed_export.hpp>`)**:
   - `build_factor_report(model)` converts `factor_analysis_model` into a Schema v2 `report_document` ready for `render_html`, `render_xlsx`, or `write_pdf`.
   - `evaluate_and_export_factor_research_detailed` executes end-to-end label generation (`next_open_to_open`, `close_to_close`, etc.), cross-sectional preprocessing (`rank`, `zscore`, `none`), diagnostics, and manifest-backed directory export.

## Complete C++23 Example: PIT Factor → IC Analysis → HTML Tear Sheet

```cpp
#include <fincore/calendar.hpp>
#include <fincore/dataframe.hpp>
#include <fincore/factor/analysis.hpp>
#include <fincore/factor/data.hpp>
#include <fincore/factor/pit.hpp>
#include <fincore/factor/report.hpp>
#include <fincore/report/html.hpp>

#include <fstream>
#include <iostream>

int main() {
    constexpr fincore::timestamp day = 86'400'000'000'000LL;
    const auto t0 = fincore::utc_timestamp(2025, 1, 6);

    std::vector<fincore::timestamp> dates;
    for (int i = 0; i < 10; ++i) {
        dates.push_back(t0 + i * day);
    }

    // Price panel for 4 assets over 10 trading days
    fincore::dataframe prices;
    prices.load_index(dates);
    prices.load_column<double>("A", {10.0, 10.1, 10.3, 10.2, 10.5, 10.7, 10.8, 11.0, 11.2, 11.5});
    prices.load_column<double>("B", {20.0, 19.9, 20.1, 20.0, 20.2, 20.1, 20.3, 20.4, 20.3, 20.5});
    prices.load_column<double>("C", {15.0, 15.2, 15.1, 15.4, 15.6, 15.5, 15.8, 16.0, 16.1, 16.3});
    prices.load_column<double>("D", {30.0, 29.7, 29.5, 29.6, 29.3, 29.1, 29.0, 28.8, 28.7, 28.5});

    // Causal PIT observations (as_of <= known_at <= effective_from)
    std::vector<fincore::pit_observation> pit_obs;
    const std::vector<std::string> symbols{"A", "B", "C", "D"};
    const std::vector<double> base_signal{1.5, 0.2, 0.9, -1.1};
    for (int d = 0; d < 8; ++d) {
        for (std::size_t s = 0; s < symbols.size(); ++s) {
            pit_obs.push_back(fincore::pit_observation{
                symbols[s],
                fincore::pit_point{
                    dates[d], dates[d], dates[d],
                    base_signal[s] + 0.05 * static_cast<double>(d)},
                true});
        }
    }

    std::vector<fincore::timestamp> eval_dates(dates.begin(), dates.begin() + 8);
    fincore::prepare_factor_config prep_cfg;
    prep_cfg.quantiles = 2;
    prep_cfg.periods = {1, 2};
    prep_cfg.max_loss = 0.50;

    const auto prepared = fincore::prepare_pit_factor_data(
        pit_obs, prices, eval_dates, prep_cfg);

    fincore::factor_analysis_config analysis_cfg;
    analysis_cfg.long_short = true;
    const auto model = fincore::analyze_factor(prepared, analysis_cfg);
    const auto inference = fincore::factor_model_inference(model);

    std::cout << "Prepared rows: " << model.factor_data.rows.size() << '\n'
              << "Fingerprint:   " << model.result_fingerprint << '\n'
              << "Horizons:      " << inference.periods.size() << '\n';

    const auto report = fincore::build_factor_report(model, "PIT Alpha Tear Sheet");
    std::ofstream{"factor_report.html", std::ios::binary}
        << fincore::render_html(report);
    return 0;
}
```

## Running the Full-Market Alpha003 A-Share Research Runner

The standalone executable target `fincore_alpha003_research` (`benchmarks/alpha003_a_stocks/cpp/alpha003_research.cpp`) loads raw per-symbol OHLCV CSVs, computes `alpha003 = -correlation(rank(open), rank(volume), 10)` across `1D`, `5D`, and `20D` horizons with `next_open_to_open` unadjusted execution labels, and writes a single self-contained offline `research.html`:

```bash
cmake -S . -B build-rel -DCMAKE_BUILD_TYPE=Release
cmake --build build-rel --target fincore_alpha003_research -j 8

./build-rel/fincore_alpha003_research \
  --data-dir benchmarks/alpha003_a_stocks/data/a_stocks \
  --max-symbols 500 \
  --out /tmp/alpha003_500_report \
  --report-template benchmarks/alpha003_a_stocks/report_template.html
```

On the full **5,471-symbol** A-share daily panel (`1,255,737` evaluated factor cells), `fincore_cpp` completes the entire CSV-to-HTML research pipeline in **1.86 seconds** on a single core (**29.85x** faster end-to-end and **31.21x** faster in the research engine than Python `fincore v0.5.2`, with `max_abs_diff = 1.027e-15` across all 8 HTML statistical tables).
