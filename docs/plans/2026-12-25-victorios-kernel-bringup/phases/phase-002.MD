# Phase 002: C++23 Kernel Frontend Semantics

[Back to Plan Index](../PLAN.md) | Previous: [Phase 001](./phase-001.MD) | Next: [Phase 003](./phase-003.MD)

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `002` |
| Title | `C++23 Kernel Frontend Semantics` |
| Covered Regions | `R2` |
| Prerequisite Phases | `001` |
| Assigned Requirement Deltas | `REQ-CPP23-13.8-02`, `REQ-CPP23-13.8-02-L01`, `REQ-CPP23-13.8-02-L02`, `REQ-CPP23-13.8-02-L03`, `REQ-CPP23-13.8-02-L04`, `REQ-CPP23-9.4-01`, `REQ-CPP23-9.4-01-L01`, `REQ-CPP23-9.4-01-L02` |
| Status | `COMPLETE` |

## Objective

Resolve the four `ISO/IEC 14882:2024` frontend defects exposed by `../VictoriOS/include/victorios/` and `../VictoriOS/kernel/*.cpp`: Pass-1 struct-field concept evaluation and cache poisoning, empty-angle default NTTP binding (`SharedRegionTable<>`), enclosing class NTTP propagation into member templates (`SharedRegionTable::destroy<Backend>`), direct-brace unsized array bound deduction (`const T arr[] { ... }`), and arrow-call receiver constness through mutable pointer members on `const` struct pointers.

## Entry Criteria

- Phase `001` exit criteria verified and green.
- Failing TDD tests reproducing all four frontend defects added to `tests/unit/` before modifying `parse` or `sema`.

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-CPP23-13.8-02` | `None` | `R2` | `SemaModule shall resolve struct-field concept constraints, empty-angle default NTTPs, and enclosing class NTTPs.` | `src/compiler/sema (modified)` | `unit`, `integration`, `resilience`, `SMT`, `BMC` |
| `REQ-CPP23-13.8-02-L01` | `REQ-CPP23-13.8-02` | `R2` | `SemaCoreAnalyse1.cpp shall defer struct-field concept checks until member and alias signatures register.` | `src/compiler/sema/SemaCoreAnalyse1.cpp (modified)` | `unit`, `resilience`, `BMC` |
| `REQ-CPP23-13.8-02-L02` | `REQ-CPP23-13.8-02` | `R2` | `SemaConcepts.cpp shall resolve member signatures without caching provisional incomplete-pass constraint failures.` | `src/compiler/sema/SemaConcepts.cpp (modified)` | `unit`, `resilience`, `SMT`, `BMC` |
| `REQ-CPP23-13.8-02-L03` | `REQ-CPP23-13.8-02` | `R2` | `SemaTemplateInstantiateLookup.cpp shall bind default NTTP arguments when class templates specify empty angle brackets.` | `src/compiler/sema/SemaTemplateInstantiateLookup.cpp (modified)` | `unit`, `integration`, `BMC` |
| `REQ-CPP23-13.8-02-L04` | `REQ-CPP23-13.8-02` | `R2` | `SemaTemplateInstantiate.cpp shall propagate enclosing class template NTTP values during member template instantiation.` | `src/compiler/sema/SemaTemplateInstantiate.cpp (modified)` | `unit`, `integration`, `BMC` |
| `REQ-CPP23-9.4-01` | `None` | `R2` | `ParseModule and SemaModule shall deduce direct-brace array bounds and preserve pointer-member pointee mutability.` | `src/compiler/parse, src/compiler/sema (modified)` | `unit`, `integration`, `resilience`, `BMC` |
| `REQ-CPP23-9.4-01-L01` | `REQ-CPP23-9.4-01` | `R2` | `ParserStmtVar.cpp shall deduce unsized array bounds from direct-list-initialiser brace element counts.` | `src/compiler/parse/ParserStmtVar.cpp (modified)` | `unit`, `integration`, `fuzz`, `BMC` |
| `REQ-CPP23-9.4-01-L02` | `REQ-CPP23-9.4-01` | `R2` | `SemaCoreCall3.cpp shall determine arrow-call receiver constness from pointee qualification rather than top-level pointer constness.` | `src/compiler/sema/SemaCoreCall3.cpp (modified)` | `unit`, `resilience`, `BMC` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Apply these model updates before editing implementation files:

- `models/sysml/requirements/cpp23_sema_reqs.sysml`: Ensure `REQ-CPP23-13.8-02` is present with `@NormativeRef` (`ISO/IEC 14882:2024`, `clause = "13.5.3 / 13.8"`).
- `models/sysml/requirements/cpp23_parse_type_reqs.sysml`: Ensure `REQ-CPP23-9.4-01` is present with `@NormativeRef` (`ISO/IEC 14882:2024`, `clause = "7.6.1.5 / 9.4.5"`).
- `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml`: Promote `REQ-CPP23-13.8-02` (`L01..L04`) and `REQ-CPP23-9.4-01` (`L01..L02`) to `status = "verified"` bound to `concept_subsumption_proof.py`, `sema_template_bmc.cpp`, `parser_bmc.cpp`, `sema_core_bmc.cpp`, and `tests/unit/test_victorios_kernel_bringup.cpp`.
- `verification/tcb_assumptions.md`: No change.

## Implementation Work Packages

Respect Clean Code limits (`<= 800` lines per file, `<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` cyclomatic complexity) and bounded leaf fan-out (`<= 1` file and `<= 10` symbols per leaf).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-002-01` | `ADD REQ-CPP23-13.8-02-L01` | `src/compiler/sema/SemaCoreAnalyse1.cpp (modified)` | Deferred struct-field constraint verification queue (`<= 3` helpers) | Cite `REQ-CPP23-13.8-02-L01`; keep file under `580` lines. |
| `WP-002-02` | `ADD REQ-CPP23-13.8-02-L02` | `src/compiler/sema/SemaConcepts.cpp (modified)` | `registerStructMethods` scope-alias resolution and cache-write guard (`<= 3` helpers) | Cite `REQ-CPP23-13.8-02-L02`; keep file strictly `<= 800` lines (`740` baseline). |
| `WP-002-03` | `ADD REQ-CPP23-13.8-02-L03` | `src/compiler/sema/SemaTemplateInstantiateLookup.cpp (modified)` | Empty-angle `<>` default NTTP argument population (`<= 2` helpers) | Cite `REQ-CPP23-13.8-02-L03`; keep file strictly `<= 800` lines (`736` baseline). |
| `WP-002-04` | `ADD REQ-CPP23-13.8-02-L04` | `src/compiler/sema/SemaTemplateInstantiate.cpp (modified)` | `Sema::instantiateMemberTemplate` enclosing NTTP `bindings.vals` merge (`<= 2` helpers) | Cite `REQ-CPP23-13.8-02-L04`; keep file under `460` lines. |
| `WP-002-05` | `ADD REQ-CPP23-9.4-01-L01` | `src/compiler/parse/ParserStmtVar.cpp (modified)` | `parsePrimaryVarInit` and `parseNextVarInit` direct-brace `deduceLocalArrayLength` calls (`2` helpers) | Cite `REQ-CPP23-9.4-01-L01`; keep file under `550` lines. |
| `WP-002-06` | `ADD REQ-CPP23-9.4-01-L02` | `src/compiler/sema/SemaCoreCall3.cpp (modified)` | `drillArrowOperators` raw-pointer `objT.isConst = objT.isPointeeConst` transfer (`1` helper) | Cite `REQ-CPP23-9.4-01-L02`; keep file under `540` lines. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -R "victorios|lexer_parser|phase2_cpp23_frontend|stage5_metaprog"` | All Phase 002 leaves | Positive and negative (`ConstraintNotSatisfied`, `const CNode*`) cases pass. |
| `integration` | `ctest --test-dir build -L integration` | `REQ-CPP23-13.8-02`, `REQ-CPP23-9.4-01` | Differential oracle matches `clang++` and `g++` across all four constructs. |
| `resilience` | `ctest --test-dir build -L resilience` | `REQ-CPP23-13.8-02-L01..L02`, `REQ-CPP23-9.4-01-L02` | Ill-formed constraints and `const`-pointee mutations emit exact diagnostics with `0` ICEs. |
| `fuzz` | `python3 tools/vanguard/vanguard.py sanitisers .` | `REQ-CPP23-9.4-01-L01` | `asan_ubsan_lexer_parser` and `fuzz_lexer_parser` pass with `0` findings. |
| `ste100` & `code-standards` | `python3 tools/vanguard/vanguard.py ste100 . && python3 tools/vanguard/vanguard.py code-standards .` | Modified files | Zero STE100, `CC-009` (`<= 800` lines), or `MISRA C++:2023` findings. |
| Formal Proof (`Z3` / `ESBMC`) | `verification/smt/concept_subsumption_proof.py`, `verification/bmc/sema_template_bmc.cpp`, `verification/bmc/parser_bmc.cpp`, `verification/bmc/sema_core_bmc.cpp` | `REQ-CPP23-13.8-02`, `REQ-CPP23-9.4-01` | Soundness `unsat` + valid/mutant `sat`; `ESBMC` vacuity probes fail cleanly. |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | All Phase 002 leaves | Zero traceability or proof-hygiene errors. |

Explicit project waivers in `vanguard.toml` remain active for `usability` and `accessibility`.

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| `SemaConcepts.cpp` (`740` lines) or `SemaTemplateInstantiateLookup.cpp` (`736` lines) breaches `800`-line `CC-009` ceiling | `High` | Keep edits compact (`<= 30` net lines) or extract private helpers into a dedicated sibling translation unit if above `785` lines. |
| Deferring struct-field concept checks suppresses diagnostics on genuinely invalid field template arguments | `High` | Re-run deferred field constraint checks immediately after Pass-1 registration completes and assert rejection in negative unit tests. |

- **Rollback Strategy:** Revert Phase 002 commits if any existing conformance baseline test (`python3 tools/run_conformance.py --check-regressions`) regresses.

## Exit Criteria Checklist

- [ ] `SysML` v2 traceability updated to `verified` with linked `SMT` and `BMC` proofs.
- [ ] All `10` VictoriOS `Kernel*.cpp` units pass `Sema` (except `KernelIrq.cpp` `__atomic_add_fetch`, scheduled for Phase 003).
- [ ] All modified files remain `<= 800` lines and pass `code-standards`, `sanitisers`, and `sysml-verify`.
