# Phase 004: Ring-3 PIE Stack Canaries, no_stack_protector Suppression, and %fs:0x28 TLS Guard

[Back to Plan Index](../PLAN.md) | Previous: [Phase 003](./phase-003.MD) | Next: [Phase 005](./phase-005.MD)

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `004` |
| Title | `Ring-3 PIE Stack Canaries, no_stack_protector Suppression, and %fs:0x28 TLS Guard` |
| Covered Regions | `R4` |
| Prerequisite Phases | `003` |
| Assigned Requirement Deltas | `REQ-SYSV-3.2.2-04`, `REQ-SYSV-3.2.2-04-L01`, `REQ-SYSV-3.2.2-04-L02`, `REQ-SDM-2.2-04`, `REQ-SDM-2.2-04-L01`, `REQ-SDM-2.2-04-L02` |
| Status | `COMPLETE` |

## Objective

Synchronise `X64MnemonicValues` in `models/sysml/abi/x64_elf64.sysml` with `X64Mnemonic::MovFromFsDisp = 141`. Suppress stack canaries on `no_stack_protector` functions, support `%fs:0x28` TLS stack-protector guards alongside freestanding `-fPIE` global `__stack_chk_guard` checks, encode `MovFromFsDisp` bytes, and enforce static MIR invariants in `MIRVerifier.cpp`.

## Entry Criteria

- Phase `003` exit criteria verified and `8/8` VictoriOS Ring-3 PIE ELFs link cleanly.
- `models/sysml/abi/x64_elf64.sysml` currently ends `X64MnemonicValues` at `Fxrstor64 = 140`.

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-SYSV-3.2.2-04` | `None` | `R4` | `X64Module shall suppress stack canaries on no_stack_protector functions and support thread-local %fs:0x28 stack-protector guards.` | `include/compiler/x64, src/compiler/x64 (modified)` | `unit`, `security` |
| `REQ-SYSV-3.2.2-04-L01` | `REQ-SYSV-3.2.2-04` | `R4` | `X64Machine.hpp shall declare MovFromFsDisp and record noStackProtector metadata on X64Function descriptors.` | `include/compiler/x64/X64Machine.hpp (modified)` | `unit`, `abi` |
| `REQ-SYSV-3.2.2-04-L02` | `REQ-SYSV-3.2.2-04` | `R4` | `X64Machine.cpp shall suppress canaries when noStackProtector is true and emit thread-local %fs:0x28 canary checks when selected.` | `src/compiler/x64/X64Machine.cpp (modified)` | `unit`, `security` |
| `REQ-SDM-2.2-04` | `None` | `R4` | `X64Module shall encode FS-segment displacement loads and verify stack-canary frame invariants in MIR.` | `src/compiler/x64 (modified)` | `unit`, `security`, `SMT`, `BMC` |
| `REQ-SDM-2.2-04-L01` | `REQ-SDM-2.2-04` | `R4` | `X64EncoderInsts.cpp shall encode MovFromFsDisp with FS prefix 0x64, REX.W, SIB addressing, and 32-bit displacement.` | `src/compiler/x64/X64EncoderInsts.cpp (modified)` | `unit`, `security` |
| `REQ-SDM-2.2-04-L02` | `REQ-SDM-2.2-04` | `R4` | `MIRVerifier.cpp shall reject stack canaries on noStackProtector functions and invalid MovFromFsDisp instructions.` | `src/compiler/x64/MIRVerifier.cpp (modified)` | `unit`, `security`, `SMT`, `BMC` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Apply the ABI enum update before editing `X64Machine.hpp`:

- `models/sysml/abi/x64_elf64.sysml`: Append `attribute MovFromFsDisp : Integer = 141;` to `X64MnemonicValues` in lockstep with `[[abi.enums]]` tracking for `X64Mnemonic`.
- `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml`: Mark all `6` Phase `004` requirements `status = "verified"` after tests pass.
- `verification/tcb_assumptions.md`: No change.

## Implementation Work Packages

Respect Clean Code limits (`<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` complexity), `MISRA C++:2023`, and leaf fan-out (`<= 1` file and `<= 10` symbols).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-004-01` | `ADD REQ-SYSV-3.2.2-04-L01` | `include/compiler/x64/X64Machine.hpp (modified)` | `X64Mnemonic::MovFromFsDisp`, `X64Function::noStackProtector` (`2` symbols) | Keep `MovFromFsDisp` at ordinal `141` matching `X64MnemonicValues`. |
| `WP-004-02` | `ADD REQ-SYSV-3.2.2-04-L02` | `src/compiler/x64/X64Machine.cpp (modified)` | `needsStrongStackProtector`, `emitLoadStackCanaryGuard`, `emitPrologueCanaryStore`, `emitEpilogueCanaryCheck` (`4` helpers) | Deduplicate prologue and epilogue guard loads so `X64Machine.cpp` stays `<= 790` lines (`< 800`); suppress canaries when `ssaFn.noStackProtector` is true. |
| `WP-004-03` | `ADD REQ-SDM-2.2-04-L01` | `src/compiler/x64/X64EncoderInsts.cpp (modified)` | `tryEmitAtomicAndTls`, `emitSegDispLoad` (`2` helpers) | Emit `0x64`, `REX.W`, `0x8B`, `ModRM(0, reg, 4)`, `0x25`, and `disp32` for `MovFromFsDisp`. |
| `WP-004-04` | `ADD REQ-SDM-2.2-04-L02` | `src/compiler/x64/MIRVerifier.cpp (modified)` | `verifyInstruction`, `verifyFunction` (`2` helpers) | Reject `fn.noStackProtector && fn.hasStackCanary` and reject `MovFromFsDisp` with non-`Bits64` width or non-`RelocationKind::None`. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -R "x64|mir|encoder"` | `REQ-SYSV-3.2.2-04-L01..L02`, `REQ-SDM-2.2-04-L01..L02` | Disassembly, byte-encoding, canary pass/trap, and negative `MIRVerifier` tests pass. |
| `security` | `objdump -d` check on `-fPIE` global and `-mstack-protector-guard=tls` objects | `REQ-SYSV-3.2.2-04-L02`, `REQ-SDM-2.2-04-L01` | `initServerStackGuard()` emits `0` canary ops; buffer frames emit `%fs:0x28` or `GOT` global guard loads. |
| `ste100` | `python3 tools/vanguard/vanguard.py ste100 .` | Docs, models, code | Zero style, British English, or `SI` unit violations. |
| `code-standards` | `python3 tools/vanguard/vanguard.py code-standards .` | Modified x64 files | Zero Clean Code or `MISRA C++:2023` violations; `X64Machine.cpp` stays `<= 800` lines. |
| `BMC` linkage | `verification/bmc/mir_verifier_bmc.cpp`, `x64_encoder_bmc.cpp` | `X64Machine.hpp` | Bound `BMC` harnesses reference declared `X64Machine.hpp` symbols including `MovFromFsDisp` and `X64Function`. |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | Phase `004` leaves + `[[abi.enums]]` | Exact ordinal match (`MovFromFsDisp == 141`), zero component mismatches, and zero orphan symbols. |

Formal `Z3`/`ESBMC` updates (obeying `smt_hygiene.py` `REQ-VG-005-07` non-vacuous mutant checks) and full `smoke`/`system`/`performance`/`coverage` suites execute in Phase `005` for `11/11` zero-waiver closure.

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| `X64Machine.cpp` (`777` lines) exceeds `CC-009` (`800` lines) | `Medium` | Extract shared `emitLoadStackCanaryGuard` helper to keep `X64Machine.cpp` at or below `790` lines. |
| `-fPIE` `GOT` indirection mismatches `ld.lld -pie -Bsymbolic` for weak `__stack_chk_guard` | `High` | Test exact `LeaRip` with `GotPcRel` (`mov r11, [rip + __stack_chk_guard@GOTPCREL]`) under `ld.lld -pie -Bsymbolic` and verify runtime value load. |
| Existing Ring-0 `-mcmodel=kernel` stack canary output regresses | `Medium` | Verify `kernel.elf` canary sequences stay intact alongside `MovFromFsDisp` support. |

- **Rollback Strategy:** Revert Phase `004` edits in `models/sysml/abi/x64_elf64.sysml`, `X64Machine.hpp`, `X64Machine.cpp`, `X64EncoderInsts.cpp`, and `MIRVerifier.cpp`.

## Exit Criteria Checklist

- [x] `models/sysml/abi/x64_elf64.sysml` and `X64Machine.hpp` agree on `MovFromFsDisp = 141`.
- [x] `X64Machine.cpp` remains strictly at or below `800` lines (`CC-009`).
- [x] `no_stack_protector` functions emit zero stack-canary stores or epilogue checks.
- [x] `-mstack-protector-guard=tls` emits exact `mov r11, %fs:0x28` (`64 4c 8b 1c 25 28 00 00 00`).
- [x] `MIRVerifier.cpp` rejects invalid `MovFromFsDisp` instructions and canaries on `noStackProtector` functions.
- [x] `ste100`, `code-standards`, `doxygen`, `dag`, and `sysml-verify` exit with code `0`.
