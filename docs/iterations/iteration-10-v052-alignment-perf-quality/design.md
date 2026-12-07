# 迭代 10：源码级诊断、架构设计与阶段拆解（`P126–P139`）

**版本：** R1，2026-12-06。  
关联：[总览](README.md)、[需求](requirements.md)、[验收](acceptance.md)。

---

## 1. 上游 `fincore`（Iterations 50–53 → `v0.5.2`）变更对 `fincore_cpp` 的全量映射审计

我们对 `fincore` 自 `3e9ef20` 至 `3a47321`（`v0.5.2`）的全部 44 项提交与 `fincore_cpp`（`8a1174f`）源码进行了逐文件交叉审计，明确区分**必须移植的真实缺陷（`PORT_DEFECT`）**、**必须升级的原生算法热点（`PORT_PERF`）**、**C++ 已天然满足项（`ALREADY_SAFE`）**与**纯 Python 生态专属项（`PYTHON_ONLY_NON_PORT`）**：

### 1.1 正确性、契约与安全加固映射表（对应 `fincore` Iterations 50 & 51）

| 上游编号 | 上游变更摘要 | `fincore_cpp` 源码核查定位与现状 | 处置分类 | 归属阶段 |
|---|---|---|---|---|
| `BUG-01` / `PERF53-01` | Pandas 3.x `StringDtype` 与 `CategoricalDtype` 流式指纹支持 | C++ `src/factor/analysis.cpp` (`fingerprint_sink`) 直接编码原生 `std::string` 与 `int64_t`，无 Pandas dtype 分派回退问题 | `ALREADY_SAFE` | — |
| `BUG-02` | 组合因子换手率遗漏、UTC 亚秒 CSV 导出 | `src/factor/research.cpp:L1044` 对每个组合因子调用完整 `evaluate_factor_research` 已保留 `turnover`；需在 `P126` 核对多因子面板汇总导出与时间精度边界 | `VERIFY_ORACLE` | `P126` |
| `BUG-03` / `BUG-04` / `SEC-04` | Python `mypy`/`ruff`、`pyproject.toml` 打包隔离、GitHub Actions 权限 | 纯 Python 类型/打包配置；C++ 对应项为 CMake 告警门禁、根目录 `cmake-i8-*.txt` 清理与 CI 工作流权限核查 | `ADAPT_CPP_INFRA` | `P138` |
| `SEC-01` / `BUG-05` | 数据源 API Key 脱敏、`validate_dates` 校验 | `src/data/providers.cpp` 为抽象 `data_provider` 基类，但 `fetch_multiple` (`L137`) 直接将 `error.what()` 存入 `batch_fetch_error::errors()`；需增加 URL 查询串敏感凭证（`apikey=`/`token=`/`key=`）脱敏过滤器，并核验 `contracts.cpp` 中 `RequestPolicy` `NaN`/`Inf` 拦截（`OCR51-09`） | `PORT_DEFECT` | `P129` |
| `SEC-02` | HTML 单元格/元数据转义与内联 `<script>`/`<style>` 闭合序列防护 | `src/report/html.cpp` 虽有 `escape_html`，但 `L662` 直接拼接 `"<script>\n" + std::string(detail::echarts_asset()) + "\n</script>\n"` 且 `style_sheet` 未统一经过内联标签闭合防护辅助函数 | `PORT_DEFECT` | `P130` |
| `SEC-03` + `OCR51-03` | XLSX 31 字符工作表名去重冲突与公式注入防护（CWE-1236） | **高危命中**：1) `src/report/xlsx.cpp:L225-L229` 中当 `sheet.name` 已满 31 字节且重名时，`sanitize_sheet_name(sheet.name + "_2")` 再次 `resize(31)` 变回原名，触发 **`while (!used_names.insert(candidate).second)` 死循环**，且按字节 `resize(31)` 可能截断 UTF-8 多字节字符；2) `text_cell` 未对 `=`、`+`、`-`、`@`、`\t`、`\r` 开头文本做 `'` 公式中和 | `PORT_DEFECT` | `P130` |
| `BUG-06` + `OCR51-10` | `round_trips` 零成交量污染 FIFO 队列、`add_closing_transactions` 无 `cash` 列报错 | **高危命中**：1) `src/portfolio/round_trips.cpp:L189-L195` 当 `block.amount == 0.0` 且 `lots.empty()` 时推入 `{signed_price=0.0, quantity=0.0}` 幽灵批次，篡改后续空头交易 `first_open_datetime`；2) `add_closing_transactions` (`L459`) 强行调用 `require_double_column(positions, cash_column)` 导致无 `cash` 持仓表抛异常 | `PORT_DEFECT` | `P128` |
| `BUG-07` | `MonteCarlo` 种子转发、`bootstrap` 零波动负均值返回 `+inf` | **命中**：`src/simulation/bootstrap.cpp:L257-L260` `checked_ratio` 在 `standard_deviation == 0.0 && mean < 0.0` 时硬编码返回 `+infinity` 而非 `-infinity`（`std::copysign(infinity, mean)`） | `PORT_DEFECT` | `P129` |
| `BUG-08` | `gev_fit` 未过滤 `±inf`、GARCH `conditional_var`/`es` 未前置校验 `alpha` | **双处命中**：1) `src/risk/evt.cpp:L561` `gev_fit` 仅过滤 `!std::isnan(value)`，放行 `±inf` 进入极值分块；2) `src/risk/garch.cpp:L456-L490` `conditional_var` 与 `conditional_es` 未前置校验 `alpha in (0, 1)`，先白跑 8,000–10,000 步优化才返回 `NaN` | `PORT_DEFECT` | `P129` |
| `BUG-09` | `FamaFrenchModel::fit` 未扣除 `risk_free_rate`、`calculate_idiosyncratic_risk` 仅拟合第 0 个资产且方差相减抵消 | **完全命中**：1) `src/attribution/fama_french.cpp:L259-L278` `FamaFrenchModel::fit` 直接回归原始 `returns` 而未扣除 `risk_free_rate_`，导致 `risk_free_rate_ != 0` 时 `alpha` 偏置且 `attribution_decomposition` 的 `unexplained` 系统性偏离；2) `calculate_idiosyncratic_risk` (`L143-L162`) 在 `!market_beta.has_value()` 时仅对 `assets.front()` 拟合 beta 并强行套用于全部资产，且用 `total_variance - beta^2 * market_variance` 在零残差样本上发生浮点相减抵消 | `PORT_DEFECT` | `P127` |
| `BUG-10` | `positions` 各函数无 `cash` 列兼容与组合报告输入对齐校验 | **命中**：`src/portfolio/positions.cpp` 中 `gross_lev` (`L206`)、`get_max_median_position_concentration` (`L162`)、`get_sector_exposures` (`L424`) 及 `src/report/portfolio.cpp` 中 `align_positions` (`L125`) 均强行要求存在 `"cash"` 列，未按可选 `cash`（缺失视为 0）处理 | `PORT_DEFECT` | `P128` |
| `OCR51-01` | `BrinsonAttribution::calculate` 方法契约与空列保护 | **命中**：`src/attribution/brinson.cpp:L239-L275` 虽然校验了 `method == "brinson" \|\| method == "brinson_hood"`，但后续完全忽略 `method` 参数，且 `checked_sector_names` (`L42`) 在循环内逐次重建 `std::unordered_set`（$O(S^2)$） | `PORT_DEFECT` | `P127` |
| `OCR51-02` / `OCR51-08` | Python `object` 数组指针哈希、`Matplotlib` 图表句柄关闭 | C++ `runtime_value_digest` 按值逐元素哈希，无指针地址泄漏；C++ 无 Matplotlib 渲染器 | `PYTHON_ONLY_NON_PORT` | — |
| `OCR51-04` | `optimize_portfolio` 行业空集下界静默丢弃与参数边界漏检 | **命中**：`src/optimization/objectives.cpp:L48-L50` 在 `bounds.indices.empty()` 时直接 `continue`，若 `sector.lower > 0.0` 会静默丢弃不可行约束；同时缺少 `sector.lower <= sector.upper` 及 `*config.target_volatility >= 0.0` 校验 | `PORT_DEFECT` | `P129` |
| `OCR51-05` | `geometric_brownian_motion` 未拦截 `initial_value <= 0` 与 `volatility < 0` | **命中**：`src/simulation/paths.cpp:L51-L68` `validate_model_inputs` 仅检查 `std::isfinite`，放行了 `initial_value <= 0.0` 和负波动率 `annualized_volatility < 0.0` | `PORT_DEFECT` | `P129` |
| `OCR51-06` | `style.cpp` 元数据对齐与漂移矩阵化 | C++ `style.cpp` 已做有限值校验，但 `calculate_style_tilts_impl` 存在 $O(T \cdot N \cdot W)$ 重复累乘与样本标准差重算，归入 `P134` 性能加速 | `PORT_PERF` | `P134` |
| `OCR51-07` | `performance/inference.cpp` 与 `twr` 漏检 `±inf` | **双处命中**：1) `src/performance/inference.cpp:L16` `clean_values` 仅检查 `!std::isnan` 而漏检 `±inf`，且未校验 `risk_free` 与 `z` 有限性；2) `src/performance/returns.cpp:L17` `twr` 在序列同时含 `-1.0` 与 `±inf` 时产生 `0.0 * inf = NaN` | `PORT_DEFECT` | `P129` |
| `OCR51-09` | `RequestPolicy` 与 `CapacityConfig` 浮点 `NaN`/`Inf` 校验绕过 | 需统一审查 `src/data/contracts.cpp` 与 `src/portfolio/capacity.cpp` 中所有配置结构体的 `NaN <= 0` 为 `false` 比较陷阱，统一改为 `!(std::isfinite(x) && x > 0.0)` | `PORT_DEFECT` | `P129` |

---

## 2. `fincore_cpp` 原生性能瓶颈源码级剖析与 C++23 架构方案（对应 `fincore` Iterations 52 & 53）

### 2.1 瓶颈一：`src/metrics/rolling.cpp` 与 `src/rolling_engine.cpp` 的逐窗口 `DataFrame` 堆分配与 $O(N \cdot W)$ 重扫（`P131`）
- **源码现状**：
  - `src/metrics/rolling.cpp:L25-L96` 中，`endpoint_output`、`full_index_output` 与 `paired_endpoint_output` 在每一个窗口起点 `start` 调用 `materialize_complete_window`，执行 `make_series`（分配 `std::vector<timestamp>(W)` + `std::vector<double>(W)` 并装载进 `hmdf::StdDataFrame`）。对 `N=2,520, W=252` 的单次 `roll_up_down_capture` 调用，竟触发 **`4,538` 次完整 `StdDataFrame` 构造/析构与 `9,076` 次 `std::vector` 堆分配**，且每个窗口重复做 $O(W)$ 扫描！
  - `src/rolling_engine.cpp:L198-L250` 虽已使用 `subspan`，但每个指标各自独立循环且窗口内仍为 $O(W)$ 线性扫描，`beta` 每次还重新调用 `align_on_common_index`。
- **C++23 优化架构**：
  1. **彻底移除 `materialize_complete_window`**：提取全套零分配 `std::span<const double>` 底层算子核，返回前仅做**单次**输出 `make_series` 构造。
  2. **分块锚点中心化双向扫描（Block-Anchored van Herk / Gil–Werman Two-Way Scan）**：将序列按块长 $W$ 切分，每块以块首首个有限值为中心化锚点 $c_b$，构建块内前缀与跨块后缀的 `(count, sum_shifted, sum_sq_shifted)` 结构体；任意长 $W$ 滑窗仅合并后缀与前缀两段（通过平行轴定理精确合并两组中心化二阶矩，**零减法消减、严格 $O(N)$ 时间复杂度、对任意窗口大小 $W$ 均无精度漂移**）。
  3. **复合收益与捕获率 $O(N)$ 核**：对 `roll_up_capture` / `roll_down_capture` / `roll_up_down_capture` 采用条件掩码下的 `std::log1p` 双向分块和 + `std::expm1`，并用双向 `min_return <= -1.0` 计数自动触发该窗口精确乘积回退。
  4. **最大回撤滑窗 $O(N)$ 核**：对累积净值序列结合单调双端队列（Monotonic Deque）或分块前缀极值扫描，将 `roll_max_drawdown` 与 `rolling_engine` 的 `max_drawdown` 从 $O(N \cdot W)$ 降至 $O(N)$，并在 `rolling_engine::compute` 中实现单次索引对齐与多指标共享扫描。

### 2.2 瓶颈二：`perf_stats_bootstrap`、`simulation::bootstrap` 与 `drawdown` 冗余构造（`P132`）
- **源码现状**：
  - `src/metrics/perf_stats.cpp:L43-L94`：每次重抽样对 13 个指标逐一调用 `bootstrap_statistic`，**内部每次都新建一个 `StdDataFrame`（1,000 次重抽样 = `13,000` 个 `StdDataFrame` + `26,000` 个 `std::vector` 堆分配 + `2,000` 次全数组 `std::sort`）**！
  - `src/simulation/bootstrap.cpp:L388-L416`：`bootstrap_summary` 对 4 个统计量独立运行 4 遍 `bootstrap_distribution`；当传入固定 `seed` 时，4 遍 `std::mt19937_64{*seed}` 生成的随机下标序列完全相同，白白多做了 3 倍随机数生成与数组收集，且 `median` 使用完整 `std::sort` 而非 `std::nth_element`。
  - `src/metrics/drawdown.cpp:L180-L194, L304-L375`：`max_drawdown` 标量函数内部竟先调用 `drawdown_series` 分配整张 `StdDataFrame`；`business_days_inclusive` 逐天循环计数（$O(D)$）而非 $O(1)$ 整周算术。
- **C++23 优化架构**：
  1. **13 指标单遍融合 Bootstrap 核（Fused Span Kernel）**：在单次遍历 `std::span<const double> resampled` 中同步累加一至四阶中心矩（Welford/Terriberry）、累积净值、最大回撤、下行平方和（Sortino）、正负收益和（Omega）及对数净值时间回归项（Stability），再用单块复用工作区调用 `std::nth_element` 一次性提取 5%（VaR）与 95%（Tail Ratio）分位，**实现循环内零堆内存分配**。
  2. **`simulation::bootstrap_summary` 同种子单遍融合**：当 `seed.has_value()` 时，单遍生成抽样序列同步计算 `mean`、`std`、`sharpe`、`sortino` 四组统计量（与原 4 遍独立调用保持 **100% 逐位相等**）。
  3. **`drawdown` 零分配化**：`max_drawdown` 直接扫描 `span`；`business_days_inclusive` 改为 $O(1)$ 整周 `5 * (days / 7)` 加余数查表；`top_drawdown_indices` 用平铺布尔活跃掩码替代循环内 `std::vector<std::size_t> next` 重分配。

### 2.3 瓶颈三：因子分析 SoA 内部布局、PIT 物化与研究评估冗余拷贝（`P133`）
- **源码现状**：
  - `src/factor/pit.cpp:L61-L97`：`materialize_pit_factor` 对每个 `date` 从头遍历全量 `observations` 并构建 `std::map<std::string, const pit_observation*>`，复杂度高达 $O(|D| \cdot |O| \log |A|)$。
  - `src/factor/analysis.cpp:L540-L585`：`by_group=true` 时，为每个行业新建 `prepared_factor_data` 深拷贝 `factor_row`（含 `std::string asset`, `std::string group`, `std::vector<double> forward_returns`），重复调用 `factor_information_coefficient(group_data, false)`（其实 `L502` 已算出全量 `grouped_information`，而单行业内 `group_neutral` 与非中性秩相关完全等价！），且对每个 `(lag, quantile)` 单独调用 `quantile_turnover`。
  - `src/factor/research.cpp`：
    1) **`L560 vs L570` 真实代码顺序缺陷**：`assemble_research` 先执行 `for (...) result.labels.push_back(...)` 填满百万行，**直到 `L570` 循环结束后才调用 `result.labels.reserve(label_row_count)`**，导致多次大数组倍增重分配！
    2) `canonical_period_label` (`L354`) 每个周期重复构建 `std::set<timestamp>` 并对有序 `prices.get_index()` 执行线性 `std::find`；
    3) `blend_combination` (`L952`) 与 `research_factor_correlations` (`L1256`) 构建嵌套红黑树 `std::map<timestamp, std::map<std::string, double>>`。
- **C++23 优化架构**：
  1. **PIT 因果物化 $O(|O| \log |O| + |A| \cdot |D|)$ 算法**：将 `asset` 字典化为连续 `uint32_t`，为每条观测预计算因果生效时间 `ready_at = std::max(known_at, effective_from)`，按 `(asset_id, ready_at, effective_from, known_at, as_of)` 单次排序去重；对每个资产维护单调递增前沿记录表（Prefix Pareto Frontier），在有序 `evaluation_dates` 上用双指针游标线性推进输出。
  2. **内部紧凑 SoA 面板视图（`detail::compact_factor_panel`）**：内部将 `prepared_factor_data` 一次性投影为平铺列存（`dates[]`, `asset_ids[]`, `group_ids[]`, `quantiles[]`, `factors[]`, 以及按周期连续存储的 `forward_returns[H * N]`），`by_group=true` 直接复用 `grouped_information` 切片、共享组索引偏移并调用批量 `quantile_turnover_many` 与 `factor_rank_autocorrelation_many`。
  3. **`research.cpp` 全面去红黑树化**：修复 `assemble_research` 的 `reserve` 顺序；`canonical_period_labels` 预建一次有序去重交易日向量并用 `std::lower_bound` 定位；`blend_combination` 与 `research_factor_correlations` 改为基于整数 `(date_id, asset_id)` 紧凑行视图做横截面内积。

### 2.4 瓶颈四：往返交易、持仓集中度与风格/多因子归因矩阵化（`P134`）
- **源码现状**：
  - `src/portfolio/round_trips.cpp:L124-L238`：`consolidated_blocks` 拷贝全量 `raw_transaction`（含 `std::string symbol`）再做 `std::stable_sort`，并用 `std::deque<queued_lot>` 逐笔出入队。
  - `src/portfolio/positions.cpp:L160-L198, L459, L604`：`get_max_median_position_concentration` 在行循环内每行分配两个 `std::vector<double>` 并执行完整 `std::ranges::sort`；`compute_style_factor_exposures` 与 `compute_volume_exposures` 在内层循环按字符串名反复查找列 `positions.get_column<double>(asset.c_str())`。
  - `src/attribution/style.cpp:L614-L662`：`calculate_style_tilts_impl` 每个交易日对每个资产重算 `compounded_return`（$O(W)$）和 `sample_standard_deviation`（$O(60)$），复杂度 $O(T \cdot N \cdot W)$。
  - `src/attribution/fama_french.cpp:L318-L335`：`get_factor_exposures` 每行调用 `slice_frame` 构造两张子 `DataFrame` 并重跑完整回归（$O(T \cdot W \cdot K^2)$）。
- **C++23 优化架构**：
  1. `round_trips` 改为对下标 `std::vector<std::size_t>` 排序 + 连续 `std::vector<queued_lot>` 游标头指针推进；
  2. `positions` 列指针（`std::span<const double>`）全部外提至行循环之外，行内中位数改用复用缓冲 + `std::nth_element`；
  3. `calculate_style_tilts_impl` 采用按资产预计算的双向分块 `log1p` 动量与 60 日方差扫描 + 复用排序工作区，复杂度降至 $O(T \cdot N \log N)$；
  4. `FamaFrenchModel::get_factor_exposures` 采用增量滑窗正规方程（滑动更新 $K+1 \le 6$ 维对称矩阵 $X^T X$ 与向量 $X^T y$，配合 Cholesky / 列主元消元），零子表分配且复杂度降至 $O(T \cdot K^3)$。

### 2.5 瓶颈五：GARCH 零分配似然闭包、EVT 单次拟合复用与有效前沿热启动（`P135`）
- **源码现状**：
  - `src/risk/garch.cpp:L106-L195, L303-L329`：`fit_garch11`、`fit_egarch`、`fit_gjr_garch` 在 Nelder-Mead 目标闭包内每次评估都重新分配 `eps` 与 `variances` 向量并重算样本均值/方差（单次拟合触发 10,000–30,000 次 `std::vector` 堆分配！）。
  - `src/risk/evt.cpp:L750-L796`：`evt_cvar` 拟合一次 `gpd_fit` 后又调用 `evt_var` 再拟合一次 `gpd_fit`；`extreme_risk` 更是连续调用 `gev_fit`/`gpd_fit`、`evt_var`、`evt_cvar`，**同一组参数重复执行 3 次完整极大似然优化**！
- **C++23 优化架构**：
  1. **GARCH 融合单标量递推**：在优化循环外一次性计算样本均值 `mean`、样本方差 `var0` 及（针对 GJR/EGARCH 的）平方冲击序列 `eps_sq`；似然评估直接使用单个 `double sigma2 = var0` 寄存器变量在线递推累加对数似然，**优化循环内堆内存分配降至严格 0 次**，收敛后再物化一次 `conditional_variances` 与 `residuals`；
  2. **EVT 拟合与分位计算解耦**：提取内部纯函数 `gev_var_from_params` / `gev_cvar_from_params` / `gpd_var_from_params` / `gpd_cvar_from_params`，使 `evt_cvar` 与 `extreme_risk` 仅执行 **1 次** MLE 拟合（立得 **3×** 加速）；
  3. **`portfolio/report` 与 `optimization/frontier` 协同优化**：`build_portfolio_report` 复用单遍计算的累计收益、回撤与对齐基准序列，消除与基准的重复 `align_on_common_index`。

### 2.6 瓶颈六：流式 `semantic_digest` 与无 `locale` HTML/CSV 数值格式化（`P136`）
- **源码现状**：
  - `src/report/models.cpp:L318-L323`：`report_document::semantic_digest()` 先拼接完整 `semantic_payload()` 大字符串再拷贝进 `"fincore.report_document.semantic_digest:v1\0" + payload` 二次分配后算 SHA-256。
  - `src/report/html.cpp:L364-L373`：`format_fixed` 与 `format_significant` 在**每个表格数字单元格**构造 `std::ostringstream`（触发全局 `std::locale` 原子引用计数与动态字符串分配）。
- **C++23 优化架构**：
  1. 为 `detail::json_writer` 增加泛型字节接收器重载（支持 `std::string` 缓冲与 `fingerprint_sink` / `sha256_hasher` 流式写入双后端），使 `semantic_digest()` 零大字符串分配直出逐位一致的 SHA-256；
  2. 将 `html.cpp` 中的 `format_fixed` / `format_significant` / `format_count` 全部替换为栈缓冲 `std::to_chars` / 无 locale 格式化，并为 `render_html` 输出缓冲预估容量 `reserve`。

---

## 3. C++23 代码质量与模块化重构方案（主线 C：`P137–P139`）

1. **巨型编译单元（Mega-TU）按子域拆分（`P137`）**：
   - `src/runtime/operations_factor.cpp`（`150.5 KB`）拆分为：`operations_factor_prep.cpp`、`operations_factor_analysis.cpp`、`operations_factor_research.cpp`、`operations_attribution.cpp`；
   - `src/runtime/operations_portfolio.cpp`（`98.3 KB`）拆分为：`operations_portfolio.cpp`、`operations_risk_opt.cpp`、`operations_simulation.cpp`；
   - `src/runtime/operations_metrics.cpp`（`72.9 KB`）拆分为：`operations_metrics_scalar.cpp`、`operations_metrics_rolling.cpp`、`operations_performance.cpp`；
   - `src/factor/performance.cpp`（`91.6 KB`）拆分为：`performance_ic.cpp`、`performance_returns.cpp`、`performance_turnover.cpp`。
2. **共享底层原语收敛与兼容别名清理（`P137–P138`）**：
   - 在 `include/fincore/detail/` 下统一沉淀：`column_checks.hpp`（列名非空/无嵌入 NUL/类型提取）、`moments.hpp`（Welford 单遍中心矩与分块锚点双向扫描原语）、`quantiles.hpp`（基于 `nth_element` 的 $O(N)$ 线性插值分位数）、`calendar_math.hpp`（UTC 日地板除与 $O(1)$ 工作日计数）；
   - 将仅含 `static_assert` 的空壳编译单元 `src/attribution/fama_french_patch.cpp` 内联收敛至头文件编译期断言，减少无效编译目标开销。
3. **编译器告警清零、Sanitizer 与基准收口（`P138–P139`）**：
   - 新增 `cmake/fincore_warnings.cmake`（默认对仓库自有目标启用严格告警，第三方 `DataFrame`/`implot` 保持 `SYSTEM` 头文件隔离）；
   - 清理仓库根目录遗留的 `cmake-i8-*.txt` 临时文件并更新 `.gitignore`；
   - 新增全领域 C++ vs. `fincore v0.5.2` 配对基准套件（覆盖因子分析、多因子研究、组合报告、滑窗套件、Bootstrap、往返交易、归因套件、GARCH/EVT、有效前沿及 Alpha003）。

---

## 4. 阶段清单与依赖关系（`P126–P139`）

沿用仓库既有 Phase 连续编号（接续 Iteration 9 的 `P125`），共划分为 14 个原子阶段，初始状态均为 `NOT_RUN`：

| Phase | 所属主线 | 涉及核心模块 / 文件 | 交付内容与可测产物 | 前置依赖 | 状态 |
|---|---|---|---|---|---|
| `P126` | 主线 A | `include/fincore/version.hpp`, `tools/replay_oracle_baseline.py`, `tools/oracles/` | 上游 Python Oracle 基线从 `3e9ef20` 升级至 `3a47321` (`v0.5.2`)；跑通差异盘点快照，锁定待修复用例清单 | 无 | `NOT_RUN` |
| `P127` | 主线 A | `src/attribution/fama_french.cpp`, `src/attribution/brinson.cpp` | 修复 `FamaFrenchModel::fit` 漏扣 `risk_free_rate_`、`calculate_idiosyncratic_risk` 逐资产独立残差波动率（`BUG-09`），对齐 `BrinsonAttribution::calculate` 方法契约并消除 `checked_sector_names` $O(S^2)$ 集合重建（`OCR51-01`） | `P126` | `NOT_RUN` |
| `P128` | 主线 A | `src/portfolio/round_trips.cpp`, `src/portfolio/positions.cpp`, `src/report/portfolio.cpp` | 修复 `fifo_round_trips` 零成交量幽灵批次污染（`BUG-06`），打通 `add_closing_transactions`、`gross_lev`、`get_max_median_position_concentration`、`get_sector_exposures` 与 `align_positions` 的可选 `cash` 列支持（`BUG-06`/`BUG-10`） | `P126` | `NOT_RUN` |
| `P129` | 主线 A | `src/simulation/{bootstrap,paths}.cpp`, `src/risk/{evt,garch}.cpp`, `src/optimization/objectives.cpp`, `src/performance/{inference,returns}.cpp`, `src/data/{providers,contracts}.cpp`, `src/portfolio/capacity.cpp` | 修复 Bootstrap 零波动负均值符号（`BUG-07`）、GBM 参数正定边界（`OCR51-05`）、`gev_fit` `±inf` 过滤与 GARCH `alpha` 前置校验（`BUG-08`）、行业空集下界不可行拦截（`OCR51-04`）、`inference`/`twr` 非有限值保护（`OCR51-07`）、配置结构体 `NaN` 拦截（`OCR51-09`）与 Provider 异常 URL 凭证脱敏（`SEC-01`） | `P126` | `NOT_RUN` |
| `P130` | 主线 A | `src/report/xlsx.cpp`, `src/report/html.cpp` | 修复 XLSX 31 字节同前缀工作表名死循环与 UTF-8 截断（`SEC-03`）、新增电子表格公式注入单引号中和（`OCR51-03`）及 HTML 内联 `<script>`/`<style>` 闭合序列安全转义（`SEC-02`） | `P126` | `NOT_RUN` |
| `P131` | 主线 B | `src/metrics/rolling.cpp`, `src/rolling_engine.cpp`, `include/fincore/detail/` | 移除 `materialize_complete_window` 逐窗口 `DataFrame` 分配；实现分块锚点中心化双向扫描 $O(N)$ 滑窗核（Sharpe/Vol/Sortino/Capture/Alpha/Beta/MaxDD）与 `rolling_engine` 单次对齐融合计算 | `P126` | `NOT_RUN` |
| `P132` | 主线 B | `src/metrics/perf_stats.cpp`, `src/simulation/bootstrap.cpp`, `src/metrics/drawdown.cpp`, `src/metrics/returns.cpp` | 消除 `perf_stats_bootstrap` 13,000 次临时 `DataFrame` 构造并实现 13 指标单遍融合 `span` 核；实现固定 `seed` 下 `simulation::bootstrap_summary` 单遍四指标融合抽样；实现 `max_drawdown` 零分配扫描与 $O(1)$ 工作日计数 | `P129` | `NOT_RUN` |
| `P133` | 主线 B | `src/factor/{pit,analysis,research,performance}.cpp` | 重构 `materialize_pit_factor` 为 $O(|O| \log |O| + |A| \cdot |D|)$ 游标算法；引入内部紧凑 SoA 面板视图并复用 `by_group` 分组 IC/批量换手率；修复 `assemble_research` 的 `labels.reserve` 顺序并消除研究相关性/组合中的嵌套 `std::map` | `P126` | `NOT_RUN` |
| `P134` | 主线 B | `src/portfolio/{round_trips,positions}.cpp`, `src/attribution/{style,fama_french}.cpp` | `round_trips` 下标排序 + 连续游标队列；`positions` 列视图外提 + `nth_element` 集中度；`calculate_style_tilts` $O(T \cdot N \log N)$ 增量扫描；`FamaFrenchModel::get_factor_exposures` 增量滑窗正规方程 | `P127`, `P128` | `NOT_RUN` |
| `P135` | 主线 B | `src/risk/{garch,evt}.cpp`, `src/report/portfolio.cpp`, `src/optimization/frontier.cpp` | GARCH/EGARCH/GJR-GARCH 零堆分配单遍对数似然递推；消除 `evt_cvar`/`extreme_risk` 重复 2–3 次 MLE 拟合；`build_portfolio_report` 共享序列与单次基准对齐 | `P128`, `P129`, `P131`, `P132` | `NOT_RUN` |
| `P136` | 主线 B | `src/report/{models,html}.cpp`, `include/fincore/detail/json.hpp` | `report_document::semantic_digest()` 流式直算 SHA-256（零全量 JSON 字符串分配，100% 摘要位级一致）；`render_html` 替换 `std::ostringstream` 为栈缓冲无 locale 数值直出 | `P130` | `NOT_RUN` |
| `P137` | 主线 C | `src/runtime/operations_*.cpp`, `src/factor/performance*.cpp`, `include/fincore/detail/`, `CMakeLists.txt` | 拆分 4 个 `70 KB–150 KB` 巨型 `.cpp` 编译单元；提取 `detail/` 共享校验/分位数/统计头消除重复实现；清理空壳 `fama_french_patch.cpp` | `P131–P136` | `NOT_RUN` |
| `P138` | 主线 C | `cmake/fincore_warnings.cmake`, `CMakeLists.txt`, `.gitignore`, `tests/` | 开启严格编译告警（`-Wall -Wextra -Wconversion -Wshadow` / `/W4`）并清零全部告警；清理根目录遗留 `cmake-i8-*.txt` 临时文件；全套 Release + ASan + UBSan 门禁验证 | `P137` | `NOT_RUN` |
| `P139` | 主线 C | `benchmarks/`, `tools/run_paired_benchmarks.py`, `docs/iterations/iteration-10-v052-alignment-perf-quality/` | 建立覆盖全 7 大子域 + Alpha003（500/全量）的 C++ vs `fincore v0.5.2` 同核配对基准套件，完成双向加速比、内存峰值、全量 CTest、安装消费者验证与正式收尾报告 | `P138` | `NOT_RUN` |

### 依赖拓扑说明

```mermaid
graph TD
    P126["P126: Oracle 升级至 v0.5.2 (3a47321)"]
    P127["P127: Fama-French & Brinson 修复"]
    P128["P128: Round-Trips & 可选 Cash 修复"]
    P129["P129: Sim / Risk / Opt / Inference 边界加固"]
    P130["P130: XLSX 防死锁/防注入 & HTML 转义"]
    P131["P131: Rolling O(N) 双向分块扫描核"]
    P132["P132: Fused Bootstrap & Drawdown 零分配"]
    P133["P133: Factor SoA / PIT 游标 / Research 优化"]
    P134["P134: Round-Trips 游标 & 风格/暴露增量核"]
    P135["P135: GARCH 零分配闭包 & EVT 拟合复用"]
    P136["P136: 流式 semantic_digest & 无 locale HTML"]
    P137["P137: 巨型编译单元拆分 & detail 公共头收敛"]
    P138["P138: 编译零告警 / Sanitizer / 仓库卫生"]
    P139["P139: 全领域 vs fincore v0.5.2 配对基准与收尾"]

    P126 --> P127
    P126 --> P128
    P126 --> P129
    P126 --> P130
    P126 --> P131
    P126 --> P133
    P129 --> P132
    P127 --> P134
    P128 --> P134
    P128 --> P135
    P129 --> P135
    P131 --> P135
    P132 --> P135
    P130 --> P136
    P131 --> P137
    P132 --> P137
    P133 --> P137
    P134 --> P137
    P135 --> P137
    P136 --> P137
    P137 --> P138
    P138 --> P139
```
