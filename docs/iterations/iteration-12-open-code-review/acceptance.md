# 迭代 12：阶段拆解、质量门禁与执行跟踪台账

**版本：** R2（全量验收通过），2026-12-07。  
**状态：** `ACCEPTED`（计划提交 `49a23a8`，`P151 → P158` 共 8 个独立原子提交阶段全部完成并验证通过）。  
关联：[总览 (`README.md`)](README.md)、[详细发现 (`findings.md`)](findings.md)。

---

## 1. 刚性质量门禁验收结果（Gate G1–G4 100% 通过）

1. **Gate G1（零回归与新编复现单测）**：`P151–P158` 每个阶段均附确定性回归测试；Release + ImPlot + Oracle CTest 全量 **`1,122 / 1,122` 项 100% 通过**（含新增无头 `fincore_implot_tests`、`NaN` 排序守卫、SVG 属性转义、DataFrame 列异常契约、8 线程并发状态读写与临时路径并发隔离测试）。
2. **Gate G2（严格零告警与单文件体积红线）**：`-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror` 全目标 **0 warning**；`src/` 下全部 `.cpp` 文件最大仅 `46,605 B`（`src/factor/analysis.cpp`），严格满足 `≤ 50,000 B`。
3. **Gate G3（UBSan 零未定义行为）**：`-DFINCORE_ENABLE_UBSAN=ON -DFINCORE_WARNINGS_AS_ERRORS=ON` 全量 CTest **`1,118 / 1,118` 项 0 UB**。
4. **Gate G4（工具链单测、跨语言 `fincore v0.5.2` 数值对拍与安装包消费契约）**：
   - `python -m unittest discover -s tools/tests`：**`86 / 86` 项 Python 单测 100% 通过**；
   - `tools/verify_installed_package.py`：**`PASS`**（离线全源码构建、可重定位 `headless` + `implot` 组件安装及下游消费端编译运行全绿）；
   - `tools/run_v052_e2e_benchmarks.py`：**`52 / 52` 项跨语言数值对拍 100% 通过**（单线程相对 Python `fincore v0.5.2` 加速比 `2.14x–41.07x`，其中 `bench_05_attribution_suite` `41.07x`、`bench_07b_risk_parity_20a` `33.51x`、`bench_01_rolling_suite_2520d` `31.34x`、`bench_07_efficient_frontier_20a_25pts` `23.75x`）。

---

## 2. 原子化执行台账（Execution Ledger）

| Phase | 编号映射 | 阶段交付内容 | 状态 | 验证结果 | 提交 SHA |
|---|---|---|---|---|---|
| `Plan` | `OCR-01..08` | 100% 文件覆盖率（`479/479` 代码文件，`149,797` LOC）Open Code Review 审计报告与 Iteration 12 迭代计划 | `ACCEPTED` | 台账闭合 `479 + 497 = 976` | `49a23a8` |
| `P151` | `OCR-01` | `perf_stats.cpp` `calc_distribution_stats` 与 `round_trips.cpp` `rt_median` 的 `NaN` 排序 UB 修复及 `fincore v0.5.2` 数值契约对齐 | `ACCEPTED` | `36/36` Release + UBSan CTest | `6af521b` |
| `P152` | `OCR-02` | `implot_backend.cpp` 图表适配器的空维度、二维乘积越界、配对长度不一致、单组刻度断言与 `int` 上界防护及无头 ImPlot 回归单测 | `ACCEPTED` | `3/3` `fincore_implot_tests` | `b5cd3f9` |
| `P153` | `OCR-03` | `plotly_document.cpp` 热力图边界 `color_stops` 的 XML 属性转义加固（`CWE-79`）与注入回归单测 | `ACCEPTED` | `11/11` Viz CTest | `c394c87` |
| `P154` | `OCR-04` | `fama_french.cpp`、`positions.cpp`、`round_trips.cpp` 缺失/错型列统一映射为 `fincore::input_error` 异常契约及单测 | `ACCEPTED` | `53/53` Release + UBSan CTest | `57189fe` |
| `P155` | `OCR-05` | `bokeh_backend` 与 `plotly_backend` `const` 状态字段原子化无锁同步及 8 线程并发回归测试 | `ACCEPTED` | `13/13` Release + UBSan CTest | `c6defe7` |
| `P156` | `OCR-06` | `run_paired_benchmarks.py` 与 `alpha003/run_benchmark.py` 等脚本 Python `bool` 子类化 `int` 校验加固与 `tools/tests` 单测 | `ACCEPTED` | `86/86` `tools/tests` | `859a706` |
| `P157` | `OCR-07` | 5 个单元测试套件固定临时目录路径的进程级唯一化隔离与 RAII 清理加固 | `ACCEPTED` | `30/30` 并行 `-j8` Release + UBSan | `d3f0507` |
| `P158` | `OCR-08` | `.github/workflows/ci.yml` 超时、SHA 固定、ImPlot/工具链/安装包门禁补全及 Iteration 12 全门禁验收收口 | `ACCEPTED` | `1,122/1,122` Release + `1,118/1,118` UBSan + `86/86` Py + `52/52` Parity + Install `PASS` | `HEAD (P158)` |
