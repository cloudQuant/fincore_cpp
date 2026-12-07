# Quality Gates & CI/CD

Every commit and release of `fincore_cpp` is validated against five automated engineering gates enforced locally and in GitHub Actions (`.github/workflows/`).

## Automated Verification Gates

| Gate | Scope | Requirement |
| --- | --- | --- |
| **G1: Zero-Warning Build & Modularity** | `src/*.cpp`, `include/fincore/**/*.hpp` | `0` warnings under `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror` (Clang/GCC) and `/W4 /WX` (MSVC); every `.cpp` file under `src/` must be `<= 50,000` bytes (`122` files, max `46,605 B`). |
| **G2: Release + ImPlot + Oracle CTest** | `tests/unit/`, `tests/oracle/` | `100%` pass across all **1,122** CTest cases (including headless `fincore_implot_tests` and Python `v0.5.2` oracle probes when enabled). |
| **G3: Memory & UB Sanitizers** | `ASan` + `UBSan` (`RelWithDebInfo`) | `100%` pass across **1,118** sanitizer-instrumented tests with `detect_leaks=1:halt_on_error=1` and `print_stacktrace=1:halt_on_error=1`. |
| **G4: Toolchain, Package & Docs Integrity** | `tools/tests`, `verify_installed_package.py`, `mkdocs` | **86/86** Python benchmark/validator unit tests pass; relocated CMake `core` + `implot` consumer builds pass after deleting source/build trees; `mkdocs build --strict` exits `0` with zero warnings. |
| **G5: Cross-Language `v0.5.2` Parity & Speed** | `tools/run_v052_e2e_benchmarks.py` | **52/52** IEEE-754 & SHA-256 parity checks pass against Python `fincore v0.5.2` (`3a47321`). |

## GitHub Actions Workflows

1. **Continuous Integration (`.github/workflows/ci.yml`)**:
   - Runs on pushes to `dev` / `master`, tags `v*`, and pull requests.
   - Executes Release + ImPlot + `-Werror` builds, source-size hygiene checks, `ctest`, `tools/tests`, and `tools/verify_installed_package.py` on **Ubuntu** and **macOS**, an **ASan + UBSan** sanitizer suite on Ubuntu, a full **Windows MSVC** (`/W4 /WX`) Release + ImPlot + CTest job, and a strict **MkDocs documentation check** (`mkdocs build --strict`).
   - All third-party GitHub Actions are pinned to full 40-character commit SHAs with minimal `contents: read` permissions and `persist-credentials: false`.
2. **Online Documentation Deployment (`.github/workflows/docs.yml`)**:
   - Validates `mkdocs build --strict` on documentation pull requests and deploys the static Material for MkDocs site directly to **GitHub Pages** (`https://cloudquant.github.io/fincore_cpp/`) on pushes to `master` (or manual `workflow_dispatch`).
   - `.readthedocs.yaml` is also provided at the repository root for Read the Docs builds (`fail_on_warning: true`).
3. **Automated Release Packaging (`.github/workflows/release.yml`)**:
   - Triggered on SemVer release tags (`v[0-9]*`) and manual `workflow_dispatch`.
   - Builds, runs the full `ctest` suite, stages relocatable `DataFrame` + `fincore` (`core` + `implot`) SDK prefixes across **Linux (`x86_64`)**, **macOS (`arm64`)**, and **Windows (`x86_64`)**, smoke-tests downstream CMake consumption against each staged archive, generates `SHA256SUMS.txt`, and publishes the artifacts to GitHub Releases.

## Running All Local Gates Before Submitting a PR

```bash
# 1. Source file size ceiling check (all src/*.cpp <= 50,000 bytes)
python3 -c '
from pathlib import Path
oversized = [(p.as_posix(), p.stat().st_size) for p in Path("src").rglob("*.cpp") if p.stat().st_size > 50000]
assert not oversized, f"Oversized translation units: {oversized}"
print("All src/*.cpp files within 50 KB ceiling.")
'

# 2. Strict zero-warning Release + ImPlot build & CTest
cmake -S . -B build-check -DCMAKE_BUILD_TYPE=Release \
  -DFINCORE_BUILD_IMPLOT=ON -DFINCORE_WARNINGS_AS_ERRORS=ON
cmake --build build-check -j 8
ctest --test-dir build-check --output-on-failure -j 8

# 3. Python toolchain unit tests
python3 -m unittest discover -s tools/tests -v

# 4. Offline relocatable CMake package verification
python3 tools/verify_installed_package.py \
  --dataframe-source third_party/DataFrame \
  --imgui-source third_party/imgui \
  --imgui-head 4e99c0ab1a28c2b3d1f250ec0266dbf1e455ef58 \
  --implot-source third_party/implot

# 5. Strict MkDocs build verification
mkdocs build --strict
```
