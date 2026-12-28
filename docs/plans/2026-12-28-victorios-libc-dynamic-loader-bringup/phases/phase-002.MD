# Phase 002: Semantic Name Lookup for Linkage Blocks and Namespace NTTP Aliases

[Back to Plan Index](../PLAN.md) | Previous: [Phase 001](./phase-001.MD) | Next: [Phase 003](./phase-003.MD)

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `002` |
| Title | `Semantic Name Lookup for Linkage Blocks and Namespace NTTP Aliases` |
| Covered Regions | `R2` |
| Prerequisite Phases | `001` |
| Assigned Requirement Deltas | `REQ-CPP23-6.5-03`, `REQ-CPP23-6.5-03-L01`, `REQ-CPP23-6.5-03-L02`, `REQ-CPP23-6.5-03-L03` |
| Status | `PLANNED` |

## Objective

Extend semantic name lookup to register and honour `using namespace` directives declared inside `extern "C"` linkage specifications without leaking beyond the linkage block. Resolve enclosing-namespace `constexpr` variables used as non-type template arguments inside `using` type aliases to unblock `ThreadAtExit.hpp:156` across approximately `40` VictoriOS `libc` translation units.

## Entry Criteria

- Phase `001` exit criteria pass, including clean `syster`, `code-standards`, and parser regression suites.
- Baseline `ctest --test-dir build -L unit` passes with zero failures.

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-CPP23-6.5-03` | `None` | `R2` | `SemaModule shall resolve namespace constant NTTP arguments in type aliases and honour using-namespace directives inside linkage specifications.` | `src/compiler/sema (modified)` | `unit`, `integration`, `resilience` |
| `REQ-CPP23-6.5-03-L01` | `REQ-CPP23-6.5-03` | `R2` | `SemaCoreAnalyse1.cpp shall register using-namespace directives declared inside extern linkage blocks into the active lexical scope.` | `src/compiler/sema/SemaCoreAnalyse1.cpp (modified)` | `unit`, `integration` |
| `REQ-CPP23-6.5-03-L02` | `REQ-CPP23-6.5-03` | `R2` | `SemaLookupNames.cpp shall search nominated namespaces from linkage-block using-directives during unqualified identifier and function lookup.` | `src/compiler/sema/SemaLookupNames.cpp (modified)` | `unit`, `resilience` |
| `REQ-CPP23-6.5-03-L03` | `REQ-CPP23-6.5-03` | `R2` | `SemaTemplateInstantiateLookup.cpp shall resolve enclosing namespace constexpr variables used as non-type template arguments inside type aliases.` | `src/compiler/sema/SemaTemplateInstantiateLookup.cpp (modified)` | `unit`, `integration` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Apply these model updates before editing source files:

- `models/sysml/verification/traceability.sysml`: Transition `REQ-CPP23-6.5-03` status from `"planned"` to `"verified"` once all Phase `002` checks and proofs pass.
- `models/sysml/verification/atomic_leaf_traceability.sysml`: Transition `REQ-CPP23-6.5-03-L01..L03` traces to `"verified"` with exact symbol bindings.
- `models/sysml/architecture/pipeline.sysml`: No change (`semaDeps` remains `parse,target,diag`).
- `verification/tcb_assumptions.md`: No change (`CENTURION-TCB-001` through `CENTURION-TCB-004` stay intact).

## Implementation Work Packages

Respect Clean Code limits (`<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` complexity), `MISRA C++:2023`, `CC-009` (`<= 800` lines per file), and bounded leaf fan-out (`<= 1` file and `<= 10` symbols per leaf).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-002-01` | `ADD REQ-CPP23-6.5-03-L01` | `src/compiler/sema/SemaCoreAnalyse1.cpp (modified)` | `registerUsingDirective`, `analyseLinkageSpec` | Register linkage-block `using namespace` directives into active lexical scope only; tag `@satisfies REQ-CPP23-6.5-03-L01`. |
| `WP-002-02` | `ADD REQ-CPP23-6.5-03-L02` | `src/compiler/sema/SemaLookupNames.cpp (modified)` | `lookupUnqualifiedInUsingDirs`, `lookupQualifiedOrUnqualified` | Search nominated namespaces inside active linkage blocks without altering C++ symbol linkage; tag `@satisfies REQ-CPP23-6.5-03-L02`. |
| `WP-002-03` | `ADD REQ-CPP23-6.5-03-L03` | `src/compiler/sema/SemaTemplateInstantiateLookup.cpp (modified)` | `resolveEnclosingNttpConst`, `resolveAliasTemplateArgs` | Resolve `inline constexpr` namespace constants in `using` alias NTTPs; tag `@satisfies REQ-CPP23-6.5-03-L03`. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -R "sema|lookup|template"` | `REQ-CPP23-6.5-03-L01..L03` | Non-zero executed tests and zero failures; covers `ThreadAtExit.hpp:156` and `extern "C" { using namespace math_internal; }` patterns. |
| `integration` | Dual-compiler differential oracle tests comparing `ccc`, `clang++`, and `g++` | `REQ-CPP23-6.5-03` | Identical name-lookup acceptance and rejection outcomes across all oracles. |
| `resilience` | Negative lookup tests verifying linkage-block `using namespace` does not leak past closing brace | `REQ-CPP23-6.5-03-L02` | Out-of-scope references fail cleanly with STE100 diagnostics. |
| `regression` | Existing `ctest --test-dir build -L unit` and VictoriOS Stage 1/2 verifiers | Baseline lookup and template IDs | Zero regressions in existing test suites. |
| `ste100` | `python3 tools/vanguard/vanguard.py ste100 .` | Docs, models, code | Zero style, British English, or `SI` unit violations. |
| `code-standards` | `python3 tools/vanguard/vanguard.py code-standards .` | Modified C++23 files | Zero Clean Code or `MISRA C++:2023` violations; `SemaTemplateInstantiateLookup.cpp <= 800` lines. |
| Formal Proof (`Z3` / `BMC`) | N/A in Phase `002`; Phase `005` binds full `SMT`/`BMC` proof closure for Stage 3 | `REQ-CPP23-6.5-03` | Proof obligations tracked without proofless `verified` claims; keep status consistent with `allow_proofless_verified = false`. |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | All repository leaves | Zero orphan code and passing verification report. |
| Commit Report | `docs/reports/commits/2026-12-28-victorios-libc-phase-002.md` | Phase commit | Executive Summary, Mermaid and SVG visuals, and LaTeX maths. |

Waivers for disciplines deferred to Phase `005` (`smoke`, `system`, `coverage`, `fuzz`, `performance`, `security`, `usability`, `accessibility`): Phase `002` modifies semantic lookup only; full `11/11` test-matrix closure executes in Phase `005` with `0` repository waivers.

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| Linkage-block `using namespace` directives leak into subsequent translation-unit declarations | High | Pop linkage-block using-directive entries strictly when exiting the `extern "C"` lexical scope. |
| `extern "C"` mistakenly strips C++ mangling from symbols found via `using namespace` | High | Preserve each resolved declaration's original linkage specification during lookup and lowering. |
| `SemaTemplateInstantiateLookup.cpp` (`758` baseline lines) approaches `800`-line limit | Medium | Extract compact helper logic or split lookup helpers cleanly to stay at or below `800` lines (`CC-009`). |

- **Rollback Strategy:** Revert Phase `002` commit; Stage 1 and Stage 2 builds remain unaffected.

## Exit Criteria Checklist

- [ ] `using namespace` inside `extern "C" { ... }` resolves nominated symbols and does not leak past the closing brace.
- [ ] Enclosing-namespace `constexpr` NTTP arguments resolve cleanly in `using` type aliases (`ThreadAtExit.hpp:156` pattern).
- [ ] Every modified file remains strictly at or below `800` lines (`CC-009`).
- [ ] All unit, oracle, resilience, and regression tests pass with zero failures.
- [ ] `ste100`, `code-standards`, `test-matrix`, and `sysml-verify` pass with exit code `0`.
- [ ] Commit engineering report saved at `docs/reports/commits/2026-12-28-victorios-libc-phase-002.md`.
