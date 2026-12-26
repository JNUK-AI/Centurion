# Phase 001: Model-First SysML Contracts, Stack-Protector Guard Modes, and no_stack_protector Parsing

[Back to Plan Index](../PLAN.md) | Previous: None | Next: [Phase 002](./phase-002.MD)

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `001` |
| Title | `Model-First SysML Contracts, Stack-Protector Guard Modes, and no_stack_protector Parsing` |
| Covered Regions | `R1` |
| Prerequisite Phases | `None` |
| Assigned Requirement Deltas | `REQ-SYSV-3.5.1-03`, `REQ-SYSV-3.5.1-03-L01`, `REQ-SYSV-3.5.1-03-L02`, `REQ-ARCH-DRV-03`, `REQ-ARCH-DRV-03-L01`, `REQ-ARCH-DRV-03-L02`, `REQ-ARCH-DRV-03-L03`, `REQ-CPP23-9.12-01`, `REQ-CPP23-9.12-01-L01`, `REQ-CPP23-9.12-01-L02`, `REQ-CPP23-9.12-01-L03` |
| Status | `COMPLETE` |

## Objective

Update authoritative `SysML` v2 requirement and traceability models first for all Stage 2 deltas. Extend `TargetInfo`, `CompileOptions`, `CompilerDriver`, `main.cpp`, and declaration attribute parsing to support stack-protector guard modes (`global` and `tls`), `-fpie`/`-fno-pie`/`-fno-pic` options, and `no_stack_protector` attributes.

## Entry Criteria

- Baseline commit `b062f38` builds cleanly and passes all `61` CTest suites.
- Existing `SysML` v2 models pass `syster` and `python3 tools/vanguard/vanguard.py sysml-verify . build`.

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-SYSV-3.5.1-03` | `None` | `R1` | `TargetInfo shall record thread-local stack-protector guard selection and resolve freestanding default global guard behaviour.` | `include/compiler/target, src/compiler/target (modified)` | `unit`, `smoke` |
| `REQ-SYSV-3.5.1-03-L01` | `REQ-SYSV-3.5.1-03` | `R1` | `TargetInfo.hpp shall declare the stackProtectorTlsGuard boolean field on TargetInfo descriptors.` | `include/compiler/target/TargetInfo.hpp (modified)` | `unit` |
| `REQ-SYSV-3.5.1-03-L02` | `REQ-SYSV-3.5.1-03` | `R1` | `TargetInfo.cpp shall initialise stackProtectorTlsGuard to false across freestanding and hosted target profiles.` | `src/compiler/target/TargetInfo.cpp (modified)` | `unit` |
| `REQ-ARCH-DRV-03` | `None` | `R1` | `CompilerDriver shall parse stack-protector guard mode flags and resolve freestanding global versus thread-local canary modes.` | `include/compiler/driver, src/compiler/driver (modified)` | `unit`, `smoke`, `resilience` |
| `REQ-ARCH-DRV-03-L01` | `REQ-ARCH-DRV-03` | `R1` | `CompileOptions in CompilerDriver.hpp shall store explicit thread-local stack-protector guard selection flags.` | `include/compiler/driver/CompilerDriver.hpp (modified)` | `unit` |
| `REQ-ARCH-DRV-03-L02` | `REQ-ARCH-DRV-03` | `R1` | `CompilerDriver.cpp shall enable global stack-protector guards on freestanding targets unless thread-local guard mode is active.` | `src/compiler/driver/CompilerDriver.cpp (modified)` | `unit`, `smoke` |
| `REQ-ARCH-DRV-03-L03` | `REQ-ARCH-DRV-03` | `R1` | `The driver entry in main.cpp shall accept -mstack-protector-guard=tls, -fpie, -fno-pie, and -fno-pic options.` | `src/compiler/driver/main.cpp (modified)` | `unit`, `resilience` |
| `REQ-CPP23-9.12-01` | `None` | `R1` | `ParseModule shall record GNU and standard no_stack_protector function attributes on parsed AST declarations.` | `include/compiler/parse, src/compiler/parse (modified)` | `unit`, `resilience` |
| `REQ-CPP23-9.12-01-L01` | `REQ-CPP23-9.12-01` | `R1` | `FunctionDecl in ASTDecl.hpp shall declare the noStackProtector boolean attribute flag.` | `include/compiler/parse/ASTDecl.hpp (modified)` | `unit` |
| `REQ-CPP23-9.12-01-L02` | `REQ-CPP23-9.12-01` | `R1` | `Parser.hpp shall declare pending no_stack_protector attribute state for function declaration parsing.` | `include/compiler/parse/Parser.hpp (modified)` | `unit` |
| `REQ-CPP23-9.12-01-L03` | `REQ-CPP23-9.12-01` | `R1` | `ParserDeclAttr.cpp shall recognise GNU and standard no_stack_protector attributes during declaration attribute parsing.` | `src/compiler/parse/ParserDeclAttr.cpp (modified)` | `unit`, `resilience` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Apply these model updates before editing source files:

- `models/sysml/requirements/target_diag_reqs.sysml`: Add `REQ-SYSV-3.5.1-03` with `@NormativeRef` and direct `doc /* ... */`.
- `models/sysml/requirements/cpp23_eh_coro_mod_reqs.sysml`: Add `REQ-ARCH-DRV-03` with `@NormativeRef` and direct `doc /* ... */`.
- `models/sysml/requirements/cpp23_parse_type_reqs.sysml`: Add `REQ-CPP23-9.12-01` with `@NormativeRef` and direct `doc /* ... */`.
- `models/sysml/requirements/cpp23_sema_reqs.sysml`: Add planned parent `REQ-CPP23-13.8-03` for Phase `002`.
- `models/sysml/requirements/abi_isa_elf_reqs.sysml`: Add planned parents `REQ-ITAN-3.3.2-02`, `REQ-ARCH-SSA-02`, `REQ-SYSV-3.2.2-04`, and `REQ-SDM-2.2-04` for Phases `003` and `004`.
- `models/sysml/requirements/cpp23_compliance_reqs.sysml`: Add planned parent `REQ-CPP23-4.1-06` for Phase `005`.
- `models/sysml/requirements/atomic_leaf_reqs.sysml`: Add all `22` Stage 2 leaf `requirement def` blocks (`Phase 001` through `Phase 005`).
- `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml`: Add `@VerificationTrace` entries for all `9` parents and `22` leaves (`status = "planned"` until each phase completes).
- `models/sysml/architecture/pipeline.sysml`: Keep existing acyclic `DAG` edges unchanged.
- `verification/tcb_assumptions.md`: No change (`CENTURION-TCB-001` through `CENTURION-TCB-004` stay intact).

## Implementation Work Packages

Respect Clean Code limits (`<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` complexity), `MISRA C++:2023`, and leaf fan-out (`<= 1` file and `<= 10` symbols).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-001-01` | `ADD REQ-SYSV-3.5.1-03-L01` | `include/compiler/target/TargetInfo.hpp (modified)` | `stackProtectorTlsGuard` (`1` field) | Tag `stackProtectorTlsGuard` with `@satisfies REQ-SYSV-3.5.1-03-L01`. |
| `WP-001-02` | `ADD REQ-SYSV-3.5.1-03-L02` | `src/compiler/target/TargetInfo.cpp (modified)` | `TargetInfo::forVictoriosKernel`, `TargetInfo::forVictoriosUserspace`, `TargetInfo::forLinuxHost` (`3` methods) | Leave `DataLayout::lp64` untouched; initialise `stackProtectorTlsGuard` to `false`. |
| `WP-001-03` | `ADD REQ-ARCH-DRV-03-L01` | `include/compiler/driver/CompilerDriver.hpp (modified)` | `stackProtectorTlsGuard`, `explicitStackProtectorGuard` (`2` fields) | Tag both new `CompileOptions` fields with `@satisfies REQ-ARCH-DRV-03-L01`. |
| `WP-001-04` | `ADD REQ-ARCH-DRV-03-L02` | `src/compiler/driver/CompilerDriver.cpp (modified)` | `configureTargetInfo` (`1` helper) | Default `target.stackProtectorGlobalGuard = true` on freestanding targets unless `tls` guard mode is active. |
| `WP-001-05` | `ADD REQ-ARCH-DRV-03-L03` | `src/compiler/driver/main.cpp (modified)` | `applyCodegenFlag`, `main` (`2` symbols) | Parse `-mstack-protector-guard=tls`, `-mstack-protector-guard=global`, `-fpie`, `-fno-pie`, and `-fno-pic`. |
| `WP-001-06` | `ADD REQ-CPP23-9.12-01-L01` | `include/compiler/parse/ASTDecl.hpp (modified)` | `noStackProtector` (`1` field) | Tag `FunctionDecl::noStackProtector` with `@satisfies REQ-CPP23-9.12-01-L01`. |
| `WP-001-07` | `ADD REQ-CPP23-9.12-01-L02` | `include/compiler/parse/Parser.hpp (modified)` | `pendingNoStackProtector_` (`1` field; net `<= 8` lines keeping file `<= 778` lines `< 800`) | Tag `pendingNoStackProtector_` with `@satisfies REQ-CPP23-9.12-01-L02`. |
| `WP-001-08` | `ADD REQ-CPP23-9.12-01-L03` | `src/compiler/parse/ParserDeclAttr.cpp (modified)` | `applyAttrName`, `applyPendingDeclAttrs` (`2` helpers) | Recognise `no_stack_protector` and `__no_stack_protector__` under GNU and `[[gnu::...]]` attribute syntax. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -R "target_and_diag|parser|driver"` | `REQ-SYSV-3.5.1-03-L01..L02`, `REQ-ARCH-DRV-03-L01..L03`, `REQ-CPP23-9.12-01-L01..L03` | Non-zero executed tests and zero failures. |
| `smoke` | `ctest --test-dir build -L smoke` | `REQ-SYSV-3.5.1-03`, `REQ-ARCH-DRV-03` | Freestanding QEMU Multiboot1 smoke test passes. |
| `resilience` | Negative CLI and attribute unit checks | `REQ-ARCH-DRV-03-L03`, `REQ-CPP23-9.12-01-L03` | Invalid guard modes diagnose cleanly; duplicate attributes stay idempotent. |
| `ste100` | `python3 tools/vanguard/vanguard.py ste100 .` | Docs, models, code | Zero style, British English, or `SI` unit violations. |
| `code-standards` | `python3 tools/vanguard/vanguard.py code-standards .` | Modified C++23 files | Zero Clean Code or `MISRA C++:2023` violations; `Parser.hpp` stays `<= 800` lines. |
| `BMC` linkage | `verification/bmc/target_diag_bmc.cpp`, `driver_options_bmc.cpp`, `parser_bmc.cpp` | `TargetInfo.hpp`, `CompilerDriver.hpp`, `ASTDecl.hpp`, `Parser.hpp` | Each traced `.hpp` has at least one declared symbol referenced in its bound `BMC` harness. |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | Phase `001` leaves | Zero orphan symbols, zero component mismatches, and intact `DataLayout::lp64` ABI hook. |

`integration`, `system`, `coverage`, `fuzz`, `performance`, and `security` run in Phase `005` for `11/11` zero-waiver test-matrix closure (`usability_ccc_cli` and `accessibility_ccc_cli` probe `{build_dir}/ccc` directly).

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| `Parser.hpp` (`770` lines) exceeds `CC-009` (`800` lines) | `Medium` | Keep net additions to `<= 8` lines (`<= 778` total) and add no inline helper bodies in `Parser.hpp`. |
| `DataLayout::lp64` ABI hook breaks in `TargetInfo.cpp` | `Medium` | Leave `DataLayout::lp64` untouched and verify via `sysml-verify`. |
| Default freestanding global guard traps functions missing `no_stack_protector` | `High` | Parse `no_stack_protector` in Phase `001` and suppress canaries in Phase `004` before enabling live Ring-3 execution tests. |

- **Rollback Strategy:** Revert Phase `001` edits across `target`, `driver`, `parse`, and `models/sysml/` if any baseline CTest or `sysml-verify` check fails.

## Exit Criteria Checklist

- [x] `SysML` v2 model deltas updated first and validated with `syster`.
- [x] All `8` leaf files satisfy `@satisfies` bindings and `<= 10` symbols per leaf.
- [x] `Parser.hpp` remains strictly at or below `800` lines (`CC-009`).
- [x] Driver accepts `-mstack-protector-guard=tls`, `-mstack-protector-guard=global`, `-fpie`, `-fno-pie`, and `-fno-pic`.
- [x] Parser records `FunctionDecl::noStackProtector` for GNU and `[[gnu::no_stack_protector]]` attributes.
- [x] `ste100`, `code-standards`, `doxygen`, `dag`, and `sysml-verify` exit with code `0`.
