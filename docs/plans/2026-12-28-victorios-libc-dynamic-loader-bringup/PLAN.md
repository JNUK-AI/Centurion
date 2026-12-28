# VictoriOS In-Tree C++23 libc, libm, and Dynamic Linker Bring-Up — Multi-Phase Change Plan

## Metadata

| Field | Value |
| :--- | :--- |
| Feature Title | `VictoriOS In-Tree C++23 libc, libm, and Dynamic Linker Bring-Up` |
| Slug | `victorios-libc-dynamic-loader-bringup` |
| Change Type | `feature` |
| Date | `2026-12-28` |
| Baseline Commit / Tag | `e133556` |
| Capture Status | `LOCKED` |
| Total Regions | `5` |
| Requirement Deltas | `ADD: 30, MODIFY: 0, DEPRECATE: 0` |
| Total Phases | `5` |

## Concept Brief

Centurion (`ccc`) already compiles all `11` VictoriOS Ring-0 kernel translation units and all `17` freestanding Ring-3 C++23 server translation units at `-O2`. Only `4/60` of VictoriOS's in-tree C++23 `libc`, `libm`, and dynamic-loader translation units compile today due to gaps across postfix `__builtin_bit_cast` parsing, unnamed fixed-type enums, visibility pragmas and attributes, linkage-block name lookup, `ConstEval` function-pointer aggregates and `long double` arithmetic, and `-fPIC` shared-object ELF64 relocations. Closing these gaps enables `ccc` to compile all `60` translation units into `libc.a`, `libm.a`, `libc_pic.a`, `libc.so`, and `ld-victorios.so` at `-O2` using sovereign `stdlib/` freestanding headers. A read-only cross-repository verifier then links, audits, stages, and executes UEFI, `-smp 4`, dynamic-loader, and `89`-utility XCU QEMU suites in `/tmp` without modifying `../VictoriOS`.

### Baseline Context and Compatibility Policy

- **Existing Subsystems Affected:** `compiler::lex`, `compiler::parse`, `compiler::sema`, `compiler::hir`, `compiler::ssa`, `compiler::x64`, `compiler::driver`, `models/sysml/`, `verification/`, `tests/`, and `tools/`.
- **Downstream Consumers:** Sibling `../VictoriOS` in-tree C++23 `libc`, `libm`, and dynamic-loader builds (`60` translation units), existing Stage 1 Ring-0 kernel (`11` translation units) and Stage 2 Ring-3 PIE servers (`17` translation units), Centurion three-stage self-hosting bootstrap, and external ISO C++23 conformance runners.
- **Compatibility Policy:** Backwards-compatible `ADD`-only extension. New visibility flags (`isHiddenVisibility`) default to `false`, `-fPIE` and `-fno-pic` global addressing remains `PC32`, and `GotPcRel` for preemptible non-hidden globals activates specifically under `-fPIC` (`-fpic`). Builds compile against Centurion's sovereign `stdlib/` freestanding headers without Clang resource-dir headers.
- **`TCB` Impact:** None. `CENTURION-TCB-001` through `CENTURION-TCB-004` in `verification/tcb_assumptions.md` remain unchanged. VictoriOS `.S` assembly stubs stay on Clang assembler, `ld.lld` stays the linker, and `../VictoriOS` stays `100%` read-only.

### Constraints (`SI` Units)

- Compile wall-clock time per VictoriOS `libc`, `libm`, or dynamic-loader translation unit stays at or below `15 s` at `-O2`.
- Peak compiler resident memory (`RSS`) per translation unit stays at or below `512 MB` (`524288 kB`).
- Emitted static and PIC objects use `0 B` stack red zone and preserve `16 B` call-site stack alignment.
- Builds use Centurion's sovereign `stdlib/` freestanding headers without referencing Clang's resource-dir include path.
- Every modified C++23 source and header file stays at or below `800` lines (`CC-009`), with functions at or below `50` lines, `5` parameters, `4` nesting levels, and `12` cyclomatic complexity.

### Explicit Non-Goals

- Compiling C99 `ports/xcu/*.c` translation units or C smoke programs (deferred for a separate C99 bring-up).
- Compiling Stage 4 hosted C++23 libraries under `userspace/libs/`.
- Self-hosting `ccc` inside VictoriOS (Stage 5).
- Assembling `libc/arch/x86_64/*.S` assembly stubs (retained on Clang assembler in the TCB).
- Modifying any tracked file inside `../VictoriOS`.

## Regions of Effort and Impact Matrix

| Region ID | Title | Owning Files / Components | Impacted Existing IDs | New ID Range | Delta Count |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `R1` | `Parser and Visibility Pragma Extensions` | `src/compiler/lex/PreprocessorDirectives.cpp`, `include/compiler/parse/ASTDecl.hpp`, `include/compiler/parse/Parser.hpp`, `src/compiler/parse/ParserExprPrimary.cpp`, `src/compiler/parse/ParserExprUnary.cpp`, `src/compiler/parse/ParserDeclEnumUsing.cpp`, `src/compiler/parse/ParserTopLevel.cpp`, `src/compiler/parse/ParserDeclAttr.cpp` | `None` | `REQ-CPP23-7.5-01` (`L01..L02`), `REQ-CPP23-9.7-01` (`L01..L02`), `REQ-ARCH-VIS-01` (`L01..L04`) | `11` (`3` parents, `8` leaves) |
| `R2` | `Semantic Name Lookup` | `src/compiler/sema/SemaCoreAnalyse1.cpp`, `src/compiler/sema/SemaLookupNames.cpp`, `src/compiler/sema/SemaTemplateInstantiateLookup.cpp` | `None` | `REQ-CPP23-6.5-03` (`L01..L03`) | `4` (`1` parent, `3` leaves) |
| `R3` | `ConstEval Aggregate Function Pointers and long double Arithmetic` | `src/compiler/sema/SemaConstEvalObject.cpp`, `src/compiler/sema/SemaConstEvalBinary.cpp` | `None` | `REQ-CPP23-7.7-04` (`L01..L02`) | `3` (`1` parent, `2` leaves) |
| `R4` | `Hidden Visibility Propagation and -fPIC Shared-Object Relocations` | `include/compiler/hir/HIR.hpp`, `src/compiler/hir/HIRDeclFunc.cpp`, `include/compiler/ssa/SSA.hpp`, `src/compiler/ssa/SSA.cpp`, `include/compiler/x64/X64Machine.hpp`, `src/compiler/x64/X64Machine.cpp`, `src/compiler/x64/ELF64Writer.cpp` | `None` | `REQ-ELF-4.3-02` (`L01..L04`), `REQ-ELF-4.4-01` (`L01..L03`) | `9` (`2` parents, `7` leaves) |
| `R5` | `Formal Proofs, Cross-Repository Stage 3 QEMU Gate, and Vanguard Closure` | `src/compiler/driver/CompilerDriverPipeline.cpp`, `src/compiler/x64/ELF64Writer.cpp`, `verification/smt/`, `verification/bmc/`, `tests/unit/test_victorios_libc_loader.cpp`, `tools/verify_victorios_libc.py` | `None` | `REQ-CPP23-4.1-07` (`L01..L02`) | `3` (`1` parent, `2` leaves) |

## Phase Dependency Graph

```mermaid
flowchart LR
    P001["Phase 001: SysML Contracts, Parser & Visibility"] --> P002["Phase 002: Semantic Name Lookup"]
    P002 --> P003["Phase 003: ConstEval Aggregates & long double"]
    P003 --> P004["Phase 004: Visibility Propagation & -fPIC Relocations"]
    P004 --> P005["Phase 005: Proofs, Stage 3 QEMU Gate & Report"]
```

## Phase Index

| Phase | Title | Link | Covered Regions | Assigned Deltas | Depends On |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `001` | `Model-First SysML Contracts, Parser Extensions, and Visibility Pragmas` | [Phase 001: Model-First SysML Contracts, Parser Extensions, and Visibility Pragmas](./phases/phase-001.MD) | `R1` | `REQ-CPP23-7.5-01`, `REQ-CPP23-7.5-01-L01..L02`, `REQ-CPP23-9.7-01`, `REQ-CPP23-9.7-01-L01..L02`, `REQ-ARCH-VIS-01`, `REQ-ARCH-VIS-01-L01..L04` | `None` |
| `002` | `Semantic Name Lookup for Linkage Blocks and Namespace NTTP Aliases` | [Phase 002: Semantic Name Lookup for Linkage Blocks and Namespace NTTP Aliases](./phases/phase-002.MD) | `R2` | `REQ-CPP23-6.5-03`, `REQ-CPP23-6.5-03-L01..L03` | `001` |
| `003` | `ConstEval Aggregate Function Pointers and long double Arithmetic` | [Phase 003: ConstEval Aggregate Function Pointers and long double Arithmetic](./phases/phase-003.MD) | `R3` | `REQ-CPP23-7.7-04`, `REQ-CPP23-7.7-04-L01..L02` | `002` |
| `004` | `Hidden Visibility Propagation and -fPIC Shared-Object Relocations` | [Phase 004: Hidden Visibility Propagation and -fPIC Shared-Object Relocations](./phases/phase-004.MD) | `R4` | `REQ-ELF-4.3-02`, `REQ-ELF-4.3-02-L01..L04`, `REQ-ELF-4.4-01`, `REQ-ELF-4.4-01-L01..L03` | `003` |
| `005` | `Formal Proofs, Cross-Repository Stage 3 QEMU Gate, and Vanguard Closure` | [Phase 005: Formal Proofs, Cross-Repository Stage 3 QEMU Gate, and Vanguard Closure](./phases/phase-005.MD) | `R5` | `REQ-CPP23-4.1-07`, `REQ-CPP23-4.1-07-L01..L02` | `004` |

## Master Requirements Delta Registry

| Action | Requirement ID | Parent | Region | Normative `shall` Statement | Target File (`new`/`modified`) | Verification | Phase |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `ADD` | `REQ-CPP23-7.5-01` | `None` | `R1` | `ParseModule shall parse __builtin_bit_cast as a primary expression so postfix calls and member accesses bind directly.` | `src/compiler/parse (modified)` | `unit`, `resilience` | `001` |
| `ADD` | `REQ-CPP23-7.5-01-L01` | `REQ-CPP23-7.5-01` | `R1` | `ParserExprPrimary.cpp shall parse __builtin_bit_cast(T, expr) as a primary expression node enabling direct postfix operations.` | `src/compiler/parse/ParserExprPrimary.cpp (modified)` | `unit`, `fuzz` | `001` |
| `ADD` | `REQ-CPP23-7.5-01-L02` | `REQ-CPP23-7.5-01` | `R1` | `ParserExprUnary.cpp shall delegate __builtin_bit_cast expressions to primary-expression parsing without duplicating unary bit-cast handling.` | `src/compiler/parse/ParserExprUnary.cpp (modified)` | `unit` | `001` |
| `ADD` | `REQ-CPP23-9.7-01` | `None` | `R1` | `ParseModule shall parse unnamed unscoped enumerations carrying an explicit fixed underlying type specifier.` | `src/compiler/parse (modified)` | `unit`, `resilience` | `001` |
| `ADD` | `REQ-CPP23-9.7-01-L01` | `REQ-CPP23-9.7-01` | `R1` | `ParserDeclEnumUsing.cpp shall parse enum : UnderlyingType declarations without requiring an enumeration identifier before the colon.` | `src/compiler/parse/ParserDeclEnumUsing.cpp (modified)` | `unit`, `fuzz` | `001` |
| `ADD` | `REQ-CPP23-9.7-01-L02` | `REQ-CPP23-9.7-01` | `R1` | `ParserTopLevel.cpp shall register unnamed fixed-underlying-type enumerations into the active namespace and translation unit.` | `src/compiler/parse/ParserTopLevel.cpp (modified)` | `unit` | `001` |
| `ADD` | `REQ-ARCH-VIS-01` | `None` | `R1` | `ParseModule shall track GNU visibility pragma push and pop directives onto parsed declaration descriptors.` | `src/compiler/lex, include/compiler/parse, src/compiler/parse (modified)` | `unit`, `resilience` | `001` |
| `ADD` | `REQ-ARCH-VIS-01-L01` | `REQ-ARCH-VIS-01` | `R1` | `PreprocessorDirectives.cpp shall preserve #pragma GCC visibility push and pop directives as deterministic marker tokens.` | `src/compiler/lex/PreprocessorDirectives.cpp (modified)` | `unit`, `fuzz` | `001` |
| `ADD` | `REQ-ARCH-VIS-01-L02` | `REQ-ARCH-VIS-01` | `R1` | `ASTDecl.hpp shall record hidden symbol visibility metadata on FunctionDecl and VarDecl descriptors.` | `include/compiler/parse/ASTDecl.hpp (modified)` | `unit` | `001` |
| `ADD` | `REQ-ARCH-VIS-01-L03` | `REQ-ARCH-VIS-01` | `R1` | `Parser.hpp shall maintain a visibility scope stack updated by visibility pragma push and pop markers.` | `include/compiler/parse/Parser.hpp (modified)` | `unit`, `resilience` | `001` |
| `ADD` | `REQ-ARCH-VIS-01-L04` | `REQ-ARCH-VIS-01` | `R1` | `ParserDeclAttr.cpp shall parse GNU visibility attributes for default and hidden symbol visibility on declarations.` | `src/compiler/parse/ParserDeclAttr.cpp (modified)` | `unit`, `resilience` | `001` |
| `ADD` | `REQ-CPP23-6.5-03` | `None` | `R2` | `SemaModule shall resolve namespace constant NTTP arguments in type aliases and honour using-namespace directives inside linkage specifications.` | `src/compiler/sema (modified)` | `unit`, `integration`, `resilience` | `002` |
| `ADD` | `REQ-CPP23-6.5-03-L01` | `REQ-CPP23-6.5-03` | `R2` | `SemaCoreAnalyse1.cpp shall register using-namespace directives declared inside extern linkage blocks into the active lexical scope.` | `src/compiler/sema/SemaCoreAnalyse1.cpp (modified)` | `unit`, `integration` | `002` |
| `ADD` | `REQ-CPP23-6.5-03-L02` | `REQ-CPP23-6.5-03` | `R2` | `SemaLookupNames.cpp shall search nominated namespaces from linkage-block using-directives during unqualified identifier and function lookup.` | `src/compiler/sema/SemaLookupNames.cpp (modified)` | `unit`, `resilience` | `002` |
| `ADD` | `REQ-CPP23-6.5-03-L03` | `REQ-CPP23-6.5-03` | `R2` | `SemaTemplateInstantiateLookup.cpp shall resolve enclosing namespace constexpr variables used as non-type template arguments inside type aliases.` | `src/compiler/sema/SemaTemplateInstantiateLookup.cpp (modified)` | `unit`, `integration` | `002` |
| `ADD` | `REQ-CPP23-7.7-04` | `None` | `R3` | `SemaModule shall evaluate constexpr aggregate arrays containing function pointers and constexpr long double arithmetic expressions.` | `src/compiler/sema (modified)` | `unit`, `integration`, `resilience` | `003` |
| `ADD` | `REQ-CPP23-7.7-04-L01` | `REQ-CPP23-7.7-04` | `R3` | `SemaConstEvalObject.cpp shall evaluate constexpr aggregate struct and array initialisers whose members store static function addresses.` | `src/compiler/sema/SemaConstEvalObject.cpp (modified)` | `unit`, `integration` | `003` |
| `ADD` | `REQ-CPP23-7.7-04-L02` | `REQ-CPP23-7.7-04` | `R3` | `SemaConstEvalBinary.cpp shall evaluate constexpr long double binary arithmetic expressions using deterministic floating-point precision.` | `src/compiler/sema/SemaConstEvalBinary.cpp (modified)` | `unit`, `resilience` | `003` |
| `ADD` | `REQ-ELF-4.3-02` | `None` | `R4` | `HirModule, SsaModule, and X64Module shall propagate hidden visibility metadata to ELF64 symbol st_other fields.` | `include/compiler/hir, src/compiler/hir, include/compiler/ssa, src/compiler/ssa (modified)` | `unit`, `integration` | `004` |
| `ADD` | `REQ-ELF-4.3-02-L01` | `REQ-ELF-4.3-02` | `R4` | `HIR.hpp shall declare isHiddenVisibility boolean metadata on HIRFunction and HIRGlobal descriptors.` | `include/compiler/hir/HIR.hpp (modified)` | `unit`, `BMC` | `004` |
| `ADD` | `REQ-ELF-4.3-02-L02` | `REQ-ELF-4.3-02` | `R4` | `HIRDeclFunc.cpp shall copy AST hidden visibility flags onto lowered HIR function and global descriptors.` | `src/compiler/hir/HIRDeclFunc.cpp (modified)` | `unit` | `004` |
| `ADD` | `REQ-ELF-4.3-02-L03` | `REQ-ELF-4.3-02` | `R4` | `SSA.hpp shall declare isHiddenVisibility boolean metadata on SSAFunction and SSAGlobal descriptors.` | `include/compiler/ssa/SSA.hpp (modified)` | `unit`, `BMC` | `004` |
| `ADD` | `REQ-ELF-4.3-02-L04` | `REQ-ELF-4.3-02` | `R4` | `SSA.cpp shall preserve HIR hidden visibility flags onto lowered SSA function and global descriptors.` | `src/compiler/ssa/SSA.cpp (modified)` | `unit` | `004` |
| `ADD` | `REQ-ELF-4.4-01` | `None` | `R4` | `X64Module shall emit STV_HIDDEN symbol visibility and GOT-relative PIC relocations for preemptible globals in shared objects.` | `include/compiler/x64, src/compiler/x64 (modified)` | `unit`, `integration`, `SMT`, `BMC` | `004` |
| `ADD` | `REQ-ELF-4.4-01-L01` | `REQ-ELF-4.4-01` | `R4` | `X64Machine.hpp shall record isHiddenVisibility metadata on X64Function and X64Global machine descriptors.` | `include/compiler/x64/X64Machine.hpp (modified)` | `unit`, `BMC` | `004` |
| `ADD` | `REQ-ELF-4.4-01-L02` | `REQ-ELF-4.4-01` | `R4` | `X64Machine.cpp shall emit GotPcRel loads for preemptible non-hidden globals under -fPIC while preserving PC32 for hidden symbols.` | `src/compiler/x64/X64Machine.cpp (modified)` | `unit`, `integration`, `SMT` | `004` |
| `ADD` | `REQ-ELF-4.4-01-L03` | `REQ-ELF-4.4-01` | `R4` | `ELF64Writer.cpp shall encode STV_HIDDEN in Elf64_Sym st_other for hidden symbols and emit valid PIC relocations.` | `src/compiler/x64/ELF64Writer.cpp (modified)` | `unit`, `integration`, `SMT`, `BMC` | `004` |
| `ADD` | `REQ-CPP23-4.1-07` | `None` | `R5` | `CompilerSystem shall compile all VictoriOS C++23 libc, libm, and dynamic-loader units at -O2 into verified ELF64 libraries.` | `src/compiler/driver, src/compiler/x64 (modified)` | `smoke`, `integration`, `system`, `performance`, `SMT`, `BMC` | `005` |
| `ADD` | `REQ-CPP23-4.1-07-L01` | `REQ-CPP23-4.1-07` | `R5` | `CompilerDriverPipeline.cpp shall lower all VictoriOS C++23 libc and loader units cleanly in static and -fPIC modes.` | `src/compiler/driver/CompilerDriverPipeline.cpp (modified)` | `smoke`, `integration`, `performance`, `SMT`, `BMC` | `005` |
| `ADD` | `REQ-CPP23-4.1-07-L02` | `REQ-CPP23-4.1-07` | `R5` | `ELF64Writer.cpp shall emit static and PIC ELF64 objects linking cleanly into libc.a, libm.a, libc.so, and ld-victorios.so.` | `src/compiler/x64/ELF64Writer.cpp (modified)` | `smoke`, `integration`, `system`, `SMT`, `BMC` | `005` |

## Model-First and Vanguard Verification Handoff

Update `models/sysml/*.sysml` before editing source files. Preserve Vanguard `978aa0b` proof hygiene (`allow_proofless_verified = false`, `bmc_overflow_check = true`, `bmc_unsigned_overflow_check = true`, `strict_symbol_component_match`, and `11/11` test-matrix disciplines with `0` waivers). Then run:

```bash
python3 tools/vanguard/vanguard.py ste100 .
python3 tools/vanguard/vanguard.py code-standards .
python3 tools/vanguard/vanguard.py test-matrix . build
python3 tools/vanguard/vanguard.py sysml-verify . build
python3 tools/vanguard/vanguard.py commit-report . --init --staged --slug victorios-libc-dynamic-loader-bringup
```

## Execution Status

| Phase | Status | Key Verified Outcome |
| :--- | :--- | :--- |
| `001` | `VERIFIED` | `SysML` contracts, primary `__builtin_bit_cast`, unnamed fixed-type enums, visibility pragmas/attributes (`4/60` TUs; 3 parser blockers cleared) |
| `002` | `VERIFIED` | Namespace NTTP aliases and linkage-block `using namespace` lookup (`25/60` TUs) |
| `003` | `VERIFIED` | `ConstEval` function-pointer aggregates, `long double` arithmetic, and global lambda scope graph (`54/60` static and `-fPIC`) |
| `004` | `VERIFIED` | `STV_HIDDEN` (`st_other == 2`), `-fPIC` `GotPcRel`/`PC32`, `__builtin_{add,sub,mul}_overflow`, braced-init member template deduction, and `typedef struct` array canonical typing (`60/60` static and `60/60` `-fPIC`) |
| `005` | `VERIFIED` | `tools/verify_victorios_libc.py` (CMake-derived, `-O2`, `ld.lld`) passes `57/57` static and `60/60` `-fPIC` TUs (`650` `STV_HIDDEN`, `0` `.dynsym` leaks, `0 B` red zone), archives `libc.a` (`7129716 B`), `libm.a` (`538824 B`), and `libc_pic.a` (`8176142 B`), links `libc.so` (`3493600 B`) and `ld-victorios.so` (`837264 B`), and passes UEFI + `-smp 4` + `89/89` XCU QEMU suites on both Clang and GCC with `../VictoriOS` unchanged; three-stage self-hosting matches `SHA-256` `dce8e5f1bf9b9634b9f41b612e2bfeaba4759dbbde52f36d920db56f28f5f888` (`166/166` TUs); `REQ-CPP23-4.1-07` (`L01`, `L02`) promoted to `verified` |
