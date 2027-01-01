# CC-17 verification and bootstrap reuse

## Executive summary

Both local runs passed all 14 merge gates. The warm run saved 28 minutes and 15 seconds.
Each run passed 74 standard tests and 74 coverage tests. Both runs completed all 18 matrix gates in 11 categories without waivers.
Vanguard checked 938 requirement traces and ran the formal proofs.

## Quantitative results and method

Run `bash tools/benchmark_gates.sh` with the Fedora toolchain profile and a trusted VictoriOS checkout.
This pair used Centurion at `c66b5c4` with the working changes and Vanguard at `1860e8c` with the evidence changes.
The VictoriOS checkout used `4493203e5aad5e8761c5ce030f1542e70174ae90`.
The build budget was five workers. CTest used four workers. Each bootstrap used up to eight workers.

The first run used serial gate scheduling and an empty bootstrap cache.
The second run used concurrent independent gates and the populated cache. Both retained existing CMake build directories.
This single pair measures the combined change on a working host. Host load can vary.
The pair cannot establish clean build speed or the separate effect of scheduling.
The launcher test forwarded local compiler and test commands. Neither benchmark used a remote worker.

| Phase | Cold, s | Warm, s |
| --- | ---: | ---: |
| Formatting, directives and DAG | 1.855 | 1.926 |
| Clang and GCC builds | 0.384 | 0.195 |
| Standard tests | 1956.764 | 967.087 |
| Documentation, language and standards | 73.894 | 53.025 |
| Coverage and dashboard | 1899.779 | 1218.984 |
| Matrix | 294.522 | 291.971 |
| Formal verification | 110.228 | 109.987 |
| Sanitisers and fuzzing | 73.552 | 72.660 |
| Commit report | 0.163 | 0.154 |
| **Total wall time** | **4411.153** | **2716.000** |

$$100 \times (4411.153 - 2716.000) / 4411.153 = 38.43\%$$

### Bootstrap time within the test phases

The chart gives the standard and coverage bootstrap times in seconds.

```mermaid
xychart-beta
    title "Bootstrap duration"
    x-axis ["Standard cold", "Standard warm", "Coverage cold", "Coverage warm"]
    y-axis "Seconds" 0 --> 1100
    bar [1071.16, 98.42, 1010.14, 348.59]
```

## Architecture and invalidation analysis

```mermaid
flowchart LR
    A[Check inputs and object] -->|Match| B[Restore object]
    A -->|Miss or coverage obligation| C[Compile source]
    B --> D[Link each stage]
    C --> D
    D --> E[Compare hashes and run smoke tests]
    E -->|Pass and inputs stable| F[Store new evidence]
```

The warm standard run reused 155 of 166 objects at each stage.
The coverage run compiled all 166 sources with the instrumented compiler and reused 155 objects at stage three.
External dependencies caused conservative misses. The sampled preprocessor source included host headers under `/usr/include`.
Compiler and runtime hashes matched across runs. Each build reproduced its own fixed point.
All four live tests ran in both builds. The matrix validated the standard Ring 3, libc and native compiler receipts before reuse.

A two-source test reused both objects across an empty commit.
A change to a macro-only header rebuilt only its consumer and changed that object.
The preprocessor now records such headers even when they contribute no source lines.

## Verification evidence and conformance

The [scorecard](../../dashboard/conformance_scorecard.md) records 6221 passes from 16456 evaluated cases.
CC-16 recorded 6206 passes. No previous pass failed.
Fourteen new passes came from the 39 explicit-object cases. A host-header case recovered from a previous timeout.
The pure ISO count rose from 3502 to 3518 of 9286.
The suite recorded 10235 expected failures, including three timeouts, and 231 skips.
It reported no regressions, compiler crashes or runtime crashes. The regression baseline stayed unchanged.

The benchmark preceded integration with the upstream Vanguard proof and host build caches.
The standalone Vanguard branch uses older consumer fixtures. Its live tests rejected the current Centurion manifest.
An isolated copy passed 423 tests, the full matrix and formal verification with the recorded consumer data.
The workbench used Centurion `66aebea` and its pinned submodule. Migration used the dashboard from `9f91b5f`.
The Centurion merge runs used the current model and compiler.

### Publication check

The final merge run used Vanguard `4c2464a` and the same compiler and runtime hashes as the conformance run.
It passed all 14 gates in 2877.380 seconds.
Both CTest suites passed all 74 cases. The matrix passed all 18 checks without waivers.
