# Phase 001: Model-First SysML Contracts, Target Profile, and Driver Flag Parity

[Back to Plan Index](../PLAN.md) | Previous: None | Next: [Phase 002](./phase-002.MD)

## Metadata

| Field | Value |
| :--- | :--- |
| Phase | `001` |
| Title | `Model-First SysML Contracts, Target Profile, and Driver Flag Parity` |
| Covered Regions | `R1` |
| Prerequisite Phases | `None` |
| Assigned Requirement Deltas | `REQ-SYSV-3.5.1-02`, `REQ-SYSV-3.5.1-02-L01`, `REQ-SYSV-3.5.1-02-L02`, `REQ-ARCH-DRV-02`, `REQ-ARCH-DRV-02-L01`, `REQ-ARCH-DRV-02-L02`, `REQ-ARCH-DRV-02-L03` |
| Status | `COMPLETE` |

## Objective

Update the authoritative `SysML` v2 requirement and traceability models first, then extend `TargetInfo`, `CompileOptions`, `CompilerDriver`, and `main.cpp` to support all freestanding VictoriOS kernel flags, Make dependency emission (`-MD`, `-MMD`, `-MF`, `-MT`), and case-aware sibling `../VictoriOS` sysroot discovery.

## Entry Criteria

- Baseline commit `66aebea` builds cleanly and passes `59/59` CTest suites.
- Existing `SysML` v2 models validate cleanly under `syster` and `vanguard.py sysml-verify . build`.

## Regions and Requirement Deltas

### Added Requirements (`ADD`)

| Requirement ID | Parent | Region | Verbatim `shall` Statement | Target File | Verification |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `REQ-SYSV-3.5.1-02` | `None` | `R1` | `TargetInfo shall record freestanding SSE prohibition, static-guard suppression, builtin suppression, and global stack-protector flags.` | `include/compiler/target, src/compiler/target (modified)` | `unit`, `smoke`, `SMT`, `BMC` |
| `REQ-SYSV-3.5.1-02-L01` | `REQ-SYSV-3.5.1-02` | `R1` | `TargetInfo.hpp shall declare boolean target fields controlling SSE, static guards, builtins, and global stack canaries.` | `include/compiler/target/TargetInfo.hpp (modified)` | `unit`, `BMC` |
| `REQ-SYSV-3.5.1-02-L02` | `REQ-SYSV-3.5.1-02` | `R1` | `TargetInfo.cpp shall initialise default SSE, static-guard, builtin, and global stack-protector flags across target profiles.` | `src/compiler/target/TargetInfo.cpp (modified)` | `unit`, `SMT`, `BMC` |
| `REQ-ARCH-DRV-02` | `None` | `R1` | `CompilerDriver shall parse Victorios kernel flags, emit dependency files, and locate sibling Victorios sysroots.` | `include/compiler/driver, src/compiler/driver (modified)` | `unit`, `integration`, `smoke`, `BMC` |
| `REQ-ARCH-DRV-02-L01` | `REQ-ARCH-DRV-02` | `R1` | `CompileOptions in CompilerDriver.hpp shall store kernel hardening flags and optional dependency output paths.` | `include/compiler/driver/CompilerDriver.hpp (modified)` | `unit`, `BMC` |
| `REQ-ARCH-DRV-02-L02` | `REQ-ARCH-DRV-02` | `R1` | `CompilerDriver.cpp shall propagate kernel hardening flags to TargetInfo, locate sibling Victorios roots, and write dependency files.` | `src/compiler/driver/CompilerDriver.cpp (modified)` | `unit`, `integration`, `BMC` |
| `REQ-ARCH-DRV-02-L03` | `REQ-ARCH-DRV-02` | `R1` | `The driver entry in main.cpp shall accept freestanding kernel flags, PIE flags, and dependency-generation options.` | `src/compiler/driver/main.cpp (modified)` | `unit`, `smoke`, `BMC` |

### Modified Requirements (`MODIFY`)

None.

### Deprecated Requirements (`DEPRECATE`)

None.

## Model-First `SysML` v2 and `TCB` Deltas

Apply these model updates before editing implementation files:

- `models/sysml/requirements/target_diag_reqs.sysml`: Add `REQ-SYSV-3.5.1-02` (`KernelHardeningAndNoSseProfileFlags`) with `@NormativeRef` and direct `doc /* ... */`.
- `models/sysml/requirements/cpp23_eh_coro_mod_reqs.sysml`: Add `REQ-ARCH-DRV-02` (`VictoriosKernelCliAndDepfileDriver`) with `@NormativeRef` and direct `doc /* ... */`.
- `models/sysml/requirements/cpp23_sema_reqs.sysml`, `models/sysml/requirements/cpp23_parse_type_reqs.sysml`, `models/sysml/requirements/abi_isa_elf_reqs.sysml`, and `models/sysml/requirements/cpp23_compliance_reqs.sysml`: Register parent `requirement def` blocks for Phases `002` through `005` (`status = "planned"`, `targetPhase = "Phase 18"` until each phase transitions to `"verified"`).
- `models/sysml/requirements/atomic_leaf_reqs.sysml`: Add leaf `requirement def` blocks for `REQ-SYSV-3.5.1-02-L01..L02` and `REQ-ARCH-DRV-02-L01..L03` (plus planned leaves for Phases `002` through `005`).
- `models/sysml/verification/traceability.sysml` and `models/sysml/verification/atomic_leaf_traceability.sysml`: Bind `@VerificationTrace` blocks for all added parents and leaves.
- `models/sysml/architecture/pipeline.sysml`: No `ModuleDagSpec` edge changes required; keep graph strictly acyclic.
- `verification/tcb_assumptions.md`: No change (`CENTURION-TCB-001` through `CENTURION-TCB-004` remain intact).

## Implementation Work Packages

Respect Clean Code limits (`<= 50` lines per function, `<= 5` parameters, `<= 4` nesting levels, `<= 12` cyclomatic complexity), `MISRA C++:2023` rules, and bounded leaf fan-out (`<= 1` file and `<= 10` symbols per leaf).

| Work Package | Action / Requirement ID | Target File (`new`/`modified`) | Planned Symbols (`<= 10` total) | `@satisfies` Updates |
| :--- | :--- | :--- | :--- | :--- |
| `WP-001-01` | `ADD REQ-SYSV-3.5.1-02-L01` | `include/compiler/target/TargetInfo.hpp (modified)` | `disableSse`, `noThreadsafeStatics`, `noBuiltin`, `stackProtectorStrong`, `stackProtectorGlobalGuard` (`5` fields) | Tag all `5` new boolean fields with `@satisfies REQ-SYSV-3.5.1-02-L01` so `REQ-SYSV-3.5.1-01-L01` stays at `7` symbols. |
| `WP-001-02` | `ADD REQ-SYSV-3.5.1-02-L02` | `src/compiler/target/TargetInfo.cpp (modified)` | `TargetInfo::forVictoriosKernel`, `TargetInfo::forVictoriosUserspace`, `TargetInfo::forLinuxHost` (`3` methods) | Initialise new `TargetInfo` booleans to `false` by default; cite `REQ-SYSV-3.5.1-02-L02`. |
| `WP-001-03` | `ADD REQ-ARCH-DRV-02-L01` | `include/compiler/driver/CompilerDriver.hpp (modified)` | `disableSse`, `noThreadsafeStatics`, `noBuiltin`, `stackProtectorStrong`, `stackProtectorGlobalGuard`, `emitDepFile`, `depFilePath`, `depTargetName` (`8` fields) | Tag all `8` new `CompileOptions` fields with `@satisfies REQ-ARCH-DRV-02-L01`. |
| `WP-001-04` | `ADD REQ-ARCH-DRV-02-L02` | `src/compiler/driver/CompilerDriver.cpp (modified)` | `configureTargetInfo`, `resolveVictoriosRoot`, `writeDepFile` (`3` internal helpers) | Propagate new options to `TargetInfo`, probe `../VictoriOS` before `../victorios`, and emit `.d` files when `emitDepFile` is active. |
| `WP-001-05` | `ADD REQ-ARCH-DRV-02-L03` | `src/compiler/driver/main.cpp (modified)` | `applyCodegenFlag`, `applyOptAndDiagFlag`, `applyDepFileFlag`, `main` (`<= 4` symbols) | Parse `-fno-threadsafe-statics`, `-fno-builtin`, `-fstack-protector-strong`, `-fno-stack-protector`, `-mstack-protector-guard=global`, `-mno-sse`/`-mno-sse2`/`-mno-mmx`, `-fPIE`/`-fpie`, and `-MD`/`-MMD`/`-MF`/`-MT`. |
| `WP-001-06` | `Verification & Tests` | `tests/unit/test_victorios_libc_link.cpp (modified)` | `findVictoriosRoot` | Probe sibling `../VictoriOS` alongside `../victorios` and add Phase 001 driver flag/depfile unit tests. |

## Verification, Formal Proof, and Regression Plan

| Discipline / Gate | Target / Command | Bound Requirements | Pass Criterion |
| :--- | :--- | :--- | :--- |
| `unit` | `ctest --test-dir build -R "target_and_diag|victorios"` | `REQ-SYSV-3.5.1-02-L01..L02`, `REQ-ARCH-DRV-02-L01..L03` | Non-zero executed tests, zero failures. |
| `smoke` | `ctest --test-dir build -L smoke` | `REQ-SYSV-3.5.1-02`, `REQ-ARCH-DRV-02` | Freestanding QEMU Multiboot1 smoke test passes. |
| `integration` | `ctest --test-dir build -R "victorios_libc_link|differential"` | `REQ-ARCH-DRV-02-L02` | Sibling `../VictoriOS` root resolves cleanly; zero oracle regressions. |
| `coverage` | `python3 tools/vanguard/vanguard.py coverage .` | Phase 001 leaves | Line `>= 90%`, function `>= 90%`, branch `>= 80%`. |
| `ste100` | `python3 tools/vanguard/vanguard.py ste100 .` | Docs, models, code | Zero style, British English, or `SI` unit violations. |
| `code-standards` | `python3 tools/vanguard/vanguard.py code-standards .` | Modified C++23 files | Zero Clean Code or `MISRA C++:2023` findings. |
| Formal Proof (`Z3` / `ESBMC`) | `verification/smt/target_layout_proof.py`, `verification/bmc/target_diag_bmc.cpp`, `verification/bmc/driver_options_bmc.cpp` | `REQ-SYSV-3.5.1-02`, `REQ-ARCH-DRV-02` | `Z3` soundness `unsat` + valid/mutant `sat`; `ESBMC` verification succeeds and fails under `-DCENTURION_BMC_VACUITY_PROBE`. |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | All Phase 001 leaves | Zero orphan symbols, zero ABI mismatches (`DataLayout::lp64` hook intact). |

Explicit project waivers in `vanguard.toml` remain active for `usability` and `accessibility` (`cli_ux_a11y` probes Python entrypoints whereas `ccc` is a native GCC-compatible ELF compiler binary). `system`, `fuzz`, `performance`, `security`, and `resilience` suites run during full gate regression in Phase 005.

## Risks, Mitigations, and Rollback Strategy

| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| `TargetInfo.hpp` symbol count exceeds `10` on `REQ-SYSV-3.5.1-01-L01` | `High` | Bind every new `TargetInfo` field explicitly to `REQ-SYSV-3.5.1-02-L01` (`5` symbols) so `REQ-SYSV-3.5.1-01-L01` stays at `7`. |
| `DataLayout::lp64` regex hook in `tools/centurion_verify_hooks.py` breaks | `Medium` | Leave `DataLayout::lp64` body untouched in `TargetInfo.cpp`. |

- **Rollback Strategy:** Revert Phase 001 edits to `TargetInfo`, `CompilerDriver`, `main.cpp`, and `models/sysml/` if any baseline CTest or `DataLayout` ABI hook fails.

## Exit Criteria Checklist

- [ ] `SysML` v2 model deltas updated first and validated with `syster`.
- [ ] Every modified header and source file satisfies `@satisfies` bindings and `<= 10` symbols per leaf.
- [ ] `ccc` accepts all `28` CLI flags used by `VictoriOS/CMakeLists.txt` (`0` rejected flags) and emits valid `.d` depfiles under `-MD`.
- [ ] `ste100`, `code-standards`, `doxygen`, `dag`, and `sysml-verify` pass with exit code `0`.
