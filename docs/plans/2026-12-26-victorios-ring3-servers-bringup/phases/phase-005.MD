# Phase 005: Formal Proofs, Combined Ring-0 and Ring-3 PIE QEMU Gate, and Vanguard Closure

[Back to Plan Index](../PLAN.md) | Previous: [Phase 004](./phase-004.MD) | Next: None

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `005` |
| Title | `Formal Proofs, Combined Ring-0 and Ring-3 PIE QEMU Gate, and Vanguard Closure` |
| Covered Regions | `R5` |
| Prerequisite Phases | `004` |
| Assigned Requirement Deltas | `REQ-CPP23-4.1-06`, `REQ-CPP23-4.1-06-L01`, `REQ-CPP23-4.1-06-L02` |
| Status | `COMPLETE` |

## Objective

Extend `Z3` SMT and `ESBMC` BMC proofs for `noStackProtector` canary suppression and `MovFromFsDisp` invariants. Add hermetic CTest coverage (`unit.victorios_ring3_servers`) and a read-only cross-repository verifier (`tools/verify_victorios_ring3.py`) that compiles `kernel.elf` plus all `8` Ring-3 PIE servers, boots them together in QEMU across UEFI, SMP, and XCU suites, passes three-stage self-hosting and all Vanguard v1.3.0 gates, and publishes the commit engineering report.

## Entry Criteria

- Phase `004` exit criteria verified and all `4` preceding phases marked `COMPLETE`.
- `../VictoriOS` working tree stays `100%` clean and read-only.

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-CPP23-4.1-06` | `None` | `R5` | `CompilerSystem shall compile all freestanding VictoriOS Ring-3 PIE servers at -O2 into bootable ELF64 executables.` | `src/compiler/driver, src/compiler/x64 (modified)` | `smoke`, `integration`, `system`, `performance`, `SMT`, `BMC` |
| `REQ-CPP23-4.1-06-L01` | `REQ-CPP23-4.1-06` | `R5` | `CompilerDriverPipeline.cpp shall lower freestanding Ring-3 PIE server translation units through HIR, SSA, and MIR without diagnostics.` | `src/compiler/driver/CompilerDriverPipeline.cpp (modified)` | `smoke`, `integration`, `performance`, `SMT`, `BMC` |
| `REQ-CPP23-4.1-06-L02` | `REQ-CPP23-4.1-06` | `R5` | `ELF64Writer.cpp shall emit position-independent ELF64 relocatable objects compatible with ld.lld PIE linking for VictoriOS Ring-3 servers.` | `src/compiler/x64/ELF64Writer.cpp (modified)` | `smoke`, `integration`, `system`, `SMT`, `BMC` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

- `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml`: Mark `REQ-CPP23-4.1-06` and `L01..L02` as `status = "verified"` and bind `tests/unit/test_victorios_ring3_servers.cpp` as `runtimeTest`.
- `verification/tcb_assumptions.md`: No change (`CENTURION-TCB-001` through `CENTURION-TCB-004` stay intact).

## Implementation Work Packages

Respect Clean Code limits (`<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` complexity), `MISRA C++:2023`, and leaf fan-out (`<= 1` file and `<= 10` symbols).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-005-01` | `ADD REQ-CPP23-4.1-06-L01` | `src/compiler/driver/CompilerDriverPipeline.cpp (modified)` | `lowerMiddleAndBackend` (`1` symbol) | Retain `REQ-CPP23-4.1-05-L01` and add `@satisfies REQ-CPP23-4.1-06-L01`. |
| `WP-005-02` | `ADD REQ-CPP23-4.1-06-L02` | `src/compiler/x64/ELF64Writer.cpp (modified)` | `ELF64Writer::writeObject` (`1` symbol) | Retain `REQ-CPP23-4.1-05-L02` and add `@satisfies REQ-CPP23-4.1-06-L02`. |
| `WP-005-03` | `Formal Proofs` | `verification/smt/mir_red_zone_proof.py (modified)`, `verification/bmc/mir_verifier_bmc.cpp (modified)` | Canary-absence and `MovFromFsDisp` proof clauses | Prove `noStackProtector => !hasStackCanary` and `MovFromFsDisp => Bits64 && None` with relaxed-guard mutants (`sat`) and vacuity probes. |
| `WP-005-04` | `Hermetic Unit Test` | `tests/unit/test_victorios_ring3_servers.cpp (new)`, `CMakeLists.txt (modified)` | `unit.victorios_ring3_servers` CTest target | Cover `no_stack_protector`, `-fPIE` global guard, `%fs:0x28` TLS guard, constrained NTTP nesting, weak-function COMDAT multi-TU PIE link, and optional `17/17` TU build when `../VictoriOS` exists. |
| `WP-005-05` | `Cross-Repo QEMU Gate` | `tools/verify_victorios_ring3.py (new)` | Ring-0 + Ring-3 compile, `objdump -d` audit, `/tmp` ESP injection, QEMU runner | Compile `11` Ring-0 + `17` Ring-3 TUs (`<= 15 s`, `<= 512 MB` RSS/TU), link `kernel.elf` + `8` PIE ELFs, audit disassembly, run `test_boot.py`, `test_smp_boot.py`, and `test_xcu_utilities.py`. |
| `WP-005-06` | `Commit Engineering Report` | `docs/reports/commits/2026-12-26-victorios-ring3-servers-bringup.md (new)` | Report sections, Mermaid diagram, SVG chart, LaTeX equations | Record verified metrics from live builds, QEMU runs, and self-hosting bootstrap. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` & `integration` | `ctest --test-dir build --output-on-failure` and `build-gcc` | All `22` Stage 2 leaves | All CTest suites pass under both `clang++` and `g++` with `-Werror`. |
| `smoke` & `system` | `python3 tools/verify_victorios_ring3.py --ccc build/ccc --require-victorios` | `REQ-CPP23-4.1-06-L01..L02` | `kernel.elf` + `8/8` PIE ELFs pass `test_boot.py`, `test_smp_boot.py`, and `test_xcu_utilities.py`. |
| `performance` | Timing and `RSS` capture inside `verify_victorios_ring3.py` | `REQ-CPP23-4.1-06-L01` | Every TU compiles in `<= 15 s` and `<= 512 MB` (`524288 kB`) peak RSS at `-O2`. |
| `security` | `objdump -d` audit inside `verify_victorios_ring3.py` | `REQ-SYSV-3.2.2-04`, `REQ-SDM-2.2-04` | `0` `XMM`/`SSE`, `0` red zone, `0` canary in `initServerStackGuard()`, active canaries in buffer frames. |
| `coverage` | `python3 tools/vanguard/vanguard.py coverage .` | All Stage 2 leaves | Meets repository line, function, and branch coverage floors. |
| `selfhost` | `ctest --test-dir build -R selfhost.three_stage_bootstrap` | All compiler modules | Byte-identical Stage 2 and Stage 3 compiler binaries (`SHA-256` fixed point). |
| Formal Proof (`Z3` / `ESBMC`) | `mir_red_zone_proof.py`, `mir_verifier_bmc.cpp` | `REQ-SDM-2.2-04-L02`, `REQ-CPP23-4.1-06` | `Z3` soundness `unsat`, valid/mutant `sat`; `ESBMC` green and vacuity probe fails. |
| `Vanguard` Gates | `format`, `dag`, `doxygen`, `ste100`, `code-standards`, `test-matrix`, `sysml-verify`, `commit-report` | All `833` requirements | Exit code `0` across every gate, `11/11` test disciplines, `0` waivers, `0` proof-hygiene findings, and `0` component mismatches. |

All `11` testing matrix disciplines execute without waivers under Vanguard `ef3c1d3`, including `usability_ccc_cli`, `accessibility_ccc_cli`, and `require_fuzz_assertions = true`.

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| One Ring-3 server traps at runtime inside QEMU under newly active global stack canaries | `High` | Inspect fault RIP with `objdump -d`, verify `initServerStackGuard()` has zero canary checks, and verify `GOT` relocation for `__stack_chk_guard`. |
| Three-stage self-hosting slows or hits timeout | `Medium` | Reuse `-O2` `build/` configuration and keep `selfhost.three_stage_bootstrap` timeout at `1800 s`. |
| Temporary `/tmp` disk image mutates `../VictoriOS` | `High` | Copy `victorios-esp.img` and ext2 images into a fresh `tempfile.TemporaryDirectory` and verify `git -C ../VictoriOS status` stays clean. |

- **Rollback Strategy:** Revert Phase `005` test, verifier, proof, or report additions cleanly without breaking completed Phases `001` through `004`.

## Exit Criteria Checklist

- [x] `Z3` SMT and `ESBMC` BMC proofs pass including relaxed-guard mutants and vacuity probes.
- [x] `unit.victorios_ring3_servers` passes under both `clang++` and `g++` builds.
- [x] `tools/verify_victorios_ring3.py --ccc build/ccc --require-victorios` passes UEFI, `-smp 4`, and XCU suites with `0` edits to `../VictoriOS`.
- [x] Every Ring-3 TU meets `<= 15 s` wall time and `<= 512 MB` (`524288 kB`) peak RSS at `-O2`.
- [x] `selfhost.three_stage_bootstrap` achieves a `SHA-256` fixed point.
- [x] All Vanguard v1.3.0 gates pass (`format`, `dag`, `doxygen`, `ste100`, `code-standards`, `test-matrix`, `coverage`, `sysml-verify`, `commit-report`).
- [x] Commit engineering report saved at `docs/reports/commits/2026-12-26-victorios-ring3-servers-bringup.md`.
