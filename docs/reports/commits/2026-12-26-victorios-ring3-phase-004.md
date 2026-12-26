# Stage 2 Phase 004: Ring-3 PIE Stack Canaries, no_stack_protector Suppression, and TLS Guard

## Executive Summary

This engineering report documents Stage 2 Phase `004` of the VictoriOS freestanding Ring-3 PIE servers bring-up under Vanguard `01fe3d6`. Model-first updates append `MovFromFsDisp = 141` to `models/sysml/abi/x64_elf64.sysml` in lockstep with `include/compiler/x64/X64Machine.hpp`. Files `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml` promote `REQ-SYSV-3.2.2-04`, `REQ-SDM-2.2-04`, and leaves `L01..L02` (`6` traces) to `verified`. File `src/compiler/x64/X64Machine.cpp` (`796` lines `<= 800`) suppresses canaries when `noStackProtector` is true and emits `%fs:0x28` TLS or `GOTPCREL` global guard loads via `emitLoadStackCanaryGuard`. File `src/compiler/x64/X64EncoderInsts.cpp` encodes `MovFromFsDisp` to `64 4c 8b 1c 25 28 00 00 00`, and `src/compiler/x64/MIRVerifier.cpp` rejects invalid `MovFromFsDisp` instructions and canaries on `noStackProtector` functions. Two `BMC` harnesses and `tests/unit/test_victorios_ring3_servers.cpp` verify `11` non-report files (`+406` / `-57` lines, `Delta = +349` LOC).

## Architecture and Implementation Flow

Model-first `SysML` v2 ABI and trace updates precede backend lowering, encoding, verification, `BMC` harnesses, and live disassembly audits.

```mermaid
flowchart LR
    Sysml["SysML ABI (MovFromFsDisp=141) & Traces"] --> Lower["X64Machine & X64EncoderInsts"]
    Lower --> Mir["MIRVerifier"]
    Mir --> Verify["2 BMC Harnesses & Unit Tests"]
    Verify --> Gate["init.elf Security Audit & Vanguard 01fe3d6"]
```

## Mathematical and Formal Canary Invariant Model

Given strong protector flag $S$, global/TLS guard flags $G_g, G_t$, `noStackProtector` flag $N$, and buffer/variadic flag $B$, canary admission predicate $C$ is:

$$
C = S \land (G_g \lor G_t) \land \neg N \land B
$$

A `MovFromFsDisp` instruction passes static `MIRVerifier` validation iff 64-bit width $W_{64}$, `None` relocation $R_{\text{none}}$, register destination $D_{\text{reg}}$, and immediate source $S_{\text{imm}}$ hold:

$$
V_{\text{fs}} = W_{64} \land R_{\text{none}} \land D_{\text{reg}} \land S_{\text{imm}}
$$

Across the `11` non-report files (`3` model, `1` plan, `4` `x64`, `2` `BMC`, and `1` unit test), net line delta and average churn are:

$$
\Delta L = 406 - 57 = 349\ \text{LOC}, \qquad \mu_L = \frac{406 + 57}{11} \approx 42.09\ \text{LOC/file}
$$

## Quantitative Breakdown and Visualisations

The chart below shows the added lines across the four subsystem groups touched in Stage 2 Phase `004`.

```mermaid
xychart-beta
    title "Phase 004 Added Lines by Subsystem (LOC)"
    x-axis ["Unit Tests", "X64 Backend", "BMC Harnesses", "SysML & Plan"]
    y-axis "Added Lines" 0 --> 250
    bar [231, 107, 53, 15]
```

| Subsystem | Files | Key Changes |
| :--- | ---: | :--- |
| `tests` | 1 | Added `MovFromFsDisp`, suppression, TLS, and runtime guard mutation tests (`+231` / `-1` lines) |
| `include/compiler/x64` & `src/compiler/x64` | 4 | Added `MovFromFsDisp`, `noStackProtector`, `emitLoadStackCanaryGuard`, `emitSegDispLoad`, and `MIRVerifier` checks (`+107` / `-42` lines) |
| `verification/bmc` | 2 | Extended `mir_verifier_bmc.cpp` and `x64_encoder_bmc.cpp` (`+53` lines) |
| `models/sysml` & `docs/plans` | 4 | Added `MovFromFsDisp = 141`, promoted `6` traces, and marked `phase-004.MD` `COMPLETE` (`+15` / `-14` lines) |

## Verification Evidence

| Check | Command | Result |
| :--- | :--- | :--- |
| `clang++` build | `cmake --build build -j` | Pass (`80/80` targets, `-Werror -Wdocumentation`) |
| Targeted CTest & oracle | `ctest --test-dir build -R "victorios_ring3_servers\|victorios_kernel_bringup\|x64\|resilience.fault_injection\|clang_gcc_oracle"` | Pass (`6/6` including `unit.victorios_ring3_servers` `0.05 s`, `differential.clang_gcc_oracle` `26.33 s`) |
| Live disassembly audit | `objdump -d` on `init.elf` and `-mstack-protector-guard=tls` object | Pass (`initServerStackGuard` `0` canary ops, `user_init.o` `R_X86_64_GOTPCREL __stack_chk_guard-0x4`, TLS `64 4c 8b 1c 25 28 00 00 00`) |
| Format, `DAG`, `STE100`, Doxygen | `format`, `dag`, `ste100`, `doxygen . build` | Pass (`295` files, `35` `STE100`, `1823` decls `100%` documented) |
| Clean Code and `MISRA C++:2023` | `python3 tools/vanguard/vanguard.py code-standards .` | Pass (`python=7`, `cpp=227`, `cpp23_exemptions=0`, `findings=0`, `X64Machine.cpp` `796` lines) |
| Full `sysml-verify` (`01fe3d6`) | `python3 tools/vanguard/vanguard.py sysml-verify . build` | Pass (`8m29s`, `327` ABI `enum_values`, `12` gates, `11/11` categories, `0` waivers) |
