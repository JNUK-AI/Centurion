# Phase 001: Model-First SysML Contracts, Parser Extensions, and Visibility Pragmas

[Back to Plan Index](../PLAN.md) | Previous: None | Next: [Phase 002](./phase-002.MD)

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `001` |
| Title | `Model-First SysML Contracts, Parser Extensions, and Visibility Pragmas` |
| Covered Regions | `R1` |
| Prerequisite Phases | `None` |
| Assigned Requirement Deltas | `REQ-CPP23-7.5-01`, `REQ-CPP23-7.5-01-L01`, `REQ-CPP23-7.5-01-L02`, `REQ-CPP23-9.7-01`, `REQ-CPP23-9.7-01-L01`, `REQ-CPP23-9.7-01-L02`, `REQ-ARCH-VIS-01`, `REQ-ARCH-VIS-01-L01`, `REQ-ARCH-VIS-01-L02`, `REQ-ARCH-VIS-01-L03`, `REQ-ARCH-VIS-01-L04` |
| Status | `PLANNED` |

## Objective

Update authoritative `SysML` v2 requirement and traceability models first for all Stage 3 deltas. Extend the preprocessor, parser, AST declarations, and attribute parser to support postfix `__builtin_bit_cast` expressions, unnamed unscoped enumerations with fixed underlying types, `#pragma GCC visibility` push/pop directives, and `__attribute__((visibility("hidden"|"default")))` attributes.

## Entry Criteria

- Baseline commit `e133556` builds cleanly and passes all existing CTest suites.
- Existing `SysML` v2 models pass `syster` and `python3 tools/vanguard/vanguard.py sysml-verify . build`.
- Sovereign `stdlib/` freestanding headers remain the target header set for Stage 3 verification.

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-CPP23-7.5-01` | `None` | `R1` | `ParseModule shall parse __builtin_bit_cast as a primary expression so postfix calls and member accesses bind directly.` | `src/compiler/parse (modified)` | `unit`, `resilience` |
| `REQ-CPP23-7.5-01-L01` | `REQ-CPP23-7.5-01` | `R1` | `ParserExprPrimary.cpp shall parse __builtin_bit_cast(T, expr) as a primary expression node enabling direct postfix operations.` | `src/compiler/parse/ParserExprPrimary.cpp (modified)` | `unit`, `fuzz` |
| `REQ-CPP23-7.5-01-L02` | `REQ-CPP23-7.5-01` | `R1` | `ParserExprUnary.cpp shall delegate __builtin_bit_cast expressions to primary-expression parsing without duplicating unary bit-cast handling.` | `src/compiler/parse/ParserExprUnary.cpp (modified)` | `unit` |
| `REQ-CPP23-9.7-01` | `None` | `R1` | `ParseModule shall parse unnamed unscoped enumerations carrying an explicit fixed underlying type specifier.` | `src/compiler/parse (modified)` | `unit`, `resilience` |
| `REQ-CPP23-9.7-01-L01` | `REQ-CPP23-9.7-01` | `R1` | `ParserDeclEnumUsing.cpp shall parse enum : UnderlyingType declarations without requiring an enumeration identifier before the colon.` | `src/compiler/parse/ParserDeclEnumUsing.cpp (modified)` | `unit`, `fuzz` |
| `REQ-CPP23-9.7-01-L02` | `REQ-CPP23-9.7-01` | `R1` | `ParserTopLevel.cpp shall register unnamed fixed-underlying-type enumerations into the active namespace and translation unit.` | `src/compiler/parse/ParserTopLevel.cpp (modified)` | `unit` |
| `REQ-ARCH-VIS-01` | `None` | `R1` | `ParseModule shall track GNU visibility pragma push and pop directives onto parsed declaration descriptors.` | `src/compiler/lex, include/compiler/parse, src/compiler/parse (modified)` | `unit`, `resilience` |
| `REQ-ARCH-VIS-01-L01` | `REQ-ARCH-VIS-01` | `R1` | `PreprocessorDirectives.cpp shall preserve #pragma GCC visibility push and pop directives as deterministic marker tokens.` | `src/compiler/lex/PreprocessorDirectives.cpp (modified)` | `unit`, `fuzz` |
| `REQ-ARCH-VIS-01-L02` | `REQ-ARCH-VIS-01` | `R1` | `ASTDecl.hpp shall record hidden symbol visibility metadata on FunctionDecl and VarDecl descriptors.` | `include/compiler/parse/ASTDecl.hpp (modified)` | `unit` |
| `REQ-ARCH-VIS-01-L03` | `REQ-ARCH-VIS-01` | `R1` | `Parser.hpp shall maintain a visibility scope stack updated by visibility pragma push and pop markers.` | `include/compiler/parse/Parser.hpp (modified)` | `unit`, `resilience` |
| `REQ-ARCH-VIS-01-L04` | `REQ-ARCH-VIS-01` | `R1` | `ParserDeclAttr.cpp shall parse GNU visibility attributes for default and hidden symbol visibility on declarations.` | `src/compiler/parse/ParserDeclAttr.cpp (modified)` | `unit`, `resilience` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Apply these model updates before editing source files:

- `models/sysml/requirements/cpp23_parse_type_reqs.sysml`: Add `REQ-CPP23-7.5-01`, `REQ-CPP23-9.7-01`, and `REQ-ARCH-VIS-01` with `@NormativeRef` and direct `doc /* ... */`.
- `models/sysml/requirements/cpp23_sema_reqs.sysml`: Add planned parents `REQ-CPP23-6.5-03` (Phase `002`) and `REQ-CPP23-7.7-04` (Phase `003`).
- `models/sysml/requirements/abi_isa_elf_reqs.sysml`: Add planned parents `REQ-ELF-4.3-02` and `REQ-ELF-4.4-01` (Phase `004`).
- `models/sysml/requirements/cpp23_compliance_reqs.sysml`: Add planned parent `REQ-CPP23-4.1-07` (Phase `005`).
- `models/sysml/requirements/atomic_leaf_reqs.sysml`: Add all `22` Stage 3 leaf `requirement def` blocks (`Phase 001` through `Phase 005`).
- `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml`: Add `@VerificationTrace` entries for all `8` parents and `22` leaves (`status = "planned"` until each phase completes).
- `models/sysml/architecture/pipeline.sysml`: Keep existing acyclic `DAG` edges unchanged (`0` new cross-module edges).
- `verification/tcb_assumptions.md`: No change (`CENTURION-TCB-001` through `CENTURION-TCB-004` stay intact).

## Implementation Work Packages

Respect Clean Code limits (`<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` complexity), `MISRA C++:2023`, `CC-009` (`<= 800` lines per file), and bounded leaf fan-out (`<= 1` file and `<= 10` symbols per leaf).

> **File-size budget note:** `include/compiler/parse/Parser.hpp` currently spans `775` lines. Keep additions in `WP-001-07` within `<= 25` net lines (or refactor existing inline helpers if needed) so `Parser.hpp` stays strictly at or below `800` lines.

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-001-01` | `ADD REQ-CPP23-7.5-01-L01` | `src/compiler/parse/ParserExprPrimary.cpp (modified)` | `parsePrimaryExpr`, `parseBuiltinBitCast` | Add `@satisfies REQ-CPP23-7.5-01-L01` to primary `__builtin_bit_cast` helper. |
| `WP-001-02` | `ADD REQ-CPP23-7.5-01-L02` | `src/compiler/parse/ParserExprUnary.cpp (modified)` | `parseUnaryExpr` | Delegate `__builtin_bit_cast` to primary-expression parsing; tag `@satisfies REQ-CPP23-7.5-01-L02`. |
| `WP-001-03` | `ADD REQ-CPP23-9.7-01-L01` | `src/compiler/parse/ParserDeclEnumUsing.cpp (modified)` | `parseEnumDef` | Accept `enum : UnderlyingType { ... }` without identifier; tag `@satisfies REQ-CPP23-9.7-01-L01`. |
| `WP-001-04` | `ADD REQ-CPP23-9.7-01-L02` | `src/compiler/parse/ParserTopLevel.cpp (modified)` | `tryParseEnumDef` | Register unnamed fixed-type enums into active namespace and translation unit; tag `@satisfies REQ-CPP23-9.7-01-L02`. |
| `WP-001-05` | `ADD REQ-ARCH-VIS-01-L01` | `src/compiler/lex/PreprocessorDirectives.cpp (modified)` | `handlePragmaDirective` | Emit deterministic marker tokens for `#pragma GCC visibility push(hidden|default)` and `pop`; tag `@satisfies REQ-ARCH-VIS-01-L01`. |
| `WP-001-06` | `ADD REQ-ARCH-VIS-01-L02` | `include/compiler/parse/ASTDecl.hpp (modified)` | `FunctionDecl::isHiddenVisibility`, `VarDecl::isHiddenVisibility` | Default both fields to `false`; tag `@satisfies REQ-ARCH-VIS-01-L02`. |
| `WP-001-07` | `ADD REQ-ARCH-VIS-01-L03` | `include/compiler/parse/Parser.hpp (modified)` | `visibilityStack_`, `currentHiddenVisibility` | Keep `Parser.hpp <= 800` lines (baseline `775` lines); tag `@satisfies REQ-ARCH-VIS-01-L03`. |
| `WP-001-08` | `ADD REQ-ARCH-VIS-01-L04` | `src/compiler/parse/ParserDeclAttr.cpp (modified)` | `applyAttrName`, `applyVisibilityAttr` | Parse `__attribute__((visibility("hidden"|"default")))` and `[[gnu::visibility(...)]]`; override pragma scope; tag `@satisfies REQ-ARCH-VIS-01-L04`. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -R "lexer|parser|preprocessor"` | `REQ-CPP23-7.5-01-L01..L02`, `REQ-CPP23-9.7-01-L01..L02`, `REQ-ARCH-VIS-01-L01..L04` | Non-zero executed tests and zero failures; covers `LoaderCore.cpp:702`, `Signal.cpp:348`, and `LocaleCatalog.cpp:48,77` patterns. |
| `fuzz` | `fuzz_lexer_parser` and `fuzz_preprocessor` via `cpp_sanitisers` | `REQ-CPP23-7.5-01-L01`, `REQ-CPP23-9.7-01-L01`, `REQ-ARCH-VIS-01-L01` | Zero crashes under `ASan`, `UBSan`, and `unsigned-integer-overflow`. |
| `resilience` | Negative parser tests for unmatched `pop`, invalid visibility string, and malformed `__builtin_bit_cast` | `REQ-CPP23-7.5-01`, `REQ-CPP23-9.7-01`, `REQ-ARCH-VIS-01` | Clean STE100 diagnostics without state corruption or crash. |
| `regression` | Existing `ctest --test-dir build -L unit` | Stage 1, Stage 2, and baseline frontend IDs | Zero regressions in existing test suites. |
| `ste100` | `python3 tools/vanguard/vanguard.py ste100 .` | Docs, models, code, diagnostics | Zero style, British English, or `SI` unit violations. |
| `code-standards` | `python3 tools/vanguard/vanguard.py code-standards .` | New and modified files | Zero Clean Code or `MISRA C++:2023` violations; `Parser.hpp <= 800` lines. |
| `BMC` linkage | `verification/bmc/parser_bmc.cpp` (with `ASTDecl.hpp` and `Parser.hpp` symbols) | `REQ-ARCH-VIS-01-L02`, `REQ-ARCH-VIS-01-L03` | Every traced `.hpp` leaf binds at least one declared symbol in its `BMC` harness and fails under vacuity probe. |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | All repository leaves | Zero orphan code and passing verification report. |
| Commit Report | `docs/reports/commits/2026-12-28-victorios-libc-phase-001.md` | Phase commit | Executive Summary, Mermaid and SVG visuals, and LaTeX maths. |

Waivers for disciplines deferred to Phase `005` (`smoke`, `integration`, `system`, `coverage`, `performance`, `security`, `usability`, `accessibility`): Phase `001` changes frontend lexical and parsing surfaces only; end-to-end library linking, QEMU execution, and full `11/11` Vanguard test-matrix closure execute in Phase `005` with `0` repository waivers.

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| `Parser.hpp` exceeds `800`-line `CC-009` limit (`775` baseline lines) | High | Limit new declarations to compact stack/accessor members or move inline helper bodies into `Parser.cpp`. |
| Unmatched `#pragma GCC visibility pop` corrupts nested visibility state | Medium | Guard stack pops against empty state and emit a deterministic diagnostic leaving active visibility unchanged. |
| Moving `__builtin_bit_cast` alters unary precedence on existing tests | Medium | Delegate from `ParserExprUnary.cpp` directly to `parsePrimaryExpr` and run full lexer/parser regression suites. |

- **Rollback Strategy:** Revert Phase `001` commit; all new visibility fields default to `false` so existing frontend callers stay unaffected.

## Exit Criteria Checklist

- [ ] `SysML` v2 model deltas updated first and validated with `syster`.
- [ ] `Parser.hpp` remains strictly at or below `800` lines (`CC-009`).
- [ ] Every new and modified implementation file satisfies `@satisfies` bindings and `<= 10` symbols per leaf.
- [ ] All new parser/visibility tests, fuzz smoke tests, and existing regression suites pass with non-zero executed tests.
- [ ] `ste100`, `code-standards`, `test-matrix`, and `sysml-verify` pass with exit code `0`.
- [ ] Commit engineering report saved at `docs/reports/commits/2026-12-28-victorios-libc-phase-001.md`.
