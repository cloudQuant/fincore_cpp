# Benchmarks

This directory contains native longitudinal performance harnesses and
cross-language end-to-end parity/speedup suites benchmarked against upstream
Python `fincore v0.5.2` (`3a47321`). Large datasets, generated CSVs, and raw
timing artifacts stay local and are gitignored.

## Iteration 10 full-domain `v0.5.2` end-to-end benchmark suite (`bench_01`–`bench_10`)

`tools/run_v052_e2e_benchmarks.py` orchestrates controlled single-thread
(`OMP_NUM_THREADS=1`, `OPENBLAS_NUM_THREADS=1`, `VECLIB_MAXIMUM_THREADS=1`,
`MKL_NUM_THREADS=1`) AB/BA interleaved paired benchmarks (`2` warmup pairs +
`10` measured AB/BA pairs, `10,000`-resample paired bootstrap 95% CI with
`seed=92026`) and **51 deterministic numerical/SHA-256 parity checks** across
all 10 Gate G5 scenarios:

```bash
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DFINCORE_WARNINGS_AS_ERRORS=ON
cmake --build build-release --target fincore_e2e_benchmark fincore_alpha003_research -j8

python tools/run_v052_e2e_benchmarks.py \
  --candidate-bin build-release/fincore_e2e_benchmark \
  --fincore-root ../fincore \
  --pairs 10 \
  --include-stage-breakdowns \
  --output-json /tmp/fincore_i10_e2e.json
```

### Verified Iteration 10 single-thread results (Apple Silicon arm64, Clang 17, `-O3`)

All **51/51** in-memory numerical/digest parity checks and **8/8** Alpha003
HTML report table checks pass within strict floating-point tolerances
(`0` to `5e-5` across MLE/QP objectives, `<= 1e-11` across analytical kernels,
`4.996e-16` / `1.027e-15` on Alpha003 500 / 5,471 panels).

| Scenario | Pre-I10 C++ (`8a1174f`) | Python `v0.5.2` (`3a47321`) | Iteration 10 C++23 | Longitudinal $S_{\text{native}}$ | Horizontal $S_{\text{vs\_v052}}$ |
|---|---:|---:|---:|---:|---:|
| `bench_01_rolling_suite_2520d` (6 rolling metrics) | 162.810 ms | 9.203 ms | 0.440–0.632 ms | **257.63x** | **20.92x** |
| `bench_01b_rolling_engine_2520d` (5-metric fused engine) | 9.924 ms | — | 0.150 ms | **66.35x** | — |
| `bench_02_perf_bootstrap_1000` (13 metrics × 1,000 draws) | 424.931 ms | 212.443 ms | 31.773–33.333 ms | **12.75x** | **6.69x** |
| `bench_03_sim_bootstrap_summary_10k` (10,000 draws) | 1,666.756 ms | 255.931 ms | 104.883–116.753 ms | **14.28x** | **2.44x** |
| `bench_04_round_trips_20k` (20,000 fills FIFO + stats) | 8.076 ms | 63.424 ms | 4.599–4.934 ms | **1.64x** | **13.79x** |
| `bench_05_attribution_suite` (Brinson + Style + FF5 + PerfAttrib) | 248.367 ms | 1,128.409 ms | 33.630–34.959 ms | **7.10x** | **33.55x** |
| `bench_06_risk_garch_evt_2520d` (GARCH + GJR + GPD + GEV) | 1,626.851 ms | 85.416 ms | 14.136–14.859 ms | **109.48x** | **6.04x** |
| `bench_07_efficient_frontier_20a_25pts` (2nd-order Active-Set QP) | 143.356 ms | 17.337 ms | 1.052–1.102 ms | **136.26x** | **15.73x** |
| `bench_08_pit_materialize_10k_252d` (PIT + Fama-MacBeth) | 153.397 ms | 16.612 ms | 3.697–3.788 ms | **40.50x** | **4.49x** |
| `bench_09_factor_analyze_by_group_50k` (Prep + 10-group IC + HTML) | 433.012 ms | 1,400.932 ms | 98.175–100.705 ms | **4.30x** | **14.27x** |
| `bench_10_alpha003_e2e` (`sample_500`, CSV -> HTML) | 298.202 ms | 7,095.669 ms | 177.943–287.148 ms | **1.04x** (research **1.30x**) | **39.88x** (research **29.81x**) |
| `bench_10_alpha003_e2e` (`full_5471`, CSV -> HTML) | 1,441.108 ms | 55,432.376 ms | 1,328.078–1,857.057 ms | **1.09x** (research **1.18x**) | **29.85x** (research **31.21x**) |

Sub-stage highlights on the 50,400-row factor pipeline:
- `fa_stage1_prepare_50k` (integer asset/group encoding + flat CSR): **19.26x** longitudinal (`115.65 ms -> 6.01 ms`), **21.60x** vs Python `v0.5.2` (`120.45 ms -> 5.58 ms`).
- `fa_stage2_analyze_by_group_50k`: **3.63x** longitudinal (`283.38 ms -> 78.01 ms`), **11.27x** vs Python `v0.5.2` (`831.47 ms -> 73.80 ms`).
- `fa_stage3_report_html` (streaming SHA-256 + `std::to_chars` HTML): **1.18x** longitudinal (`10.94 ms -> 9.25 ms`), **29.17x** vs Python `v0.5.2` (`305.30 ms -> 10.47 ms`).
- `research_eval_2f_rank_50k` / `zscore_50k`: **3.38x / 3.32x** longitudinal, **17.77x / 19.49x** vs Python `v0.5.2`.
- `pf_report_html_2520d_20ktxn`: **2.90x** longitudinal (`39.77 ms -> 13.74 ms`), **15.59x** vs Python `v0.5.2` (`194.60 ms -> 12.48 ms`).

## alpha003 A-share parity and performance benchmark

[`alpha003_a_stocks/`](alpha003_a_stocks/README.md) compares the Python
`fincore` package with native `fincore_cpp` on the same 5,471-symbol A-share
daily panel for Alpha101 alpha003:

```
alpha003 = -1 * correlation(rank(open), rank(volume), 10)
```

Both runners load the raw per-symbol CSVs independently, compute `alpha003`,
evaluate it through `evaluate_factor_research`, and render the self-contained
8-table single-file HTML tear sheet (`report.html`).

### Current Iteration 10 status (single-thread AB/BA interleaved vs `fincore v0.5.2`)

- **Numeric parity:** all 8 HTML report tables pass (`tolerance = 1e-6`), with
  maximum absolute differences of **4.996e-16** (`sample_500`, 498 evaluated
  assets, 114,509 factor cells) and **1.027e-15** (`full_5471`, 5,449 evaluated
  assets, 1,255,737 factor cells).
- **Single-thread speedup vs `fincore v0.5.2`:** **39.88x** end-to-end wall
  (**29.81x** research stage) on `sample_500`, and **29.85x** paired end-to-end
  wall (**31.21x** research stage) on `full_5471`.
- **Peak RSS:** **58.42 MiB** on `sample_500` and **575.10 MiB** on `full_5471`
  under macOS arm64 16 KB pages (`ru_maxrss` lifetime resident high-water mark,
  within `+1.69%` of the `8a1174f` baseline `565.56 MiB`; Iteration 9's
  `239 MB` figure reflects Windows `PeakWorkingSetSize` active working set).

## Benchmark targets and harnesses

| Source | Purpose | Build / use |
|---|---|---|
| `e2e_v052_benchmark.cpp` | Iteration 10 full-domain longitudinal & cross-language (`v0.5.2`) worker (`bench_01`–`bench_09` + sub-stages, JSON verification + interactive AB/BA mode) | CMake target `fincore_e2e_benchmark` (paired with `tools/run_v052_e2e_benchmarks.py`) |
| `alpha003_a_stocks/cpp/alpha003_research.cpp` | End-to-end CSV -> Alpha003 -> factor research -> single-file HTML report runner (`bench_10`) | CMake target `fincore_alpha003_research` |
| `factor_pipeline_benchmark.cpp` | Iteration 7/8/9 compute-once factor/rolling pipeline measurements; JSON per case | CMake target `fincore_factor_benchmark` (paired with `tools/run_paired_benchmarks.py`) |
| `factor_alignment_benchmark.cpp` | Iteration 7 factor-alignment C4-vs-current harness | Manual build; POSIX `getrusage`; not a CMake target |
| `factor_layout_comparison.cpp` | Layout/memory experiment with `fork`/`waitpid` | Manual build; POSIX only; not a CMake target |
