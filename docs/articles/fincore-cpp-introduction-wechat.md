# fincore_cpp 用 C++ 做量化分析与因子研究

做量化研究，计算一个因子只是开始。接下来还要看它与未来收益的关系，比较不同分位的表现，检查换手、覆盖率和稳定性，再把结果整理成能交流的报告。策略进入组合阶段后，收益、回撤、风险和归因又会成为每天重复运行的工作。

Python 版 **fincore** 把这些分析能力组织在同一个项目里。**fincore_cpp** 则是它的 C++ 重构版本：使用 C++23 和原生 DataFrame，把量化分析能力提供给 C++ 程序，也为较大规模的批量研究提供一条更直接的计算路径。

这篇文章介绍它能做什么、迭代 10 完成了哪些底层架构升级、如何安装和调用，以及与最新封版的 Python `fincore v0.5.2` 在十个核心场景下的实测性能对比。功能和测试数据以 **2026 年 12 月 7 日的 dev 分支**（提交 `c36fa3c`，对齐上游 `fincore v0.5.2` / `3a47321`）为准。

## 从 Python fincore 到 C++ 原生库

Python fincore 面向收益与风险分析、因子研究、组合分析和报告生成，适合与 pandas 等工具一起使用。只想使用 Python 版本，可以在 Python 3.11 及以上环境中通过 PyPI 安装：

```bash
python -m pip install fincore
```

这条命令安装的是 Python 项目。它的功能模块与安装说明见 [fincore 的 PyPI 页面](https://pypi.org/project/fincore/)。

fincore_cpp 采用 CMake 构建，通过头文件和链接库接入 C++ 工程。它以 `DataFrame` 为数据基础，使用明确的数值列、时间索引和结果类型。收益分析、因子计算与报告生成可以在同一个原生程序中完成。

两者共享许多分析概念，但接入方式不同。**当前 fincore_cpp 没有 Python 绑定，也不能直接接收 pandas 对象。** 从 Python 迁移时，需要把输入数据、时间戳、缺失值和返回结果映射到 C++ API，而不是只替换一行 import。

## 项目能完成哪些分析

### 收益与风险绩效

输入策略或资产的收益序列，可以计算累计收益、年化收益、波动率、Sharpe、Sortino、Calmar、最大回撤、alpha、beta 等指标，也可以按年度或滚动窗口观察它们的变化。

这类分析适合回答两个问题：策略整体表现如何，以及这种表现是否随着时间发生了变化。对于带基准的分析，索引对齐和收益频率需要按相应 API 的约定设置。

### 因子研究

因子研究是重点打磨的工作流。项目提供因子数据准备、Point-in-Time（PIT）因果物化、收益标签构建、横截面 rank 或 z-score 预处理，以及后续的研究统计。

常用输出包括：

- Pearson IC 与 Rank IC，用于观察因子值和未来收益的关系。
- IC 汇总与 ICIR，用于了解相关性的平均水平和稳定程度。
- 分位收益与高低分位价差，用于观察因子的排序效果。
- 分位换手、滞后相关、覆盖率和诊断信息，用于检查信号变化与数据质量。

此外还有多因子比较、相关性、组合、分组与分段研究接口。使用者可以分别研究不同时间区间和资产集合，而不必为每一种分析重新拼装整条计算流程。

### 组合与交易记录分析

项目可以分析已有持仓和成交记录，包括多空暴露、杠杆、集中度、换手、滑点调整、容量，以及往返交易（Round-Trips）统计。

例如，同样的收益曲线，可能来自分散的小仓位，也可能来自少数资产的集中暴露。把收益统计和持仓、交易分析放在一起，才能更完整地理解结果。

这里处理的是已有数据的分析；行情接入、订单执行和策略撮合仍需由外部系统提供。

### 风险模型与组合分析

更深入的分析能力包括 GARCH 家族模型、极值风险估计（EVT GPD / GEV）、VaR 与 ES 检验、滚动风险预测，以及 Brinson 归因、风格漂移和 Fama-French 多因子回归。这里的风险回测用于检查风险预测与实际观测的关系。

组合构建方面，项目提供均值方差、最大 Sharpe、有效前沿和风险平价等接口；模拟方面包括 Monte Carlo、Bootstrap 和压力情景。模型参数、约束和数值求解条件仍需要由使用者根据自己的研究目标确定。

### 报告与可视化

计算结果可以组织为报告，输出 HTML、XLSX、原生 PDF 等格式。HTML 支持内联 SVG 或嵌入 ECharts 资源；桌面图表另有可选的 ImPlot 组件。核心计算库可以独立构建，不要求启用 GUI。

Alpha003 benchmark 的输出采用单文件离线形态：Python 和 C++ 各自只生成一个离线 `research.html`，图表、样式和八张研究统计表嵌入同一个文件。文件可以直接分享和打开，不需要同时携带一批 CSV 和 JSON。

这些能力按 C++ 原生接口提供。Python 对象语义、PyMC 后验对象，以及依赖外部行情 SDK 的在线调用不属于当前原生兼容范围。具体对齐台账可查阅仓库中的[迭代 10 验收记录](../iterations/iteration-10-v052-alignment-perf-quality/acceptance.md)与[原生能力验收记录](https://github.com/cloudQuant/fincore_cpp/blob/dev/docs/acceptance/2026-10-24-iteration-8-native-parity-acceptance.md)。

## 迭代 10：对齐 fincore v0.5.2 与全链路 C++23 架构升级

在 Python 版 `fincore` 封版 `v0.5.2` 之前，上游连续完成了四轮质量加固与纯 Python 矩阵化提速，修复了多处边界与安全细节，也让 Python 侧的滚动指标、归因与因子流水线快了一个数量级。为了让原生版本在正确性契约、计算性能与工程可维护性上同步演进，`fincore_cpp` 在迭代 10 完成了三条主线的系统改造：

1. **契约重锚定与边界安全加固**：将跨语言对拍基线升级至 `fincore v0.5.2`（`3a47321`），逐项同步了 Fama-French 非零无风险利率扣除与多资产特质风险、Brinson Carino 累积归因与列对齐、往返交易零成交量跳过与可选 `cash` 持仓兼容、零波动负均值 Bootstrap 符号保持、GBM / EVT / GARCH 非有限值（`±inf`）守卫、优化器空集行业约束校验、XLSX 31 字符工作表重名防死锁与公式防注入转义（CWE-1236），以及 HTML 内联脚本闭合转义。
2. **核心数值与内存布局重构**：消除了非 Alpha003 模块中逐窗口构造临时 `DataFrame`、红黑树重排和格式化锁竞争等瓶颈：
   - **双向分块扫描滑窗核**：用 $O(N)$ 前缀/后缀分块扫描替代 $O(N \cdot W)$ 窗口切片拷贝，覆盖 6 项滚动绩效算子与融合 `rolling_engine`，纵向提速达 **257.63 倍**。
   - **二阶有效集凸二次规划（Active-Set QP）**：将均值方差有效前沿求解从一阶投影梯度法升级为二阶有效集箱式等式约束 QP 与解析前沿包络求解器，20 资产 25 点有效前沿纵向提速 **136.26 倍**。
   - **零分配风险似然与单遍融合 Bootstrap**：GARCH / GJR 极大似然优化改为固定工作区零堆分配闭包，EVT 极值风险合并重复单纯形拟合（风险套件纵向提速 **109.48 倍**）；13 指标 `perf_stats_bootstrap` 与 10,000 次 `bootstrap_summary` 在连续缓冲区内单遍完成抽样归约。
   - **整数资产/行业编码与扁平 CSR 因子核**：在 `prepare_factor_data` 与分组因子分析中，用紧凑整数编码和压缩稀疏行（CSR）视图替代高频字符串拷贝与哈希查找（预处理阶段纵向提速 **19.26 倍**）；PIT 因子采用单趟因果游标物化（纵向提速 **40.50 倍**）；滚动多因子暴露采用正交 Givens QR 增删更新。
   - **流式摘要与无 `locale` 报表直出**：`semantic_digest` 采用流式硬件加速 SHA-256 直算，HTML / CSV 渲染改用 `std::to_chars` 直接格式化浮点数，避开 `std::ostringstream` 全局本地化锁竞争。
3. **模块化编译单元与严格门禁**：将原先 70 KB 至 150 KB 的 4 个巨型 `.cpp` 拆分为 16 个内聚编译单元（全仓 `src/` 下 122 个源文件单文件均不超过 46.5 KB，拆分文件不超过 893 行），提炼 `include/fincore/detail/` 公共数值与列校验原语；全目标开启 `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror`（MSVC `/W4 /WX`）**0 告警**门禁、UBSan/ASan 检查及 `1,107` 项 CTest 测试。

## 安装 fincore_cpp

下面以 Windows 上的核心计算库为例。需要准备 Git、CMake 3.25 或更高版本、Ninja，以及支持项目所需 C++23 特性的编译器。以下示例使用 Visual Studio 2022 的 MSVC 19.42。

请在 **Visual Studio Developer PowerShell** 中运行命令，并确认 `cmake`、`ninja` 和 MSVC 编译器可用。先递归克隆 `dev` 分支，让 Git 同时取得固定版本的依赖：

```powershell
git clone --branch dev --recurse-submodules https://github.com/cloudQuant/fincore_cpp.git
cd fincore_cpp
```

已有仓库则可以补齐子模块：

```powershell
git submodule update --init --recursive
```

配置 Release 构建，关闭测试和可选 GUI，先编译核心库：

```powershell
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DFINCORE_BUILD_TESTING=OFF -DFINCORE_BUILD_IMPLOT=OFF
cmake --build build-win --target fincore --parallel 4
```

`FINCORE_BUILD_TESTING` 默认开启；这里关闭它是为了让初次构建只关注库本身。需要运行项目测试时再开启，此时还需要 GoogleTest 依赖。

接下来把 DataFrame 和 fincore 安装到同一个目录。以下使用构建目录内的 `stage`，可以改成自己选择的绝对路径：

```powershell
$prefix = Join-Path $PWD.Path 'build-win/stage'
cmake --install build-win/_deps/dataframe-build --prefix "$prefix" --config Release
cmake --install build-win --prefix "$prefix" --component fincore --config Release
```

这里有两条安装命令，是因为 fincore 的 CMake 包会查找 `DataFrame::DataFrame` 依赖。只安装 `fincore` 组件，并不会把 DataFrame 一起安装。使用同一构建中的依赖，也能减少编译器和运行库配置不一致的问题。

macOS、Linux 同样采用 CMake 构建，但应使用满足项目要求的工具链，并按目标平台验证。这里展示的命令和接入示例使用 Windows 路径及 PowerShell 语法。

## 写一个可以运行的 C++ 例子

在仓库根目录新建 `demo` 目录，放入下面两个文件。

`demo/CMakeLists.txt`：

```cmake
cmake_minimum_required(VERSION 3.25)
project(fincore_demo LANGUAGES CXX)

find_package(fincore 0.5 CONFIG REQUIRED COMPONENTS core)
add_executable(fincore_demo main.cpp)
target_link_libraries(fincore_demo PRIVATE fincore::fincore)
```

`demo/main.cpp`：

```cpp
#include <fincore/calendar.hpp>
#include <fincore/dataframe.hpp>
#include <fincore/metrics.hpp>
#include <iostream>

int main() {
    const auto returns = fincore::make_series(
        {fincore::utc_timestamp(2025, 1, 6),
         fincore::utc_timestamp(2025, 1, 7),
         fincore::utc_timestamp(2025, 1, 8),
         fincore::utc_timestamp(2025, 1, 9),
         fincore::utc_timestamp(2025, 1, 10)},
        fincore::returns_column,
        {0.01, -0.005, 0.02, -0.01, 0.008});

    std::cout << "cumulative_return="
              << fincore::cumulative_return(returns) << '\n';
    std::cout << "max_drawdown="
              << fincore::max_drawdown(returns) << '\n';
    std::cout << "sharpe="
              << fincore::sharpe_ratio(returns) << '\n';
}
```

这里的 `0.01` 表示 1% 的单期收益，时间索引由 `utc_timestamp` 构造。Sharpe 使用默认的 252 年化因子和零无风险收益；五个观测只是接口示例，不适合据此评价策略。

继续在前面的 PowerShell 会话中编译并运行，`$prefix` 保持为刚才的安装目录：

```powershell
cmake -S demo -B build-demo -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$prefix"
cmake --build build-demo --parallel 4
./build-demo/fincore_demo.exe
```

这组示例数据的输出为：

```text
cumulative_return=0.0229169
max_drawdown=-0.01
sharpe=6.04755
```

这个程序通过安装后的 CMake 包寻找头文件和库，C++23 要求会从链接目标传递给调用方。实际接入时，再把示例序列换成自己的数据，并保持收益单位、频率和缺失值处理方式一致。

## 与 Python fincore v0.5.2 的十景性能对比

迭代 10 将性能评测从单一 Alpha003 报告流程扩展为覆盖全部核心模块的十个端到端场景（`bench_01` 至 `bench_10`），既包含纯内存算子与报告流水线，也保留从原始 CSV 独立读取、计算 `alpha003 = -correlation(rank(open), rank(volume), 10)`（1D、5D、20D 预测周期，五分位分组，`next-open-to-open` 未复权标签）到写出单文件 `research.html` 的完整 A 股研究流程。

这组测试在 Apple Silicon（arm64）平台上完成，严格锁定单线程执行（`OMP_NUM_THREADS=1`、`OPENBLAS_NUM_THREADS=1`、`VECLIB_MAXIMUM_THREADS=1`、`MKL_NUM_THREADS=1`）。C++ 端使用 AppleClang 17 `-O3 -DNDEBUG` 构建；Python 端使用 Python 3.12.11、NumPy 2.5.5、pandas 3.1.2 及已完成全栈向量化优化的 `fincore v0.5.2`（`3a47321`）。内存基准套件（`bench_01` 至 `bench_09`）共享同一份确定性 IEEE-754 二进制夹具，每个场景先运行 2 对预热，再按 AB/BA 交替顺序运行 10 对采样；同时与迭代 10 之前的 C++ 基线（`8a1174f`）做纵向对比：

| 场景编号与评测内容 | 迭代 10 前 C++ (`8a1174f`) | Python `v0.5.2` (`3a47321`) | 迭代 10 C++23 | 纵向原生提速 | 相对 Python `v0.5.2` 加速比 |
| --- | ---: | ---: | ---: | ---: | ---: |
| `bench_01`：6 项滚动绩效算子（2,520 日，窗口 252） | 162.810 ms | 9.203 ms | 0.440–0.632 ms | **257.63 倍** | **20.92 倍** |
| `bench_02`：13 指标 `perf_stats_bootstrap`（1,000 次） | 424.931 ms | 212.443 ms | 31.773–33.333 ms | **12.75 倍** | **6.69 倍** |
| `bench_03`：`simulation::bootstrap_summary`（10,000 次） | 1,666.756 ms | 255.931 ms | 104.883–116.753 ms | **14.28 倍** | **2.44 倍** |
| `bench_04`：20,000 笔成交往返交易配对与统计 | 8.076 ms | 63.424 ms | 4.599–4.934 ms | **1.64 倍** | **13.79 倍** |
| `bench_05`：归因全套（Brinson + 风格漂移 + FF 五因子 + 组合归因） | 248.367 ms | 1,128.409 ms | 33.630–34.959 ms | **7.10 倍** | **33.55 倍** |
| `bench_06`：风险建模全套（GARCH + GJR + EVT GPD/GEV，2,520 日） | 1,626.851 ms | 85.416 ms | 14.136–14.859 ms | **109.48 倍** | **6.04 倍** |
| `bench_07`：20 资产 25 点均值方差有效前沿（二阶有效集 QP） | 143.356 ms | 17.337 ms | 1.052–1.102 ms | **136.26 倍** | **15.73 倍** |
| `bench_08`：10,000 条 PIT 因果物化 + Fama-MacBeth 回归 | 153.397 ms | 16.612 ms | 3.697–3.788 ms | **40.50 倍** | **4.49 倍** |
| `bench_09`：50,400 行 10 行业因子清洗、分组分析与 HTML 报告 | 433.012 ms | 1,400.932 ms | 98.175–100.705 ms | **4.30 倍** | **14.27 倍** |
| `bench_10`：Alpha003 端到端（500 只 A 股 CSV 到 HTML） | 298.202 ms | 7,095.669 ms | 177.943–287.148 ms | **1.04 倍**（研究 **1.30 倍**） | **39.88 倍**（研究 **29.81 倍**） |
| `bench_10`：Alpha003 端到端（全市场 5,471 只 A 股 CSV 到 HTML） | 1,441.108 ms | 55,432.376 ms | 1,328.078–1,857.057 ms | **1.09 倍**（研究 **1.18 倍**） | **29.85 倍**（研究 **31.21 倍**） |

把 50,400 行因子与组合流水线进一步按子阶段拆开，可以看到不同计算形态的倍率分布：因子数据预处理（`prepare_factor_data`）从 Python 的 `120.45 ms` 降至 `5.58 ms`（**21.60 倍**）；双因子横截面研究评估（Rank / Z-Score）分别达到 **17.77 倍** 与 **19.49 倍**；因子 HTML 报告渲染与确定性摘要从 `305.30 ms` 降至 `10.47 ms`（**29.17 倍**）；含 20,000 笔交易的组合 HTML 报告构建渲染达到 **15.59 倍**。而像 10,000 次重抽样 `bootstrap_summary` 这类在 Python 侧已高度依赖连续 NumPy 归约的密集算子，C++23 单核仍保持 **2.44 倍** 的稳定优势。

所有加速数据均建立在逐项数值对拍通过的前提之上：

- **内存套件 51 项断言 100% 通过**：涵盖分组 IC 矩阵、分位收益、换手率、自相关、PIT 物化结果（`0.0` 误差）、Fama-MacBeth 标准误、滚动指标、往返交易盈亏、Brinson 累积归因、Fama-French 回归暴露、GARCH 对数似然、EVT VaR/CVaR、25 点有效前沿波动率，以及 `semantic_digest` 和 `result_fingerprint` 的 SHA-256 逐字节可复现校验。
- **Alpha003 八张 HTML 统计表 100% 通过**：500 股（498 只有效评估证券、114,509 个因子单元，峰值 RSS 约 `58.4 MiB`）与全市场 5,471 股（5,449 只有效证券、1,255,737 个因子单元，峰值 RSS 约 `575.1 MiB`）的最大绝对误差分别为 `4.996e-16` 与 `1.027e-15`，远低于 `1e-6` 的门限。

需要注意，端到端文件基准会受到磁盘缓存与操作系统后台 I/O 的影响，因此进程总墙钟耗时的波动通常高于纯内存计算（例如全量 5,471 股在去除文件读写后的纯研究引擎阶段，Python 为 `18.04 秒`、C++ 为 `0.578 秒`，IQR/中位数均小于 `2%`，稳定在 **31.21 倍**）。完整测量规程、Bootstrap 置信区间与可复现说明见仓库中的 [基准套件文档](../../benchmarks/README.md) 和 [迭代 10 验收台账](../iterations/iteration-10-v052-alignment-perf-quality/acceptance.md)。

## 生成自己的研究报告与复现基准

Alpha003 示例位于 `benchmarks/alpha003_a_stocks/`。准备好数据后，可以只运行 C++ 端：

```powershell
cmake --build build-win --target fincore_alpha003_research --parallel 4
./build-win/fincore_alpha003_research.exe --data-dir benchmarks/alpha003_a_stocks/data/a_stocks --max-symbols 500 --out benchmarks/alpha003_a_stocks/results-my-research --report-template benchmarks/alpha003_a_stocks/report_template.html
```

运行成功后，输出目录中只有 `research.html`。打开它可以查看 IC、分位收益、价差、换手、稳定性和覆盖信息，切换不同预测周期。完整计算仍然执行，大型 signals、labels 和因子面板明细不再写入报告。

输出目录需要不存在或为空。重新运行时请换一个目录，或自行处理已有结果，程序不会覆盖旧报告。

**示例原始行情数据没有放进 Git 仓库，克隆后需要自行准备。** 数据目录由每个证券一个 CSV 和共享交易日历组成，字段与布局见[数据说明](https://github.com/cloudQuant/fincore_cpp/blob/dev/benchmarks/alpha003_a_stocks/data/README.md)。复现 Alpha003 双端性能比较还需要固定版本的 Python fincore；具体入口、环境和命令见 [benchmark 使用说明](https://github.com/cloudQuant/fincore_cpp/blob/dev/benchmarks/alpha003_a_stocks/README.md)。统一对比脚本最终保留两份研究 HTML 和一份 `comparison.html`，预热与重复样本的临时输出会自动清理。

如果希望在无需外部行情数据的情况下直接复现 `bench_01` 至 `bench_09` 的跨语言对拍与单核配对计时，可以编译 `fincore_e2e_benchmark` 并运行编排脚本（需准备上游 `fincore v0.5.2` 的 Python 环境）：

```bash
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --target fincore_e2e_benchmark -j8
python tools/run_v052_e2e_benchmarks.py \
  --candidate-bin build-release/fincore_e2e_benchmark \
  --fincore-root ../fincore \
  --pairs 10 \
  --include-stage-breakdowns \
  --output-json /tmp/fincore_i10_e2e.json
```

## 如何选择和参与

如果现有工作流主要在 Python 中进行，经过 `v0.5.2` 向量化升级后的 Python fincore 依然是直接且快速的入口。如果希望把分析能力嵌入 C++ 程序，或者需要高频批量运行滚动绩效、多因子横截面研究、组合归因、二阶 QP 有效前沿与离线报告生成，可以从 fincore_cpp 的一个小模块开始，先核对数据约定和结果，再测量自己业务中的耗时。

项目采用 MIT 许可证，依赖组件保留各自的许可证与声明。欢迎通过 Issue 提供最小复现、性能样本或功能需求，也欢迎提交改进。我们希望后续优化继续围绕具体工作量展开：减少重复计算与不必要的分配，保持严格编译与测试门禁，让结果保持可解释，并让每一次加速都有对应的正确性检查。

- [fincore_cpp 项目与 dev 分支](https://github.com/cloudQuant/fincore_cpp/tree/dev)
- [Python fincore 项目](https://github.com/cloudQuant/fincore)
- [fincore_cpp 问题反馈](https://github.com/cloudQuant/fincore_cpp/issues)
- [fincore_cpp 许可证](https://github.com/cloudQuant/fincore_cpp/blob/dev/LICENSE)
