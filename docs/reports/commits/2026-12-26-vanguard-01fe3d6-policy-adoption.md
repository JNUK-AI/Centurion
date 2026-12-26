# Vanguard 01fe3d6 Upgrade: Stateful Differential Fuzzing and Fault-Injection Resilience

## Executive Summary

This engineering report documents upgrading `tools/vanguard` from `ef3c1d3` to `01fe3d6` and adopting its applicable verification policies in `vanguard.toml`. Centurion enables `require_stateful_differential_fuzz = true` with `min_stateful_fuzz_runs = 5000` through `tests/fuzz/fuzz_stateful_differential.cpp`. Centurion also enables `require_resilience_rollback_gates = true` with `min_resilience_fault_gates = 1` through `tests/unit/test_resilience_fault_injection.cpp`, registered as `resilience.fault_injection` in `CMakeLists.txt`. Option `require_bmc_mutator_coverage` remains `false` because the `16` mutator-declaring compiler headers under `include/compiler/` define out-of-line STL-backed compiler passes. Existing `require_bmc_component_linkage` remains strictly enforced across all `36/36` `BMC` harnesses. Across `5` non-report files (`+499` / `-1` lines, `Delta = +498` LOC), `sysml-verify . build` passes `12` gates across `11/11` categories with `0` waivers.

## Architecture and Verification Flow

Upgrading the submodule unlocks opt-in fuzz and fault-injection policies enforced inside the `11/11` zero-waiver test matrix.

```mermaid
flowchart LR
    Sub["tools/vanguard (01fe3d6)"] --> Cfg["vanguard.toml & CMakeLists.txt"]
    Cfg --> Fuzz["fuzz_stateful_differential (-runs=5000)"]
    Cfg --> Fault["resilience.fault_injection (4 Suites)"]
    Fuzz --> Matrix["Test Matrix: 12 Gates, 11/11, 0 Waivers"]
    Fault --> Matrix
```

## Mathematical and Quantitative Churn Model

For every fuzz input sequence of length $N$ executing operations on a compiler subsystem and its reference shadow model, differential soundness requires:

$$
\forall k \in \{0, \dots, N - 1\}, \qquad \text{State}_k = \text{Shadow}_k
$$

Across the `5` non-report files (`1` submodule pointer, `1` manifest, `1` CMake file, `1` fuzz target, and `1` resilience test), net line delta and average churn are:

$$
\Delta L = 499 - 1 = 498\ \text{LOC}, \qquad \mu_L = \frac{499 + 1}{5} = 100.00\ \text{LOC/file}
$$

## Quantitative Breakdown and Visualisations

The chart below shows the added lines across the four groups updated for Vanguard `01fe3d6`.

```mermaid
xychart-beta
    title "Vanguard 01fe3d6 Adoption Added Lines (LOC)"
    x-axis ["Fuzz Target", "Resilience Test", "Manifest & CMake", "Submodule"]
    y-axis "Added Lines" 0 --> 250
    bar [234, 219, 45, 1]
```

| Subsystem | Files | Key Changes |
| :--- | ---: | :--- |
| `tests/fuzz` | 1 | Added `fuzz_stateful_differential.cpp` (`+234` lines, `8` stateful ops, `-runs=5000`) |
| `tests/unit` | 1 | Added `test_resilience_fault_injection.cpp` (`+219` lines, rollback, IR/MIR/ELF, and CLI faults) |
| `vanguard.toml` & `CMakeLists.txt` | 2 | Enabled both policies and registered `resilience.fault_injection` (`+45` lines) |
| `tools/vanguard` | 1 | Advanced submodule pointer from `ef3c1d3` to `01fe3d6` (`+1` / `-1` lines) |

## Verification Evidence

| Check | Command | Result |
| :--- | :--- | :--- |
| `clang++` build | `cmake --build build -j` | Pass (`-Werror -Wdocumentation`) |
| Fault-injection suite | `ctest --test-dir build -L resilience_fault` | Pass (`0.01 s`, `1/1`) |
| Format, `DAG`, `STE100`, Doxygen | `format`, `dag`, `ste100`, `doxygen . build` | Pass (`295` files, `35` `STE100`, `1822` decls `100%` documented) |
| Clean Code and `MISRA C++:2023` | `python3 tools/vanguard/vanguard.py code-standards .` | Pass (`python=7`, `cpp=227`, `cpp23_exemptions=0`, `findings=0`) |
| Full `sysml-verify` (`01fe3d6`) | `python3 tools/vanguard/vanguard.py sysml-verify . build` | Pass (`8m29s`, `fuzz_and_sanitisers` `18` checks, `resilience_fault_injection` `1` check, `12` gates, `11/11`, `0` waivers) |
