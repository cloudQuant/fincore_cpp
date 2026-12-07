# Native Usage, Packaging and Migration Notes

`fincore_cpp` is a native **C++23 / DataFrame** library aligned with upstream Python `fincore v0.5.2` (`3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb`). It has no Python bindings or `import fincore` runtime layer. Refer to the [online documentation](https://cloudquant.github.io/fincore_cpp/), [`CHANGELOG.md`](../../CHANGELOG.md), and the [Iteration 12 Open Code Review acceptance](../iterations/iteration-12-open-code-review/acceptance.md) for current compiler, sanitizer, package, and parity verification results.

## Build and install

CMake 3.25+ and a C++23 compiler (Clang 17+, AppleClang 16+, GCC 13+, or MSVC 19.40+) are required. Pin `DataFrame` to `90aa4acf6437d5a34f7ab8dfb6e9250c3d53d230` (`third_party/DataFrame`). Either provide an existing `DataFrame::DataFrame` target, let `FINCORE_DATAFRAME_SOURCE_DIR` default to `third_party/DataFrame` for a source build, or install `DataFrame` into your target prefix first so downstream CMake consumers can resolve `find_dependency(DataFrame CONFIG REQUIRED)` cleanly:

```sh
PREFIX=/path/to/prefix

cmake -S third_party/DataFrame -B dataframe-build \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DHMDF_TESTING=OFF -DHMDF_EXAMPLES=OFF -DHMDF_BENCHMARKS=OFF
cmake --build dataframe-build -j4
cmake --install dataframe-build --prefix "$PREFIX"

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$PREFIX" -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DFINCORE_DATAFRAME_SOURCE_DIR=""
cmake --build build -j4
ctest --test-dir build --output-on-failure -j4
cmake --install build --prefix "$PREFIX" --component fincore
```

The `fincore` component installs the core library, all public headers under `include/fincore/`, CMake config/version/targets (`fincoreConfig.cmake`, `fincoreConfigVersion.cmake`, `fincoreTargets.cmake`), embedded offline report assets, `README.md`, and `LICENSE`. GoogleTest is required only when `FINCORE_BUILD_TESTING=ON`; fully disconnected offline test builds can supply `FETCHCONTENT_SOURCE_DIR_GOOGLETEST`.

Enable `FINCORE_BUILD_IMPLOT=ON` (using `third_party/imgui` @ `4e99c0ab1a28c2b3d1f250ec0266dbf1e455ef58` and `third_party/implot` @ `7eeb9168d2e5e6b14e266d8782ecf7e649dfc3a4`, or custom `FINCORE_IMGUI_SOURCE_DIR` / `FINCORE_IMPLOT_SOURCE_DIR`) to build the optional desktop visualization adapter. Install that separate component with:

```sh
cmake --install build --prefix "$PREFIX" --component implot
```

Building the interactive desktop demo additionally requires `FINCORE_BUILD_IMPLOT_DEMO=ON` and platform window/OpenGL dependencies. Core headers never include or depend on GUI headers.

## Consume a relocated installed prefix

```cmake
cmake_minimum_required(VERSION 3.25)
project(consumer LANGUAGES CXX)

find_package(fincore 0.5 CONFIG REQUIRED COMPONENTS core OPTIONAL_COMPONENTS implot)

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE fincore::fincore)
```

Configure the consumer with `-DCMAKE_PREFIX_PATH=/relocated/prefix`. `fincoreConfig.cmake` resolves the installed `DataFrame` package automatically unless `DataFrame::DataFrame` already exists in the build. Consumers do not need either source checkout. GUI consumers request `COMPONENTS implot` (or check `fincore_implot_FOUND` after `OPTIONAL_COMPONENTS implot`) and link `fincore::implot`.

Executable public-only acceptance consumers live under `tests/consumer/`. `tools/verify_installed_package.py` builds in a fresh scratch root, relocates the installed prefixes, deletes all source and build trees, and runs headless, ImPlot, and negative component checks:

```sh
python3 tools/verify_installed_package.py \
  --dataframe-source third_party/DataFrame \
  --imgui-source third_party/imgui \
  --imgui-head 4e99c0ab1a28c2b3d1f250ec0266dbf1e455ef58 \
  --implot-source third_party/implot
```

C++ ABI compatibility across mismatched compilers or standard libraries is not guaranteed; build `DataFrame`, `fincore`, and downstream consumers with a compatible toolchain.

## Data, runtime and report contracts

- **Timestamps & Frames**: Timestamps are UTC nanoseconds (`fincore::timestamp`, `std::int64_t`); `fincore::utc_timestamp` constructs them. Labelled frames require sorted unique indices. Native numeric series columns are `double`; missing or mistyped DataFrame columns raise `fincore::fincore_error` (`input_error`). Multi-input alignment follows each API's declared strict, inner, or outer-drop-NaN policy. MWR is positional; XIRR sorts and aggregates UTC days and uses `/365`.
- **Owning Result Models & Thread Safety**: Result structs own their data. `portfolio_inputs` distinguishes absent (`std::nullopt`) from supplied-empty optional tables and deep-copies on ingestion and materialization. `analysis_context::summary()` synchronizes its lazy scalar cache via an internal `std::mutex` for concurrent `const` readers, and `bokeh_backend` / `plotly_backend` track `last_show_status()` via lock-free atomics.
- **Factor Pipeline**: Factor workflows follow `prepare_*` (or `materialize_pit_factor` → `prepare_pit_factor_data`) → `analyze_factor` → `build_factor_report` / chart projection; renderers consume pre-computed models without repeating analytical work. Full-universe `group_snapshots` remain distinct from per-subgroup `grouped_results`.
- **Runtime Catalog**: `builtin_catalog()` registers 48 canonical source operation IDs out of the 273 descriptors in `all_operations()`. `plan` is an ordered flat request list. `session` caches deterministic operations only, owns inputs/outputs, and rejects execution after `close()`.
- **Reports & Offline Assets**: Shared report schema v2 includes units, legends, and offline asset text. `report_html_options.language` accepts `"en"` or `"zh"`, localizing standard section/metric labels while preserving caller text and numeric values. The offline `echarts` backend embeds Apache ECharts 5.5.0 (`sha256: 42f8329d989b6f6539dd2b15bbdf0d82025762ac112fbb60dc57b27d7bcf3946`), while `inline_svg` renders dependency-free inline SVG charts.
- **Independent Version Domains**: Native CMake package ABI version (`0.5.2`, unified with pinned Python oracle `0.5.2`), runtime result JSON envelope (`schema_version = 1`), report document (`schema_version = 2`), factor fingerprint (`version = 2`), and artifact bundle manifest (`schema_version = 2`) are distinct version domains. Artifact bundle writers compute actual byte lengths and SHA-256 digests, reject unsafe or pre-existing paths, and clean up partial outputs on failure.

## Validation and migration boundaries

- **Sanitizers & Compiler Gates**: Enable `FINCORE_WARNINGS_AS_ERRORS=ON`, `FINCORE_ENABLE_ASAN=ON`, and `FINCORE_ENABLE_UBSAN=ON` in CI and pre-release checks. On macOS, use Homebrew LLVM Clang for full ASan+UBSan coverage if AppleClang lacks leak detection.
- **Intentional Native Boundaries**: Live network market-data SDKs, Python dynamic module discovery, PyMC posterior objects, and Matplotlib/Bokeh live Python artist objects are outside the native C++ scope. Native GARCH MLE rejects non-finite or zero-variance series after `NaN` cleaning, and IRR rejects roots whose normalized NPV residual exceeds `1e-10`. Native capability parity does not constitute a GIPS compliance claim.
