# Phase 002: Constrained Class Template NTTP Instantiation and Canonical Record Refresh

[Back to Plan Index](../PLAN.md) | Previous: [Phase 001](./phase-001.MD) | Next: [Phase 003](./phase-003.MD)

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `002` |
| Title | `Constrained Class Template NTTP Instantiation and Canonical Record Refresh` |
| Covered Regions | `R2` |
| Prerequisite Phases | `001` |
| Assigned Requirement Deltas | `REQ-CPP23-13.8-03`, `REQ-CPP23-13.8-03-L01`, `REQ-CPP23-13.8-03-L02` |
| Status | `COMPLETE` |

## Objective

Fix semantic instantiation of concept-constrained class templates carrying concrete evaluated non-type template arguments (NTTPs). Ensure `SemaCoreType3.cpp` refreshes `canonicalType` to the instantiated concrete record node so `VfsMain.cpp` resolves `Ext2Fs<CachedBlockDevice<IpcBlockDevice, 256U>>` cleanly.

## Entry Criteria

- Phase `001` exit criteria verified and `build/` tests pass.
- `VfsMain.cpp` reproduces the constrained NTTP failure before this change (`red` TDD step).

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-CPP23-13.8-03` | `None` | `R2` | `SemaModule shall instantiate concept-constrained class templates carrying concrete non-type arguments and refresh canonical record types.` | `src/compiler/sema (modified)` | `unit`, `integration` |
| `REQ-CPP23-13.8-03-L01` | `REQ-CPP23-13.8-03` | `R2` | `SemaTemplateInstantiateHelpers.cpp shall classify concrete evaluated non-type template arguments as non-dependent during constrained class instantiation.` | `src/compiler/sema/SemaTemplateInstantiateHelpers.cpp (modified)` | `unit`, `integration` |
| `REQ-CPP23-13.8-03-L02` | `REQ-CPP23-13.8-03` | `R2` | `SemaCoreType3.cpp shall refresh canonicalType to the instantiated record node when resolving concrete class template specialisations.` | `src/compiler/sema/SemaCoreType3.cpp (modified)` | `unit`, `integration` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Phase `001` registers `REQ-CPP23-13.8-03` and leaves `L01..L02` in `models/sysml/requirements/cpp23_sema_reqs.sysml` and `models/sysml/requirements/atomic_leaf_reqs.sysml`. No additional `SysML` architecture or `TCB` edits are required for Phase `002`.

- `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml`: Flip `REQ-CPP23-13.8-03` and `L01..L02` to `status = "verified"` once Phase `002` tests pass.
- `verification/tcb_assumptions.md`: No change.

## Implementation Work Packages

Respect Clean Code limits (`<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` complexity), `MISRA C++:2023`, and leaf fan-out (`<= 1` file and `<= 10` symbols).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-002-01` | `ADD REQ-CPP23-13.8-03-L01` | `src/compiler/sema/SemaTemplateInstantiateHelpers.cpp (modified)` | `hasDependentTemplateArg` (`1` helper) | Delegate `BaseTypeKind::TemplateParam` checks to `isUnboundTemplateArg(arg)` so concrete values like `256U` pass as non-dependent. |
| `WP-002-02` | `ADD REQ-CPP23-13.8-03-L02` | `src/compiler/sema/SemaCoreType3.cpp (modified)` | `resolveTemplateRecordType` (`1` helper) | Refresh `canonicalType` to the instantiated concrete `StructDecl` name when resolving concrete specialisations such as `Ext2Fs<CachedBlockDevice<IpcBlockDevice, 256U>>`. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -R "sema|template|concepts"` | `REQ-CPP23-13.8-03-L01..L02` | New constrained NTTP test passes with zero regressions. |
| `integration` | Compile `../VictoriOS/userspace/vfs/VfsMain.cpp` at `-O2` | `REQ-CPP23-13.8-03` | `VfsMain.cpp` compiles cleanly (`17/17` Ring-3 TUs succeed). |
| `ste100` | `python3 tools/vanguard/vanguard.py ste100 .` | Docs, models, code | Zero style, British English, or `SI` unit violations. |
| `code-standards` | `python3 tools/vanguard/vanguard.py code-standards .` | Modified Sema files | Zero Clean Code or `MISRA C++:2023` violations. |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | Phase `002` leaves | Zero orphan symbols, zero component mismatches, and valid leaf bindings. |

`smoke`, `system`, `coverage`, `fuzz`, `performance`, `security`, and `resilience` run in Phase `005` for `11/11` zero-waiver test-matrix closure (`usability_ccc_cli` and `accessibility_ccc_cli` probe `{build_dir}/ccc`). Every `verified` Phase `002` trace binds a real `SMT`, `TLA+`, or `BMC` proof obeying Vanguard `ef3c1d3` hygiene rules.

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| Treating an unbound NTTP identifier as concrete skips deferred instantiation | `High` | Delegate strictly to `isUnboundTemplateArg(arg)` and add negative tests with dependent `template <size_t N>` wrappers. |
| Refreshing `canonicalType` prematurely invalidates recursive record lookup | `Medium` | Refresh only after concrete specialisation resolution succeeds and verify full `differential.clang_gcc_oracle` parity. |

- **Rollback Strategy:** Revert Phase `002` edits in `SemaTemplateInstantiateHelpers.cpp` and `SemaCoreType3.cpp` if any template or concept regression fails.

## Exit Criteria Checklist

- [x] `hasDependentTemplateArg` classifies concrete evaluated NTTPs as non-dependent via `isUnboundTemplateArg`.
- [x] `SemaCoreType3.cpp` refreshes `canonicalType` for resolved concrete class template specialisations.
- [x] `VfsMain.cpp` compiles cleanly at `-O2` with `ccc` (`17/17` VictoriOS Ring-3 TUs green).
- [x] Existing Sema, template, and concept unit tests pass with zero regressions.
- [x] `ste100`, `code-standards`, `doxygen`, `dag`, and `sysml-verify` exit with code `0`.
