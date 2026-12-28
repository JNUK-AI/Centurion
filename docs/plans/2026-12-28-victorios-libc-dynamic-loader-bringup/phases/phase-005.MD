# Phase 005: Formal Proofs, Cross-Repository Stage 3 QEMU Gate, and Vanguard Closure

[Back to Plan Index](../PLAN.md) | Previous: [Phase 004](./phase-004.MD) | Next: None

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `005` |
| Title | `Formal Proofs, Cross-Repository Stage 3 QEMU Gate, and Vanguard Closure` |
| Covered Regions | `R5` |
| Prerequisite Phases | `004` |
| Assigned Requirement Deltas | `REQ-CPP23-4.1-07`, `REQ-CPP23-4.1-07-L01`, `REQ-CPP23-4.1-07-L02` |
| Status | `VERIFIED` |

## Objective

Close Stage 3 end-to-end by verifying that `ccc` compiles all `60` VictoriOS C++23 `libc`, `libm`, and dynamic-loader translation units at `-O2` using sovereign `stdlib/` freestanding headers into `libc.a`, `libm.a`, `libc_pic.a`, `libc.so`, and `ld-victorios.so`. Execute formal `Z3` `SMT` and `ESBMC` overflow proofs, read-only cross-repository UEFI / `-smp 4` / dynamic-loader / `89`-utility XCU QEMU verification in `/tmp`, deterministic three-stage self-hosting, and full Vanguard `978aa0b` closure with `0` waivers.

## Entry Criteria

- Phases `001` through `004` exit criteria pass with zero failures.
- `../VictoriOS` working tree stays `100%` clean and read-only.

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-CPP23-4.1-07` | `None` | `R5` | `CompilerSystem shall compile all VictoriOS C++23 libc, libm, and dynamic-loader units at -O2 into verified ELF64 libraries.` | `src/compiler/driver, src/compiler/x64 (modified)` | `smoke`, `integration`, `system`, `performance`, `SMT`, `BMC` |
| `REQ-CPP23-4.1-07-L01` | `REQ-CPP23-4.1-07` | `R5` | `CompilerDriverPipeline.cpp shall lower all VictoriOS C++23 libc and loader units cleanly in static and -fPIC modes.` | `src/compiler/driver/CompilerDriverPipeline.cpp (modified)` | `smoke`, `integration`, `performance`, `SMT`, `BMC` |
| `REQ-CPP23-4.1-07-L02` | `REQ-CPP23-4.1-07` | `R5` | `ELF64Writer.cpp shall emit static and PIC ELF64 objects linking cleanly into libc.a, libm.a, libc.so, and ld-victorios.so.` | `src/compiler/x64/ELF64Writer.cpp (modified)` | `smoke`, `integration`, `system`, `SMT`, `BMC` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Apply these model updates before marking Phase `005` complete:

- `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml`: Mark all `8` Stage 3 parents and `22` leaves `"verified"` only after every `SMT`, `BMC`, unit, and QEMU proof passes (`allow_proofless_verified = false`).
- `models/sysml/architecture/pipeline.sysml`: Confirm acyclic module `DAG` remains intact.
- `verification/tcb_assumptions.md`: Confirm zero edits (`CENTURION-TCB-001` through `CENTURION-TCB-004` stay intact).

## Implementation Work Packages

Respect Clean Code limits (`<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` complexity), `MISRA C++:2023`, `CC-009` (`<= 800` lines per file), and bounded leaf fan-out (`<= 1` file and `<= 10` symbols per leaf).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-005-01` | `ADD REQ-CPP23-4.1-07-L01` | `src/compiler/driver/CompilerDriverPipeline.cpp (modified)` | `runCompilePipeline` | Ensure static and `-fPIC` Stage 3 pipelines pass `-O2`, `0 B` red zone, and sovereign `stdlib/` paths; tag `@satisfies REQ-CPP23-4.1-07-L01`. |
| `WP-005-02` | `ADD REQ-CPP23-4.1-07-L02` | `src/compiler/x64/ELF64Writer.cpp (modified)` | `writeElf64Object` | Verify static and PIC object emission links cleanly via `ld.lld` into `libc.a`, `libm.a`, `libc_pic.a`, `libc.so`, and `ld-victorios.so`; tag `@satisfies REQ-CPP23-4.1-07-L02`. |
| `WP-005-03` | Proof & Verification | `verification/smt/`, `verification/bmc/` | `STV_HIDDEN` and `GotPcRel` proofs; visibility field `BMC` linkage | Add non-tautological `unsat`/`sat`/mutant `Z3` checks; run `ESBMC` with `--overflow-check --unsigned-overflow-check` and failing vacuity probes. |
| `WP-005-04` | Unit & Cross-Repo Runner | `tests/unit/test_victorios_libc_loader.cpp (new)`, `tools/verify_victorios_libc.py (new)` | End-to-end Stage 3 verifier | Compile all `60` TUs (`<= 15 s`, `<= 512 MB` `RSS` each), archive/link libraries, audit `STV_HIDDEN` and `0 B` red zone, and run UEFI, `-smp 4`, `hello_dynamic`, `hello_shared`, `hello_dlfcn`, and `89`-utility XCU QEMU suites in `/tmp`. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -L unit` (includes `test_victorios_libc_loader.cpp`) | `REQ-CPP23-4.1-07` | Non-zero executed tests and zero failures across dual `clang++` and `g++` builds. |
| `smoke` & `system` | `python3 tools/verify_victorios_libc.py --ccc build/ccc --require-victorios` | `REQ-CPP23-4.1-07-L01..L02` | `60/60` TUs compiled at `-O2`, `libc.a`, `libm.a`, `libc_pic.a`, `libc.so`, `ld-victorios.so` linked, UEFI + `-smp 4` + dynamic-loader (`hello_dynamic`, `hello_shared`, `hello_dlfcn`) + `89/89` XCU utilities pass in QEMU; `git -C ../VictoriOS status --short` empty. |
| `performance` | Per-TU wall time and peak `RSS` inside `verify_victorios_libc.py` | `REQ-CPP23-4.1-07-L01` | Every TU compiles in `<= 15 s` and `<= 512 MB` (`524288 kB`) peak `RSS`. |
| `integration` | `verify_victorios_kernel.py`, `verify_victorios_ring3.py`, and self-hosting `selfhost.three_stage_bootstrap` | Stage 1, Stage 2, and Stage 3 closure | `SHA-256(ccc-stage2) == SHA-256(ccc-stage3)` across all compiler TUs; zero Stage 1/2 regressions. |
| `fuzz`, `coverage`, `security`, `resilience`, `usability`, `accessibility` | `python3 tools/vanguard/vanguard.py test-matrix . build` | Full Vanguard `978aa0b` matrix | `11/11` categories green with `0` waivers. |
| Formal Proof (`Z3` / `TLA+` / `ESBMC`) | `python3 tools/vanguard/vanguard.py sysml-verify . build` | All `833` baseline + `30` Stage 3 requirements | Soundness `unsat`, valid model `sat`, mutant `sat`; `ESBMC` overflow and vacuity probes green; `15/15` gates pass. |
| `format`, `dag`, `doxygen`, `ste100`, `code-standards` | `python3 tools/vanguard/vanguard.py <gate> .` | Repository-wide | Exit code `0`, `0` findings, `100%` Doxygen coverage, `0` new clean-allow waivers. |
| Commit Report | `docs/reports/commits/2026-12-28-victorios-libc-dynamic-loader-bringup.md` | Closure commit | Executive Summary, Mermaid diagrams, accessible SVG figure, and LaTeX equations; passes `commit-report . --staged`. |

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| Live QEMU dynamic-loader tests expose latent runtime bugs in `libc.so` or `ld-victorios.so` | High | Bisect failing objects against Clang-built artefacts in `/tmp`, add minimal unit regression tests, and keep `../VictoriOS` read-only. |
| Compile time or peak `RSS` exceeds `15 s` or `512 MB` (`524288 kB`) on large `math/` or `posix/` TUs | Medium | Profile hot passes and enforce per-TU `SI` budgets inside `tools/verify_victorios_libc.py`. |
| Unverified `STV_HIDDEN` or relocation proof violates `strict_hygiene` | Medium | Run `vanguard.py sysml-verify . build` with `allow_proofless_verified = false` and verify failing `BMC` vacuity probes. |

- **Rollback Strategy:** Revert Phase `005` commit or individual work-package commits; `../VictoriOS` remains untouched throughout.

## Exit Criteria Checklist

- [x] `57/57` static and `60/60` `-fPIC` VictoriOS C++23 `libc`, `libm`, and dynamic-loader TUs compile at `-O2` using sovereign `stdlib/` headers within `<= 15 s` and `<= 512 MB` (`524288 kB`) peak `RSS` (Clang: `max_wall=0.722 s` / `0.985 s`, `max_rss=55176 kB` / `54916 kB`; GCC: `max_wall=0.293 s` / `0.283 s`, `max_rss=57540 kB` / `57136 kB`).
- [x] `libc.a` (`7129716 B`), `libm.a` (`538824 B`), `libc_pic.a` (`8176142 B`), `libc.so` (`3493600 B`), and `ld-victorios.so` (`837264 B`) link cleanly with `ld.lld` and pass `STV_HIDDEN` (`650` symbols, `0` `.dynsym` leaks, `4/4` `DEFAULT` exports) and `0 B` red-zone audits.
- [x] UEFI, `-smp 4`, `hello_dynamic`, `hello_shared`, `hello_dlfcn`, and `89/89` XCU utility QEMU suites pass in `/tmp` on both Clang and GCC builds with `0` edits to `../VictoriOS`.
- [x] Three-stage self-hosting produces matching `SHA-256` digests (`dce8e5f1bf9b9634b9f41b612e2bfeaba4759dbbde52f36d920db56f28f5f888`, `19746392 B`) across `166/166` compiler TUs.
- [x] All `Z3` `SMT`, `TLA+`, and `ESBMC` overflow/vacuity proofs pass, and `vanguard.py sysml-verify . build` passes all gates (`0` planned requirements, `11/11` test-matrix categories, `0` waivers).
- [x] Closure engineering report saved at `docs/reports/commits/2026-12-28-victorios-libc-phase-005-closure.md`.
