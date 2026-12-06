# 迭代 10：对齐 fincore v0.5.2、全链路原生性能再提速与 C++23 代码质量治理

**版本：** R1，2026-12-06（Asia/Singapore / UTC+8）。  
**状态：** `PLANNED`（计划已完成源码级核验，`P126–P139` 全部为 `NOT_RUN`，待按阶段原子化实施）。  
**基线身份：**
- **`fincore_cpp` 基线**：分支 `dev` @ `8a1174fe5a08fd524f6728536fc0b34c55d59c27`（Iteration 9 收尾提交 `699b2ed` + Alpha003 单文件 HTML 基准 `ac7d785`/`45b9f07` + 介绍文档 `8a1174f`）。
- **`fincore` 上游目标基线**：分支 `dev` @ `3a47321`（已封版 `v0.5.2`，含 Iteration 50–53 全部修复与纯 Python 向量化提速；当前 `fincore_cpp` 仍固定于旧快照 `3e9ef205ef2023f92e89fddd1052d46b16429c64` / `0.5.2.dev0`）。

---

## 1. 迭代背景与核心驱动力

自 2026-10-25 `fincore_cpp` 完成 Iteration 9 收尾以来，上游 Python 版 `fincore`（`3e9ef20..3a47321`）连续完成了四个关键迭代并正式封版 `v0.5.2`：

1. **正确性、边界与安全加固（Iterations 50 & 51：`BUG-01..10`、`SEC-01..04`、`OCR51-01..10`）**：修复了 Fama-French 无风险利率未扣除与特质风险单资产套用、Brinson 归因列对齐与方法分发、往返交易（Round-Trips）零成交量污染 FIFO 队列与无 `cash` 持仓兼容、Bootstrap 零波动负均值符号翻转、EVT/GARCH/模拟/绩效推断非有限值（`±inf`）漏检、优化器行业空集约束静默丢弃、XLSX 31 字符工作表名前缀冲突与电子表格公式注入（CWE-1236）等 24 项真实问题。经对 `fincore_cpp` 源码逐文件核查，**上述与语言无关的领域逻辑缺陷在 `fincore_cpp` 中有 16 处原样存在（含 1 处 XLSX 重名无限循环隐患）**。
2. **上游性能分母剧变（Iterations 52 & 53：`PERF52-01..10`、`PERF53-01..10`）**：Python 版 `fincore` 在零编译扩展前提下完成了全栈矩阵化与无减法分块扫描改造，端到端提速 **12.80×**（`fa_full_e2e_50k`：`11.02s → 0.86s`）、**19.99×**（`pf_full_e2e_no_bootstrap`：`3.50s → 0.175s`）、**48.88×**（`attribution_full_suite`：`1.68s → 0.034s`）以及 **228.14×**（`pf_rolling_suite_2520d`：`1.54s → 6.74ms`）。而 `fincore_cpp` 在 Iteration 9 仅重点优化了 `alpha003` 的 `next_open_to_open` 路径，**其余子域仍保留大量 $O(N \cdot W)$ 逐窗口构造 `StdDataFrame`、`perf_stats_bootstrap` 单次调用构造 13,000 个临时 `DataFrame`、`materialize_pit_factor` $O(|D| \cdot |O| \log |A|)$ 全量重扫、GARCH 似然闭包内成千上万次堆分配、EVT `extreme_risk` 重复 3 次 Nelder-Mead 拟合、HTML 逐单元格 `std::ostringstream` 本地化锁竞争等明显原生性能短板**。若不升级非 `alpha003` 内核与因子内部 SoA 布局，在面对最新 `fincore v0.5.2` 时，多个子模块的 C++/Python 加速比将被大幅压缩甚至局部倒挂。
3. **C++23 代码质量与工程债务治理**：当前仓库存在超大编译单元（如 `src/runtime/operations_factor.cpp` 达 `150.5 KB`、`src/runtime/operations_portfolio.cpp` 达 `98.3 KB`、`src/factor/performance.cpp` 达 `91.6 KB`）、跨模块重复手写统计/分位数/校验辅助函数、严格编译告警（`-Wall -Wextra -Wconversion -Wshadow` / `/W4`）未统一收口，以及根目录遗留未跟踪临时文件等问题。

---

## 2. 阅读与执行入口

- **[需求与刚性契约 (`requirements.md`)](requirements.md)**：定义上游 `v0.5.2` 对齐边界、原生性能加速目标、数值/摘要一致性红线、安全准则与代码质量指标。
- **[源码级诊断、架构设计与阶段拆解 (`design.md`)](design.md)**：逐条映射 `fincore` Iterations 50–53 变更至 `fincore_cpp` 精确源码位置，给出三大主线共 **14 个有界阶段（`P126–P139`）** 的技术方案与依赖图。
- **[验收协议与门禁记录 (`acceptance.md`)](acceptance.md)**：定义跨平台 Release/ASan/UBSan 门禁、`v0.5.2` Oracle 对拍、全领域配对基准测试规程、编译单元规模/零告警检查及分轮提交表。

---

## 3. 三大推进主线概览（Phases `P126–P139`）

| 主线 | 阶段范围 | 核心交付目标 |
|---|---|---|
| **主线 A：上游 `fincore v0.5.2` 契约重锚定、缺陷修复与安全加固** | `P126–P130` | 将 Python Oracle 从 `3e9ef20` (`0.5.2.dev0`) 升级至 `3a47321` (`0.5.2`)；修复源码核实确认的 Fama-French、Brinson、Round-Trips、Positions、Bootstrap、GBM、EVT/GARCH、Optimization、Inference/TWR、XLSX 无限循环与公式注入、HTML 内联脚本闭合转义等全部领域缺陷。 |
| **主线 B：全领域原生 C++23 性能深度提速** | `P131–P136` | 消除 `metrics/rolling.cpp` 与 `perf_stats_bootstrap` 中成千上万次临时 `StdDataFrame` 堆分配；实现双向分块前缀/后缀 $O(N)$ 滑窗核、单遍融合 Bootstrap 核、PIT $O(|O| \log |O| + |A| \cdot |D|)$ 游标物化、因子内部字典编码 SoA 与分行业复用、Round-Trips 索引排序与游标配对、风格漂移与滚动暴露增量 Gram 矩阵、GARCH 零分配似然闭包与 EVT 单次拟合复用、流式 `semantic_digest` 与无 `locale` HTML/CSV 数值直出。 |
| **主线 C：C++23 代码质量重构、模块化拆分与全领域 `v0.5.2` 对拍收口** | `P137–P139` | 拆分 4 个 `70 KB–150 KB` 巨型 `.cpp` 编译单元、收敛 `detail::` 公共数值/安全原语、清理遗留兼容补丁与工作区杂项、开启严格编译器零告警与静态检查，并相对 `fincore v0.5.2` 完成全领域正确性对拍与配对性能基准报告。 |
