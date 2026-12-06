# 迭代 10：需求与不可变工程契约

**版本：** R1，2026-12-06。  
关联：[总览](README.md)、[设计](design.md)、[验收](acceptance.md)。

---

## R1 — 上游 `fincore v0.5.2` 语义对齐与公开 API 稳定性

1. **Oracle 基线升级**：将 `fincore_cpp` 绑定的上游 Python 参考实现从 `3e9ef205ef2023f92e89fddd1052d46b16429c64`（`0.5.2.dev0`）正式升级并锁定至 `3a47321`（`fincore v0.5.2` 封版提交），同步更新 `include/fincore/version.hpp` 中的 `pinned_version_string`（`"0.5.2"`）及 `tools/` 下全部 Oracle 回放脚本。
2. **上游修复完整映射**：对 `fincore` Iteration 50（`BUG-01..10`, `SEC-01..04`）与 Iteration 51（`OCR51-01..10`）共 24 项变更逐项建立处置台账（`PORT_REQUIRED` / `ALREADY_SATISFIED` / `PYTHON_ONLY_NON_PORT`）。凡属领域数学定义、边界输入契约、安全转义规则的修复必须在 C++ 原生层 100% 落地并通过跨语言 Oracle 验证；纯 Python 运行时/打包专属问题（如 Pandas 3.x `StringDtype`、`pyproject.toml`、`matplotlib` 句柄泄漏）明确记录为 `PYTHON_ONLY_NON_PORT`，不得混入无关胶水代码。
3. **原生公开 API 零破坏性漂移**：保持 `include/fincore/**` 现有命名空间、公开结构体字段、函数重载签名与异常层级向后兼容；内部引入紧凑 SoA 视图、零拷贝 `std::span` 内核或流式哈希器均通过内部 `detail` 层承载，所有既有消费者编译与安装验证测试（`verify_installed_package.py`）必须零修改通过。

---

## R2 — 全领域原生性能目标（对比自身基线 `8a1174f` 与 `fincore v0.5.2`）

鉴于上游 Python `fincore v0.5.2` 已完成全栈 NumPy/SciPy 向量化加速，本轮性能提升同时设立**纵向原生自身提速目标**（C++ Candidate vs. C++ Baseline `8a1174f`）与**横向跨语言领先目标**（`fincore v0.5.2` vs. C++ Candidate，同机同核单线程）：

1. **滚动指标与 `rolling_engine`（`2,520` 日，`window=252`）**：
   - 彻底消除滑窗循环内的临时 `dataframe` 构造与 $O(N \cdot W)$ 重复扫描；
   - `roll_sharpe_ratio`、`roll_annual_volatility`、`roll_sortino_ratio`、`roll_up_down_capture`、`roll_max_drawdown` 及 `rolling_engine::compute` 纵向相对 `8a1174f` 提速 **≥ 15×**，横向相对已向量化的 `fincore v0.5.2`（6 项套件 `6.74 ms`）达到 **≥ 10×**（目标套件耗时 **< 0.65 ms**）。
2. **组合绩效、回撤表与 Bootstrap（`2,520` 日，`1,000`–`10,000` 次重抽样）**：
   - 消除 `perf_stats_bootstrap` 中 `13 × n_samples` 次临时 `dataframe` 构造，融合 13 项指标于单遍 `std::span<const double>` 扫描；
   - `perf_stats_bootstrap(1000)` 与 `simulation::bootstrap_summary(10000)` 纵向相对 `8a1174f` 提速 **≥ 15×**，横向相对 `fincore v0.5.2` 达到 **≥ 10×**。
3. **往返交易、持仓暴露与归因套件（`20,000` 笔成交 / `2,520 × 50` 资产面板）**：
   - `extract_round_trips`、`gen_round_trip_stats`、`calculate_style_tilts`、`FamaFrenchModel::get_factor_exposures`、`BrinsonAttribution::calculate` 纵向提速 **≥ 5×–20×**，横向相对 `fincore v0.5.2` 归因套件（`34.33 ms`）与往返交易套件（`46.65 ms`）均达到 **≥ 10×**。
4. **风险 GARCH/EVT 与组合有效前沿优化（`2,520` 日 / `20–50` 资产 × `25–50` 前沿点）**：
   - 消除 `fit_garch11`/`fit_gjr_garch`/`fit_egarch` 优化内循环全部堆内存分配，消除 `extreme_risk` 重复 3 次拟合；
   - 纵向提速 **≥ 4×–10×**，横向相对 `fincore v0.5.2`（`lfilter` C 级加速后 GJR-GARCH `9.26 ms`、有效前沿 `12.66 ms`）保持 **≥ 3×–8×** 稳定优势。
5. **因子分析、PIT 物化、报告渲染与 Alpha003 全流程**：
   - `materialize_pit_factor(10k, 252d)` 从 $O(|D| \cdot |O| \log |A|)$ 降至 $O(|O| \log |O| + |A| \cdot |D|)$，纵向提速 **≥ 25×**；
   - `analyze_factor(by_group=true)` 消除分行业重复深拷贝与重复 IC/换手率计算，纵向提速 **≥ 3×**；
   - `report_document::semantic_digest` 与 `render_html` 消除中间全量 JSON 物化及逐格 `std::ostringstream` 本地化开销，纵向提速 **≥ 3×**；
   - **Alpha003 端到端基准（500 股票与全量 5,471 股票）**：在修复 `assemble_research` 预分配顺序、引入紧凑 SoA 面板视图及加速 CSV/HTML 路径后，C++ 绝对耗时相对 `8a1174f` 进一步下降 **≥ 20%**，峰值工作集（RSS）不高于 Iteration 9 收尾基线（`239 MB`）的 **100%**（力争进一步降低 15%+），并补齐 Iteration 9 延期的稳定配对统计记录。

---

## R3 — 数值精度、IEEE-754 边界与确定性摘要不变量

1. **禁用非标准浮点重排**：严禁在默认 Release 构建中启用 `-ffast-math`、`-fno-honor-nans`、`-fno-signed-zeros` 或 MSVC `/fp:fast`，确保 `std::isnan`、`std::isfinite`、`std::signbit` 与补偿求和/中心化方差行为严格符合 IEEE-754 binary64 标准。
2. **双向分块扫描精度保护**：所有 $O(N)$ 滑窗二阶矩（波动率、夏普、索提诺、Beta/Alpha）严禁使用朴素全局前缀平方和相减 $\sum x_i^2 - (\sum x_i)^2/n$（在大均值偏移或长序列下会发生灾难性有效数字抵消），必须采用**分块锚点中心化双向前缀/后缀扫描（Block-Anchored Two-Way Scan）**或周期重锚定算法，确保与逐窗口双遍基准的相对/绝对误差 **≤ `1e-12`**（全流程研究对拍误差上限保持 **≤ `1e-6`** 并报告实际最大误差）。
3. **确定性摘要逐字节一致**：
   - `report_document::semantic_digest()` 流式哈希化改造前后，输出的 64 字符十六进制 SHA-256 摘要必须 **100% 逐字节一致**；
   - `analyze_factor` 的 `result_fingerprint`、`runtime_value_digest` 与 `artifact_manifest` SHA-256 摘要在内部重构前后保持 **100% 逐字节一致**；
   - 固定随机种子 `seed` 下，`simulation::bootstrap_summary` 融合抽样改造前后与单指标 `bootstrap_distribution` 产生 **100% 位级一致（Bit-Identical）** 的统计分布与置信区间。

---

## R4 — 安全与输入信任边界要求

1. **电子表格公式注入防护（CWE-1236）**：`render_xlsx` 对所有文本型单元格（指标文本、表头、行标签、备注等），凡首字符（或跳过前导空白后首字符）属于 `=`、`+`、`-`、`@`、`\t`、`\r` 之一者，必须自动前置单引号 `'` 进行公式中和，同时严格保持数值型单元格（`xlsx_cell::kind::number`，如负收益率 `-0.05`）仍以纯数值写入 `<v>`。
2. **XLSX 工作表名长度截断与去重防死锁**：修复 `build_sheets` 在两个 section 共享 ≥31 字节前缀时 `sanitize_sheet_name(sheet.name + "_" + suffix)` 截断回原名导致的无限循环，保证任意 UTF-8 输入下截断不破坏多字节字符边界且有限步终止。
3. **HTML 内联脚本/样式逃逸防护**：`render_html` 在嵌入内联 `<script>` 与 `<style>` 内容及元数据徽章时，确保任何 `</script`、`</style`、`<!--` 序列均被安全转义，杜绝标签提前闭合注入。

---

## R5 — C++23 代码质量、编译单元治理与可维护性要求

1. **巨型编译单元拆分**：将当前超过 `70 KB` 的巨型实现文件（`src/runtime/operations_factor.cpp`、`src/runtime/operations_portfolio.cpp`、`src/factor/performance.cpp`、`src/runtime/operations_metrics.cpp`）按领域职责拆分为内聚子模块，拆分后新增/重构的单个 `.cpp` 文件规模原则上控制在 **≤ 900 行（或 ≤ 40 KB）**，提升多核增量编译速度并降低编译器峰值内存。
2. **消除跨模块重复样板代码**：收敛散布在 8+ 个 `.cpp` 中的重复 `linear_percentile`、`population_variance`、`sample_std`、NUL 列名校验、安全分位数插值与时间日取整辅助函数至 `include/fincore/detail/` 共享头并配备独立单元测试。
3. **零编译告警与 Sanitizer 洁净门禁**：
   - 在 Clang / GCC 下为 `fincore` 库与测试目标开启 `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow`（MSVC 下 `/W4`），消除现有编译告警（含 Iteration 9 遗留的测试 `C4858` 告警）；
   - Release 构建与 `FINCORE_ENABLE_ASAN=ON` + `FINCORE_ENABLE_UBSAN=ON` 构建全量 CTest **100% 通过、0 内存泄漏、0 未定义行为**。
4. **仓库卫生治理**：清理或归档根目录遗留临时构建片段（如未跟踪的 `cmake-i8-*.txt`），完善 `.gitignore` 对本地 `build-*` 与 `CMakeFiles/` 产物的隔离，不破坏用户未提交的有效文档工作。

---

## R6 — 分轮原子交付与证据驱动修订规程

1. 严格沿用“**实现一轮 → 定向单元/Oracle/Sanitizer 验证 → 配对基准实测 → 原子 `git commit`（仅暂存该阶段涉及的确切文件）**”的工作流推进 `P126–P139`。
2. 禁止打包大爆炸式提交；禁止在未跑通回归测试或存在精度退化的情况下合入性能优化；若某一候选微优化在同 CPU 配对实测中收益落在噪声区间或带来负收益，必须如实记录并回退该微改动（参考 Iteration 9 `P119`/`P123` 惯例）。
