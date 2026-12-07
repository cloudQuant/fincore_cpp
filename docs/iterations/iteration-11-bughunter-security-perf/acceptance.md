# 迭代 11：阶段拆解、质量门禁与执行跟踪台账

**版本：** R1，2026-12-07。  
**状态：** `PLANNED`（按 `P140 → P150` 顺序逐个修复、逐个验证、逐个原子提交）。  
关联：[总览 (`README.md`)](README.md)、[详细发现 (`findings.md`)](findings.md)。

---

## 1. 刚性门禁要求（每阶段必检，收口全检）

1. **Gate G1（零回归与新编复现单测）**：每个修复阶段必须同步编写能够精确触发原缺陷/安全边界的确定性 GTest 回归测试，且全量现有测试（`1,107+` 项）100% 通过。
2. **Gate G2（严格零告警与文件规模）**：`-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror` 全目标 **0 warning**；所有 `src/` 下 `.cpp` 文件保持 `≤ 50 KB`。
3. **Gate G3（UBSan 零未定义行为）**：开启 `-DFINCORE_ENABLE_UBSAN=ON -DFINCORE_WARNINGS_AS_ERRORS=ON` 全量运行新增有符号溢出、浮点强转、`std::sort` `NaN` 等边界测试，确保 **0 UB**。
4. **Gate G4（跨语言 `fincore v0.5.2` 对拍与安装契约）**：`P150` 收口时重跑 `verify_installed_package.py`、`tools/tests` 与 `run_v052_e2e_benchmarks.py`（含新增 `risk_parity` 对拍与计时），100% 通过。

---

## 2. 原子化执行台账（Execution Ledger）

| Phase | 编号映射 | 阶段交付内容 | 状态 | 验证结果 | 提交 SHA |
|---|---|---|---|---|---|
| `P140` | `SEC-11-01`, `SEC-11-02` | `detail::json` 拒绝过长 UTF-8/代理项；`factor`/`runtime` JSON 解析与序列化递归深度限制、控制字符与孤立代理项拦截 | `NOT_RUN` | — | — |
| `P141` | `SEC-11-03`, `SEC-11-04` | XLSX 前导换行/空白/管道符公式防注入加固、ZIP 16/32 位溢出守卫与 PDF 过长 UTF-8 拦截 | `NOT_RUN` | — | — |
| `P142` | `SEC-11-05`, `SEC-11-06` | Bokeh/Plotly 内联 JSON `<`/`>`/`&` 脚本安全转义；`printf_tick_formatter` 多位宽度修复、宽度精度上限与 `%d` 浮点强转 UB 修复 | `NOT_RUN` | — | — |
| `P143` | `SEC-11-07`, `SEC-11-08` | `providers.cpp` URL Basic Auth / Header Token 凭据脱敏扩展与 ISO-8601 UTC `'Z'`/`+00:00` 解析支持 | `NOT_RUN` | — | — |
| `P144` | `BUG-11-01`, `BUG-11-02` | `risk/backtesting.cpp` 重复时间戳/`±Inf` 守卫、`es_calibration_score` `NaN` 排序 UB 与越界修复、`kupiec_lr` 与 `n_bootstrap=0` 边界修复 | `NOT_RUN` | — | — |
| `P145` | `BUG-11-03`, `BUG-11-04` | `factor/timedelta.cpp` 有符号 64 位溢出 UB 与死检查修复、空交易日历死循环防护与 `infer_trading_calendar` 步长优化 | `NOT_RUN` | — | — |
| `P146` | `BUG-11-05`, `BUG-11-06` | `data/snapshots.cpp` 无符号 64 位整数符号翻转修复；`factor/serialization.cpp` `bad_variant_access` 与负整数回绕修复 | `NOT_RUN` | — | — |
| `P147` | `BUG-11-07`, `BUG-11-08` | `factor/artifacts.cpp` `build_ic_qq` 零均值/单位尺度标准化修复；`portfolio/transactions.cpp` 溢出 UB、死 `catch` 与缺失列校验修复 | `NOT_RUN` | — | — |
| `P148` | `BUG-11-09` | `analysis_context` `const` 懒加载缓存 `std::mutex` 线程安全同步与并发回归测试 | `NOT_RUN` | — | — |
| `P149` | `PERF-11-01` | `optimization/risk_parity.cpp` Spinu 对数障碍循环坐标下降（CCD）二阶解析求解器升级与对拍测速 | `NOT_RUN` | — | — |
| `P150` | `PERF-11-02`, `QUAL-11-01` | `artifacts`/`snapshots` 无 `locale` `to_chars` 与流式 SHA-256、`transactions` $O(N)$ 滑窗、E2E 套件纳入 `risk_parity` 及全门禁收口 | `NOT_RUN` | — | — |
