# Phase 003: Weak-Function Static Local COMDAT Linkage and HIR/SSA Attribute Propagation

[Back to Plan Index](../PLAN.md) | Previous: [Phase 002](./phase-002.MD) | Next: [Phase 004](./phase-004.MD)

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `003` |
| Title | `Weak-Function Static Local COMDAT Linkage and HIR/SSA Attribute Propagation` |
| Covered Regions | `R3` |
| Prerequisite Phases | `002` |
| Assigned Requirement Deltas | `REQ-ITAN-3.3.2-02`, `REQ-ITAN-3.3.2-02-L01`, `REQ-ITAN-3.3.2-02-L02`, `REQ-ITAN-3.3.2-02-L03`, `REQ-ARCH-SSA-02`, `REQ-ARCH-SSA-02-L01`, `REQ-ARCH-SSA-02-L02`, `REQ-ARCH-SSA-02-L03` |
| Status | `COMPLETE` |

## Objective

Assign weak COMDAT linkage to static local variables and guards declared inside weak functions so multi-TU servers such as `posix.elf` link without duplicate `_ZZ__stack_chk_failE4kMsg` symbols. Propagate `noStackProtector` through `HIR` and `SSA` descriptors and reject unsafe cross-attribute leaf inlining inside `SSAOptimizerMem2RegInline.cpp`.

## Entry Criteria

- Phase `002` exit criteria verified and `17/17` Ring-3 translation units compile individually.
- Multi-TU linking of `posix.elf` reproduces duplicate `_ZZ__stack_chk_failE4kMsg` before this change (`red` TDD step).

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-ITAN-3.3.2-02` | `None` | `R3` | `HIRModule shall assign weak COMDAT linkage to static locals in weak functions and lower no_stack_protector function attributes.` | `include/compiler/hir, src/compiler/hir (modified)` | `unit`, `integration` |
| `REQ-ITAN-3.3.2-02-L01` | `REQ-ITAN-3.3.2-02` | `R3` | `HIRStmtStatic.cpp shall emit weak COMDAT linkage for static local storage and guards declared inside weak functions.` | `src/compiler/hir/HIRStmtStatic.cpp (modified)` | `unit`, `integration` |
| `REQ-ITAN-3.3.2-02-L02` | `REQ-ITAN-3.3.2-02` | `R3` | `HIRFunction in HIR.hpp shall declare the noStackProtector boolean attribute field.` | `include/compiler/hir/HIR.hpp (modified)` | `unit` |
| `REQ-ITAN-3.3.2-02-L03` | `REQ-ITAN-3.3.2-02` | `R3` | `HIRDeclFunc.cpp shall propagate FunctionDecl::noStackProtector onto lowered HIRFunction descriptors.` | `src/compiler/hir/HIRDeclFunc.cpp (modified)` | `unit` |
| `REQ-ARCH-SSA-02` | `None` | `R3` | `SSAModule shall preserve no_stack_protector function attributes on lowered SSA functions and block unsafe cross-attribute inlining.` | `include/compiler/ssa, src/compiler/ssa (modified)` | `unit`, `security` |
| `REQ-ARCH-SSA-02-L01` | `REQ-ARCH-SSA-02` | `R3` | `SSAFunction in SSA.hpp shall declare the noStackProtector boolean attribute field.` | `include/compiler/ssa/SSA.hpp (modified)` | `unit` |
| `REQ-ARCH-SSA-02-L02` | `REQ-ARCH-SSA-02` | `R3` | `SSA.cpp shall copy HIRFunction::noStackProtector onto lowered SSAFunction descriptors.` | `src/compiler/ssa/SSA.cpp (modified)` | `unit` |
| `REQ-ARCH-SSA-02-L03` | `REQ-ARCH-SSA-02` | `R3` | `SSAOptimizerMem2RegInline.cpp shall reject inlining when caller and callee noStackProtector attributes differ.` | `src/compiler/ssa/SSAOptimizerMem2RegInline.cpp (modified)` | `unit`, `security` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Phase `001` registers `REQ-ITAN-3.3.2-02`, `REQ-ARCH-SSA-02`, and leaves `L01..L03` under `models/sysml/requirements/`.

- `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml`: Mark all `8` Phase `003` requirements `status = "verified"` after tests pass.
- `verification/tcb_assumptions.md`: No change.

## Implementation Work Packages

Respect Clean Code limits (`<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` complexity), `MISRA C++:2023`, and leaf fan-out (`<= 1` file and `<= 10` symbols).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-003-01` | `ADD REQ-ITAN-3.3.2-02-L01` | `src/compiler/hir/HIRStmtStatic.cpp (modified)` | `isWeakStaticOwnerFn` (`1` helper) | Include `fn->isWeak` in `isWeakStaticOwnerFn` so weak-function static locals and guards emit weak COMDAT linkage. |
| `WP-003-02` | `ADD REQ-ITAN-3.3.2-02-L02` | `include/compiler/hir/HIR.hpp (modified)` | `noStackProtector` (`1` field) | Tag `HIRFunction::noStackProtector` with `@satisfies REQ-ITAN-3.3.2-02-L02`. |
| `WP-003-03` | `ADD REQ-ITAN-3.3.2-02-L03` | `src/compiler/hir/HIRDeclFunc.cpp (modified)` | `assignFunctionSymbol` (`1` helper) | Copy `fn->noStackProtector` onto `HIRFunction::noStackProtector`. |
| `WP-003-04` | `ADD REQ-ARCH-SSA-02-L01` | `include/compiler/ssa/SSA.hpp (modified)` | `noStackProtector` (`1` field) | Tag `SSAFunction::noStackProtector` with `@satisfies REQ-ARCH-SSA-02-L01`. |
| `WP-003-05` | `ADD REQ-ARCH-SSA-02-L02` | `src/compiler/ssa/SSA.cpp (modified)` | `buildFunction` (`1` helper) | Copy `hirFn.noStackProtector` onto `SSAFunction::noStackProtector`. |
| `WP-003-06` | `ADD REQ-ARCH-SSA-02-L03` | `src/compiler/ssa/SSAOptimizerMem2RegInline.cpp (modified)` | `inlineCallsInBlock` (`1` helper) | Skip inlining when `state.caller.noStackProtector != cit->second.noStackProtector`. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -R "hir|ssa"` | `REQ-ITAN-3.3.2-02-L01..L03`, `REQ-ARCH-SSA-02-L01..L03` | Weak static local COMDAT, attribute propagation, and inline rejection tests pass. |
| `integration` | Link all `9` `Posix*.cpp` objects into `posix.elf` with `ld.lld` | `REQ-ITAN-3.3.2-02-L01` | Zero duplicate `_ZZ__stack_chk_failE4kMsg` linker errors (`8/8` ELFs link). |
| `security` | Verify `initServerStackGuard()` stays out-of-line under `-O2` | `REQ-ARCH-SSA-02-L03` | Caller and callee with mismatched `noStackProtector` flags never inline. |
| `ste100` | `python3 tools/vanguard/vanguard.py ste100 .` | Docs, models, code | Zero style, British English, or `SI` unit violations. |
| `code-standards` | `python3 tools/vanguard/vanguard.py code-standards .` | Modified HIR and SSA files | Zero Clean Code or `MISRA C++:2023` violations. |
| `BMC` linkage | `verification/bmc/hir_verifier_bmc.cpp`, `ssa_verifier_bmc.cpp` | `HIR.hpp`, `SSA.hpp` | Both traced `.hpp` leaves expose at least one declared symbol referenced in their bound `BMC` harness. |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | Phase `003` leaves | Zero orphan symbols, zero component mismatches, and valid leaf bindings. |

`smoke`, `system`, `coverage`, `fuzz`, `performance`, and `resilience` run in Phase `005` for `11/11` zero-waiver test-matrix closure (`usability_ccc_cli` and `accessibility_ccc_cli` probe `{build_dir}/ccc`). Every `verified` Phase `003` trace binds a real `SMT`, `TLA+`, or `BMC` proof obeying Vanguard `ef3c1d3` hygiene rules.

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| Weak-function static local fix accidentally weakens non-weak local statics | `Medium` | Scope strictly to `fn->isWeak` inside `isWeakStaticOwnerFn` while keeping `fnIsLocal` returning `false`. |
| Inlining `noStackProtector` callee breaks caller stack canary semantics | `High` | Reject inlining on any mismatch `caller.noStackProtector != callee.noStackProtector` in `inlineCallsInBlock`. |

- **Rollback Strategy:** Revert Phase `003` edits in `HIRStmtStatic.cpp`, `HIR.hpp`, `HIRDeclFunc.cpp`, `SSA.hpp`, `SSA.cpp`, and `SSAOptimizerMem2RegInline.cpp`.

## Exit Criteria Checklist

- [x] Weak functions emit weak COMDAT linkage for block-scope static storage and guard variables.
- [x] `noStackProtector` propagates intact from `FunctionDecl` through `HIRFunction` to `SSAFunction`.
- [x] `SSAOptimizerMem2RegInline.cpp` rejects inlining across mismatched `noStackProtector` attributes.
- [x] All `8` VictoriOS Ring-3 PIE servers link cleanly with `ld.lld`.
- [x] `ste100`, `code-standards`, `doxygen`, `dag`, and `sysml-verify` exit with code `0`.
