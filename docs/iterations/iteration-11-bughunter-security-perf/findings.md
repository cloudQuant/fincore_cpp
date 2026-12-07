# 迭代 11：全仓 BugHunter、安全审计与性能优化详细清单

关联：[总览 (`README.md`)](README.md)、[验收与阶段台账 (`acceptance.md`)](acceptance.md)。

---

## 一、防御性安全审计发现（`security-audit-skill`）

### `SEC-11-01`（High / `CWE-116`）：`detail::append_json_string` 放行过长 UTF-8 编码与 UTF-16 代理码位
- **源码位置**：`include/fincore/detail/json.hpp:223-253`
- **证据与机理**：`append_json_string` 解码多字节 UTF-8 时仅检查前导位模式与后续字节 `(continuation & 0xC0) == 0x80`，未拒绝 2 字节过长编码（`code_point < 0x80`，如 `\xC0\xA2` 解码为双引号码位 `\u0022`）、3 字节过长编码（`code_point < 0x800`）、4 字节过长编码（`code_point < 0x10000`）以及 UTF-8 编码的代理项码位（`0xD800..0xDFFF`，会直接输出孤立的非法 JSON `\ud800`）。
- **修复方案（`P140`）**：严格按 RFC 3629 校验首字节范围（`0xC2..0xF4`）、最短编码下界、非代理区（`< 0xD800` 或 `> 0xDFFF`）与上界 `<= 0x10FFFF`，任一违例立即抛出 `input_error{"report text must be valid UTF-8"}`。

### `SEC-11-02`（High / `CWE-674`、`CWE-20`）：`factor/serialization.cpp` 与 `runtime/serialization.cpp` 无界 JSON 递归栈溢出与非法控制字符/孤立低代理项放行
- **源码位置**：`src/factor/serialization.cpp:251-415, 502-532, 639-692`；`src/runtime/serialization.cpp:299-336`
- **证据与机理**：
  1. `factor::json_parser` 的 `parse_value`/`parse_array`/`parse_object` 完全没有递归深度限制，深层嵌套的 `[` 或 `{` 输入即可触发进程栈溢出崩溃；序列化侧 `to_json_string`、`canonical_factor_value` 与 `runtime::append_json` 同样缺少深度保护。
  2. `factor::json_parser::parse_string` 未拒绝字符串字面量中未转义的原始控制字符（`< 0x20`，违反 RFC 8259 §7），且对孤立低代理项 `\uDC00..\uDFFF` 未报错而是直接编码为非法三字节 WTF-8 序列，亦未校验原始多字节 UTF-8 合法性。
- **修复方案（`P140`）**：统一施加 `maximum_depth = 128U` 嵌套上限；拒绝未转义 `< 0x20` 控制字符与孤立低代理项 `\uDC00..\uDFFF`，并在字符串解析收尾执行严格 UTF-8 校验。

### `SEC-11-03`（Medium / `CWE-1236`）：`xlsx.cpp` 前导换行/空白符与管道符绕过电子表格公式防注入
- **源码位置**：`src/report/xlsx.cpp:28-50`
- **证据与机理**：`sanitize_excel_text` 仅检查首字符 `=+-@\t\r` 或连续 ASCII 空格 `' '` 后的 `=+-@`。若单元格文本以 `'\n'`、`'|'`（管道触发符）或制表符/换行混合前导空白加运算符开头，不会跳过全部控制空白或拦截 `'|'`，导致公式防注入存在绕过盲区。
- **修复方案（`P141`）**：将 `'\n'`、`'\v'`、`'\f'`、`'|'` 纳入首字符触发集，并在扫描首个非空白字符时覆盖全部 ASCII 空白（`' '`、`'\t'`、`'\n'`、`'\r'`、`'\v'`、`'\f'`）且拦截 `=+-@|`。

### `SEC-11-04`（Medium / `CWE-190`、`CWE-116`）：ZIP 归档 16/32 位整数截断损坏与 PDF 过长 UTF-8 放行
- **源码位置**：`src/report/xlsx.cpp:238-288`；`src/report/pdf.cpp:47-100`
- **证据与机理**：
  1. `build_zip` 直接执行 `static_cast<uint16_t>(entries.size())`、`static_cast<uint16_t>(entry.first.size())` 与 `static_cast<uint32_t>(entry.second.size())` / `output.size()`，超界时静默回绕生成损坏的 ZIP 中央目录。
  2. `pdf.cpp` 的 `encode_text` 未拒绝 2/3/4 字节过长 UTF-8 与代理项码位（例如 3 字节过长序列解码出 `0xA0..0xFF` 会直接写入 PDF 文本流）。
- **修复方案（`P141`）**：在 `build_zip` 中显式校验条目数、文件名长度、单条目体积、中央目录偏移与总大小是否落在标准 ZIP32 范围内（超界抛出 `input_error`）；在 `pdf.cpp::encode_text` 中补齐过长 UTF-8 与代理码位拒绝逻辑。

### `SEC-11-05`（Medium / `CWE-79`）：`bokeh_document::to_html` 与 `plotly_document::to_html` 内联 JSON 未转义注释与标签起始符
- **源码位置**：`src/viz/bokeh_document.cpp:600-611`；`src/viz/plotly_document.cpp:641-652`
- **证据与机理**：两处 `to_html()` 将 JSON 嵌入脚本块时仅将闭合斜杠替换为 `<\/`。根据 WHATWG HTML5 原始文本脚本块状态机规范（13.2.5.4 Script data escaped state），若文本含 HTML 注释起始符与嵌套脚本起始标记，仅转义闭合斜杠仍可能触发解析状态异常。
- **修复方案（`P142`）**：与 `report/html.cpp` 保持一致，将内联 JSON 中的 `<`、`>`、`&` 统一编码为合法 JSON Unicode 转义 `\u003c`、`\u003e`、`\u0026`，完全消除 HTML 脚本状态转换且保持 JSON 语义不变。

### `SEC-11-06`（Medium-High / `CWE-400`、`CWE-681`）：`printf_tick_formatter` 宽度/精度内存耗尽 DoS、多位宽度缺陷与浮点转整型 UB
- **源码位置**：`src/viz/bokeh_document.cpp:259-355`
- **证据与机理**：
  1. 超大宽度或精度格式串（如 `"%999999999f"`）会使 `std::snprintf` 请求近 GB 级缓冲区，单次格式化即可耗尽内存（`CWE-400`）。
  2. 当转换符为 `%d`/`%i` 且输入 `value` 为 `NaN`、`±Inf` 或绝对值超出 `long long` 表示范围（如 `1e30`）时，`static_cast<long long>(std::trunc(value))` 触发 C++ 标准未定义行为（`[conv.fpint]`，UBSan 直接报错）。
  3. 解析宽度首数字时立即置 `seen_width = true`，导致任何两位以上宽度（如 `"%10.2f"`、`"%-12d"`）第二位数字被误判为非法转换符而报错。
- **修复方案（`P142`）**：修正多数字宽度解析状态机，限制宽度与精度上限不大于 `128`（超界抛 `input_error`），并在 `%d`/`%i` 分支对非有限值或超出 `[LLONG_MIN, LLONG_MAX]` 的浮点数做显式安全处理。

### `SEC-11-07` & `SEC-11-08`（Medium / `CWE-532`）：`providers.cpp` 错误消息凭据脱敏盲区与 ISO-8601 UTC 时区后缀支持
- **源码位置**：`src/data/providers.cpp:16-80, 148-204`
- **证据与机理**：
  1. `sanitize_provider_error` 未脱敏 URI 用户信息段中的 Basic Auth 凭据（`<scheme>://<user>:<pass>@<host>`）、`Basic ` / `Token ` 认证头、`X-API-Key:` 头以及 `password` / `passwd` / `client_secret` / `auth_token` 查询参数。
  2. `parse_iso_utc` 遇到标准 ISO-8601 UTC 尾缀 `'Z'`/`'z'` 或 `'+00:00'`（如 `"2020-01-01T09:30:00Z"`）时直接报错拒绝。
- **修复方案（`P143`）**：扩展 `sanitize_provider_error` 覆盖 URI 用户信息密码、`Basic `/`Token ` 令牌、`x-api-key:` 键值与敏感查询参数；在 `parse_iso_utc` 中支持尾部 `'Z'`/`'z'` 与 `'+00:00'`/`'-00:00'`，对非零时区偏移保持明确报错。

---

## 二、BugHunter 逻辑缺陷、UB 与并发竞争发现（`claude-bughunter`）

### `BUG-11-01` & `BUG-11-02`（High）：`risk/backtesting.cpp` 多处 UB、越界读取、无穷大穿透与重复时间戳漏检
- **源码位置**：`src/risk/backtesting.cpp:38-64, 92-108, 166-182, 217-326, 374-395`
- **证据与机理**：
  1. `align_finite_pairs` 未校验 `forecast` / `realized` 是否含重复时间戳（与上游 Python `fincore` `_align` 契约不一致），且仅跳过 `std::isnan` 而放行 `±Inf`，导致 `backtest_es` 中 `-inf - (-inf) = NaN`。
  2. `es_calibration_score` 未校验 `confidence_level` 范围（若小于 `0` 或大于 `1` 会导致 `linear_quantile` 中 `values[upper]` 越界内存读取），且当 `realized` 含 `NaN` 时直接调用 `std::sort` 破坏严格弱序触发 C++ UB。
  3. `kupiec_lr` 当 `exceptions > observations` 或 `confidence_level` 不在 `(0, 1)` 时计算负对数产生 `NaN` 后被 `std::max(0.0, NaN)` 静默吞没为 `0.0`；`backtest_var` 未校验 `significance in (0, 1)`；`backtest_es` 在 `n_bootstrap == 0` 时执行 `0.0 / 0.0`。
- **修复方案（`P144`）**：在 `align_finite_pairs` 中拒绝重复时间戳与 `±Inf`；在 `linear_quantile` / `es_calibration_score` 中先校验 `confidence_level` 并处理 `NaN`/`±Inf`；补齐 `kupiec_lr`、`backtest_var`、`backtest_es` 参数边界与 `n_bootstrap == 0` 保护。

### `BUG-11-03` & `BUG-11-04`（High）：`factor/timedelta.cpp` 有符号 64 位整数溢出 UB、死代码检查与空日历死循环
- **源码位置**：`src/factor/timedelta.cpp:39-51, 170-220, 281-315`
- **证据与机理**：
  1. `add_custom_calendar_timedelta` 第 214 行先计算 `const std::int64_t result = rolled * nanoseconds_per_day + time_of_day + remainder;`（溢出即触发有符号 UB），随后才写恒为假的死代码范围判断。
  2. `parse_timedelta_nanoseconds` 中 `total += value * unit_multiplier(unit)` 与 `-total` 无任何乘法/加法溢出检查（如 `"200000D"` 在 UBSan 下直接触发有符号溢出报错）。
  3. `next_trading_day` / `previous_trading_day` 在 `weekdays` 全 `false`（或连续节假日超界）时陷入无限循环直至溢出 UB；`infer_trading_calendar` 对超长跨度无保护且重复扫描 7 遍全区间。
- **修复方案（`P145`）**：使用 `__int128` / 预检安全算术在溢出发生前抛出 `factor_data_error`；为空交易日历或极端连续无交易日添加有界终止报错；将 `infer_trading_calendar` 优化为按活跃星期步长 `+7` 扫描并限制合理最大跨度。

### `BUG-11-05` & `BUG-11-06`（High）：`data/snapshots.cpp` 无符号 64 位整数符号翻转与 `factor/serialization.cpp` 反序列化崩溃/回绕
- **源码位置**：`src/data/snapshots.cpp:43-46, 92-99`；`src/factor/serialization.cpp:195-203, 225-240`
- **证据与机理**：
  1. `snapshots.cpp::integral_field` 对 `unsigned long` 和 `unsigned long long` 执行 `static_cast<std::int64_t>(value)`，导致大于 `INT64_MAX` 的无符号列值变为负数，污染 CSV 快照与 `dataframe_content_sha256`。
  2. `factor/serialization.cpp::read_loss_report` 直接调用 `.as_number()`（若 JSON 为整型 `0` 或类型不符则抛出未捕获 `std::bad_variant_access` 而非 `input_error`），且对负整数直接 `static_cast<std::size_t>` 回绕为 `SIZE_MAX`；`read_integers` 未校验 `[INT_MIN, INT_MAX]` 范围。
- **修复方案（`P146`）**：区分有符号/无符号整型使用 `std::to_chars` 精确格式化；在 `factor/serialization.cpp` 中新增 `read_non_negative_size`、`read_bounded_int` 与兼容整型/浮点的 `read_number` 校验器。

### `BUG-11-07` & `BUG-11-08`（Medium-High）：`factor/artifacts.cpp` `build_ic_qq` 零均值/单位尺度跳过标准化缺陷与 `portfolio/transactions.cpp` 溢出 UB 及死 `catch` 块
- **源码位置**：`src/factor/artifacts.cpp:498-500`；`src/portfolio/transactions.cpp:364-388, 443-446, 529-552`
- **证据与机理**：
  1. `build_ic_qq` 将标准化条件写为 `mean != 0.0 && scale != 1.0 && scale > 0.0`。当对称 IC 序列均值恰好为 `0.0`（但标准差为 `0.05`）或标准差恰好为 `1.0`（但均值为 `0.2`）时，完全跳过 `(x - mean) / scale` 标准化，违背 `statsmodels.qqplot(..., fit=True)` 语义。
  2. `transactions.cpp` 两处 `*newest - static_cast<long long>(*last_n_days) * nanoseconds_per_day` 在 `last_n_days >= 106,752` 时触发有符号 64 位乘法/减法溢出 UB；`get_low_liquidity_transactions` 中 `catch (const input_error&)` 无法捕获 `StdDataFrame::get_column` 抛出的 `hmdf::DataFrameError`；`days_to_liquidate_positions` 未校验 `prices`/`volumes` 是否包含对应标的 `double` 列。
- **修复方案（`P147`）**：将 `build_ic_qq` 标准化条件修正为 `scale > 0.0`；在 `transactions.cpp` 中引入饱和下界计算 `cutoff_timestamp`，并通过 `require_double_column` 统一校验标的价格与成交量列，确保异常类型严格符合 `fincore::input_error` 契约。

### `BUG-11-09`（Medium）：`analysis_context` `const` 观察方法无锁并发修改 `mutable` 缓存导致数据竞争 UB
- **源码位置**：`include/fincore/analysis_context.hpp:18-38`；`src/analysis_context.cpp:24-66`
- **证据与机理**：`cached()`、`summary()`、`computation_count()` 均声明为 `const`，内部直接读写 `mutable std::map` 缓存而无互斥同步；多线程共享读取同一 `const analysis_context` 实例时立即构成 C++ 数据竞争 UB。
- **修复方案（`P148`）**：引入 `mutable std::mutex mutex_` 保护缓存查询与回填，并补齐线程安全的拷贝/移动构造与赋值函数及多线程并发单元测试。

---

## 三、算法与工程性能优化（`PERF-11-01..02`）

### `PERF-11-01`：`risk_parity` 严格凸对数障碍循环坐标下降（Spinu CCD）求解器
- **源码位置**：`src/optimization/risk_parity.cpp:69-135`
- **现状瓶颈**：当前使用通用投影梯度惩罚求解器，每步迭代通过 $2N$ 次扰动计算中心有限差分梯度（单步复杂度 $O(N^3)$，且每次调用产生 $4N+2$ 次 `std::vector` 堆分配与 `std::function` 间接调用），在 20–100 资产规模下耗时数毫秒至数十毫秒且精度受限于有限差分步长 `1e-6`。
- **优化方案（`P149`）**：基于 Spinu (2013) 等价凸规划 $\min_{x > 0} \frac{1}{2} x^\top \Sigma x - \sum_{i=1}^n b_i \ln x_i$，实现零堆分配循环坐标下降（CCD）核：每更新一个分量 $x_i$ 仅用二次方程求根公式 $x_i^{\text{new}} = \frac{-c_i + \sqrt{c_i^2 + 4 \Sigma_{ii} b_i}}{2 \Sigma_{ii}}$（其中 $c_i = (\Sigma x)_i - \Sigma_{ii} x_i$）并以 $O(N)$ 增量更新 $\Sigma x$，整轮扫描仅 $O(N^2)$，十余轮即收敛至 `1e-14` 相对风险贡献精度，预期提速 **50x–200x**（对含零预算 $b_i = 0$ 或奇异半正定矩阵提供正则化与安全回退）。

### `PERF-11-02`：无 `locale` `std::to_chars` SVG/快照格式化、流式快照哈希与 $O(N)$ 流动性滑窗核
- **源码位置**：`src/factor/artifacts.cpp:27-39, 138-149`；`src/data/snapshots.cpp:106-134`；`src/portfolio/transactions.cpp:364-388`
- **优化方案（`P150`）**：
  1. 用栈缓冲 `std::to_chars` 替换 `artifacts.cpp::format_number` 中逐点构造 `std::ostringstream` + `imbue(std::locale::classic())`，并用 `detail::civil_from_days` 整数日历算术替换 `year_month` 的字符串格式化再 `std::stoi` 往返；
  2. 将 `snapshots.cpp::dataframe_content_sha256` 升级为流式分块喂入 `detail::sha256_hasher`，消除整表 CSV 临时大字符串分配，同时加速 `canonical_dataframe_csv`；
  3. 将 `transactions.cpp::rolling_mean_dollar_volume` 从 $O(N \cdot W)$ 双重循环升级为 $O(N)$ 滑动窗口累计（配合周期性重求和消除浮点漂移）。
