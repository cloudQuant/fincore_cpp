# fincore_cpp | C++23 原生量化绩效、风险与多因子研究引擎

**当前版本：** `0.5.2` · **跨语言对齐基线：** `fincore v0.5.2` (`3a47321`) · **语言标准：** `C++23` · **构建工具：** `CMake 3.25+` · **开源协议：** [MIT](LICENSE)

[在线文档](https://cloudquant.github.io/fincore_cpp/) · [English README](README.md) · [架构与性能深度介绍](docs/articles/fincore-cpp-introduction-wechat.md) · [原生接入与打包指南](docs/guides/native-usage.md) · [性能基准](benchmarks/README.md) · [更新日志](CHANGELOG.md)

**fincore_cpp** 是基于 **C++23** 与 [`DataFrame`](https://github.com/cloudQuant/DataFrame) 构建的高性能原生量化绩效评估、组合分析、多期归因、风险建模、凸优化、蒙特卡洛模拟与横截面多因子研究库。项目完整对齐上游 Python [**fincore v0.5.2**](https://github.com/cloudQuant/fincore)（`3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`）十大分析领域契约，零 Python 运行时依赖，提供确定性 SHA-256 语义摘要与可重定位 CMake 安装包，并在严格单核对拍下相对已完成全栈向量化优化的 Python `fincore v0.5.2` 实现 **2.1 倍至 41.1 倍** 的端到端加速。

## 核心特性

- **对齐 `fincore v0.5.2` 全领域分析契约**：覆盖 `metrics`、`performance`、`portfolio`、`attribution`、`risk`、`optimization`、`factor_analysis`、`simulation`、`report`、`data` 十大领域共 **273** 项标准算子描述符，以及 `viz`、`extensions` 与 48 算子 `runtime` 会话执行引擎。
- **面向大面板的 C++23 数值核心**：
  - $O(N)$ 前缀/后缀双栈分块滑窗核，驱动 6 项滚动算子与融合 `rolling_engine`（相对 Python `v0.5.2` 加速 **20.9 倍**，纵向原生加速 **257.6 倍**）。
  - 二阶有效集凸二次规划（Active-Set QP）求解均值方差 `efficient_frontier`（加速 **15.7–23.8 倍**），以及 Spinu (2013) 对数障碍循环坐标下降（CCD）求解 `risk_parity`（加速 **20.9–33.5 倍**）。
  - 整数资产/行业字典编码、扁平 CSR 横截面视图、单趟因果游标 Point-in-Time（`PIT`）因子物化，以及正交 Givens QR 滚动多因子暴露更新。
  - 固定工作区零堆分配 GARCH / EGARCH / GJR-GARCH 极大似然拟合，以及单遍连续缓冲区融合 `perf_stats_bootstrap` / `bootstrap_summary`。
- **离线自包含多格式报告与可选桌面可视化**：
  - 计算与渲染解耦的 Schema v2 `report_document`：支持确定性离线 HTML（内联 SVG 或内嵌 **Apache ECharts 5.5.0**，支持 `en` / `zh` 双语标签）、原生 XLSX（含 CWE-1236 公式防注入转义）、原生 PDF 1.4，以及 Plotly / Bokeh 文档投影。
  - 可选 `fincore::implot` 桌面图表组件（`FINCORE_BUILD_IMPLOT=ON`），核心库保持 100% 无头（headless）编译。
- **严苛工程质量与安全基线**：
  - 全目标通过 `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror`（Clang/GCC）及 `/W4 /WX`（MSVC）**0 告警**门禁。
  - `src/` 下全部 122 个编译单元单文件体积严格控制在 `50 KB` 以内（最大 `46.6 KB`）。
  - 通过 **1,122** 项 Release + ImPlot + Oracle CTest、**1,118** 项 ASan/UBSan 内存与未定义行为检测、**86** 项工具链单测、**52** 项跨语言数值/摘要对拍，以及 **100% 文件覆盖率（479/479）Open Code Review** 深度代码复审。

## 十大分析领域与头文件导航

| 领域模块 | 核心公开头文件 | 主要能力 |
| --- | --- | --- |
| **绩效与滑窗** | `<fincore/metrics.hpp>`, `<fincore/rolling_engine.hpp>`, `<fincore/analysis_context.hpp>` | 累计/年化收益、波动率、Sharpe、Sortino、Calmar、Omega、Stutzer、最大回撤、Alpha/Beta、择时捕获比、年度统计、$O(N)$ 滚动算子、`perf_stats_bootstrap`、线程安全惰性缓存 `analysis_context` |
| **现金流绩效** | `<fincore/performance/returns.hpp>`, `<fincore/performance/cashflows.hpp>`, `<fincore/performance/inference.hpp>` | 时间加权收益（TWR）、资金加权收益（MWR / IRR / UTC 日粒度 XIRR）、现金流调整收益、Bootstrap 置信区间推断与披露汇总 |
| **组合与成交** | `<fincore/portfolio.hpp>` | 不可变 `portfolio_inputs`、多空暴露、总杠杆、持仓集中度、换手率、滑点扣除、流动性与容量估算、FIFO 往返交易（`extract_round_trips`）与盈亏归因 |
| **多维归因** | `<fincore/attribution.hpp>`, `<fincore/attribution/fama_french.hpp>` | 多期 Brinson-Fachler + Carino 平滑链接、风格漂移与风格绩效、扣除无风险利率的 Fama-French 三/五因子回归、Givens QR 滚动因子暴露、`perf_attrib` |
| **风险建模** | `<fincore/risk/models.hpp>`, `<fincore/risk/garch.hpp>`, `<fincore/risk/evt.hpp>`, `<fincore/risk/backtesting.hpp>` | 历史/参数/Cornish-Fisher VaR 与 ES、GARCH(1,1) / EGARCH / GJR-GARCH 拟合与多步预测、极值理论（Hill、GPD MLE/PWM、GEV）、Kupiec / Christoffersen / Acerbi-Szekely 风险回测与滚动验证 |
| **组合优化** | `<fincore/optimization/objectives.hpp>`, `<fincore/optimization/frontier.hpp>`, `<fincore/optimization/risk_parity.hpp>` | 二阶有效集 QP 均值方差 `efficient_frontier`、带行业与权重上下界的 `optimize_portfolio`（最小方差、最大 Sharpe、目标收益/波动率）、Spinu 凸 CCD `risk_parity` |
| **多因子研究** | `<fincore/factor/data.hpp>`, `<fincore/factor/pit.hpp>`, `<fincore/factor/analysis.hpp>`, `<fincore/factor/research_detailed_export.hpp>` | 因果 `PIT` 因子物化、`prepare_factor_data`、Pearson/Rank IC、ICIR、FDR 显著性检验、分位收益与价差、分位换手、自相关、事件研究、Fama-MacBeth（IID / Newey-West）、单文件离线 HTML 研究报告 |
| **随机模拟** | `<fincore/simulation.hpp>` | 几何布朗运动（GBM）、Cholesky 多资产相关路径、蒙特卡洛 VaR/CVaR、`bootstrap_distribution` / `bootstrap_summary`、历史与参数压力测试情景 |
| **报告与可视化** | `<fincore/report/portfolio.hpp>`, `<fincore/report/html.hpp>`, `<fincore/report/xlsx.hpp>`, `<fincore/report/renderers.hpp>`, `<fincore/viz.hpp>` | Schema v2 `report_document`、离线 HTML（`inline_svg` / `echarts`，支持中英文）、XLSX、原生 PDF 1.4、带 SHA-256 清单的 `artifact_bundle` v2、Plotly/Bokeh 投影、可选 `fincore::implot` |
| **数据与运行时** | `<fincore/dataframe.hpp>`, `<fincore/calendar.hpp>`, `<fincore/data.hpp>`, `<fincore/runtime.hpp>`, `<fincore/errors.hpp>` | UTC 纳秒索引 `StdDataFrame<timestamp>`、凭证脱敏内容寻址数据快照、48 算子 `builtin_catalog()` 运行时会话、确定性 JSON 序列化信封 v1、结构化异常 `fincore_error` |

## 单线程实测性能（对比 Python `fincore v0.5.2`）

测试平台为 Apple Silicon（`arm64`），严格锁定单线程（`OMP_NUM_THREADS=1`、`OPENBLAS_NUM_THREADS=1`、`VECLIB_MAXIMUM_THREADS=1`、`MKL_NUM_THREADS=1`），C++ 使用 AppleClang 17 `-O3 -DNDEBUG`，Python 使用 3.12.11 + `fincore v0.5.2`（`3a47321`），每景 2 对预热 + 10 对 AB/BA 交替采样，全部数值与 SHA-256 摘要断言 100% 通过：

| 场景与工作负载 | 迭代 10 前 C++ (`8a1174f`) | Python `v0.5.2` (`3a47321`) | `fincore_cpp` C++23 | 纵向原生提速 | 相对 Python `v0.5.2` 加速比 |
| --- | ---: | ---: | ---: | ---: | ---: |
| `bench_01`：6 项滚动绩效算子（`2,520` 日，窗口 `252`） | `162.81 ms` | `9.20 ms` | **`0.44 ms`** | **`257.63x`** | **`20.92x`** |
| `bench_02`：13 指标 `perf_stats_bootstrap`（`1,000` 次抽样） | `424.93 ms` | `212.44 ms` | **`31.77 ms`** | **`12.75x`** | **`6.69x`** |
| `bench_03`：`simulation::bootstrap_summary`（`10,000` 次抽样） | `1,666.76 ms` | `255.93 ms` | **`104.88 ms`** | **`14.28x`** | **`2.44x`** |
| `bench_04`：`20,000` 笔成交 FIFO 往返交易配对与统计 | `8.08 ms` | `63.42 ms` | **`4.60 ms`** | **`1.64x`** | **`13.79x`** |
| `bench_05`：归因全套（Brinson + 风格漂移 + FF 五因子 + 组合归因） | `248.37 ms` | `1,128.41 ms` | **`33.63 ms`** | **`7.10x`** | **`33.55x`** |
| `bench_06`：风险全套（GARCH + GJR + EVT GPD/GEV，`2,520` 日） | `1,626.85 ms` | `85.42 ms` | **`14.14 ms`** | **`109.48x`** | **`6.04x`** |
| `bench_07`：`20` 资产 `25` 点均值方差有效前沿（二阶有效集 QP） | `143.36 ms` | `17.34 ms` | **`1.05 ms`** | **`136.26x`** | **`15.73x`** |
| `bench_07b`：`20` 资产风险平价 `risk_parity`（Spinu 凸 CCD） | `12.40 ms` | `4.18 ms` | **`0.13 ms`** | **`95.38x`** | **`32.15x`** |
| `bench_08`：`10,000` 条 PIT 因果物化 + Fama-MacBeth 回归 | `153.40 ms` | `16.61 ms` | **`3.70 ms`** | **`40.50x`** | **`4.49x`** |
| `bench_09`：`50,400` 行 `10` 行业因子清洗、分组分析与 HTML 报告 | `433.01 ms` | `1,400.93 ms` | **`98.18 ms`** | **`4.30x`** | **`14.27x`** |
| `bench_10`：Alpha003 端到端（`500` 只 A 股 CSV → 单文件 HTML） | `298.20 ms` | `7,095.67 ms` | **`177.94 ms`** | **`1.04x`** | **`39.88x`** |
| `bench_10`：Alpha003 端到端（全市场 `5,471` 只 A 股 CSV → HTML） | `1,441.11 ms` | `55,432.38 ms` | **`1,857.06 ms`** | **`1.18x`（研究）** | **`29.85x`（研究 `31.21x`）** |

详细子阶段耗时拆解、峰值内存与复现脚本请参阅 [`benchmarks/README.md`](benchmarks/README.md)。

## 构建、安装与快速上手

### 1. 递归克隆仓库与固定版本子模块

```bash
git clone --recurse-submodules https://github.com/cloudQuant/fincore_cpp.git
cd fincore_cpp
```

### 2. 编译与运行测试套件

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DFINCORE_BUILD_IMPLOT=ON \
  -DFINCORE_ENABLE_STRICT_WARNINGS=ON \
  -DFINCORE_WARNINGS_AS_ERRORS=ON

cmake --build build -j 8
ctest --test-dir build --output-on-failure -j 8
```

### 3. 安装可重定位 CMake 包并在下游工程中调用

将 `DataFrame` 与 `fincore` 安装至同一前缀目录 `$PREFIX`：

```bash
PREFIX="$PWD/stage"

cmake -S third_party/DataFrame -B build-df \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DHMDF_TESTING=OFF -DHMDF_EXAMPLES=OFF -DHMDF_BENCHMARKS=OFF
cmake --build build-df -j 8
cmake --install build-df --prefix "$PREFIX"

cmake -S . -B build-pkg \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$PREFIX" -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DFINCORE_DATAFRAME_SOURCE_DIR="" -DFINCORE_BUILD_TESTING=OFF -DFINCORE_BUILD_IMPLOT=ON
cmake --build build-pkg -j 8
cmake --install build-pkg --prefix "$PREFIX" --component fincore
cmake --install build-pkg --prefix "$PREFIX" --component implot
```

下游工程 `CMakeLists.txt`：

```cmake
cmake_minimum_required(VERSION 3.25)
project(fincore_demo LANGUAGES CXX)

find_package(fincore 0.5 CONFIG REQUIRED COMPONENTS core)
add_executable(fincore_demo main.cpp)
target_link_libraries(fincore_demo PRIVATE fincore::fincore)
```

`main.cpp`（计算核心绩效指标并输出中文离线 HTML 组合报告）：

```cpp
#include <fincore/calendar.hpp>
#include <fincore/dataframe.hpp>
#include <fincore/metrics.hpp>
#include <fincore/report/html.hpp>
#include <fincore/report/portfolio.hpp>

#include <fstream>
#include <iostream>

int main() {
    const auto returns = fincore::make_series(
        {fincore::utc_timestamp(2025, 1, 6),
         fincore::utc_timestamp(2025, 1, 7),
         fincore::utc_timestamp(2025, 1, 8),
         fincore::utc_timestamp(2025, 1, 9),
         fincore::utc_timestamp(2025, 1, 10)},
        fincore::returns_column,
        {0.012, -0.004, 0.018, -0.007, 0.009});

    std::cout << "cumulative_return=" << fincore::cumulative_return(returns) << '\n'
              << "max_drawdown=" << fincore::max_drawdown(returns) << '\n'
              << "sharpe_ratio=" << fincore::sharpe_ratio(returns) << '\n';

    const auto doc = fincore::build_portfolio_report(
        returns, nullptr, "策略组合绩效报告", nullptr, 3U);

    fincore::report_html_options opts;
    opts.language = "zh";
    opts.chart_backend = fincore::report_chart_backend::echarts;
    std::ofstream{"portfolio_report_zh.html", std::ios::binary}
        << fincore::render_html(doc, opts);
    return 0;
}
```

## 文档与历史验收记录

- **在线文档站点**：[https://cloudquant.github.io/fincore_cpp/](https://cloudquant.github.io/fincore_cpp/)（本地可通过 `mkdocs serve` 或 `mkdocs build --strict` 构建预览）
- **原生接入、迁移与边界说明**：[`docs/guides/native-usage.md`](docs/guides/native-usage.md)
- **公众号技术长文**：[`docs/articles/fincore-cpp-introduction-wechat.md`](docs/articles/fincore-cpp-introduction-wechat.md)
- **迭代演进与历史阶段验收归档**：[`CHANGELOG.md`](CHANGELOG.md)、[`docs/iterations/`](docs/iterations/) 与 [`docs/acceptance/historical-phase-log.md`](docs/acceptance/historical-phase-log.md)

## 社区与微信公众号

扫码关注微信公众号，获取 `fincore`、`fincore_cpp` 与 `backtrader` 量化研究、C++23 / 纯 Python 性能优化实战与版本更新动态：

![微信公众号二维码](docs/images/wechat-qrcode.jpeg)

## 许可证与第三方声明

`fincore_cpp` 采用 [MIT 许可证](LICENSE) 开源；固定版本依赖（`DataFrame`、`Dear ImGui`、`ImPlot`）及内嵌前端资源（`Apache ECharts 5.5.0`）各自保留原有开源许可证与版权声明，详见 [`licenses/`](licenses/)。
