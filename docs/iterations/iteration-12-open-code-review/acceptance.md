# 迭代 12：阶段拆解、质量门禁与执行跟踪台账

**版本：** R1（计划执行中），2026-12-07。  
**状态：** `IN_PROGRESS`（`P151 → P158` 共 8 个独立原子提交阶段）。  
关联：[总览 (`README.md`)](README.md)、[详细发现 (`findings.md`)](findings.md)。

---

## 1. 刚性质量门禁定义（Gate G1–G4）

1. **Gate G1（零回归与新编复现单测）**：`P151–P158` 每个阶段均附确定性回归测试；Release + ImPlot + Oracle CTest 全量 100% 通过。
2. **Gate G2（严格零告警与单文件体积红线）**：`-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror` 全目标 **0 warning**；`src/` 下全部 `.cpp` 文件严格满足 `≤ 50,000 B`。
3. **Gate G3（UBSan 零未定义行为）**：`-DFINCORE_ENABLE_UBSAN=ON -DFINCORE_WARNINGS_AS_ERRORS=ON` 全量 CTest **0 UB**（覆盖新增 `NaN` 分布统计、ImPlot 畸形维度、8 线程 `bokeh_backend`/`plotly_backend` 并发状态读写等测试）。
4. **Gate G4（工具链单测、跨语言 `fincore v0.5.2` 数值对拍与安装包消费契约）**：
   - `python3 -m unittest discover -s tools/tests` 全绿；
   - `tools/verify_installed_package.py` 离线可重定位安装与 `headless` + `implot` 消费端契约 `PASS`；
   - `tools/run_v052_e2e_benchmarks.py` 跨语言数值对拍 100% 通过。

---

## 2. 原子化执行台账（Execution Ledger）

| Phase | 编号映射 | 阶段交付内容 | 状态 | 验证结果 | 提交 SHA |
|---|---|---|---|---|---|
| `P151` | `OCR-01` | `perf_stats.cpp` `calc_distribution_stats` 与 `round_trips.cpp` `rt_median` 的 `NaN` 排序 UB 修复及 `fincore v0.5.2` 数值契约对齐 | `NOT_RUN` | 待执行 | `-` |
| `P152` | `OCR-02` | `implot_backend.cpp` 7 个图表适配器的空维度、二维乘积越界、配对长度不一致与 `int` 上界防护及无头 ImPlot 回归单测 | `NOT_RUN` | 待执行 | `-` |
| `P153` | `OCR-03` | `plotly_document.cpp` 热力图边界 `color_stops` 的 XML 属性转义加固（`CWE-79`）与注入回归单测 | `NOT_RUN` | 待执行 | `-` |
| `P154` | `OCR-04` | `fama_french.cpp`、`positions.cpp`、`round_trips.cpp` 缺失/错型列统一映射为 `fincore::input_error` 异常契约及单测 | `NOT_RUN` | 待执行 | `-` |
| `P155` | `OCR-05` | `bokeh_backend` 与 `plotly_backend` `const` 状态字段原子化无锁同步及 8 线程并发回归测试 | `NOT_RUN` | 待执行 | `-` |
| `P156` | `OCR-06` | `run_paired_benchmarks.py` 与 `alpha003/run_benchmark.py` Python `bool` 子类化 `int` 校验加固与 `tools/tests` 单测 | `NOT_RUN` | 待执行 | `-` |
| `P157` | `OCR-07` | 5 个单元测试套件固定临时目录路径的进程级唯一化隔离与 RAII 清理加固 | `NOT_RUN` | 待执行 | `-` |
| `P158` | `OCR-08` | `.github/workflows/ci.yml` 超时、SHA 固定、ImPlot/工具链/安装包门禁补全及 Iteration 12 全门禁验收收口 | `NOT_RUN` | 待执行 | `-` |
