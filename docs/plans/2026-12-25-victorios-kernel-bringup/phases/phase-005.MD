# Phase 005: Formal Proofs, Cross-Repository Kernel QEMU Gate, and Vanguard Closure

[Back to Plan Index](../PLAN.md) | Previous: [Phase 004](./phase-004.MD) | Next: None

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `005` |
| Title | `Formal Proofs, Cross-Repository Kernel QEMU Gate, and Vanguard Closure` |
| Covered Regions | `R5` |
| Prerequisite Phases | `004` |
| Assigned Requirement Deltas | `REQ-CPP23-4.1-05`, `REQ-CPP23-4.1-05-L01`, `REQ-CPP23-4.1-05-L02` |
| Status | `COMPLETE` |

## Objective

Complete end-to-end verification of `REQ-CPP23-4.1-05`: add the read-only cross-repository `tools/verify_victorios_kernel.py` runner that compiles all `11` `../VictoriOS/kernel/*.cpp` units with `ccc -O2`, audits machine code and resource budgets (`<= 15 s`, `<= 512 MB` RSS), links `kernel.elf` via `ld.lld` in `/tmp`, boots VictoriOS under single-core UEFI and `-smp 4` QEMU, runs every Vanguard v1.3.0 gate, and writes the commit engineering report.

## Entry Criteria

- Phases `001` through `004` exit criteria verified and green.
- All `30` added requirements (`9` parents, `21` leaves) present in `models/sysml/`.

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-CPP23-4.1-05` | `None` | `R5` | `CompilerSystem shall compile all freestanding Victorios microkernel units at O2 into bootable ELF64 objects.` | `src/compiler/driver, src/compiler/x64 (modified)` | `smoke`, `integration`, `system`, `performance`, `SMT`, `BMC` |
| `REQ-CPP23-4.1-05-L01` | `REQ-CPP23-4.1-05` | `R5` | `CompilerDriverPipeline.cpp shall lower freestanding kernel translation units through verified HIR, SSA, and MIR stages.` | `src/compiler/driver/CompilerDriverPipeline.cpp (modified)` | `smoke`, `integration`, `performance`, `SMT`, `BMC` |
| `REQ-CPP23-4.1-05-L02` | `REQ-CPP23-4.1-05` | `R5` | `ELF64Writer.cpp shall emit kernel-model relocatable ELF64 objects compatible with ld.lld higher-half kernel scripts.` | `src/compiler/x64/ELF64Writer.cpp (modified)` | `smoke`, `integration`, `system`, `SMT`, `BMC` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Apply these model updates before final gate closure:

- `models/sysml/requirements/cpp23_compliance_reqs.sysml`: Ensure `REQ-CPP23-4.1-05` (`VictoriosFreestandingKernelClosure`) is present with `@NormativeRef` (`ISO/IEC 14882:2024`, `volume = "Core"`, `clause = "4.1"`).
- `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml`: Promote `REQ-CPP23-4.1-05` (`L01..L02`) to `status = "verified"` bound to `mir_red_zone_proof.py`, `mir_verifier_bmc.cpp`, `elf64_writer_bmc.cpp`, and `tools/verify_victorios_kernel.py`. Confirm zero `planned` items remain across all `30` added requirements.
- `verification/tcb_assumptions.md`: No change (`strict_tcb_paths = true` preserved).

## Implementation Work Packages

Respect Clean Code limits (`<= 800` lines per file, `<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` cyclomatic complexity) and bounded leaf fan-out (`<= 1` file and `<= 10` symbols per leaf).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-005-01` | `ADD REQ-CPP23-4.1-05-L01` | `src/compiler/driver/CompilerDriverPipeline.cpp (modified)` | `lowerMiddleAndBackend` freestanding kernel verification citation (`<= 2` symbols) | Cite `REQ-CPP23-4.1-05-L01`. |
| `WP-005-02` | `ADD REQ-CPP23-4.1-05-L02` | `src/compiler/x64/ELF64Writer.cpp (modified)` | `ELF64Writer::writeObject` kernel-model relocatable ELF64 citation (`<= 2` symbols) | Cite `REQ-CPP23-4.1-05-L02`. |
| `WP-005-03` | `Formal Proofs` | `verification/smt/mir_red_zone_proof.py (modified)`, `verification/bmc/mir_verifier_bmc.cpp (modified)`, `verification/bmc/target_diag_bmc.cpp (modified)`, `verification/bmc/driver_options_bmc.cpp (modified)` | `Z3` canary/frame-alignment obligations and `ESBMC` symbolic `nondet` harnesses | Ensure vacuity failure under `-DCENTURION_BMC_VACUITY_PROBE` with `VANGUARD_VACUITY_PROBE`. |
| `WP-005-04` | `Cross-Repo QEMU Runner` | `tools/verify_victorios_kernel.py (new)` | Modular Python verification runner (`<= 350` lines, functions `<= 50` lines) | Compiles `11/11` `kernel/*.cpp` TUs with `ccc -O2` into `/tmp`, audits `0` `XMM` instructions and `SI` budgets (`<= 15 s`, `<= 512 MB`), builds temporary FAT32 ESP in `/tmp`, and runs single-core UEFI and `-smp 4` QEMU boot checks without modifying `../VictoriOS`. |
| `WP-005-05` | `Manifest, CMake & Tests` | `tests/unit/test_victorios_kernel_bringup.cpp (new)`, `CMakeLists.txt (modified)`, `vanguard.toml (modified)` | Unit test target `unit.victorios_kernel_bringup` and CTest target `smoke.victorios_live_kernel` | Register `tools/verify_victorios_kernel.py` in `vanguard.toml` `[ste100]`, `[code_standards]`, and `security_static` `scan_roots`. |
| `WP-005-06` | `Commit Engineering Report` | `docs/reports/commits/2026-12-26-victorios-kernel-bringup.md (new)` | Executive Summary, Mermaid pipeline diagram, SVG/chart metrics, and LaTeX frame-alignment proofs | Validate with `python3 tools/vanguard/vanguard.py commit-report .`. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -L unit` | All `21` new leaves | `>= 60` unit CTest suites pass (`0` failures) under both `clang++` and `g++` builds. |
| `smoke` | `python3 tools/verify_victorios_kernel.py --require-victorios --mode boot` | `REQ-CPP23-4.1-05` | `11/11` kernel TUs compiled by `ccc -O2` pass UEFI single-core QEMU boot. |
| `integration` | `python3 tools/verify_victorios_kernel.py --require-victorios --mode smp4` and differential oracle | `REQ-CPP23-4.1-05-L01..L02` | `ccc`-built `kernel.elf` boots `-smp 4` in QEMU (`AP` startup and `TLB` shootdown pass). |
| `system` | `ctest --test-dir build -L system` and three-stage self-hosting check | `REQ-CPP23-4.1-05`, baseline `REQ-CPP23-4.1-04` | Zero conformance regressions; `SHA-256(stage2) == SHA-256(stage3)`. |
| `coverage` | `python3 tools/vanguard/vanguard.py coverage .` | `src/compiler` | Line `>= 90%`, function `>= 90%`, branch `>= 80%`, per-file floors met. |
| `fuzz` | `python3 tools/vanguard/vanguard.py sanitisers .` | `lex`, `parse`, `stdlib` | All `ASan`/`UBSan` suites and `libFuzzer` targets pass. |
| `performance` | `ctest --test-dir build -L performance` and per-TU budget check in `verify_victorios_kernel.py` | `REQ-CPP23-4.1-05-L01` | Wall time `<= 15.0 s` and peak RSS `<= 524288 kB` (`512 MB`). |
| `security` | `python3 tools/vanguard/vanguard.py test-matrix . build` (`security_static`) + `objdump` canary/no-SSE audit | `REQ-SYSV-3.2.2-03`, `REQ-SDM-2.2-03` | Zero static security findings, `0` `XMM` instructions, stack canaries verified. |
| `resilience` | `ctest --test-dir build -L resilience` | Negative Sema and MIRVerifier tests | Zero ICEs across malformed inputs. |
| `ste100` & `code-standards` | `python3 tools/vanguard/vanguard.py ste100 . && python3 tools/vanguard/vanguard.py code-standards .` | Repository-wide | Exit code `0`, `0` findings. |
| `doxygen` & `dag` | `python3 tools/vanguard/vanguard.py doxygen . && python3 tools/vanguard/vanguard.py dag .` | Repository-wide | `0` undocumented symbols, `0` DAG or `library_isolation` violations. |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | All `802` repository requirements | Exit code `0`, `100%` traceability, `0` proof-hygiene defects. |
| Commit Report | `python3 tools/vanguard/vanguard.py commit-report .` | `docs/reports/commits/2026-12-26-victorios-kernel-bringup.md` | Exit code `0` on Executive Summary, visuals, LaTeX equations, British English, and `SI` units. |

Explicit project waivers in `vanguard.toml` remain active for `usability` and `accessibility` (`cli_tool` ELF binary boundary).

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| Isolated sandbox CTest lacks filesystem visibility of `../VictoriOS` | `Medium` | Skip gracefully with exit `0` when `../VictoriOS` is absent during sandboxed CTest, and enforce hard failure under `--require-victorios` during live QEMU verification. |
| Prebuilt Ring-3 server ELFs absent if `../VictoriOS/build` is clean | `Medium` | Assemble `kernel/arch/x86_64/*.S` in `/tmp` and either reuse `../VictoriOS/build/*.elf` or invoke a `/tmp` build directory (`cmake -S ../VictoriOS -B /tmp/victorios_ref_build`) so `../VictoriOS` stays `100%` read-only. |

- **Rollback Strategy:** Revert Phase 005 runner/manifest additions or isolate any QEMU boot divergence by bisecting the `11` kernel `.o` objects between `ccc` and `clang++` in `/tmp`.

## Exit Criteria Checklist

- [x] All `11/11` `../VictoriOS/kernel/*.cpp` units compile at `-O2` with `ccc`, link into `kernel.elf`, and pass single-core UEFI and `-smp 4` QEMU boot checks.
- [x] `../VictoriOS` working tree remains `100%` clean and unmodified.
- [x] All Vanguard v1.3.0 gates (`format`, `dag`, `doxygen`, `ste100`, `code-standards`, `test-matrix`, `sysml-verify`, `commit-report`) pass with exit code `0`.
- [x] Three-stage self-hosting and conformance regression checks pass with zero regressions.
