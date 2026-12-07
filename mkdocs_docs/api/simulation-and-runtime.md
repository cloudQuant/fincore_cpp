# Simulation, Data & Runtime API

## Stochastic Simulation & Stress Testing (`<fincore/simulation.hpp>`)

`<fincore/simulation.hpp>` includes the entire `fincore::simulation` domain:

| Header | Capabilities |
| --- | --- |
| `<fincore/simulation/parameters.hpp>` & `<fincore/simulation/correlation.hpp>` | Drift/volatility parameter estimation from historical `dataframe` returns and positive-definite Cholesky correlation decomposition. |
| `<fincore/simulation/paths.hpp>` | Single-asset and correlated multi-asset Geometric Brownian Motion (`GBM`) path generators backed by deterministic `mt19937` seeding (with strict non-finite parameter guards). |
| `<fincore/simulation/monte_carlo.hpp>` & `<fincore/simulation/result.hpp>` | `monte_carlo` simulation runner returning terminal wealth quantiles, simulated path matrices, and Monte Carlo `VaR` / `CVaR`. |
| `<fincore/simulation/bootstrap.hpp>` | `bootstrap_distribution` (both explicit index-matrix and seeded IID/block overloads) and fused single-pass `bootstrap_summary` (preserving sign on zero-volatility negative-mean series). |
| `<fincore/simulation/scenarios.hpp>` | Historical drawdown replay and parametric shock scenarios (`shock_returns`, multi-factor stress shocks). |

## Data Contracts, Snapshots & Extensions (`<fincore/data.hpp>`, `<fincore/extensions.hpp>`)

- **`<fincore/data/contracts.hpp>`**: Canonical schema validators for OHLCV bars, return frames, factor panels, and ISO-8601 UTC timestamp strings (`Z` and `+00:00` suffixes).
- **`<fincore/data/providers.hpp>`**: Offline provider descriptors with automatic redaction of URI userinfo (`user:pass@host`) and sensitive HTTP headers.
- **`<fincore/data/snapshots.hpp>`**: Content-addressed immutable data snapshots (`schema_version == 1`) with streaming SHA-256 digests and uint64/double CSV round-trip fidelity.
- **`<fincore/extensions/snapshot.hpp>` & `<fincore/extensions/discovery.hpp>`**: Deterministic C++ capability registration and immutable extension state snapshots.

## Runtime Sessions, Serialization & Artifact Bundles (`<fincore/runtime.hpp>`)

- **`<fincore/runtime/runtime.hpp>`**:
  - `fincore::builtin_catalog()` registers **48** high-level canonical operation IDs (covering scalar/rolling metrics, performance, portfolio, attribution, risk, optimization, simulation, factor preparation/analysis/research, and report builders).
  - `fincore::session` executes single requests (`run`) or flat ordered `plan` batches (`batch`), caching deterministic operation outputs by input semantic digest and rejecting calls after `close()`.
- **`<fincore/runtime/serialization.hpp>`**:
  - Deterministic JSON envelope (`"schema": "fincore.runtime_result"`, `"schema_version": 1`) encoding `int64`, exact IEEE-754 hex `$f64` `double` values (preserving `-0.0` and `NaN` payloads cleanly), `dataframe`, `report_document`, and `risk_validation_report`, hardened with RFC 3629 UTF-8 validation and bounded recursion depth.
- **`<fincore/runtime/utilities.hpp>`**:
  - `artifact_bundle` and `write_artifact_bundle(bundle, directory)` writing Schema v2 `.fincore-manifest.json` records with verified byte lengths, media types, provenance maps, and lowercase 64-hex SHA-256 digests.

## Version & Error Headers

- **`<fincore/version.hpp>`**: `version_string` (`"0.5.2"`), `pinned_version_string` (`"0.5.2"`), `pinned_oracle_commit` (`"3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb"`), and `fincore::version()`.
- **`<fincore/errors.hpp>`**: `fincore_error`, `error_info`, factory helpers (`validation_error`, `insufficient_data_error`, `data_alignment_error`, `numerical_error`, `input_contract_error`, `numerical_convergence_error`), and `handle_numerical_error`.
