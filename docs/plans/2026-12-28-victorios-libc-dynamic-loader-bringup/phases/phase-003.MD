# Phase 003: ConstEval Aggregate Function Pointers and long double Arithmetic

[Back to Plan Index](../PLAN.md) | Previous: [Phase 002](./phase-002.MD) | Next: [Phase 004](./phase-004.MD)

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `003` |
| Title | `ConstEval Aggregate Function Pointers and long double Arithmetic` |
| Covered Regions | `R3` |
| Prerequisite Phases | `002` |
| Assigned Requirement Deltas | `REQ-CPP23-7.7-04`, `REQ-CPP23-7.7-04-L01`, `REQ-CPP23-7.7-04-L02` |
| Status | `PLANNED` |

## Objective

Extend `ConstEval` to evaluate `constexpr` aggregate arrays and structs containing static function-pointer addresses (`StringTokenErr.hpp:243` `kClasses[]` pattern) and deterministic `constexpr` `long double` binary arithmetic (`MathExpLog.cpp:163` `kLog2e`, `kLn2`, and `kPiL` pattern). Preserve constant-expression rejection for non-constant runtime operands and division-by-zero undefined behaviour.

## Entry Criteria

- Phase `002` exit criteria pass with clean regression suites and `code-standards` checks.
- Baseline `ctest --test-dir build -R consteval` passes with zero failures.

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-CPP23-7.7-04` | `None` | `R3` | `SemaModule shall evaluate constexpr aggregate arrays containing function pointers and constexpr long double arithmetic expressions.` | `src/compiler/sema (modified)` | `unit`, `integration`, `resilience` |
| `REQ-CPP23-7.7-04-L01` | `REQ-CPP23-7.7-04` | `R3` | `SemaConstEvalObject.cpp shall evaluate constexpr aggregate struct and array initialisers whose members store static function addresses.` | `src/compiler/sema/SemaConstEvalObject.cpp (modified)` | `unit`, `integration` |
| `REQ-CPP23-7.7-04-L02` | `REQ-CPP23-7.7-04` | `R3` | `SemaConstEvalBinary.cpp shall evaluate constexpr long double binary arithmetic expressions using deterministic floating-point precision.` | `src/compiler/sema/SemaConstEvalBinary.cpp (modified)` | `unit`, `resilience` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Apply these model updates before editing source files:

- `models/sysml/verification/traceability.sysml`: Maintain `REQ-CPP23-7.7-04` trace binding and transition to `"verified"` only when backed by proof evidence (`allow_proofless_verified = false`).
- `models/sysml/verification/atomic_leaf_traceability.sysml`: Bind `REQ-CPP23-7.7-04-L01` and `REQ-CPP23-7.7-04-L02` to their exact `SemaConstEvalObject.cpp` and `SemaConstEvalBinary.cpp` symbols.
- `models/sysml/architecture/pipeline.sysml`: No change (`0` new cross-module edges).
- `verification/tcb_assumptions.md`: No change (`CENTURION-TCB-001` through `CENTURION-TCB-004` stay intact).

## Implementation Work Packages

Respect Clean Code limits (`<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` complexity), `MISRA C++:2023`, `CC-009` (`<= 800` lines per file), and bounded leaf fan-out (`<= 1` file and `<= 10` symbols per leaf).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-003-01` | `ADD REQ-CPP23-7.7-04-L01` | `src/compiler/sema/SemaConstEvalObject.cpp (modified)` | `evalAggregateInit`, `evalFuncPtrElement` | Preserve mangled symbol identity for static function addresses inside `constexpr` aggregates; tag `@satisfies REQ-CPP23-7.7-04-L01`. |
| `WP-003-02` | `ADD REQ-CPP23-7.7-04-L02` | `src/compiler/sema/SemaConstEvalBinary.cpp (modified)` | `evalLongDoubleBinary`, `evalBinaryFloat` | Support deterministic `long double` `+`, `-`, `*`, `/` in `constexpr` evaluation while rejecting division by zero in `consteval` contexts; tag `@satisfies REQ-CPP23-7.7-04-L02`. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -R "consteval|sema"` | `REQ-CPP23-7.7-04-L01..L02` | Non-zero executed tests and zero failures; covers `kClasses[]` aggregate function pointers and `MathExpLog.cpp` `long double` constants. |
| `integration` | Differential oracle tests comparing `ccc`, `clang++`, and `g++` | `REQ-CPP23-7.7-04-L01` | Static aggregate arrays emit matching symbol relocations (`R_X86_64_64` or `-fPIC` `R_X86_64_RELATIVE`). |
| `resilience` | Negative `consteval` tests for non-constant operands and division by zero | `REQ-CPP23-7.7-04-L02` | Invalid constant expressions fail cleanly with STE100 diagnostics. |
| `regression` | Existing `ctest --test-dir build -L unit` | Baseline `ConstEval` IDs | Zero regressions in existing `constexpr` and `consteval` suites. |
| `ste100` | `python3 tools/vanguard/vanguard.py ste100 .` | Docs, models, code | Zero style, British English, or `SI` unit violations. |
| `code-standards` | `python3 tools/vanguard/vanguard.py code-standards .` | Modified C++23 files | Zero Clean Code or `MISRA C++:2023` violations; files stay `<= 800` lines. |
| Formal Proof (`Z3` / `BMC`) | N/A in Phase `003`; Phase `005` binds full `SMT`/`BMC` proof closure | `REQ-CPP23-7.7-04` | Keep proof status truthful under `allow_proofless_verified = false`. |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | All repository leaves | Zero orphan code and passing verification report. |
| Commit Report | `docs/reports/commits/2026-12-28-victorios-libc-phase-003.md` | Phase commit | Executive Summary, Mermaid and SVG visuals, and LaTeX maths. |

Waivers for disciplines deferred to Phase `005` (`smoke`, `system`, `coverage`, `fuzz`, `performance`, `security`, `usability`, `accessibility`): Phase `003` changes constant evaluation only; full `11/11` test-matrix closure executes in Phase `005` with `0` repository waivers.

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| Mangled function-pointer identity lost when lowering `constexpr` aggregates to HIR | High | Store canonical symbol identifier alongside `APValue` address records and verify emitted relocations via `objdump -r`. |
| `long double` constant evaluation accepts undefined division by zero in `consteval` | Medium | Guard divisor against exact zero before executing floating-point division and emit diagnostic. |
| Deterministic rounding drift between `ccc` host builds | Low | Verify `clang++` and `g++` dual-compiler builds produce identical `constexpr` results on all math constants. |

- **Rollback Strategy:** Revert Phase `003` commit; existing integral and `double` `ConstEval` paths remain untouched.

## Exit Criteria Checklist

- [ ] `static constexpr` aggregate arrays storing static function pointers evaluate and retain mangled symbol identities.
- [ ] `constexpr long double` binary arithmetic evaluates deterministically while rejecting non-constant operands and zero division.
- [ ] Every modified file remains at or below `800` lines (`CC-009`).
- [ ] All unit, oracle, resilience, and regression tests pass with zero failures.
- [ ] `ste100`, `code-standards`, `test-matrix`, and `sysml-verify` pass with exit code `0`.
- [ ] Commit engineering report saved at `docs/reports/commits/2026-12-28-victorios-libc-phase-003.md`.
