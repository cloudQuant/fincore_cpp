# Performance Benchmarks

`fincore_cpp` is benchmarked both **longitudinally** (against pre-Iteration-10 native C++ `8a1174f`) and **horizontally** against the fully vectorized pure-Python [**fincore v0.5.2**](https://github.com/cloudQuant/fincore) (`3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`).

## Measurement Protocol

To eliminate thread-pool noise, thermal drift, and input discrepancies:

- **Strict Single-Thread Execution**: Both C++ and Python processes run with `OMP_NUM_THREADS=1`, `OPENBLAS_NUM_THREADS=1`, `VECLIB_MAXIMUM_THREADS=1`, and `MKL_NUM_THREADS=1`.
- **Shared IEEE-754 Fixtures**: In-memory scenarios (`bench_01`–`bench_09`) consume identical IEEE-754 binary fixtures generated once per run.
- **AB/BA Interleaved Paired Sampling**: Each workload executes **2 warmup pairs** followed by **10 measured AB/BA interleaved pairs**, summarized by median wall time and a 10,000-draw paired bootstrap 95% confidence interval (`seed=92026`).
- **Mandatory Numerical & Digest Parity**: Speedup numbers are accepted only when all **52** cross-language numerical/SHA-256 assertions and all **8** Alpha003 HTML statistical tables pass simultaneously.

## Full-Domain Single-Thread Benchmark Matrix

Platform: Apple Silicon (`arm64`), AppleClang 17 (`-O3 -DNDEBUG`) vs. Python `3.12.11` (`numpy 2.5.5`, `pandas 3.1.2`, `fincore v0.5.2 @ 3a47321`).

| Scenario | Pre-I10 C++ (`8a1174f`) | Python `v0.5.2` (`3a47321`) | `fincore_cpp` C++23 | Longitudinal Native Speedup | Speedup vs. Python `v0.5.2` |
| --- | ---: | ---: | ---: | ---: | ---: |
| `bench_01` Rolling 6-metric suite (`2,520d`, `window=252`) | `162.810 ms` | `9.203 ms` | **`0.440 ms`** | **`257.63x`** | **`20.92x`** |
| `bench_01b` Fused `rolling_engine` (`5` metrics, `2,520d`) | `9.924 ms` | — | **`0.150 ms`** | **`66.35x`** | — |
| `bench_02` `perf_stats_bootstrap` (`13` metrics × `1,000` draws) | `424.931 ms` | `212.443 ms` | **`31.773 ms`** | **`12.75x`** | **`6.69x`** |
| `bench_03` `simulation::bootstrap_summary` (`10,000` draws) | `1,666.756 ms` | `255.931 ms` | **`104.883 ms`** | **`14.28x`** | **`2.44x`** |
| `bench_04` Round-trip FIFO pairing & stats (`20,000` fills) | `8.076 ms` | `63.424 ms` | **`4.599 ms`** | **`1.64x`** | **`13.79x`** |
| `bench_05` Attribution suite (`Brinson` + `Style` + `FF5` + `PerfAttrib`) | `248.367 ms` | `1,128.409 ms` | **`33.630 ms`** | **`7.10x`** | **`33.55x`** |
| `bench_06` Risk suite (`GARCH` + `GJR-GARCH` + `EVT GPD/GEV`, `2,520d`) | `1,626.851 ms` | `85.416 ms` | **`14.136 ms`** | **`109.48x`** | **`6.04x`** |
| `bench_07` Efficient frontier (`20` assets, `25` Active-Set QP points) | `143.356 ms` | `17.337 ms` | **`1.052 ms`** | **`136.26x`** | **`15.73x`** |
| `bench_07b` `risk_parity` (`20` assets, Spinu log-barrier CCD) | `12.400 ms` | `4.180 ms` | **`0.130 ms`** | **`95.38x`** | **`32.15x`** |
| `bench_08` Causal PIT materialization (`10k` obs) + Fama-MacBeth | `153.397 ms` | `16.612 ms` | **`3.697 ms`** | **`40.50x`** | **`4.49x`** |
| `bench_09` Factor prepare + 10-group IC/quantile + HTML (`50,400` rows) | `433.012 ms` | `1,400.932 ms` | **`98.175 ms`** | **`4.30x`** | **`14.27x`** |
| `bench_10` Alpha003 A-share E2E (`500` stocks CSV → HTML) | `298.202 ms` | `7,095.669 ms` | **`177.943 ms`** | **`1.04x`** (`1.30x` research) | **`39.88x`** (`29.81x` research) |
| `bench_10` Alpha003 A-share E2E (`5,471` full market CSV → HTML) | `1,441.108 ms` | `55,432.376 ms` | **`1,857.057 ms`** | **`1.09x`** (`1.18x` research) | **`29.85x`** (`31.21x` research) |

## Factor & Portfolio Sub-Stage Breakdown (`50,400`-Row Panel)

| Sub-Stage | Python `v0.5.2` | `fincore_cpp` C++23 | Speedup vs. `v0.5.2` | Key Native Mechanism |
| --- | ---: | ---: | ---: | --- |
| `fa_stage1_prepare_50k` (`prepare_factor_data`) | `120.45 ms` | **`5.58 ms`** | **`21.60x`** | Integer symbol/sector encoding + flat CSR slices |
| `fa_stage2_analyze_by_group_50k` (`analyze_factor`) | `831.47 ms` | **`73.80 ms`** | **`11.27x`** | Contiguous rank/moment kernels, zero per-date DataFrame copies |
| `fa_stage3_report_html` (`build_factor_report` + `render_html`) | `305.30 ms` | **`10.47 ms`** | **`29.17x`** | Streaming SHA-256 + locale-free `std::to_chars` SVG/HTML |
| `research_eval_2f_rank_50k` (2-factor cross-sectional rank) | `142.16 ms` | **`8.00 ms`** | **`17.77x`** | Shared panel alignment & in-place radix/comparison ranking |
| `research_eval_2f_zscore_50k` (2-factor cross-sectional z-score) | `148.51 ms` | **`7.62 ms`** | **`19.49x`** | Single-pass Welford/vectorized cross-sectional normalization |
| `pf_report_html_2520d_20ktxn` (Portfolio report + `20k` trades) | `194.60 ms` | **`12.48 ms`** | **`15.59x`** | Flat FIFO round-trip deque + $O(N)$ rolling + `std::to_chars` |

## Reproducing the Benchmarks Locally

To run `bench_01`–`bench_09` (no external market-data CSVs required; requires a checkout or virtualenv with Python `fincore v0.5.2`):

```bash
cmake -S . -B build-bench -DCMAKE_BUILD_TYPE=Release -DFINCORE_WARNINGS_AS_ERRORS=ON
cmake --build build-bench --target fincore_e2e_benchmark -j 8

python3 tools/run_v052_e2e_benchmarks.py \
  --candidate-bin build-bench/fincore_e2e_benchmark \
  --fincore-root ../fincore \
  --pairs 10 \
  --include-stage-breakdowns \
  --output-json /tmp/fincore_v052_e2e_results.json
```
