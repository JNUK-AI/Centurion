# Engineering Report: Ring3 Source Discovery

- **Date:** `2026-12-28`
- **Scope:** `8` non-report file(s), `+311` / `-75` lines (`Delta = +236` LOC)

## 1. Executive Summary

Centurion listed 17 Ring-3 sources. The VictoriOS boot image now needs 28 sources for eight executables.
The runner reads expanded CMake commands and validates the graph before compilation.
Discovery passed. The combined live run exposed a compiler failure before boot.

## 2. Architectural and Behavioural Analysis

```mermaid
flowchart LR
    Commit["Repository Diff"]
    S0["tools (1 files, +147/-72)"]
    Commit --> S0
    S1["tests (1 files, +104/-0)"]
    Commit --> S1
    S2["verification (2 files, +35/-0)"]
    Commit --> S2
    S3["(root) (2 files, +23/-1)"]
    Commit --> S3
    S4["models (2 files, +2/-2)"]
    Commit --> S4
    Gate["Verification Gates"]
    S0 --> Gate
    S1 --> Gate
    S2 --> Gate
    S3 --> Gate
    S4 --> Gate
```

```mermaid
sequenceDiagram
    autonumber
    participant Runner
    participant CMake
    participant Compiler as Centurion
    participant Linker
    Runner->>CMake: Configure in a temporary directory
    CMake-->>Runner: Expanded commands
    Runner->>Runner: Resolve boot files, link order and sources
    Runner->>Compiler: Compile and audit each object
    alt All objects pass
        Runner->>Linker: Link each ordered input list
    else Compilation fails
        Runner->>Runner: Stop before staging
    end
```

## 3. Mathematical and Scientific Formulation

Each executable supplies an ordered sequence of object inputs. Compile each distinct object once and preserve its position in every link.
The eight links require 33 object references. Six links share one memory implementation.

$$
N_{compile}=33-(6-1)=28, \\qquad N_{additional}=28-17=11
$$

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 311 - 75 = 236
$$

$$
\mu_L = 48.25\ \text{LOC/file}, \qquad \sigma_L = 71.77\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for ring3-source-discovery](figures/2026-12-28-ring3-source-discovery-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["tools", "tests", "verification", "(root)", "models"]
    y-axis "Changed Lines" 0 --> 220
    bar [219, 104, 35, 24, 4]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `tools` | 1 | +147 | -72 | 219 |
| `tests` | 1 | +104 | -0 | 104 |
| `verification` | 2 | +35 | -0 | 35 |
| `(root)` | 2 | +23 | -1 | 24 |
| `models` | 2 | +2 | -2 | 4 |

## 5. Verification Evidence

The command `python3 tests/freestanding/test_ring3_sources.py` passed four tests.
The main CTest run passed all 65 cases in 151.56 s. The matrix smoke tests cover discovery and the live kernel.
The separate command `python3 tools/verify_victorios_ring3.py --require-victorios` returned one at `VfsMain.cpp` against VictoriOS `c73f5d2`.
Centurion could not resolve `importTarEntry` in the lambda at `VfsCore.hpp` line 81.

An isolated probe checked each configured source with the same flags.
Ten sources passed and 18 produced the same unresolved name.
The probe linked six complete executables and verified the initial server guard.
Neither the file server nor the system interface server linked. The combined boot and utility tests did not run.
The previous runner also rejected `VfsMain.cpp` with this diagnostic.

## 6. Risks, Limitations, and Trade-Offs

The live command requires a trusted sibling and its CMake configuration dependencies.
The reader expects top-level custom commands for boot image staging, linking and compilation.
The reader uses Centurion flags and rejects invalid paths. The sibling fingerprint excludes ignored files.
The [open finding](../../../verification/escapes/ESC-2026-001.json) blocks publication until the combined checks pass.
Reverting restores an incomplete fixed list.
