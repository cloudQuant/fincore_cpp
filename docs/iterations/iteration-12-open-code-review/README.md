# 迭代 12：Alibaba Open Code Review（100% 文件覆盖率）高精复审与原子化修复计划

**版本：** R2（全量验收通过），2026-12-07（Asia/Tokyo / UTC+9）。  
**状态：** `ACCEPTED`（计划提交 `49a23a8`，`P151–P158` 共 8 个独立原子提交阶段全部完成并验证通过）。  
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

## 2. 经交叉验证确认并全部闭环修复的 8 项问题概览

1. **`OCR-01`（`High` | 阶段 `P151`，提交 `6af521b`）**：
   `src/metrics/perf_stats.cpp` 中 `calc_distribution_stats` 与 `src/portfolio/round_trips.cpp` 中 `rt_median` 消除 `NaN` 严格弱序排序 UB，并分别对齐 Python `fincore v0.5.2` `np.percentile` 传播语义与 `pandas` `skipna=True` 统计口径。
2. **`OCR-02`（`High` | 阶段 `P152`，提交 `b5cd3f9`）**：
   `src/viz/implot_backend.cpp` 全部 ImPlot 渲染适配器补齐非空、二维网格乘积容量、配对序列长度、单组柱状图刻度重载与浮点转 64 位整数上界守卫，新增无头 GTest 测试套件 `fincore_implot_tests`。
3. **`OCR-03`（`High` | 阶段 `P153`，提交 `c394c87`）**：
   `src/viz/plotly_document.cpp` 对热力图边界色标 `color_stops` 执行 `escape_xml(color)` 实体编码，阻断 `CWE-79` SVG/HTML 属性逃逸与脚本注入。
4. **`OCR-04`（`Medium` | 阶段 `P154`，提交 `57189fe`）**：
   `src/attribution/fama_french.cpp`、`src/portfolio/positions.cpp`、`src/portfolio/round_trips.cpp` 统一将缺失列与错型列异常收敛为公开 `fincore::input_error` 契约，杜绝底层 `hmdf::ColNotFound` 逃逸。
5. **`OCR-05`（`Medium` | 阶段 `P155`，提交 `c6defe7`）**：
   `bokeh_backend` 与 `plotly_backend` 将 `const` 方法共享状态升级为可拷贝/移动包装的无锁 `std::atomic<std::uint8_t>` 状态码，通过 8 线程并发读写 UBSan 验证。
6. **`OCR-06`（`Medium` | 阶段 `P156`，提交 `859a706`）**：
   `tools/run_paired_benchmarks.py`、`tools/run_benchmarks.py`、`tools/run_v052_e2e_benchmarks.py` 与 `benchmarks/alpha003_a_stocks/run_benchmark.py` 显式拦截 Python `bool` 子类化 `int` 数值混入漏洞。
7. **`OCR-07`（`Low-Medium` | 阶段 `P157`，提交 `d3f0507`）**：
   5 个单元测试套件的临时目录/文件升级为进程 PID + 单调时钟 + 原子序号唯一路径与 RAII 清理，消除工作目录污染与并行 `ctest -j8` 竞争。
8. **`OCR-08`（`Low-Medium` | 阶段 `P158`，当前收口提交）**：
   `.github/workflows/ci.yml` 增加 `timeout-minutes: 30`、`actions/checkout` 40 位 Commit SHA 锁定与 `persist-credentials: false`，补齐 `-DFINCORE_BUILD_IMPLOT=ON`、`tools/tests` 及可重定位安装包消费端验证门禁，并完成 Gate G1–G4 全量验收收口。

---

## 3. 文档导航

- **[详细复审发现与修复规范 (`findings.md`)](findings.md)**：逐条记录 `OCR-01..OCR-08` 的精确 `file:line` 源码证据、触发输入、假阳性剔除说明与最小向后兼容修复方案。
- **[原子阶段拆解、门禁与验收台账 (`acceptance.md`)](acceptance.md)**：记录 `P151–P158` 共 8 个独立原子提交阶段的回归测试、质量门禁（Gate G1–G4）结果与提交 SHA 台账。
