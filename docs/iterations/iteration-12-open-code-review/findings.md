# 迭代 12：Open Code Review 详细复审发现与修复设计

**基线：** `dev` @ `2e69f2b0c2698b865dd3a0831dcde840371fb3c9`（参考上游 `fincore v0.5.2` @ `3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`）。  
关联：[总览 (`README.md`)](README.md)、[验收台账 (`acceptance.md`)](acceptance.md)。

---

## 1. High 级别缺陷与安全隐患

### `OCR-01`（`P151`）：`calc_distribution_stats` 与 `rt_median` 未守卫 `NaN` 导致排序 UB 及 Oracle 契约偏差

- **精确位置**：
  - `src/metrics/perf_stats.cpp:472, 543-570`
  - `src/portfolio/round_trips.cpp:337-350`
- **根因与复现条件**：
  1. `calc_distribution_stats(std::span<const double> values)` 直接构造 `std::vector<double> sorted(values.begin(), values.end())` 并调用 `std::sort(sorted.begin(), sorted.end())`。当 `perf_stats_bootstrap` 的任意抽样轮次产生 `NaN`（例如零波动或全正抽样的 `Sharpe ratio` / `Sortino ratio`、`max_dd == 0` 的 `Calmar ratio`、`losses == 0` 的 `Omega ratio`，或输入含任意 `NaN` 时 `Daily value at risk` 在全部抽样轮次均为 `NaN`），`std::less<double>` 在 `NaN` 上违反不可传递性与等价不可比传递性（C++ `[alg.sorting]` 未定义行为）。同时，`linear_percentile(sorted, p)` 按下标读取非 `NaN` 槽位，返回伪造有限分位数，而上游 Python `fincore v0.5.2`（`fincore/metrics/perf_stats.py:621-646`）调用 `np.percentile(x, ...)` / `np.mean(x)` / `np.std(x)` 在存在任意 `NaN` 时确定性返回全字段 `NaN`。
  2. `rt_median(std::vector<double> values)` 在 `gen_round_trip_stats` 中直接对拷贝后的 `values` 调用 `std::nth_element` 与 `std::max_element`，若调用方传入含 `NaN` 的 `returns` 列同样触发严格弱序违规 UB。
- **最小向后兼容修复**：
  - `calc_distribution_stats`：若 `values.empty()` 或 `std::any_of` 检出 `std::isnan(v)`，在 `std::sort` 前直接返回 `{nan, nan, nan, nan, nan, nan, nan, nan}`，严格对齐 `fincore v0.5.2`。
  - `rt_median`：在调用 `std::nth_element` 前用 `std::erase_if` 过滤 `std::isnan(v)`；若过滤后为空则返回 `rt_nan`（对齐 `pandas.Series.median(skipna=True)`）。

### `OCR-02`（`P152`）：`implot_backend.cpp` 7 个图表适配器缺失容器维度与长度上界校验

- **精确位置**：`src/viz/implot_backend.cpp:85-134, 145-158, 176-190, 198-221, 224-237, 240-264, 267-273`
- **根因与复现条件**：
  - `plot_histogram`（`lines 224-231`）：未校验 `bins.edges.size() >= bins.counts.size() + 1U` 即访问 `bins.edges[index + 1U]`，当 `edges` 短于 `counts + 1` 时发生堆缓冲区越界读取。
  - `plot_monthly_heatmap`（`lines 85-131`）：未校验 `!grid.columns.empty()` 及 `grid.values.size() >= grid.years.size() * grid.columns.size()`；空 `columns` 导致 `month_pointers.front()` 空容器解引用，短 `values` 导致 `ImPlot::PlotHeatmap` 越界读。
  - `plot_bar_chart`（`lines 198-220`）：未校验 `!chart.series_labels.empty()`、`!chart.group_labels.empty()` 及 `chart.values.size() >= chart.series_labels.size() * chart.group_labels.size()`。
  - `plot_correlation_matrix`（`lines 240-263`）：未校验 `matrix.values.size() >= matrix.labels.size() * matrix.labels.size()`。
  - `plot_series_chart`（`lines 145-158`）、`plot_drawdown_chart`（`lines 176-190`）：未校验 `series.index.size() == series.values.size()` 即以 `series.values.size()` 作为点数读取 `x.data()`。
  - `plot_frontier_chart`（`lines 267-273`）：未校验 `chart.volatilities.size() == chart.returns.size()`。
  - 同时 `plot_series` 及全部传入 `static_cast<int>(count)` 的位点需守卫元素个数不超过 `std::numeric_limits<int>::max()`。
- **最小向后兼容修复**：
  - 提取 `checked_plot_count` / `checked_grid_dimensions` 内联辅助函数，在 `ImPlot::BeginPlot` 前（或单条子序列渲染前）校验维度非空、无乘法溢出、长度匹配及 `int` 范围；不满足前置条件的畸形输入安全跳过渲染（与同文件 `lines 299-395` 的防御约定一致），并在 ImPlot 无头上下文单测中覆盖全部畸形输入组合。

### `OCR-03`（`P153`）：`plotly_document.cpp` 热力图边界色标未转义引发 `CWE-79` SVG/HTML 属性注入

- **精确位置**：`src/viz/plotly_document.cpp:290-305, 477-487`
- **根因与复现条件**：
  - `interpolate_color(const std::vector<std::pair<double, std::string>>& stops, double t)` 在 `stops.size() == 1`、`clamped <= stops.front().first`（如热力图最小值单元格 `t == 0.0`）或 `clamped >= stops.back().first`（如热力图最大值单元格 `t == 1.0`）时，直接返回未经 `parse_hex_color` 校验或 XML 转义的原始字符串。
  - `render_heatmap_trace` 在 `line 485` 执行 `"\" fill=\"" + color + "\"/>"`，且 `plotly_document::to_html()` 直接将该 SVG 嵌入 HTML 文档。若 `color_stops` 含 `"><script>alert(1)</script>`，生成的 HTML/SVG 将出现未转义脚本标签与属性逃逸。
- **最小向后兼容修复**：
  - 在 `src/viz/plotly_document.cpp:485` 对 `color` 调用 `escape_xml(color)`（与同文件 `lines 387, 439, 513` 保持统一），确保所有属性值中的 `&`、`<`、`>`、`"`、`'` 均被严格实体编码。

---

## 2. Medium 级别契约、并发与工具链问题

### `OCR-04`（`P154`）：归因与组合模块缺失/错型列逃逸第三方 `hmdf::DataFrameError`

- **精确位置**：
  - `src/attribution/fama_french.cpp:435-436`
  - `src/portfolio/positions.cpp:544-573, 624-625`
  - `src/portfolio/round_trips.cpp:458-466, 635`
- **根因与复现条件**：
  - 上述 5 个公开 API 路径直接调用 `frame.get_column<T>(name)` 而未先校验列存在性与实际 `std::type_index`，当调用方传入缺少对应列或列类型不匹配的 `dataframe` 时，会抛出第三方 `hmdf::ColNotFound`（继承自 `hmdf::DataFrameError`，不继承自 `fincore::fincore_error`），破坏 `fincore` 公开错误体系契约。
- **最小向后兼容修复**：
  - `FamaFrenchModel::predict` 改用 `require_double_column(factor_data, factor)`（并校验行数与 `factor_data.get_index()` 对齐）；
  - `compute_style_factor_exposures` 与 `compute_panel_exposures` 使用类型安全的 `double` 列查找辅助函数，对缺失或类型不匹配的列统一抛出 `fincore::input_error`；
  - `gen_round_trip_stats` 与 `agg_all_long_short` 增加 `require_typed_column<bool>` / `require_string_column` / `require_typed_column<timestamp>` 校验，缺失或错型列统一抛出 `fincore::input_error`。

### `OCR-05`（`P155`）：`bokeh_backend` 与 `plotly_backend` 的 `const` 方法共享可变状态数据竞争 UB

- **精确位置**：
  - `include/fincore/viz/bokeh_document.hpp:173`、`src/viz/bokeh_document.cpp:621-634`
  - `include/fincore/viz/plotly_document.hpp:207`、`src/viz/plotly_document.cpp:671-684`
- **根因与复现条件**：
  - `show(...) const` 与 `last_show_status() const` 均为 `const` 成员函数，但内部直接读写非原子的 `mutable std::string_view last_show_status_`（16 字节指针+长度对）。多线程共享同一 `const` 后端实例并发渲染/查询状态时构成 C++ `[intro.races]` 数据竞争未定义行为。
- **最小向后兼容修复**：
  - 将内部成员替换为 `mutable std::atomic<std::uint8_t> last_show_status_code_{0U}`，通过无锁原子 `store(..., std::memory_order_release)` / `load(std::memory_order_acquire)` 映射至静态字符串字面量 `"not_shown"` / `"headless_noop"` / `"displayed"`，保持所有公开签名不变，并新增 8 线程并发读写压力单测。

### `OCR-06`（`P156`）：Python 基准与对拍脚本 `bool` 子类化 `int` 数值校验漏洞

- **精确位置**：
  - `tools/run_paired_benchmarks.py:182, 213, 232, 352, 386, 597, 601, 605, 799`
  - `benchmarks/alpha003_a_stocks/run_benchmark.py:221, 357, 398`
- **根因与复现条件**：
  - Python 中 `isinstance(True, int)` 与 `isinstance(False, (int, float))` 均返回 `True`。当被校验 JSON 负载中的耗时、内存字节数或采样轮次意外写入布尔值时，现有校验器不会报错或降级为缺失值，而是按 `1` 或 `0` 参与加速比和报表聚合。
- **最小向后兼容修复**：
  - 定义显式排除 `bool` 的 `_is_int` 与 `_is_real_number` 校验辅助函数并替换上述全部位点，在 `tools/tests` 中补充布尔值载荷拒绝/降级回归测试。

---

## 3. Low-Medium 级别测试隔离与 CI/CD 治理问题

### `OCR-07`（`P157`）：5 个单元测试套件硬编码临时路径引发并发 `ctest` 竞争

- **精确位置**：
  - `tests/unit/report_renderers_test.cpp:201`
  - `tests/unit/risk_report_serialization_test.cpp:66, 77, 90`
  - `tests/unit/runtime_lifecycle_test.cpp:28, 43`
  - `tests/unit/viz_documents_test.cpp:46`
  - `tests/unit/viz_html_builder_test.cpp:207`
- **最小向后兼容修复**：
  - 为上述临时路径生成逻辑加入进程级唯一标识（PID + 高精度时钟 + 原子递增序号）并在测试结束时通过 RAII / 显式清理移除临时目录，杜绝跨进程与并行 `ctest -j` 冲突。

### `OCR-08`（`P158`）：GitHub Actions CI 工作流超时、供应链锁定与构建门禁补全

- **精确位置**：`.github/workflows/ci.yml:10-71`
- **最小向后兼容修复**：
  - 为 `build-and-test`、`sanitizers`、`windows` 三个 Job 增设 `timeout-minutes: 30`；
  - 将 `actions/checkout` 固定至完整 40 位 Commit SHA 并显式配置 `persist-credentials: false`；
  - 在 `build-and-test` Job 中增补 `-DFINCORE_BUILD_IMPLOT=ON` 编译测试、`python3 -m unittest discover -s tools/tests` 以及 `python3 tools/verify_installed_package.py` 下游安装包消费端契约验证。

---

## 4. 已核实并剔除的假阳性记录

1. `src/optimization/numerics.cpp:144`、`src/risk/evt.cpp:369`、`src/risk/garch_bfgs_internal.hpp:238`：`objective_of` 已将所有非有限目标函数输出转换为 `+infinity`，Nelder-Mead 排序数组不含 `NaN`。
2. `src/simulation/bootstrap.cpp:181, 186, 443`、`src/portfolio/positions.cpp:322-330`、`src/risk/walk_forward.cpp:53`：调用排序/选择算法前均已完成有限值/非 `NaN` 过滤。
3. `benchmarks/alpha003_a_stocks/measurement.py:266`：`subprocess.Popen` 明确使用列表参数且 `shell=False`。
4. `src/runtime/runtime.cpp:475`：`analysis_session::run` 在 `close()` 后抛出 `std::runtime_error` 属于 `tests/unit/runtime_test.cpp:397-399` 显式锁定的公开契约。
