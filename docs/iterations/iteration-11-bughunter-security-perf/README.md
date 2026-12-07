# 迭代 11：全仓深度缺陷猎捕（BugHunter）、防御性安全审计与内核再优化

**版本：** R2（已验收收口），2026-12-07（Asia/Tokyo / UTC+9）。  
**状态：** `ACCEPTED`（`P140–P150` 共 11 个原子阶段全部修复、零告警与 UBSan 全门禁验证通过并提交至 `dev`）。  
**基线身份：**
- **`fincore_cpp` 起始基线**：分支 `dev` @ `cfcac35`（迭代 10 收口 `c36fa3c` + 公众号长文同步 `cfcac35`）。
- **`fincore` 上游参考基线**：分支 `dev` @ `3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`（封版 `v0.5.2`）。

---

## 1. 审计方法与总体发现概览

基于 `claude-bughunter`（不变量契约映射、状态与持久化追踪、并发与生命周期审查、边界值与 C++ 未定义行为探测）与 `security-audit-skill`（信任边界梳理、注入与序列化加固、DoS 与资源上界控制、凭据脱敏与文件导出安全）两套方法论，对 `fincore_cpp` 全仓 `include/`、`src/`、`cmake/`、`.github/` 与 `tools/` 进行了逐模块深度审查，共定位并核实 **20 项真实缺陷、安全隐患与高收益优化点**（零误报，全部附精确 `file:line` 源码证据）：

- **主线 S — 防御性安全加固（`SEC-11-01..08`，阶段 `P140–P143`）**：
  1. `include/fincore/detail/json.hpp` 过长（Overlong）UTF-8 编码与 UTF-16 代理项（Surrogate）绕过校验；
  2. `src/factor/serialization.cpp` 与 `src/runtime/serialization.cpp` 无界 JSON 递归导致栈溢出 DoS（`CWE-674`）、未转义控制字符（`< 0x20`）及孤立低代理项（`\uDC00..\uDFFF`）生成非法 WTF-8 字节；
  3. `src/report/xlsx.cpp` 前导换行/制表符与管道符绕过电子表格公式防注入（`CWE-1236`）、ZIP 归档 16/32 位整数静默截断（`CWE-190`）及 `src/report/pdf.cpp` 过长 UTF-8 注入；
  4. `src/viz/{bokeh_document,plotly_document}.cpp` 内联 `<script type="application/json">` 未转义 `<!--` / `<script` 状态机跳出隐患（`CWE-79`），以及 `printf_tick_formatter` 超大宽度/精度导致单刻度 GB 级内存分配 DoS（`CWE-400`）与浮点转整型未定义行为（`CWE-681`）；
  5. `src/data/providers.cpp` 异常信息遗漏 URL Basic Auth（`https://user:pass@host`）、`Basic`/`Token` 头、`X-API-Key` 头等凭据脱敏（`CWE-532`）。
- **主线 B — 逻辑缺陷、C++ 未定义行为（UB）与并发竞争修复（`BUG-11-01..09`，阶段 `P144–P148`）**：
  1. `src/risk/backtesting.cpp`：`align_finite_pairs` 漏检重复时间戳与 `±Inf`、`es_calibration_score` 将含 `NaN` 向量直接传入 `std::sort` 触发严格弱序违规 UB 且未校验 `confidence_level` 导致数组越界读取、`kupiec_lr` 越界静默返回 `0.0`、`backtest_es` 在 `n_bootstrap == 0` 时产生 `0.0 / 0.0`；
  2. `src/factor/timedelta.cpp`：`add_custom_calendar_timedelta` 在有符号 `int64_t` 溢出发生后才执行恒假的 `result < INT64_MIN` 死代码检查、`parse_timedelta_nanoseconds` 大跨度乘法有符号溢出 UB、空交易日历 `next_trading_day` 死循环；
  3. `src/data/snapshots.cpp`：`integral_field` 将 `unsigned long` / `unsigned long long` 强转为 `std::int64_t`，导致大于 `INT64_MAX` 的无符号整数在快照 CSV 与 SHA-256 摘要中翻转为负数；
  4. `src/factor/serialization.cpp`：`read_loss_report` 对整型 `0` 调用 `.as_number()` 抛出未捕获 `std::bad_variant_access`、负计数强转 `size_t` 回绕为 `SIZE_MAX`；
  5. `src/factor/artifacts.cpp`：`build_ic_qq` 错误写成 `mean != 0.0 && scale != 1.0 && scale > 0.0`，当对称 IC 序列 `mean == 0.0` 或单位尺度 `scale == 1.0` 时完全跳过标准化；`printf_tick_formatter` 多位宽度（如 `"%10.2f"`）状态机提前终止报错；
  6. `src/portfolio/transactions.cpp`：`last_n_days * nanoseconds_per_day` 有符号 64 位乘法溢出 UB、`catch (const input_error&)` 捕获不到 `StdDataFrame::get_column` 抛出的 `hmdf::DataFrameError` 死代码，以及 `days_to_liquidate_positions` 缺失价格/成交量列未映射为 `fincore::input_error`；
  7. `src/analysis_context.cpp`：`const` 观察方法在无锁状态下并发读写 `mutable std::map` 缓存引发数据竞争 UB。
- **主线 P — 算法复杂度降维与零分配性能优化（`PERF-11-01..02` & `QUAL-11-01`，阶段 `P149–P150`）**：
  1. `src/optimization/risk_parity.cpp`：当前每步迭代使用 $2N$ 次全协方差矩阵乘法的中心有限差分数值梯度（单步 $O(N^3)$）与高频堆分配；升级为 Spinu (2013) 严格凸对数障碍循环坐标下降（CCD）解析求解器（单轮 $O(N^2)$、零堆分配、机器精度收敛）；
  2. `src/factor/artifacts.cpp`、`src/data/snapshots.cpp` 与 `src/portfolio/transactions.cpp`：消除 SVG 逐点 `std::ostringstream` + `std::locale` 构造与时间戳字符串往返解析，实现快照流式 SHA-256 摘要直算，并将 `rolling_mean_dollar_volume` 从 $O(N \cdot W)$ 降维至 $O(N)$ 滑窗扫描，最后完成全门禁回归与基准固化。

---

## 2. 文档导航

- **[详细审计报告与修复方案 (`findings.md`)](findings.md)**：逐条列出 `SEC-11-01..08`、`BUG-11-01..09`、`PERF-11-01..02` 的源码定位、触发条件、危害分析与精确修复设计。
- **[阶段拆解、门禁与验收台账 (`acceptance.md`)](acceptance.md)**：定义 `P140–P150` 共 11 个独立原子提交阶段的验证标准与执行记录表。
