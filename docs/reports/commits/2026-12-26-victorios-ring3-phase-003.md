# Stage 2 Phase 003: Weak-Function Static Local COMDATs and HIR/SSA Guard Propagation

## Executive Summary

This engineering report documents Stage 2 Phase `003` of the VictoriOS freestanding Ring-3 PIE servers bring-up under Vanguard `01fe3d6`. Model-first updates in `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml` promote `REQ-ITAN-3.3.2-02`, `REQ-ARCH-SSA-02`, and leaves `L01..L03` (`8` traces) from `planned` to `verified`. Function `isWeakStaticOwnerFn` in `src/compiler/hir/HIRStmtStatic.cpp` now checks `fn->isWeak` so static locals and guards emit weak COMDAT linkage. Lowering propagates `noStackProtector` across `HIR.hpp`, `HIRDeclFunc.cpp`, `SSA.hpp`, and `SSA.cpp`. Function `inlineCallsInBlock` in `src/compiler/ssa/SSAOptimizerMem2RegInline.cpp` rejects inlining when caller and callee guard flags differ. Three `BMC` harnesses and `tests/unit/test_victorios_ring3_servers.cpp` verify `13` non-report files (`+269` / `-18` lines, `Delta = +251` LOC), linking all `8/8` unmodified VictoriOS Ring-3 PIE servers cleanly with `ld.lld`.

## Architecture and Implementation Flow

Model-first `SysML` v2 trace updates precede `HIR` and `SSA` edits, followed by `BMC` harnesses, unit tests, and live `ld.lld` linking.

```mermaid
flowchart LR
    Sysml["SysML Traces (+8 Verified)"] --> Hir["HIRStmtStatic & HIRDeclFunc"]
    Sysml --> Ssa["SSA & SSAOptimizerMem2RegInline"]
    Hir --> Verify["3 BMC Harnesses & Unit Tests"]
    Ssa --> Verify
    Verify --> Gate["8/8 VictoriOS PIE ELFs & Vanguard 01fe3d6"]
```

## Mathematical and Formal Linkage Model

Given TU-local flag $L$, weak flag $F_w$, inline/constexpr flag $F_i$, special-function flag $F_s$, and member-owner flag $F_m$, weak COMDAT linkage predicate $W$ is:

$$
W = \neg L \land (F_w \lor F_i \lor F_s \lor F_m)
$$

Given base inline eligibility $E$ and caller/callee `noStackProtector` flags $A_{\text{caller}}, A_{\text{callee}}$, leaf inlining guard $I$ is:

$$
I = E \land (A_{\text{caller}} = A_{\text{callee}})
$$

Across the `13` non-report files (`2` model, `1` plan, `6` `HIR`/`SSA`, `3` `BMC`, and `1` unit test), net line delta and average churn are:

$$
\Delta L = 269 - 18 = 251\ \text{LOC}, \qquad \mu_L = \frac{269 + 18}{13} \approx 22.08\ \text{LOC/file}
$$

## Quantitative Breakdown and Visualisations

The chart below shows the added lines across the four subsystem groups touched in Stage 2 Phase `003`.

```mermaid
xychart-beta
    title "Phase 003 Added Lines by Subsystem (LOC)"
    x-axis ["Unit Tests", "BMC Harnesses", "HIR & SSA C++23", "SysML & Plan"]
    y-axis "Added Lines" 0 --> 180
    bar [172, 60, 22, 15]
```

| Subsystem | Files | Key Changes |
| :--- | ---: | :--- |
| `tests` | 1 | Added weak COMDAT and cross-attribute inline rejection tests (`+172` / `-1` lines) |
| `verification/bmc` | 3 | Updated `hir_verifier_bmc`, `ssa_verifier_bmc`, and `ssa_optimizer_bmc` (`+60` lines) |
| `include/compiler` & `src/compiler` | 6 | Added `fn->isWeak` COMDAT check, `noStackProtector` fields, and inline guard (`+22` / `-2` lines) |
| `models/sysml` & `docs/plans` | 3 | Promoted `8` traces to `verified`; marked `phase-003.MD` `COMPLETE` (`+15` / `-15` lines) |

## Verification Evidence

| Check | Command | Result |
| :--- | :--- | :--- |
| `clang++` build | `cmake --build build -j` | Pass (`117/117` targets, `-Werror -Wdocumentation`) |
| CTest & differential oracle | `ctest --test-dir build -R "victorios_ring3_servers\|hir\|ssa\|clang_gcc_oracle"` | Pass (`5/5`, `26.47 s`) |
| Live VictoriOS Ring-3 link | `build/ccc -O2 -fPIE` + `ld.lld` (`17` TUs) | Pass (`8/8` PIE ELFs, `posix.elf` `993928 B`, `initServerStackGuard` out-of-line, `../VictoriOS` clean) |
| Format, `DAG`, `STE100`, Doxygen | `format`, `dag`, `ste100`, `doxygen . build` | Pass (`295` files, `35` `STE100`, `1822` decls `100%` documented) |
| Clean Code and `MISRA C++:2023` | `python3 tools/vanguard/vanguard.py code-standards .` | Pass (`python=7`, `cpp=227`, `cpp23_exemptions=0`, `findings=0`) |
| Full `sysml-verify` (`01fe3d6`) | `python3 tools/vanguard/vanguard.py sysml-verify . build` | Pass (`8m29s`, `833` reqs, `12` gates, `11/11` categories, `0` waivers) |
