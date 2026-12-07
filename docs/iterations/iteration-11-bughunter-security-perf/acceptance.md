# 迭代 11：阶段拆解、质量门禁与执行跟踪台账

**版本：** R2（全量验收通过），2026-12-07。  
**状态：** `ACCEPTED`（`P140 → P150` 共 11 个独立原子提交阶段全部完成并验证通过）。  
关联：[总览 (`README.md`)](README.md)、[详细发现 (`findings.md`)](findings.md)。

---

## 1. 刚性门禁验收结果（Gate G1–G4 100% 通过）

1. **Gate G1（零回归与新编复现单测）**：`P140–P150` 每阶段均补充确定性 GTest 边界/并发/安全回归单测；Release + ImPlot + Oracle CTest 共 **`1,113 / 1,113` 项 100% 通过**。
2. **Gate G2（严格零告警与文件规模）**：`-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror` 全目标 **0 warning**；`src/` 下全部 `.cpp` 文件最大仅 `46,605 B`（`src/factor/analysis.cpp`），严格满足 `≤ 50,000 B`。
3. **Gate G3（UBSan 零未定义行为）**：`-DFINCORE_ENABLE_UBSAN=ON -DFINCORE_WARNINGS_AS_ERRORS=ON` 全量运行 **`1,111 / 1,111` 项单测 0 UB**（含新增有符号溢出、浮点转整型、`NaN` 排序、8 线程并发竞争与深层 JSON 边界压测）。
4. **Gate G4（跨语言 `fincore v0.5.2` 对拍、工具链测试与安装契约）**：
   - `tools/tests`：**`84 / 84` 项 Python 测试通过**；
   - `tools/verify_installed_package.py`：**`PASS`**（离线全源码构建、可重定位 `headless` + `implot` 组件安装与下游消费者契约全绿）；
   - `tools/run_v052_e2e_benchmarks.py`：**`52 / 52` 项跨语言数值对拍 100% 通过**；新增 20 资产风险平价 `bench_07b_risk_parity_20a` 单线程中位耗时 **`0.367 ms`**（相对 Python `fincore v0.5.2` SciPy SLSQP `7.673 ms` 提速 **`20.90x`**），因子 HTML/SVG 报告渲染 `fa_stage3_report_html` 提速 **`29.78x`**（`265.897 ms` vs `8.929 ms`）。

---

## 2. 原子化执行台账（Execution Ledger）

| Phase | 编号映射 | 阶段交付内容 | 状态 | 验证结果 | 提交 SHA |
|---|---|---|---|---|---|
| `P140` | `SEC-11-01`, `SEC-11-02` | `detail::json` 拒绝过长 UTF-8/代理项；`factor`/`runtime` JSON 解析与序列化递归深度限制（`128`）、控制字符与孤立代理项拦截 | `ACCEPTED` | `1,108/1,108` CTest | `dd61313` |
| `P141` | `SEC-11-03`, `SEC-11-04` | XLSX 前导换行/空白/管道符公式防注入加固、ZIP 16/32 位溢出守卫与 PDF 过长 UTF-8 拦截 | `ACCEPTED` | `1,109/1,109` CTest | `f246d0d` |
| `P142` | `SEC-11-05`, `SEC-11-06` | Bokeh/Plotly 内联 JSON `<`/`>`/`&` 脚本安全转义；`printf_tick_formatter` 多位宽度修复、宽度精度上限（`128`）与 `%d` 浮点强转 UB 修复 | `ACCEPTED` | `1,110/1,110` CTest | `8f11642` |
| `P143` | `SEC-11-07`, `SEC-11-08` | `providers.cpp` URL Basic Auth / Header Token 凭据脱敏扩展与 ISO-8601 UTC `'Z'`/`+00:00` 解析支持 | `ACCEPTED` | `1,110/1,110` CTest | `2a24786` |
| `P144` | `BUG-11-01`, `BUG-11-02` | `risk/backtesting.cpp` 重复时间戳/`±Inf` 守卫、`es_calibration_score` `NaN` 排序 UB 与越界修复、`kupiec_lr` 与 `n_bootstrap=0` 边界修复 | `ACCEPTED` | `1,111/1,111` CTest | `91cfce0` |
| `P145` | `BUG-11-03`, `BUG-11-04` | `factor/timedelta.cpp` 有符号 64 位溢出 UB 与死检查修复、空交易日历死循环防护与 `infer_trading_calendar` 步长 7 优化 | `ACCEPTED` | `1,112/1,112` CTest | `eaa0169` |
| `P146` | `BUG-11-05`, `BUG-11-06` | `data/snapshots.cpp` 无符号 64 位整数符号翻转修复；`factor/serialization.cpp` `bad_variant_access` 与负整数回绕修复 | `ACCEPTED` | `1,112/1,112` CTest | `a940480` |
| `P147` | `BUG-11-07`, `BUG-11-08` | `factor/artifacts.cpp` `build_ic_qq` 零均值/单位尺度标准化修复；`portfolio/transactions.cpp` 溢出 UB、死 `catch` 与缺失列校验修复 | `ACCEPTED` | `1,112/1,112` CTest | `8034447` |
| `P148` | `BUG-11-09` | `analysis_context` `const` 懒加载缓存 `std::mutex` 线程安全同步与 8 线程并发回归测试 | `ACCEPTED` | `1,113/1,113` CTest | `1fb1a41` |
| `P149` | `PERF-11-01` | `optimization/risk_parity.cpp` Spinu 对数障碍循环坐标下降（CCD）二阶解析求解器升级与对拍测速 | `ACCEPTED` | `1,113/1,113` CTest | `f6076f9` |
| `P150` | `PERF-11-02`, `QUAL-11-01` | `artifacts`/`snapshots` 无 `locale` `to_chars` 与 16 KB 流式 SHA-256、`transactions` $O(N)$ 滑窗、E2E 套件纳入 `risk_parity` 及全门禁收口 | `ACCEPTED` | `1,113/1,113` Release + `1,111/1,111` UBSan + `52/52` Parity + Install `PASS` | `HEAD (P150)` |
