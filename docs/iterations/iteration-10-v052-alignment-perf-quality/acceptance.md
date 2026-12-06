# 迭代 10：验收协议、质量门禁与执行跟踪表

**版本：** R1，2026-12-06。  
**状态：** `PLANNED`（所有验收项初始状态为 `NOT_RUN`）。  
关联：[总览](README.md)、[需求](requirements.md)、[设计](design.md)。

---

## 1. 正确性、安全与代码质量门禁（Gates G1–G5）

每一阶段提交前须通过定向门禁；`P138–P139` 收口时须全量通过以下五道门禁：

### G1 — 跨语言 `fincore v0.5.2`（`3a47321`）Oracle 对拍门禁
- [ ] Python 环境固定指向 `fincore` @ `3a47321`（离线虚拟环境 `$HOME/.venvs/fincore`），`include/fincore/version.hpp` 中 `pinned_version_string == "0.5.2"`。
- [ ] `tools/replay_oracle_baseline.py`、`tools/check_research_detailed_oracle.py` 及新增的 Iteration 10 边界回归套件（覆盖 Fama-French 非零 `risk_free_rate`、多资产特质风险、Brinson 方法分发、零成交量 Round-Trips、无 `cash` 列持仓与组合报告、零波动负均值 Bootstrap、GBM 非正初值/负波动率拒绝、`gev_fit` 含 `±inf`、空集行业约束、XLSX 31 字符同前缀工作表与公式注入转义）**100% 通过**。
- [ ] 确定性摘要契约校验：`report_document::semantic_digest()`、`analyze_factor` 的 `result_fingerprint`、`runtime_value_digest` 与优化重构前参考输出 **100% SHA-256 逐字节相等**；固定 `seed` 的 `simulation::bootstrap_summary` 与单指标 `bootstrap_distribution` **100% 逐位相等**。

### G2 — 全量单元测试与 Sanitizer 洁净门禁
- [ ] **Release 全量测试**：
  ```bash
  cmake -S . -B build-i10-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DFINCORE_BUILD_TESTING=ON
  cmake --build build-i10-release --parallel
  ctest --test-dir build-i10-release --output-on-failure
  ```
  全部现有测试（基线 `1,092+` 项）及新增回归测试 **100% 通过，退出码 0**。
- [ ] **ASan + UBSan 全量测试**（macOS/Linux Clang 或 GCC；Windows 验证 MSVC ASan）：
  ```bash
  cmake -S . -B build-i10-san -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DFINCORE_BUILD_TESTING=ON -DFINCORE_ENABLE_ASAN=ON -DFINCORE_ENABLE_UBSAN=ON
  cmake --build build-i10-san --parallel
  ctest --test-dir build-i10-san --output-on-failure
  ```
  **0 内存越界、0 Use-After-Free、0 有符号溢出/未对齐/除零未定义行为**。

### G3 — 编译器零告警与模块化规模门禁
- [ ] 自有目标开启严格告警（Clang/GCC `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow`；MSVC `/W4`）完整构建 **0 warning**。
- [ ] 拆分后的 `src/runtime/operations_*.cpp` 与 `src/factor/performance_*.cpp` 单文件行数均 **≤ 900 行**，无任何 `> 50 KB` 的新增或未拆分巨型业务 `.cpp` 残留。
- [ ] `git status` 无未受控的临时构建配置残片（`cmake-i8-*.txt` 已清理，`build-*` 被 `.gitignore` 正确忽略）。

### G4 — 独立安装消费者契约门禁
- [ ] 执行 `cmake --install build-i10-release --prefix build-i10-install` 并运行 `python tools/verify_installed_package.py`，验证外部 `find_package(fincore CONFIG REQUIRED)` 头文件闭包、导出 CMake target 及链接运行完全正常。

### G5 — 全领域同核配对性能基准与无退化门禁
- [ ] **测量控制**：沿用 Iteration 9 严格同核单线程规范（`OMP_NUM_THREADS=1`、`OPENBLAS_NUM_THREADS=1`、`VECLIB_MAXIMUM_THREADS=1`、`MKL_NUM_THREADS=1`，C++ 单线程执行），采用 **2 对预热 + 至少 10 对 AB/BA 交替采样**，报告中位数、IQR、min/max；若 IQR/median > 10% 则标记 `INCONCLUSIVE` 并排查后台负载干扰。
- [ ] **双基线对比矩阵**：同时记录：
  1. **纵向加速比** $S_{\text{native}} = \text{median}(T_{\text{cpp, 8a1174f}}) / \text{median}(T_{\text{cpp, candidate}})$（使用 10,000 次配对 Bootstrap 95% CI，`seed=92026`，验证通用基准无 >5% 退化且目标改造算子达到 `requirements.md` R2 门槛）；
  2. **横向加速比** $S_{\text{vs\_v052}} = \text{median}(T_{\text{py, 3a47321}}) / \text{median}(T_{\text{cpp, candidate}})$，覆盖以下 10 个核心评测场景：
     - `bench_01_rolling_suite_2520d`（6 项滚动绩效算子 + `rolling_engine`）
     - `bench_02_perf_bootstrap_1000`（13 指标 `perf_stats_bootstrap`，`2,520` 日 × `1,000` 次）
     - `bench_03_sim_bootstrap_summary_10k`（`simulation::bootstrap_summary`，`10,000` 次）
     - `bench_04_round_trips_20k`（`extract_round_trips` + `gen_round_trip_stats`，`20,000` 笔成交）
     - `bench_05_attribution_suite`（`Brinson` + `style_tilts` + `perf_by_style` + `FamaFrench exposures`）
     - `bench_06_risk_garch_evt_2520d`（`fit_garch11` + `fit_gjr_garch` + `extreme_risk`）
     - `bench_07_efficient_frontier_20a_25pts`（均值方差有效前沿求解）
     - `bench_08_pit_materialize_10k_252d`（`materialize_pit_factor` 因果物化）
     - `bench_09_factor_analyze_by_group_50k`（50,400 行 · 10 行业 `analyze_factor` + `render_html` + `semantic_digest`）
     - `bench_10_alpha003_e2e`（500 股票与全量 5,471 股票完整流水线，同时监控峰值 RSS ≤ `239 MB`）

---

## 2. 阶段执行记录表（Execution Ledger）

每完成一轮，在此表回填实际验证证据、耗时比值与原子提交 SHA（未执行前严禁预填 `PASS`）：

| Phase | 阶段名称 | 状态 | 单元/Oracle/Sanitizer 结果 | 纵向提速 ($S_{\text{native}}$) | 横向对比 `v0.5.2` ($S_{\text{vs\_v052}}$) | 提交 SHA |
|---|---|---|---|---:|---:|---|
| `P126` | Oracle 升级至 `fincore v0.5.2` (`3a47321`) | `PASS` | `1092/1092` GTest · `check_research_detailed_oracle` `PASS` · `93` tool tests `PASS` | — | — | `e60479b` |
| `P127` | Fama-French 与 Brinson 归因缺陷修复 | `PASS` | `1092/1092` GTest（含 `v0.5.2` Oracle 对拍常量） | — | — | `4df7e08` |
| `P128` | Round-Trips 零成交修复与可选 `cash` 列对齐 | `PASS` | `1093/1093` GTest（含零成交 FIFO 与无 `cash` 列回归） | — | — | `6a3a512` |
| `P129` | Simulation / Risk / Opt / Inference / Data 边界与脱敏加固 | `PASS` | `1093/1093` GTest（含边界校验与 API 密钥脱敏） | — | — | `b2df0aa` |
| `P130` | XLSX 重名防死锁、公式防注入与 HTML 内联转义 | `PASS` | `1095/1095` Release + ASan/UBSan GTest · `93` tool tests `PASS` | — | — | `12794f8` |
| `P131` | Rolling 指标与 `rolling_engine` $O(N)$ 双向分块核 | `NOT_RUN` | — | — | — | — |
| `P132` | `perf_stats_bootstrap`、`simulation::bootstrap` 与 `drawdown` 融合核 | `NOT_RUN` | — | — | — | — |
| `P133` | Factor SoA 视图、PIT 游标物化与 Research 去红黑树化 | `NOT_RUN` | — | — | — | — |
| `P134` | Round-Trips 游标、Positions 外提与风格/暴露增量矩阵核 | `NOT_RUN` | — | — | — | — |
| `P135` | GARCH 零分配闭包、EVT 单次拟合复用与组合报告去重 | `NOT_RUN` | — | — | — | — |
| `P136` | 流式 `semantic_digest` 与无 `locale` HTML/CSV 数值直出 | `NOT_RUN` | — | — | — | — |
| `P137` | 巨型编译单元拆分与 `detail::` 公共辅助层收敛 | `NOT_RUN` | — | — | — | — |
| `P138` | 编译零告警、Sanitizer 全绿与仓库根目录卫生清理 | `NOT_RUN` | — | — | — | — |
| `P139` | 全领域 vs `fincore v0.5.2` 配对基准实测与迭代收尾 | `NOT_RUN` | — | — | — | — |

---

## 3. 计划修订记录

| 版本 | 日期 | 变更摘要 | 依据与状态 |
|---|---|---|---|
| R1 | 2026-12-06 | 基于 `fincore` `3e9ef20..3a47321`（Iterations 50–53 / `v0.5.2`）与 `fincore_cpp` `8a1174f` 全仓源码交叉审计创建迭代 10 计划（`P126–P139`） | 源码级核验完成；实施状态 `NOT_RUN` |
