# Stage 2 Phase 001: SysML Contracts, Guard Modes, and no_stack_protector Parsing

## Executive Summary

This engineering report documents Stage 2 Phase `001` of the VictoriOS freestanding Ring-3 PIE servers bring-up under Vanguard `ef3c1d3`. Model-first updates register all `31` Stage 2 `SysML` v2 requirements and traces (`11` Phase `001` `verified` with real proofs, `20` Phases `002..005` `planned`). Implementation adds `stackProtectorTlsGuard` across `TargetInfo` and `CompileOptions`, resolves freestanding global versus hosted TLS guard defaults in `CompilerDriver`, accepts `-mstack-protector-guard=tls` in `main.cpp`, and parses GNU and standard `no_stack_protector` function attributes without cross-declaration leakage. Three `BMC` harnesses and `unit.victorios_ring3_servers` verify the slice across `27` non-report files (`+1287` / `-15` lines, `Delta = +1272` LOC), passing `sysml-verify . build` (`833` requirements, `11/11` disciplines, `0` waivers).

## Architecture and Implementation Flow

Model-first `SysML` v2 updates precede C++23 edits across `target`, `driver`, and `parse`, followed by `BMC` header symbol-linkage updates, unit tests, and full Vanguard `ef3c1d3` verification.

```mermaid
flowchart LR
    Sysml["SysML v2 Models (+31 Req Deltas)"] --> Target["TargetInfo: stackProtectorTlsGuard"]
    Sysml --> Driver["CompilerDriver & main.cpp: Guard Modes + PIE"]
    Sysml --> Parse["Parser & ASTDecl: no_stack_protector Attr"]
    Target --> Bmc["3 BMC Harnesses + unit.victorios_ring3_servers"]
    Driver --> Bmc
    Parse --> Bmc
    Bmc --> Gate["Vanguard ef3c1d3: sysml-verify & 11/11 (0 Waivers)"]
```

## Mathematical and Formal Guard-Mode Model

Given freestanding flag $F$, strong stack-protector flag $S$, and mutually exclusive CLI guard selectors $C_g, C_t$ ($\neg(C_g \land C_t)$), `applyStackProtectorGuardMode` selects global guard $G_g$ and TLS guard $G_t$ as:

$$
G_t = C_t \lor (\neg F \land S \land \neg C_g), \qquad G_g = C_g \lor (F \land S \land \neg C_t), \qquad \neg(G_g \land G_t)
$$

Across the `27` non-report files (`10` model/plan, `12` compiler, `3` `BMC`, and `2` test/CMake), net line delta and average churn are:

$$
\Delta L = 1287 - 15 = 1272\ \text{LOC}, \qquad \mu_L = \frac{1287 + 15}{27} \approx 48.22\ \text{LOC/file}
$$

## Quantitative Breakdown and Visualisations

The chart below shows the added lines across the four subsystems touched in Stage 2 Phase `001`.

```mermaid
xychart-beta
    title "Phase 001 Added Lines by Subsystem (LOC)"
    x-axis ["SysML Models", "Compiler C++23", "Unit Test + CMake", "BMC Harnesses"]
    y-axis "Added Lines" 0 --> 1000
    bar [961, 95, 186, 38]
```

| Subsystem | Files | Key Changes |
| :--- | ---: | :--- |
| `models/sysml` | 9 | Registered `9` parents and `22` atomic leaves (`11` `verified`, `20` `planned`) |
| `target` & `driver` | 5 | Added `stackProtectorTlsGuard`, `applyStackProtectorGuardMode`, and `=tls`/`=global` CLI handling |
| `parse` | 7 | Added `FunctionDecl::noStackProtector`, `pendingNoStackProtector_`, and leak-free consume/reset |
| `verification/bmc` | 3 | Updated `target_diag_bmc`, `driver_options_bmc`, and `parser_bmc` with real symbol checks |
| `tests` & `CMakeLists.txt` | 2 | Added `unit.victorios_ring3_servers` (`177` lines) covering defaults, CLI flags, and attribute parsing |
| `docs/plans` | 1 | Marked `phases/phase-001.MD` `COMPLETE` with all exit criteria checked |

## Verification Evidence

| Check | Command | Result |
| :--- | :--- | :--- |
| `clang++` build | `cmake --build build -j` | Pass (`-Werror -Wdocumentation`) |
| Targeted CTest suites | `ctest --test-dir build -R "victorios_ring3_servers\|victorios_kernel_bringup\|target_and_diag\|parser\|driver"` | Pass (`6/6`, `0.43 s`) |
| Format, `DAG`, `STE100`, Doxygen | `format`, `dag`, `ste100`, `doxygen . build` | Pass (`293` files, `35` `STE100`, `1820` decls `100%` documented) |
| Clean Code and `MISRA C++:2023` | `python3 tools/vanguard/vanguard.py code-standards .` | Pass (`python=7`, `cpp=227`, `cpp23_exemptions=0`, `findings=0`) |
| Full `sysml-verify` (`ef3c1d3`) | `python3 tools/vanguard/vanguard.py sysml-verify . build` | Pass (`833` reqs, `652` symbols, `0` mismatches, `9/9` `SMT`, `6/6` `TLA+`, `36/36` `BMC`, `11/11` `0` waivers) |
