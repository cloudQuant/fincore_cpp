# `cloudQuant` Quantitative Research Ecosystem

`fincore_cpp` is part of the `cloudQuant` open-source quantitative trading and research stack, pairing rapid Python research workflows with deterministic, high-throughput native C++23 execution and evaluation engines.

| Project | Language | Role in the Ecosystem |
| --- | --- | --- |
| [**fincore**](https://github.com/cloudQuant/fincore) | Python 3.11+ | Canonical pure-Python quantitative performance, risk, attribution, optimization, and factor analytics platform (`v0.5.2`). Serves as the reference specification and cross-language oracle for `fincore_cpp`. |
| [**fincore_cpp**](https://github.com/cloudQuant/fincore_cpp) | C++23 | Native C++23 implementation of `fincore v0.5.2` built on `DataFrame`, delivering 2.1x–41.1x single-thread speedups, relocatable CMake packaging, offline HTML/XLSX/PDF reporting, and optional ImPlot desktop dashboards. |
| [**DataFrame**](https://github.com/cloudQuant/DataFrame) | C++23 | Columnar in-memory C++ DataFrame library providing the underlying `hmdf::StdDataFrame` tabular container pinned by `fincore_cpp`. |
| [**backtrader**](https://github.com/cloudQuant/backtrader) | Python | Actively maintained algorithmic-trading framework for multi-asset backtesting and live execution. |
| [**backtrader-skills**](https://github.com/cloudQuant/backtrader-skills) | Python | Offline strategy authoring, AST static review, and isolated child-process verification tooling for `backtrader`. |
| [**backtrader-mcp**](https://github.com/cloudQuant/backtrader-mcp) | Python | Local-first Model Context Protocol (MCP) server for immutable datasets, strategy drafts, and reproducible backtest runs. |
| [**backtrader_web**](https://github.com/cloudQuant/backtrader_web) | Vue 3 + FastAPI | "AI for Investor": web-based full-lifecycle strategy research, backtest analytics, paper trading, and live execution management platform. |
| [**backtrader-agent**](https://github.com/cloudQuant/backtrader-agent) | Python | Offline-first quantitative strategy agent runtime with content-addressed storage and hash-bound execution provenance. |

## Choosing Between Python `fincore` and C++23 `fincore_cpp`

- Choose **Python `fincore` (`pip install fincore`)** when your research pipeline lives in Jupyter, pandas, NumPy, or Python `backtrader`, and sub-second pure-Python `v0.5.2` vectorized analytics fit your iteration loop.
- Choose **C++23 `fincore_cpp` (`find_package(fincore 0.1 CONFIG REQUIRED)`)** when embedding portfolio/risk/factor analytics directly inside a C++23 backtester, risk server, or desktop workstation, or when evaluating thousands of equities and rolling/attribution sweeps at native memory bandwidth without a Python interpreter.
