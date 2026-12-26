# Phase 004: Ring-0 x86-64 Hardening: Global Stack Canaries and Strict No-SSE Enforcement

[Back to Plan Index](../PLAN.md) | Previous: [Phase 003](./phase-003.MD) | Next: [Phase 005](./phase-005.MD)

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `004` |
| Title | `Ring-0 x86-64 Hardening: Global Stack Canaries and Strict No-SSE Enforcement` |
| Covered Regions | `R4` |
| Prerequisite Phases | `003` |
| Assigned Requirement Deltas | `REQ-SYSV-3.2.2-03`, `REQ-SYSV-3.2.2-03-L01`, `REQ-SYSV-3.2.2-03-L02`, `REQ-SDM-2.2-03`, `REQ-SDM-2.2-03-L01`, `REQ-SDM-2.2-03-L02` |
| Status | `COMPLETE` |

## Objective

Implement global stack-protector canary instrumentation (`-fstack-protector-strong -mstack-protector-guard=global`) and strict GP-only no-SSE enforcement (`-mno-sse`, `-mno-sse2`, `-mno-mmx`) in `X64Machine` and `MIRVerifier` so Ring-0 code enforces VictoriOS `ChaCha20` stack-canary protection and never faults under lazy FPU ownership (`CR0.TS = 1`).

## Entry Criteria

- Phase `003` exit criteria verified and green.
- Failing TDD unit tests added for stack-canary frame slot ordering (`[rbp - 8]`), corrupted-canary `__stack_chk_fail` trap execution, variadic prologue no-`XMM` emission under `disableSse`, and `MIRVerifier` rejection of `XMM` operands under `disableSse`.

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-SYSV-3.2.2-03` | `None` | `R4` | `X64Module shall emit global stack-protector canary checks around protected stack frames while preserving 16-byte stack alignment.` | `include/compiler/x64, src/compiler/x64 (modified)` | `unit`, `security`, `smoke`, `SMT`, `BMC` |
| `REQ-SYSV-3.2.2-03-L01` | `REQ-SYSV-3.2.2-03` | `R4` | `X64Machine.hpp shall declare stack-protector frame metadata on X64Function descriptors.` | `include/compiler/x64/X64Machine.hpp (modified)` | `unit`, `security`, `BMC` |
| `REQ-SYSV-3.2.2-03-L02` | `REQ-SYSV-3.2.2-03` | `R4` | `X64Machine.cpp shall load global __stack_chk_guard canaries in prologues, verify them before returns, and trap via __stack_chk_fail.` | `src/compiler/x64/X64Machine.cpp (modified)` | `unit`, `security`, `smoke`, `SMT`, `BMC` |
| `REQ-SDM-2.2-03` | `None` | `R4` | `X64Module shall suppress XMM register emission and reject SSE operands when target SSE generation is disabled.` | `src/compiler/x64 (modified)` | `unit`, `security`, `smoke`, `SMT`, `BMC` |
| `REQ-SDM-2.2-03-L01` | `REQ-SDM-2.2-03` | `R4` | `X64Machine.cpp shall omit variadic XMM register saves and reject floating-point SSE lowering when disableSse is active.` | `src/compiler/x64/X64Machine.cpp (modified)` | `unit`, `smoke`, `BMC` |
| `REQ-SDM-2.2-03-L02` | `REQ-SDM-2.2-03` | `R4` | `MIRVerifier.cpp shall reject any XMM operand or SSE mnemonic when TargetInfo::disableSse is active.` | `src/compiler/x64/MIRVerifier.cpp (modified)` | `unit`, `security`, `resilience`, `SMT`, `BMC` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Apply these model updates before editing implementation files:

- `models/sysml/requirements/abi_isa_elf_reqs.sysml`: Ensure `REQ-SYSV-3.2.2-03` and `REQ-SDM-2.2-03` are present with `@NormativeRef` citations (`System V AMD64 ABI` `3.2.2` and `Intel SDM` `Vol. 1 / 13.1`).
- `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml`: Promote `REQ-SYSV-3.2.2-03` (`L01..L02`) and `REQ-SDM-2.2-03` (`L01..L02`) to `status = "verified"` bound to `mir_red_zone_proof.py`, `mir_verifier_bmc.cpp`, and `tests/unit/test_victorios_kernel_bringup.cpp`.
- `verification/tcb_assumptions.md`: No change.

## Implementation Work Packages

Respect Clean Code limits (`<= 800` lines per file, `<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` cyclomatic complexity) and bounded leaf fan-out (`<= 1` file and `<= 10` symbols per leaf).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-004-01` | `ADD REQ-SYSV-3.2.2-03-L01` | `include/compiler/x64/X64Machine.hpp (modified)` | `X64Function::hasStackCanary`, `X64Function::canaryRbpOffset` (`2` fields) | Tag both fields with `@satisfies REQ-SYSV-3.2.2-03-L01`. |
| `WP-004-02` | `ADD REQ-SYSV-3.2.2-03-L02` | `src/compiler/x64/X64Machine.cpp (modified)` | `needsStrongStackProtector`, `[rbp - 8]` canary slot allocation in `layoutFunctionFrame`, `%r11` load/scrub in `emitPrologue`, `%r10`/`%r11` check in `emitEpilogueAndRet`, cold `call __stack_chk_fail` block (`<= 4` helpers) | Cite `REQ-SYSV-3.2.2-03-L02`; exclude `__stack_chk_fail` from self-instrumentation; keep `X64Machine.cpp` `<= 780` lines. |
| `WP-004-03` | `ADD REQ-SDM-2.2-03-L01` | `src/compiler/x64/X64Machine.cpp (modified)` | Skip variadic `XMM0..XMM7` RSA saves in `emitPrologue` when `ctx.target.disableSse` is `true` (`1` guard) | Cite `REQ-SDM-2.2-03-L01`. |
| `WP-004-04` | `ADD REQ-SDM-2.2-03-L02` | `src/compiler/x64/MIRVerifier.cpp (modified)` | `isSseInstructionOrOperand` check inside `verifyInstruction` and `verifyFunction` (`2` helpers) | Cite `REQ-SDM-2.2-03-L02`; verify canary slot `canaryRbpOffset == -8` sits strictly above deeper `Alloca` offsets and within `frameSizeBytes`. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -R "x64_mir_elf|phase1_backend|victorios"` | All Phase 004 leaves | Valid canary execution returns `0`; simulated stack buffer overflow invokes `__stack_chk_fail`; `disableSse` variadic function emits `0` `XMM` instructions. |
| `security` | `objdump -d -M intel` audit + `MIRVerifier` negative tests | `REQ-SYSV-3.2.2-03-L02`, `REQ-SDM-2.2-03-L02` | Canary secret scrubbed (`xor r11, r11`), `0` `XMM` operands accepted under `disableSse`, `0` red-zone offsets. |
| `smoke` | `ctest --test-dir build -L smoke` | `REQ-SYSV-3.2.2-03`, `REQ-SDM-2.2-03` | Freestanding QEMU kernel smoke test boots cleanly with `-mno-sse2`. |
| `ste100` & `code-standards` | `python3 tools/vanguard/vanguard.py ste100 . && python3 tools/vanguard/vanguard.py code-standards .` | Modified files | Zero STE100, `CC-009` (`<= 800` lines), or `MISRA C++:2023` findings. |
| Formal Proof (`Z3` / `ESBMC`) | `verification/smt/mir_red_zone_proof.py`, `verification/bmc/mir_verifier_bmc.cpp` | `REQ-SYSV-3.2.2-03`, `REQ-SDM-2.2-03` | `Z3` proves `allocaOff + allocaSize <= -8`, `frameSizeBytes % 16 == 0`, and mutant `sat`; `ESBMC` verifies `MIRVerifier` no-SSE and canary invariants with failing vacuity probe. |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | All Phase 004 leaves | Zero orphan symbols or ABI mismatches (`X64Mnemonic` enum unchanged). |

Explicit project waivers in `vanguard.toml` remain active for `usability` and `accessibility`.

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| Prologue/epilogue canary check clobbers incoming argument registers (`%rdi..%r9`, `%al`) or return registers (`%rax`, `%rdx`) | `High` | Restrict canary temporaries exclusively to caller-saved `%r11` (prologue) and `%r10`/`%r11` (epilogue). |
| Instrumenting `__stack_chk_fail` causes infinite recursion on canary failure | `High` | Skip canary instrumentation when `ssaFn.symbolName == "__stack_chk_fail"`. |
| `X64Machine.cpp` (`696` lines) approaches `800`-line `CC-009` ceiling | `Medium` | Keep canary helpers modular (`<= 65` lines) or place frame-canary emission helpers in `X64LowerMemAndCall.cpp` (`446` lines) if needed. |

- **Rollback Strategy:** Disable stack-canary emission via `-fno-stack-protector` while isolating any frame-offset issue, or revert Phase 004 edits cleanly.

## Exit Criteria Checklist

- [x] `SysML` v2 traceability updated to `verified` for `REQ-SYSV-3.2.2-03` and `REQ-SDM-2.2-03`.
- [x] Disassembly of all `11` compiled VictoriOS kernel `.o` files shows `0` `XMM` instructions and valid `__stack_chk_guard` / `__stack_chk_fail` checks.
- [x] `MIRVerifier` formal `Z3` and `ESBMC` proofs pass (including vacuity failure check).
