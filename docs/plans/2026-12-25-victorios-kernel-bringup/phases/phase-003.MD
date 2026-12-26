# Phase 003: Freestanding Static Locals, Builtin Suppression, and Atomic Fetch Builtins

[Back to Plan Index](../PLAN.md) | Previous: [Phase 002](./phase-002.MD) | Next: [Phase 004](./phase-004.MD)

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `003` |
| Title | `Freestanding Static Locals, Builtin Suppression, and Atomic Fetch Builtins` |
| Covered Regions | `R3` |
| Prerequisite Phases | `002` |
| Assigned Requirement Deltas | `REQ-ITAN-3.3.2-01`, `REQ-ITAN-3.3.2-01-L01`, `REQ-ITAN-3.3.2-01-L02`, `REQ-CPP23-33.5-01`, `REQ-CPP23-33.5-01-L01`, `REQ-CPP23-33.5-01-L02` |
| Status | `COMPLETE` |

## Objective

Implement guardless function-local `static` initialisation under `-fno-threadsafe-statics` (`Itanium C++ ABI §3.3.2`), preserve freestanding symbol definitions under `-fno-builtin`, and complete semantic validation plus single-evaluation HIR lowering for post-operation `__atomic_*_fetch` builtins so all `11/11` VictoriOS kernel units compile and link cleanly with `ld.lld`.

## Entry Criteria

- Phase `002` exit criteria verified and green.
- Failing TDD tests added for `-fno-threadsafe-statics` (verifying zero `__cxa_guard_*` references and zero `LOCK CMPXCHG` guard loops), `-fno-builtin` `memcpy`/`memset` definitions, and `__atomic_add_fetch`/`__atomic_sub_fetch`/`__atomic_and_fetch`/`__atomic_or_fetch`/`__atomic_xor_fetch`.

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-ITAN-3.3.2-01` | `None` | `R3` | `HirModule shall emit guardless static-local initialisation when threadsafe statics are disabled and honour builtin suppression.` | `include/compiler/hir, src/compiler/hir (modified)` | `unit`, `integration`, `smoke`, `BMC` |
| `REQ-ITAN-3.3.2-01-L01` | `REQ-ITAN-3.3.2-01` | `R3` | `HIRStmtStatic.cpp shall emit direct byte-flag static initialisation without __cxa_guard runtime calls when noThreadsafeStatics is active.` | `src/compiler/hir/HIRStmtStatic.cpp (modified)` | `unit`, `smoke`, `BMC` |
| `REQ-ITAN-3.3.2-01-L02` | `REQ-ITAN-3.3.2-01` | `R3` | `ABIInfo.hpp shall expose target threadsafe-static and builtin-suppression queries to HIR lowering units.` | `include/compiler/hir/ABIInfo.hpp (modified)` | `unit`, `BMC` |
| `REQ-CPP23-33.5-01` | `None` | `R3` | `SemaModule and HirModule shall validate and lower post-operation atomic fetch builtins returning updated values.` | `src/compiler/sema, src/compiler/hir (modified)` | `unit`, `integration`, `SMT`, `BMC` |
| `REQ-CPP23-33.5-01-L01` | `REQ-CPP23-33.5-01` | `R3` | `SemaCoreCall1.cpp shall type-check __atomic_add_fetch, __atomic_sub_fetch, __atomic_and_fetch, __atomic_or_fetch, and __atomic_xor_fetch calls.` | `src/compiler/sema/SemaCoreCall1.cpp (modified)` | `unit`, `resilience`, `BMC` |
| `REQ-CPP23-33.5-01-L02` | `REQ-CPP23-33.5-01` | `R3` | `HIRExprBuiltins.cpp shall lower post-operation __atomic_*_fetch calls to atomic read-modify-write sequences returning the updated result.` | `src/compiler/hir/HIRExprBuiltins.cpp (modified)` | `unit`, `integration`, `SMT`, `BMC` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Apply these model updates before editing implementation files:

- `models/sysml/requirements/abi_isa_elf_reqs.sysml`: Ensure `REQ-ITAN-3.3.2-01` is present with `@NormativeRef` (`Itanium C++ ABI`, `volume = "Base"`, `clause = "3.3.2"`).
- `models/sysml/requirements/cpp23_sema_reqs.sysml`: Ensure `REQ-CPP23-33.5-01` is present with `@NormativeRef` (`ISO/IEC 14882:2024`, `volume = "Core"`, `clause = "4.7 / 33.5"`).
- `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml`: Promote `REQ-ITAN-3.3.2-01` (`L01..L02`) and `REQ-CPP23-33.5-01` (`L01..L02`) to `status = "verified"` bound to `abi_info_bmc.cpp`, `hir_verifier_bmc.cpp`, `ssa_translation_validation.py`, and `tests/unit/test_victorios_kernel_bringup.cpp`.
- `verification/tcb_assumptions.md`: No change.

## Implementation Work Packages

Respect Clean Code limits (`<= 800` lines per file, `<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` cyclomatic complexity) and bounded leaf fan-out (`<= 1` file and `<= 10` symbols per leaf).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-003-01` | `ADD REQ-ITAN-3.3.2-01-L02` | `include/compiler/hir/ABIInfo.hpp (modified)` | `ABIInfo::noThreadsafeStatics`, `ABIInfo::noBuiltin` (`2` methods) | Tag both methods with `@satisfies REQ-ITAN-3.3.2-01-L02`. |
| `WP-003-02` | `ADD REQ-ITAN-3.3.2-01-L01` | `src/compiler/hir/HIRStmtStatic.cpp (modified)` | Guardless byte-flag acquire/release helpers when `ctx.abi->noThreadsafeStatics()` is `true` (`<= 3` helpers) | Cite `REQ-ITAN-3.3.2-01-L01`; initialise static aggregates directly in global `.bss`/`.data` storage without stack temporaries. |
| `WP-003-03` | `ADD REQ-CPP23-33.5-01-L01` | `src/compiler/sema/SemaCoreCall1.cpp (modified)` | `isAtomicRmwBuiltin` and builtin folding guard when `noBuiltin` is active (`<= 2` helpers) | Cite `REQ-CPP23-33.5-01-L01`; validate pointer target, value conversion, and memory order. |
| `WP-003-04` | `ADD REQ-CPP23-33.5-01-L02` | `src/compiler/hir/HIRExprBuiltins.cpp (modified)` | Single-evaluation lowering for `__atomic_add_fetch`, `__atomic_sub_fetch`, `__atomic_and_fetch`, `__atomic_or_fetch`, and `__atomic_xor_fetch` (`<= 2` helpers) | Cite `REQ-CPP23-33.5-01-L02`; verify `HIRVerifier` passes on side-effecting operands. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -R "victorios|stage4_abi|sema_hir"` | All Phase 003 leaves | Non-zero executed tests, zero failures. |
| `integration` | `ctest --test-dir build -L integration` | `REQ-CPP23-33.5-01-L02`, `REQ-ITAN-3.3.2-01-L01` | Differential oracle matches `clang++` and `g++` for all five `__atomic_*_fetch` ops across `1 B..8 B` widths. |
| `smoke` | `ctest --test-dir build -L smoke` | `REQ-ITAN-3.3.2-01` | Freestanding `static` aggregate initialisation runs cleanly with `0` undefined runtime symbols. |
| `ste100` & `code-standards` | `python3 tools/vanguard/vanguard.py ste100 . && python3 tools/vanguard/vanguard.py code-standards .` | Modified files | Zero STE100, Clean Code, or `MISRA C++:2023` findings. |
| Formal Proof (`Z3` / `ESBMC`) | `verification/smt/ssa_translation_validation.py`, `verification/bmc/abi_info_bmc.cpp`, `verification/bmc/hir_verifier_bmc.cpp` | `REQ-ITAN-3.3.2-01`, `REQ-CPP23-33.5-01` | `Z3` soundness `unsat` + valid/mutant `sat`; `ESBMC` vacuity probes fail cleanly. |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | All Phase 003 leaves | Zero orphan symbols or traceability errors. |

Explicit project waivers in `vanguard.toml` remain active for `usability` and `accessibility`.

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| Double evaluation of `val` operand in `__atomic_sub_fetch(ptr, f(), order)` | `Medium` | Store `lowerExpr(call->args[1])` into a single HIR temporary slot before `FetchAdd`/`FetchSub` and post-operation addition/subtraction. |
| Large `static KernelState state {}` overflows `16 kB` kernel stack if materialised on stack | `High` | Confirm `HIRStmtStatic.cpp` writes zero/NSDMI fields directly to `makeGlobalAddr(meta.varSym)` with `0 B` local aggregate `Alloca`. |

- **Rollback Strategy:** Revert Phase 003 changes to `ABIInfo.hpp`, `HIRStmtStatic.cpp`, `SemaCoreCall1.cpp`, and `HIRExprBuiltins.cpp` if `HIRVerifier` or `SSAVerifier` rejects any lowered function.

## Exit Criteria Checklist

- [x] `SysML` v2 traceability updated to `verified` for `REQ-ITAN-3.3.2-01` and `REQ-CPP23-33.5-01`.
- [x] All `11/11` `../VictoriOS/kernel/*.cpp` units compile to `.o` at `-O2` and link with `ld.lld` (`0` undefined symbols).
- [x] `doxygen`, `ste100`, `code-standards`, and `sysml-verify` pass with exit code `0`.
