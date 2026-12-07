# 迭代 12：Alibaba Open Code Review（100% 文件覆盖率）高精复审与原子化修复计划

**版本：** R1（计划制定），2026-12-07（Asia/Tokyo / UTC+9）。  
**状态：** `IN_PROGRESS`（`P151–P158` 共 8 个原子阶段逐项修复与验证）。  
**基线身份：**
- **`fincore_cpp` 起始基线**：分支 `dev` @ `2e69f2b0c2698b865dd3a0831dcde840371fb3c9`（迭代 11 全量验收收口 `P150`）。
- **`fincore` 上游参考基线**：分支 `dev` @ `3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`（封版 `v0.5.2`）。

---

## 1. 100% 覆盖率审计范围与台账

基于 Alibaba Open Code Review（`ocr` Delegation Mode）高精代码复审规范，对 `fincore_cpp` 全仓 `git ls-files` 受控条目执行确定性盘点、五大规则组逐文件扫描与跨调用链假阳性剔除：

- **受控条目总数（`total_files`）**：`976`（严格满足 `reviewed_files + skipped_files == total_files`，即 `479 + 497 = 976`）。
- **已审可审代码文件（`reviewed_files`）**：`479 / 479`（**可审代码覆盖率 `100.00%`**，共 `149,797` LOC）：
  1. **分片 1 — 核心基础设施 / 绩效指标 / 模拟引擎**：`88` 个文件，`15,671` LOC；
  2. **分片 2 — 因子计算 / 深度研究 / PIT 时点对齐**：`47` 个文件，`17,639` LOC；
  3. **分片 3 — 组合头寸 / 容量成交 / 风险优化 / 归因**：`58` 个文件，`15,651` LOC；
  4. **分片 4 — 报表渲染 / 可视化后端 / Runtime / 构建与工具链**：`114` 个文件，`40,811` LOC；
  5. **分片 5 — 单元测试 / 消费端测试 / 基准与示例**：`172` 个文件，`60,025` LOC。
- **显式分类跳过非代码条目（`skipped_files`）**：`497`（`492` 个 Markdown 设计/计划/历史验收记录、`3` 个 `160000` Git 子模块指针 `third_party/{DataFrame,googletest,implot}`、`1` 个第三方压缩前端脚本 `assets/report/echarts.min.js`、`1` 个 `LICENSE` 许可证文件）。

---

## 2. 经交叉验证确认的 8 项问题概览（按严重度与修复顺序）

1. **`OCR-01`（`High` | 正确性与边界逻辑 / C++ 严格弱序 UB 与 Oracle 偏差，阶段 `P151`）**：
   `src/metrics/perf_stats.cpp` 中 `calc_distribution_stats` 未检测 `NaN` 即调用 `std::sort`（违反 C++ `[alg.sorting]` 严格弱序导致未定义行为，且分位数返回任意有限值而非与 Python `fincore v0.5.2` `np.percentile` 一致的 `NaN`）；`src/portfolio/round_trips.cpp` 中 `rt_median` 同样未处理 `NaN` 即调用 `std::nth_element` / `std::max_element`。
2. **`OCR-02`（`High` | 内存安全与边界校验 / ImPlot 适配器堆越界读 UB，阶段 `P152`）**：
   `src/viz/implot_backend.cpp` 中 `plot_histogram`、`plot_monthly_heatmap`、`plot_bar_chart`、`plot_correlation_matrix`、`plot_series_chart`、`plot_drawdown_chart`、`plot_frontier_chart` 共 7 个渲染适配器在向 ImPlot C 风格指针接口传入 `.data()` 前缺失非空、二维网格乘积长度、配对数组等长及 `int` 上界校验。
3. **`OCR-03`（`High` | 安全与信任边界 / `CWE-79` SVG-HTML 属性注入，阶段 `P153`）**：
   `src/viz/plotly_document.cpp` 中 `interpolate_color` 在首尾阈值边界或单色标分支原样返回未经校验与转义的 `color_stops` 字符串，`render_heatmap_trace` 将其直接拼接进 `"\" fill=\"" + color + "\"/>"` 并内联输出至 HTML。
4. **`OCR-04`（`Medium` | 公开异常契约一致性 / 第三方 `hmdf::DataFrameError` 逃逸，阶段 `P154`）**：
   `src/attribution/fama_french.cpp`（`FamaFrenchModel::predict`）、`src/portfolio/positions.cpp`（`compute_style_factor_exposures` 与 `compute_panel_exposures`）、`src/portfolio/round_trips.cpp`（`gen_round_trip_stats` 与 `agg_all_long_short`）在缺失列或列类型不匹配时直接调用 `StdDataFrame::get_column<T>()`，逃逸底层 `hmdf::ColNotFound` 而非公开契约规定的 `fincore::input_error`。
5. **`OCR-05`（`Medium` | 并发与生命周期安全 / `const` 方法共享可变状态数据竞争 UB，阶段 `P155`）**：
   `bokeh_backend` 与 `plotly_backend` 在 `show(...) const` 与 `last_show_status() const` 中无同步读写 16 字节非原子 `mutable std::string_view last_show_status_`，共享 `const` 实例并发调用时触发 C++ `[intro.races]` 数据竞争 UB。
6. **`OCR-06`（`Medium` | 正确性与边界逻辑 / Python `bool` 子类化 `int` 校验陷阱，阶段 `P156`）**：
   `tools/run_paired_benchmarks.py` 与 `benchmarks/alpha003_a_stocks/run_benchmark.py` 在 JSON 数值字段校验中使用 `isinstance(v, (int, float))` 或 `isinstance(v, int)` 而未排除 `bool`，导致布尔值 `true` / `false` 被静默当作 `1` / `0`。
7. **`OCR-07`（`Low-Medium` | 资源与并行测试卫生 / 固定临时目录并发冲突，阶段 `P157`）**：
   `report_renderers_test`、`risk_report_serialization_test`、`runtime_lifecycle_test`、`viz_documents_test`、`viz_html_builder_test` 共 5 个测试文件使用硬编码临时目录路径，多进程并发运行 `ctest` 时存在文件系统竞争。
8. **`OCR-08`（`Low-Medium` | 安全与 CI/CD 工作流治理，阶段 `P158`）**：
   `.github/workflows/ci.yml` 缺少 `timeout-minutes`、`actions/checkout` 40 位 SHA 固定与 `persist-credentials: false`，且未覆盖 `-DFINCORE_BUILD_IMPLOT=ON`、`tools/tests` 与 `tools/verify_installed_package.py` 验收门禁。

---

## 3. 文档导航

- **[详细复审发现与修复规范 (`findings.md`)](findings.md)**：逐条记录 `OCR-01..OCR-08` 的精确 `file:line` 源码证据、触发输入、假阳性剔除说明与最小向后兼容修复方案。
- **[原子阶段拆解、门禁与验收台账 (`acceptance.md`)](acceptance.md)**：定义 `P151–P158` 共 8 个独立原子提交阶段的回归测试、质量门禁（Gate G1–G4）与执行记录表。
