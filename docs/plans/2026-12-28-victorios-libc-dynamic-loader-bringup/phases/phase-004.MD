# Phase 004: Hidden Visibility Propagation and -fPIC Shared-Object Relocations

[Back to Plan Index](../PLAN.md) | Previous: [Phase 003](./phase-003.MD) | Next: [Phase 005](./phase-005.MD)

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `004` |
| Title | `Hidden Visibility Propagation and -fPIC Shared-Object Relocations` |
| Covered Regions | `R4` |
| Prerequisite Phases | `003` |
| Assigned Requirement Deltas | `REQ-ELF-4.3-02`, `REQ-ELF-4.3-02-L01`, `REQ-ELF-4.3-02-L02`, `REQ-ELF-4.3-02-L03`, `REQ-ELF-4.3-02-L04`, `REQ-ELF-4.4-01`, `REQ-ELF-4.4-01-L01`, `REQ-ELF-4.4-01-L02`, `REQ-ELF-4.4-01-L03` |
| Status | `PLANNED` |

## Objective

Propagate `isHiddenVisibility` metadata from AST declarations through `HIR`, `SSA`, and `x64` machine descriptors into `ELF64_Sym::st_other` (`STV_HIDDEN = 0x2`). Emit `GotPcRel` (`R_X86_64_GOTPCREL`) loads for preemptible non-hidden globals under `-fPIC` while preserving `PC32` addressing for hidden symbols, `-fPIE` servers, and `-fno-pic` static archives.

## Entry Criteria

- Phase `003` exit criteria pass with clean regression suites and `code-standards` checks.
- Baseline `ctest --test-dir build -R "hir|ssa|x64|elf"` passes with zero failures.

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-ELF-4.3-02` | `None` | `R4` | `HirModule, SsaModule, and X64Module shall propagate hidden visibility metadata to ELF64 symbol st_other fields.` | `include/compiler/hir, src/compiler/hir, include/compiler/ssa, src/compiler/ssa (modified)` | `unit`, `integration` |
| `REQ-ELF-4.3-02-L01` | `REQ-ELF-4.3-02` | `R4` | `HIR.hpp shall declare isHiddenVisibility boolean metadata on HIRFunction and HIRGlobal descriptors.` | `include/compiler/hir/HIR.hpp (modified)` | `unit`, `BMC` |
| `REQ-ELF-4.3-02-L02` | `REQ-ELF-4.3-02` | `R4` | `HIRDeclFunc.cpp shall copy AST hidden visibility flags onto lowered HIR function and global descriptors.` | `src/compiler/hir/HIRDeclFunc.cpp (modified)` | `unit` |
| `REQ-ELF-4.3-02-L03` | `REQ-ELF-4.3-02` | `R4` | `SSA.hpp shall declare isHiddenVisibility boolean metadata on SSAFunction and SSAGlobal descriptors.` | `include/compiler/ssa/SSA.hpp (modified)` | `unit`, `BMC` |
| `REQ-ELF-4.3-02-L04` | `REQ-ELF-4.3-02` | `R4` | `SSA.cpp shall preserve HIR hidden visibility flags onto lowered SSA function and global descriptors.` | `src/compiler/ssa/SSA.cpp (modified)` | `unit` |
| `REQ-ELF-4.4-01` | `None` | `R4` | `X64Module shall emit STV_HIDDEN symbol visibility and GOT-relative PIC relocations for preemptible globals in shared objects.` | `include/compiler/x64, src/compiler/x64 (modified)` | `unit`, `integration`, `SMT`, `BMC` |
| `REQ-ELF-4.4-01-L01` | `REQ-ELF-4.4-01` | `R4` | `X64Machine.hpp shall record isHiddenVisibility metadata on X64Function and X64Global machine descriptors.` | `include/compiler/x64/X64Machine.hpp (modified)` | `unit`, `BMC` |
| `REQ-ELF-4.4-01-L02` | `REQ-ELF-4.4-01` | `R4` | `X64Machine.cpp shall emit GotPcRel loads for preemptible non-hidden globals under -fPIC while preserving PC32 for hidden symbols.` | `src/compiler/x64/X64Machine.cpp (modified)` | `unit`, `integration`, `SMT` |
| `REQ-ELF-4.4-01-L03` | `REQ-ELF-4.4-01` | `R4` | `ELF64Writer.cpp shall encode STV_HIDDEN in Elf64_Sym st_other for hidden symbols and emit valid PIC relocations.` | `src/compiler/x64/ELF64Writer.cpp (modified)` | `unit`, `integration`, `SMT`, `BMC` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Apply these model updates before editing source files:

- `models/sysml/abi/x64_elf64.sysml`: Document `STV_HIDDEN` (`0x2`) symbol visibility invariant and `-fPIC` `GotPcRel` selection contract alongside existing `RelocationKindValues`.
- `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml`: Update `REQ-ELF-4.3-02`, `REQ-ELF-4.4-01`, and leaves `L01..L04` / `L01..L03` bindings.
- `models/sysml/architecture/pipeline.sysml`: No change (`hir -> ssa -> x64` remains strictly acyclic).
- `verification/tcb_assumptions.md`: No change (`CENTURION-TCB-001` through `CENTURION-TCB-004` stay intact).

## Implementation Work Packages

Respect Clean Code limits (`<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` complexity), `MISRA C++:2023`, `CC-009` (`<= 800` lines per file), and bounded leaf fan-out (`<= 1` file and `<= 10` symbols per leaf).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-004-01` | `ADD REQ-ELF-4.3-02-L01` | `include/compiler/hir/HIR.hpp (modified)` | `HIRFunction::isHiddenVisibility`, `HIRGlobal::isHiddenVisibility` | Default to `false`; tag `@satisfies REQ-ELF-4.3-02-L01`. |
| `WP-004-02` | `ADD REQ-ELF-4.3-02-L02` | `src/compiler/hir/HIRDeclFunc.cpp (modified)` | `lowerFuncDecl`, `lowerGlobalVarDecl` | Copy AST `isHiddenVisibility` onto `HIRFunction` and `HIRGlobal`; tag `@satisfies REQ-ELF-4.3-02-L02`. |
| `WP-004-03` | `ADD REQ-ELF-4.3-02-L03` | `include/compiler/ssa/SSA.hpp (modified)` | `SSAFunction::isHiddenVisibility`, `SSAGlobal::isHiddenVisibility` | Default to `false`; tag `@satisfies REQ-ELF-4.3-02-L03`. |
| `WP-004-04` | `ADD REQ-ELF-4.3-02-L04` | `src/compiler/ssa/SSA.cpp (modified)` | `lowerHirFunction`, `lowerHirGlobal` | Copy `HIR` visibility flags to `SSA` descriptors; tag `@satisfies REQ-ELF-4.3-02-L04`. |
| `WP-004-05` | `ADD REQ-ELF-4.4-01-L01` | `include/compiler/x64/X64Machine.hpp (modified)` | `X64Function::isHiddenVisibility`, `X64Global::isHiddenVisibility` | Default to `false`; tag `@satisfies REQ-ELF-4.4-01-L01`. |
| `WP-004-06` | `ADD REQ-ELF-4.4-01-L02` | `src/compiler/x64/X64Machine.cpp (modified)` | `emitGlobalAddrLoad`, `shouldUseGotPcRel` | Emit `GotPcRel` for preemptible non-hidden globals under `-fPIC`; keep `PC32` for hidden, `-fPIE`, and `-fno-pic`; tag `@satisfies REQ-ELF-4.4-01-L02`. |
| `WP-004-07` | `ADD REQ-ELF-4.4-01-L03` | `src/compiler/x64/ELF64Writer.cpp (modified)` | `encodeSymbolOther`, `writeSymtab` | Encode `STV_HIDDEN` (`0x2`) in `Elf64_Sym::st_other` for hidden symbols and emit valid PIC relocations; tag `@satisfies REQ-ELF-4.4-01-L03`. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -R "hir|ssa|x64|elf"` | `REQ-ELF-4.3-02-L01..L04`, `REQ-ELF-4.4-01-L01..L03` | Non-zero executed tests and zero failures; covers `STV_HIDDEN` `st_other` and `R_X86_64_GOTPCREL` emission. |
| `integration` | `readelf -s`, `objdump -r`, and `ld.lld -shared` synthetic shared-object link test | `REQ-ELF-4.4-01-L02`, `REQ-ELF-4.4-01-L03` | Interposable globals link via GOT cleanly with `0` forbidden `R_X86_64_PC32` diagnostics; hidden symbols show `HIDDEN` in `readelf -s`. |
| `regression` | Existing Stage 1 (`verify_victorios_kernel.py`) and Stage 2 (`verify_victorios_ring3.py`) suites | Baseline `-fno-pic` and `-fPIE` addressing | Zero change to `-fPIE` or `-fno-pic` relocation semantics; all Stage 1/2 checks pass. |
| `ste100` | `python3 tools/vanguard/vanguard.py ste100 .` | Docs, models, code | Zero style, British English, or `SI` unit violations. |
| `code-standards` | `python3 tools/vanguard/vanguard.py code-standards .` | Modified C++23 files | Zero Clean Code or `MISRA C++:2023` violations; every file stays `<= 800` lines. |
| Formal Proof (`SMT` / `BMC`) | Extend `verification/smt/` ELF64 relocation/visibility proof and `verification/bmc/` linkage for `HIR.hpp`, `SSA.hpp`, `X64Machine.hpp` | `REQ-ELF-4.3-02-L01`, `REQ-ELF-4.3-02-L03`, `REQ-ELF-4.4-01` | Soundness `unsat`, valid model `sat`, relaxed-guard mutant `sat`; `ESBMC` overflow checks and vacuity probes pass. |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | All repository leaves | Zero orphan code and passing verification report. |
| Commit Report | `docs/reports/commits/2026-12-28-victorios-libc-phase-004.md` | Phase commit | Executive Summary, Mermaid and SVG visuals, and LaTeX maths. |

Waivers for disciplines deferred to Phase `005` (`smoke`, `system`, `coverage`, `fuzz`, `performance`, `security`, `usability`, `accessibility`): Phase `004` completes IR visibility propagation and `-fPIC` relocations; full cross-repository Stage 3 QEMU and `11/11` Vanguard test-matrix closure execute in Phase `005` with `0` repository waivers.

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| `-fPIC` `GotPcRel` inadvertently changes `-fPIE` or `-fno-pic` global addressing | High | Gate `shouldUseGotPcRel` strictly on `-fPIC` (`-fpic`) and `!isHiddenVisibility`; re-run Stage 1 and Stage 2 verifiers. |
| `STV_HIDDEN` applied to exported `extern "C"` entrypoints breaks `libc.so` dynamic symbol resolution | High | Verify `readelf -Ws` on `libc.so` keeps public APIs `DEFAULT` and `math_internal`/`locale_internal` symbols `HIDDEN`. |
| Missing `isHiddenVisibility` copy across SSA optimisation passes drops visibility | Medium | Assert visibility preservation in unit tests covering `-O2` SSA lowering and inlining. |

- **Rollback Strategy:** Revert Phase `004` commit; all visibility flags default to `false`, preserving baseline `STV_DEFAULT` output.

## Exit Criteria Checklist

- [ ] `isHiddenVisibility` propagates cleanly from AST through `HIR`, `SSA`, `X64Machine`, and `ELF64_Sym::st_other`.
- [ ] Under `-fPIC`, preemptible non-hidden globals emit `GotPcRel` while hidden symbols retain `PC32`.
- [ ] `-fPIE` and `-fno-pic` addressing remain unchanged and Stage 1/2 verifiers stay green.
- [ ] `Z3` `SMT` and `ESBMC` harnesses bind `HIR.hpp`, `SSA.hpp`, and `X64Machine.hpp` with passing overflow checks and vacuity probes.
- [ ] `ste100`, `code-standards`, `test-matrix`, and `sysml-verify` pass with exit code `0`.
- [ ] Commit engineering report saved at `docs/reports/commits/2026-12-28-victorios-libc-phase-004.md`.
