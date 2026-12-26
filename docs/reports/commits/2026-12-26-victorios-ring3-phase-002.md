# Stage 2 Phase 002: Constrained Class NTTP Instantiation and Canonical Record Refresh

## Executive Summary

This engineering report documents Stage 2 Phase `002` of the VictoriOS freestanding Ring-3 PIE servers bring-up under Vanguard `ef3c1d3`. Model-first updates in `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml` promote `REQ-CPP23-13.8-03`, `REQ-CPP23-13.8-03-L01`, and `REQ-CPP23-13.8-03-L02` from `planned` to `verified`. In `src/compiler/sema/SemaTemplateInstantiateHelpers.cpp`, `hasDependentTemplateArg` now uses an iterative worklist that delegates to `isUnboundTemplateArg(*cur)`. In `src/compiler/sema/SemaCoreType3.cpp`, `refreshInstantiatedCanonicalType` refreshes stale `TemplateSpec` canonical types to concrete `Record` nodes. Updates extend `verification/bmc/sema_template_bmc.cpp` with `verifyConstrainedNttpDependencyRules()` and `tests/unit/test_victorios_ring3_servers.cpp` with `testPhase2ConstrainedClassNttpAndCanonicalRefresh()`. Unmodified `../VictoriOS/userspace/vfs/VfsMain.cpp` now compiles at `-O2 -fPIE`, completing `17/17` Ring-3 C++23 translation units across `7` non-report files (`+193` / `-12` lines, `Delta = +181` LOC).

## Architecture and Implementation Flow

Model-first `SysML` v2 trace updates precede C++23 changes in `sema`, followed by `BMC` verification, unit tests, and live `VfsMain.cpp` compilation.

```mermaid
flowchart LR
    Sysml["SysML Traceability (REQ-CPP23-13.8-03)"] --> Helpers["SemaTemplateInstantiateHelpers::hasDependentTemplateArg"]
    Sysml --> Core["SemaCoreType3::refreshInstantiatedCanonicalType"]
    Helpers --> Bmc["sema_template_bmc & unit.victorios_ring3_servers"]
    Core --> Bmc
    Bmc --> Gate["VfsMain.cpp (17/17 Ring-3 TUs) & Vanguard ef3c1d3"]
```

## Mathematical and Formal Dependency Model

Given template argument worklist $W$, type dependency predicate $D(T)$ checks whether any reachable node $u \in W$ satisfies unbound predicate $U(u)$ (`isUnboundTemplateArg`):

$$
D(T) = \exists u \in \text{Reachable}(T, W) : U(u)
$$

When instantiation yields a concrete `Record` for specialisation $T$, canonical refresh replaces stale `TemplateSpec` links with the interned record type:

$$
C'(T) = \text{intern}(\text{Record}(T))
$$

Across the `7` non-report files (`2` model, `1` plan, `2` `sema`, `1` `BMC`, and `1` unit test), net line delta and average churn are:

$$
\Delta L = 193 - 12 = 181\ \text{LOC}, \qquad \mu_L = \frac{193 + 12}{7} \approx 29.29\ \text{LOC/file}
$$

## Quantitative Breakdown and Visualisations

The chart below shows the added lines across the four subsystem groups touched in Stage 2 Phase `002`.

```mermaid
xychart-beta
    title "Phase 002 Added Lines by Subsystem (LOC)"
    x-axis ["Unit Tests", "Sema C++23", "BMC Harness", "SysML & Plan"]
    y-axis "Added Lines" 0 --> 140
    bar [126, 33, 25, 9]
```

| Subsystem | Files | Key Changes |
| :--- | ---: | :--- |
| `tests` | 1 | Added `testPhase2ConstrainedClassNttpAndCanonicalRefresh()` (`+126` / `-1` lines) |
| `src/compiler/sema` | 2 | Iterative `hasDependentTemplateArg` worklist and `refreshInstantiatedCanonicalType` (`+33` / `-2` lines) |
| `verification/bmc` | 1 | Added `verifyConstrainedNttpDependencyRules()` in `sema_template_bmc.cpp` (`+25` lines) |
| `models/sysml` & `docs/plans` | 3 | Promoted `REQ-CPP23-13.8-03` and leaves `L01`/`L02`; marked `phase-002.MD` `COMPLETE` (`+9` / `-9` lines) |

## Verification Evidence

| Check | Command | Result |
| :--- | :--- | :--- |
| `clang++` build | `cmake --build build -j` | Pass (`-Werror -Wdocumentation`) |
| CTest & differential oracle | `ctest --test-dir build` | Pass (`unit.sema_class_model` `0.47 s`, `unit.sema_templates_concepts` `1.13 s`, `unit.victorios_ring3_servers` `0.03 s`, `differential.clang_gcc_oracle` `26.45 s`) |
| Live `VfsMain.cpp` compile | `build/ccc -O2 -fPIE` on `../VictoriOS/userspace/vfs/VfsMain.cpp` | Pass (exit `0`, `745 kB` ELF64 object, `17/17` Ring-3 TUs, `../VictoriOS` clean) |
| Format, `DAG`, `STE100`, Doxygen | `format`, `dag`, `ste100`, `doxygen . build` | Pass (`293` files, `1820` decls `100%` documented) |
| Clean Code and `MISRA C++:2023` | `python3 tools/vanguard/vanguard.py code-standards .` | Pass (`python=7`, `cpp=227`, `cpp23_exemptions=0`, `findings=0`) |
| Pre-push `sysml-verify` (`ef3c1d3`) | `python3 tools/vanguard/vanguard.py sysml-verify . build` | Pass (`833` requirements, `11/11` disciplines, `0` waivers) |
