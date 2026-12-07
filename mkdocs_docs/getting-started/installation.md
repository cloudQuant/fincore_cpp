# Installation & CMake Packaging

`fincore_cpp` uses standard modern CMake (`3.25+`) and requires a C++23-capable compiler. It builds cleanly on **Linux (`x86_64` / `aarch64`)**, **macOS (`arm64` / `x86_64`)**, and **Windows (`x86_64` MSVC)**.

## Toolchain Requirements

| Requirement | Minimum Supported Version | Tested Reference Toolchain |
| --- | --- | --- |
| **CMake** | `3.25` | `3.30+` |
| **LLVM Clang / AppleClang** | Clang `17+` / AppleClang `16+` | AppleClang `17`, LLVM Clang `19` |
| **GCC** | `13+` | GCC `13` / `14` (`ubuntu-latest`) |
| **MSVC** | `19.40+` (VS 2022 `17.10+`) | MSVC `19.42` (`windows-latest`, `/utf-8`) |
| **Python** *(optional)* | `3.11+` | Only for benchmark/oracle scripts & `verify_installed_package.py` |

## Pinned Dependencies

`fincore_cpp` pins exact commits for its third-party submodules under `third_party/`:

| Dependency | Component | Submodule Path | Pinned Commit / Version | License |
| --- | --- | --- | --- | --- |
| `cloudQuant/DataFrame` | Required (`core`) | `third_party/DataFrame` | `90aa4acf6437d5a34f7ab8dfb6e9250c3d53d230` | BSD-3-Clause |
| `cloudQuant/imgui` | Optional (`implot`) | `third_party/imgui` | `4e99c0ab1a28c2b3d1f250ec0266dbf1e455ef58` | MIT |
| `cloudQuant/implot` | Optional (`implot`) | `third_party/implot` | `7eeb9168d2e5e6b14e266d8782ecf7e649dfc3a4` | MIT |
| Apache ECharts | Embedded (`core`) | `assets/report/echarts.min.js` | `5.5.0` (`sha256: 42f8329d...`) | Apache-2.0 |

Clone the repository recursively so all submodules are populated at their exact commits:

```bash
git clone --recurse-submodules https://github.com/cloudQuant/fincore_cpp.git
cd fincore_cpp
```

If you already cloned without `--recurse-submodules`:

```bash
git submodule update --init --recursive
```

## Building from Source

=== "macOS / Linux"

    ```bash
    cmake -S . -B build \
      -DCMAKE_BUILD_TYPE=Release \
      -DFINCORE_BUILD_TESTING=ON \
      -DFINCORE_BUILD_IMPLOT=ON \
      -DFINCORE_ENABLE_STRICT_WARNINGS=ON \
      -DFINCORE_WARNINGS_AS_ERRORS=ON

    cmake --build build -j 8
    ctest --test-dir build --output-on-failure -j 8
    ```

=== "Windows (VS 2022 Developer PowerShell)"

    ```powershell
    cmake -S . -B build-win -G Ninja `
      -DCMAKE_BUILD_TYPE=Release `
      -DFINCORE_BUILD_TESTING=ON `
      -DFINCORE_BUILD_IMPLOT=ON `
      -DFINCORE_ENABLE_STRICT_WARNINGS=ON `
      -DFINCORE_WARNINGS_AS_ERRORS=ON

    cmake --build build-win --parallel 4
    ctest --test-dir build-win --output-on-failure -j 4
    ```

## Installing a Relocatable CMake Prefix

`fincoreConfig.cmake` resolves `DataFrame::DataFrame` automatically via `find_dependency(DataFrame CONFIG REQUIRED)`. To produce a self-contained, relocatable SDK directory (`$PREFIX`) that downstream projects can consume without keeping any source or build tree on disk, install `DataFrame` and `fincore` into the same prefix:

```bash
PREFIX="$PWD/stage-sdk"

# Step 1: Build and install pinned DataFrame into $PREFIX
cmake -S third_party/DataFrame -B build-df \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DHMDF_TESTING=OFF \
  -DHMDF_EXAMPLES=OFF \
  -DHMDF_BENCHMARKS=OFF
cmake --build build-df -j 8
cmake --install build-df --prefix "$PREFIX"

# Step 2: Build fincore against the installed DataFrame in $PREFIX
cmake -S . -B build-fincore \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$PREFIX" \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DFINCORE_DATAFRAME_SOURCE_DIR="" \
  -DFINCORE_BUILD_TESTING=OFF \
  -DFINCORE_BUILD_IMPLOT=ON
cmake --build build-fincore -j 8

# Step 3: Install headless 'fincore' component and optional 'implot' component
cmake --install build-fincore --prefix "$PREFIX" --component fincore
cmake --install build-fincore --prefix "$PREFIX" --component implot
```

!!! note "Component Isolation"
    - `--component fincore` installs `libfincore`, all public headers under `include/fincore/`, `fincoreConfig.cmake`, `fincoreConfigVersion.cmake`, `fincoreTargets.cmake`, `README.md`, and `LICENSE`.
    - `--component implot` additionally installs `fincoreImPlotTargets.cmake`, `fincore::implot`, `fincore::imgui`, `fincore::implot_vendor`, vendored ImGui/ImPlot headers under `include/fincore/third_party/`, and license files under `share/licenses/fincore/implot/`.

## CMake Configuration Options

| Option | Default | Effect |
| --- | --- | --- |
| `FINCORE_BUILD_TESTING` | `ON` | Enables CTest unit, regression, and package consumer tests (fetches GoogleTest unless pre-supplied via `FETCHCONTENT_SOURCE_DIR_GOOGLETEST`). |
| `FINCORE_BUILD_IMPLOT` | `OFF` | Builds the optional `fincore::implot` desktop visualization target. |
| `FINCORE_BUILD_IMPLOT_DEMO` | `OFF` | Builds the interactive GLFW + OpenGL3 ImPlot dashboard (`examples/implot_dashboard.cpp`); requires `FINCORE_BUILD_IMPLOT=ON`. |
| `FINCORE_ENABLE_STRICT_WARNINGS` | `ON` | Applies `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow` (Clang/GCC) or `/W4` (MSVC). |
| `FINCORE_WARNINGS_AS_ERRORS` | `OFF` | Applies `-Werror` or `/WX` to all `fincore` targets. |
| `FINCORE_ENABLE_ASAN` | `OFF` | Enables AddressSanitizer on `fincore` and source-built `DataFrame`. |
| `FINCORE_ENABLE_UBSAN` | `OFF` | Enables UndefinedBehaviorSanitizer on `fincore` and source-built `DataFrame`. |
| `FINCORE_ENABLE_ORACLE_CTEST` | `OFF` | Registers Python `fincore v0.5.2` cross-language oracle probe tests in CTest. |
| `FINCORE_DATAFRAME_SOURCE_DIR` | `third_party/DataFrame` | Path to a local `DataFrame` source tree; pass `""` to resolve an installed `DataFrame` via `find_package`. |
| `FINCORE_IMGUI_SOURCE_DIR` | `third_party/imgui` | Path to Dear ImGui source directory when `FINCORE_BUILD_IMPLOT=ON`. |
| `FINCORE_IMPLOT_SOURCE_DIR` | `third_party/implot` | Path to ImPlot source directory when `FINCORE_BUILD_IMPLOT=ON`. |

## Verifying Relocatable Installation Offline

The repository provides `tools/verify_installed_package.py`, which stages a clean build in `/tmp`, asserts that zero source or build paths leak into installed `.cmake` metadata, moves the installed prefix to a new location, deletes the source and build directories, and compiles/runs downstream consumers (`headless`, `implot`, `optional_missing`, and expected-failure negative checks):

```bash
python3 tools/verify_installed_package.py \
  --dataframe-source third_party/DataFrame \
  --imgui-source third_party/imgui \
  --imgui-head 4e99c0ab1a28c2b3d1f250ec0266dbf1e455ef58 \
  --implot-source third_party/implot
```
