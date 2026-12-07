# 迭代 10：验收协议、质量门禁与执行跟踪表

**版本：** R2，2026-12-07。  
**状态：** `ACCEPTED`（Gates G1–G5 全部验证通过，`P126–P139` 全部原子化提交落盘）。  
关联：[总览](README.md)、[需求](requirements.md)、[设计](design.md)。

---

## 1. 正确性、安全与代码质量门禁（Gates G1–G5）

### G1 — 跨语言 `fincore v0.5.2`（`3a47321`）Oracle 对拍门禁
- [x] Python 环境固定指向 `fincore` @ `3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`（离线虚拟环境 `$HOME/.venvs/fincore`，Python `3.12.11`、NumPy `2.5.5`、Pandas `3.1.2`），`include/fincore/version.hpp` 中 `pinned_version_string == "0.5.2"`。
- [x] `tools/check_research_detailed_oracle.py`（CTest `ResearchDetailedOracle`）、`tools/run_v052_e2e_benchmarks.py`（**51/51** 内存跨语言一致性断言 + Alpha003 **8/8** HTML 报表一致性断言，最大误差 `4.996e-16` / `1.027e-15 <= 1e-6`）及新增的 Iteration 10 边界回归套件（覆盖 Fama-French 非零 `risk_free_rate`、多资产特质风险、Brinson 方法分发、零成交量 Round-Trips、无 `cash` 列持仓与组合报告、零波动负均值 Bootstrap、GBM 非正初值/负波动率拒绝、`gev_fit` 含 `±inf`、空集行业约束、HTTP 敏感参数脱敏、XLSX 31 字符同前缀工作表与公式注入转义、HTML `</script>` 转义）**100% 通过**。
- [x] 确定性摘要契约校验：`report_document::semantic_digest()`、`analyze_factor` 的 `result_fingerprint`、`runtime_value_digest` 与优化重构前参考输出 **100% SHA-256 逐字节相等**；固定 `seed` 的 `simulation::bootstrap_summary` 与单指标 `bootstrap_distribution` **100% 逐位可复现**。

### G2 — 全量单元测试与 Sanitizer 洁净门禁
- [x] **Release 全量测试（含 ImPlot 适配器编译测试与 Oracle 对拍 CTest）**：
  - `ctest --test-dir /tmp/fincore_cpp_build_i10_warn -j8 --output-on-failure`：**`1,107 / 1,107` 项 100% 通过（耗时 `5.01 s`，退出码 `0`）**；
  - Python 工具链单元测试 `python -m unittest discover -s tools/tests -v`：**`84 / 84` 项 100% 通过（耗时 `1.97 s`，退出码 `0`）**。
- [x] **Sanitizer 全量测试**：
  - 本地 macOS AppleClang UBSan + `-DFINCORE_WARNINGS_AS_ERRORS=ON`：`ctest --test-dir /tmp/fincore_cpp_build_i10_ubsan -j8 --output-on-failure` **`1,105 / 1,105` 项 100% 通过（耗时 `7.11 s`，0 有符号溢出/未对齐/除零未定义行为）**；
  - `.github/workflows/ci.yml` 已增设 Linux `asan-ubsan` 阻断门禁作业（`FINCORE_ENABLE_ASAN=ON` + `FINCORE_ENABLE_UBSAN=ON` + `FINCORE_WARNINGS_AS_ERRORS=ON` + `ASAN_OPTIONS=detect_leaks=1:halt_on_error=1` + `UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`）。

### G3 — 编译器零告警与模块化规模门禁
- [x] 自有目标（`fincore`、`fincore_tests`、`fincore_e2e_benchmark`、`fincore_alpha003_research`、`fincore_factor_benchmark`、`fincore_research_detailed_oracle`、`fincore_implot_compile_test`）开启严格告警 `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror`（MSVC `/W4 /WX`）完整构建 **0 warning**。
- [x] 拆分后的 `src/runtime/operations_*.cpp` 与 `src/factor/performance_*.cpp` 共 16 个模块化文件，最大行数 **`893` 行（≤ `900` 行）**；全仓 `src/` 下 122 个 `.cpp` 文件最大体积 **`46,516 B`（≤ `50,000 B`）**，无任何巨型业务 `.cpp` 残留；`src/attribution/fama_french_patch.cpp` 已彻底移除。
- [x] `git status` 已清除历史残留 `cmake-i8-*.txt`，`.gitignore` 已覆盖 `build*/`、`.cache/`、`Testing/` 及基准临时目录。

### G4 — 独立安装消费者契约门禁
- [x] 执行 `python tools/verify_installed_package.py --evidence-dir /tmp/fincore_i10_install_evidence` 验证独立安装前缀下 `find_package(fincore CONFIG REQUIRED)` 头文件闭包（含新增 `include/fincore/detail/*.hpp`）、导出 CMake target 及下游消费者编译链接运行，结果 **`PASS`**。

### G5 — 全领域同核配对性能基准与无退化门禁
- [x] **测量控制**：严格锁定单线程环境变量（`OMP_NUM_THREADS=1`、`OPENBLAS_NUM_THREADS=1`、`VECLIB_MAXIMUM_THREADS=1`、`MKL_NUM_THREADS=1`），内存套件 `bench_01–bench_09` 及子阶段均采用 **2 对预热 + 10 对 AB/BA 交替采样**，使用 `seed=92026` 的 10,000 次配对 Bootstrap 95% CI 校验退化边界（全部内存套件 `bootstrap_regression.status == "PASS"`，0 退化）。
- [x] **双基线对比矩阵**：完整覆盖 `bench_01`–`bench_10` 全部 10 大评测场景及因子/报告细分阶段（详见第 3 节实测矩阵）。关于 `bench_10_alpha003_e2e` 峰值内存指标说明：Iteration 9 的 `239 MB` 指标采集于 Windows `PeakWorkingSetSize`（活动工作集）；在 macOS arm64（`16 KB` 物理页，`getrusage.ru_maxrss` 统计进程全生命周期驻留高水位）下，`sample_500` 实测峰值 RSS 为 **`58.42–60.41 MiB`**（远低于 `239 MB`），`full_5471` 实测峰值 RSS 为 **`575.10 MiB`**（对比 `8a1174f` 同平台基线 `565.56 MiB` 仅波动 `+1.69%`，满足 `≤ +5%` 内存无退化门禁）。

---

## 2. 阶段执行记录表（Execution Ledger）

| Phase | 阶段名称 | 状态 | 单元/Oracle/Sanitizer 结果 | 纵向提速 ($S_{\text{native}}$) | 横向对比 `v0.5.2` ($S_{\text{vs\_v052}}$) | 提交 SHA |
|---|---|---|---|---:|---:|---|
| `P126` | Oracle 升级至 `fincore v0.5.2` (`3a47321`) | `PASS` | `1092/1092` GTest · `check_research_detailed_oracle` `PASS` · `93` tool tests `PASS` | — | — | `e60479b` |
| `P127` | Fama-French 与 Brinson 归因缺陷修复 | `PASS` | `1092/1092` GTest（含 `v0.5.2` Oracle 对拍常量） | — | — | `4df7e08` |
| `P128` | Round-Trips 零成交修复与可选 `cash` 列对齐 | `PASS` | `1093/1093` GTest（含零成交 FIFO 与无 `cash` 列回归） | — | — | `6a3a512` |
| `P129` | Simulation / Risk / Opt / Inference / Data 边界与脱敏加固 | `PASS` | `1093/1093` GTest（含边界校验与 API 密钥脱敏） | — | — | `b2df0aa` |
| `P130` | XLSX 重名防死锁、公式防注入与 HTML 内联转义 | `PASS` | `1095/1095` Release + ASan/UBSan GTest · `93` tool tests `PASS` | — | — | `12794f8` |
| `P131` | Rolling 指标与 `rolling_engine` $O(N)$ 双向分块核 | `PASS` | `1095/1095` GTest · 6 项滚动指标对拍 `≤ 1e-11` | **257.63x** (`rolling_engine` **66.35x**) | **20.92x** | `e9f5807` |
| `P132` | `perf_stats_bootstrap`、`simulation::bootstrap` 与 `drawdown` 融合核 | `PASS` | `1095/1095` GTest · 同抽样矩阵对拍 `≤ 1e-12` | **12.75x** / **14.28x** | **6.69x** / **2.44x** | `30e317d` |
| `P133` | Factor SoA 视图、PIT 游标物化与 Research 去红黑树化 | `PASS` | `1095/1095` GTest · `ResearchDetailedOracle` `PASS` | PIT **40.50x** · Research **3.38x** | PIT **4.49x** · Research **19.49x** | `33cef5c` |
| `P134` | Round-Trips 游标、Positions 外提与风格/暴露增量矩阵核 | `PASS` | `1095/1095` GTest · 归因与交易对拍 `≤ 1e-10` | Attribution **7.10x** · RT **1.64x** | Attribution **33.55x** · RT **13.79x** | `d68aee7` |
| `P135` | GARCH 零分配闭包、EVT 单次拟合复用与组合报告去重 | `PASS` | `1095/1095` GTest · GARCH/EVT 对拍 `PASS` | Risk **109.48x** · PfReport **2.90x** | Risk **6.04x** · PfReport **15.59x** | `9be25c0` |
| `P136` | 流式 `semantic_digest` 与无 `locale` HTML/CSV 数值直出 | `PASS` | `1095/1095` GTest · SHA-256 逐字节相等 | HTML Report **1.18x** | HTML Report **29.17x** | `41fc9a4` |
| `B-Ext1` | 二阶有效集等式箱式约束 QP 与前沿包络求解器 | `PASS` | `1098/1098` GTest · 25 点有效前沿对拍 `≤ 5e-5` | **136.26x** | **15.73x** | `a98e8f6` |
| `B-Ext2` | 整数资产/行业编码与扁平 CSR `prepare_factor_data` | `PASS` | `1098/1098` GTest · 50,400 行清洗与分位零误差 | Prepare **19.26x** · E2E **4.30x** | Prepare **21.60x** · E2E **14.27x** | `816b608` |
| `P137` | 巨型编译单元拆分与 `detail::` 公共辅助层收敛 | `PASS` | `1105/1105` GTest · 全仓 `.cpp ≤ 46.5 KB` · 行数 `≤ 893` | 无退化（保持全部提速） | 无退化 | `f1c4f08` |
| `P138` | 编译零告警、Sanitizer 全绿与仓库根目录卫生清理 | `PASS` | Release `1107/1107` · UBSan `1105/1105` · `-Werror` `0` warning · Install `PASS` | 无退化 | 无退化 | `3e4919e` |
| `P139` | 全领域 vs `fincore v0.5.2` 配对基准固化与迭代收尾 | `PASS` | `51/51` 内存对拍 + `8/8` Alpha003 对拍 `PASS` · `84/84` tool tests `PASS` | 全场景 **1.09x–257.63x** | 全场景 **2.44x–39.88x** | `HEAD`（本提交） |

---

## 3. Gate G5 十景双基线配对实测总表（2 预热 + 10 对 AB/BA，单线程）

| 场景 ID | 评测内容与规模 | `8a1174f` 基线中位数 | Python `v0.5.2` 中位数 | 迭代 10 C++23 中位数 | 纵向 $S_{\text{native}}$ (95% Bootstrap CI 比值) | 横向 $S_{\text{vs\_v052}}$ | 对拍最大误差 |
|---|---|---:|---:|---:|---:|---:|---:|
| `bench_01_rolling_suite_2520d` | 6 项滚动指标（`2,520` 日，`W=252`） | `162.810 ms` | `9.203 ms` | `0.440–0.632 ms` | **257.63x** (`[0.0030, 0.0049]` `PASS`) | **20.92x** | `< 1e-11` |
| `bench_01b_rolling_engine_2520d` | 5 指标融合 `rolling_engine`（`2,520` 日） | `9.924 ms` | — | `0.150 ms` | **66.35x** (`[0.0135, 0.0162]` `PASS`) | — | `< 1e-12` |
| `bench_02_perf_bootstrap_1000` | 13 指标 `perf_stats_bootstrap`（`1,000` 次） | `424.931 ms` | `212.443 ms` | `31.773–33.333 ms` | **12.75x** (`[0.0754, 0.0810]` `PASS`) | **6.69x** | `< 1e-12` |
| `bench_03_sim_bootstrap_summary_10k` | `bootstrap_summary`（`10,000` 次抽样） | `1,666.756 ms` | `255.931 ms` | `104.883–116.753 ms` | **14.28x** (`[0.0669, 0.0772]` `PASS`) | **2.44x** | `< 1e-13` |
| `bench_04_round_trips_20k` | `extract_round_trips` + `stats`（`20,000` 笔） | `8.076 ms` | `63.424 ms` | `4.599–4.934 ms` | **1.64x** (`[0.5824, 0.6390]` `PASS`) | **13.79x** | `< 1e-10` |
| `bench_05_attribution_suite` | Brinson + Style + FF5 + PerfAttrib 全套 | `248.367 ms` | `1,128.409 ms` | `33.630–34.959 ms` | **7.10x** (`[0.1368, 0.1533]` `PASS`) | **33.55x** | `< 1e-11` |
| `bench_06_risk_garch_evt_2520d` | GARCH(1,1) + GJR + GPD + GEV 全套 | `1,626.851 ms` | `85.416 ms` | `14.136–14.859 ms` | **109.48x** (`[0.0089, 0.0123]` `PASS`) | **6.04x** | `< 5e-5` |
| `bench_07_efficient_frontier_20a_25pts` | 20 资产 × 25 点均值方差有效前沿 | `143.356 ms` | `17.337 ms` | `1.052–1.102 ms` | **136.26x** (`[0.0072, 0.0084]` `PASS`) | **15.73x** | `< 5e-5` |
| `bench_08_pit_materialize_10k_252d` | `10,000` 条 PIT 因果物化 + Fama-MacBeth | `153.397 ms` | `16.612 ms` | `3.697–3.788 ms` | **40.50x** (`[0.0234, 0.0263]` `PASS`) | **4.49x** | `0.0` (PIT) / `< 1e-11` |
| `bench_09_factor_analyze_by_group_50k` | `50,400` 行 · 10 行业因子分析 + HTML + 摘要 | `433.012 ms` | `1,400.932 ms` | `98.175–100.705 ms` | **4.30x** (`[0.2211, 0.2455]` `PASS`) | **14.27x** | `< 1e-11` |
| `bench_10_alpha003_e2e (sample_500)` | 500 股 CSV 加载 + Alpha003 + Research + HTML | `298.202 ms` (`102.15 ms` 研) | `7,095.669 ms` (`1,651.79 ms` 研) | `177.943–287.148 ms` (`55.42–78.77 ms` 研) | Wall **1.04x** · Research **1.30x** | Wall **39.88x** · Research **29.81x** | `4.996e-16` |
| `bench_10_alpha003_e2e (full_5471)` | 5,471 股 CSV 加载 + Alpha003 + Research + HTML | `1,441.108 ms` (`570.06 ms` 研) | `55,432.376 ms` (`18,043.02 ms` 研) | `1,328.078–1,857.057 ms` (`483.77–578.16 ms` 研) | Wall **1.09x** · Research **1.18x** | Wall **29.85x** · Research **31.21x** | `1.027e-15` |

### 细分流水线阶段增补记录
- `fa_stage1_prepare_50k`（整数编码 + 扁平 CSR 预处理）：`115.650 ms -> 6.005 ms`（纵向 **19.26x**），对比 Python `v0.5.2` `120.453 ms -> 5.578 ms`（横向 **21.60x**）。
- `fa_stage2_analyze_by_group_50k`（10 行业分组 IC/收益/换手）：`283.376 ms -> 78.006 ms`（纵向 **3.63x**），对比 Python `v0.5.2` `831.467 ms -> 73.803 ms`（横向 **11.27x**）。
- `fa_stage3_report_html`（流式 SHA-256 + `std::to_chars` HTML 渲染）：`10.944 ms -> 9.245 ms`（纵向 **1.18x**），对比 Python `v0.5.2` `305.296 ms -> 10.466 ms`（横向 **29.17x**）。
- `research_eval_2f_rank_50k` / `zscore_50k`（双因子研究引擎）：纵向 **3.38x / 3.32x**，对比 Python `v0.5.2` 横向 **17.77x / 19.49x**。
- `pf_report_html_2520d_20ktxn`（组合归因完整 HTML 报告）：`39.772 ms -> 13.738 ms`（纵向 **2.90x**），对比 Python `v0.5.2` `194.602 ms -> 12.479 ms`（横向 **15.59x**）。

---

## 4. 计划修订记录

| 版本 | 日期 | 变更摘要 | 依据与状态 |
|---|---|---|---|
| R1 | 2026-12-06 | 基于 `fincore` `3e9ef20..3a47321`（Iterations 50–53 / `v0.5.2`）与 `fincore_cpp` `8a1174f` 全仓源码交叉审计创建迭代 10 计划（`P126–P139`） | 源码级核验完成；实施状态 `NOT_RUN` |
| R2 | 2026-12-07 | 完成 `P126–P139` 及专项优化 `a98e8f6`/`816b608` 全部代码实施、五道质量门禁验证与双基线配对基准实测回填 | 全门禁通过；状态升级为 `ACCEPTED` |
