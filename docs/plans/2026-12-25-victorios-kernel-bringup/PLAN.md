# VictoriOS Freestanding Kernel Bring-Up — Multi-Phase Change Plan

## Metadata

| Field | Value |
| :--- | :--- |
| Feature Title | `VictoriOS Freestanding Kernel Bring-Up` |
| Slug | `victorios-kernel-bringup` |
| Change Type | `feature` |
| Date | `2026-12-25` |
| Baseline Commit / Tag | `66aebea` (`v0.0.0`) |
| Capture Status | `LOCKED` |
| Total Regions | `5` |
| Requirement Deltas | `ADD: 30, MODIFY: 0, DEPRECATE: 0` |
| Total Phases | `5` |

## Concept Brief

Centurion (`ccc`) currently validates freestanding x86-64 compilation against a synthetic 150-line Multiboot1 kernel and rejects eight CLI, semantic, HIR, and Ring-0 hardening constructs used by `../VictoriOS/kernel/*.cpp`. This feature closes those eight concrete gaps so `ccc` compiles all 11 freestanding C++23 microkernel translation units of VictoriOS at `-O2` with global stack canaries and strict GP-only `-mno-sse2` enforcement. A read-only cross-repository verification runner then links `kernel.elf` with `ld.lld` and verifies single-core UEFI and four-core SMP boot in QEMU without modifying `../VictoriOS`.

### Baseline Context and Compatibility Policy

- **Existing Subsystems Affected:** `compiler::target`, `compiler::driver`, `compiler::parse`, `compiler::sema`, `compiler::hir`, `compiler::x64`, `models/sysml/`, `verification/`, `tests/`, and `tools/`.
- **Downstream Consumers:** Sibling `../VictoriOS` freestanding kernel build (`11` C++23 translation units and `43` headers), Centurion three-stage self-hosting bootstrap, and external ISO C++23 conformance runners.
- **Compatibility Policy:** Backwards-compatible opt-in extension. New `TargetInfo` and `CompileOptions` hardening booleans default to `false` so all 59 existing CTest suites, conformance baselines, and three-stage bootstrap digests remain unchanged.
- **`TCB` Impact:** None. `CENTURION-TCB-001` through `CENTURION-TCB-004` in `verification/tcb_assumptions.md` remain unchanged.

### Constraints (`SI` Units)

- Compile wall-clock time per VictoriOS kernel translation unit stays at or below `15 s` at `-O2`.
- Peak compiler resident memory (`RSS`) per translation unit stays at or below `512 MB` (`524288 kB`).
- Emitted Ring-0 objects use `0 B` stack red zone, preserve `16 B` call-site stack alignment, and emit `0` `XMM` or `SSE` instructions when `-mno-sse` or `-mno-sse2` is active.
- Stack-canary frames place the `8 B` canary at `[rbp - 8]` strictly above all stack `Alloca` buffers and verify `[rip + __stack_chk_guard]` before every return.
- Every modified C++23 and Python source file remains at or below `800` lines (`CC-009`), with functions at or below `50` lines, `5` parameters, `4` nesting levels, and `12` cyclomatic complexity.

### Explicit Non-Goals

- Assembling `kernel/arch/x86_64/*.S` files (retained on Clang assembler in the TCB).
- Compiling the PE/COFF UEFI bootloader `BOOTX64.EFI` (`x86_64-unknown-windows`).
- Compiling Ring-3 `-fPIE` servers with `%fs:0x28` TLS stack canaries (scheduled for Stage 2).
- Compiling in-tree `libc`, `libm`, and `ld-victorios.so` (scheduled for Stage 3).
- Compiling hosted C++23 `userspace/libs/` targets or self-hosting `ccc` inside VictoriOS (scheduled for Stages 4 and 5).
- Modifying any tracked file inside `../VictoriOS`.

## Regions of Effort and Impact Matrix

| Region ID | Title | Owning Files / Components | Impacted Existing IDs | New ID Range | Delta Count |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `R1` | `Target Profile, CLI Flags, and Victorios Root Discovery` | `include/compiler/target/TargetInfo.hpp`, `src/compiler/target/TargetInfo.cpp`, `include/compiler/driver/CompilerDriver.hpp`, `src/compiler/driver/CompilerDriver.cpp`, `src/compiler/driver/main.cpp` | `None` | `REQ-SYSV-3.5.1-02` (`L01..L02`), `REQ-ARCH-DRV-02` (`L01..L03`) | `7` (`2` parents, `5` leaves) |
| `R2` | `C++23 Kernel Frontend Semantics` | `src/compiler/sema/SemaCoreAnalyse1.cpp`, `src/compiler/sema/SemaConcepts.cpp`, `src/compiler/sema/SemaTemplateInstantiateLookup.cpp`, `src/compiler/sema/SemaTemplateInstantiate.cpp`, `src/compiler/parse/ParserStmtVar.cpp`, `src/compiler/sema/SemaCoreCall3.cpp` | `None` | `REQ-CPP23-13.8-02` (`L01..L04`), `REQ-CPP23-9.4-01` (`L01..L02`) | `8` (`2` parents, `6` leaves) |
| `R3` | `Freestanding Static Locals, Builtin Suppression, and Atomic Fetch Builtins` | `src/compiler/hir/HIRStmtStatic.cpp`, `include/compiler/hir/ABIInfo.hpp`, `src/compiler/sema/SemaCoreCall1.cpp`, `src/compiler/hir/HIRExprBuiltins.cpp` | `None` | `REQ-ITAN-3.3.2-01` (`L01..L02`), `REQ-CPP23-33.5-01` (`L01..L02`) | `6` (`2` parents, `4` leaves) |
| `R4` | `Ring-0 x86-64 Hardening: Global Stack Canaries and Strict No-SSE Enforcement` | `include/compiler/x64/X64Machine.hpp`, `src/compiler/x64/X64Machine.cpp`, `src/compiler/x64/MIRVerifier.cpp` | `None` | `REQ-SYSV-3.2.2-03` (`L01..L02`), `REQ-SDM-2.2-03` (`L01..L02`) | `6` (`2` parents, `4` leaves) |
| `R5` | `Formal Proofs, Cross-Repository Kernel QEMU Gate, and Vanguard Closure` | `src/compiler/driver/CompilerDriverPipeline.cpp`, `src/compiler/x64/ELF64Writer.cpp`, `models/sysml/`, `verification/`, `tests/`, `tools/verify_victorios_kernel.py` | `None` | `REQ-CPP23-4.1-05` (`L01..L02`) | `3` (`1` parent, `2` leaves) |

## Phase Dependency Graph

```mermaid
flowchart LR
    P001["Phase 001: SysML Contracts, Target & Driver Flags"] --> P002["Phase 002: C++23 Kernel Frontend Semantics"]
    P002 --> P003["Phase 003: Static Locals & Atomic Fetch Builtins"]
    P003 --> P004["Phase 004: Ring-0 Stack Canaries & No-SSE"]
    P004 --> P005["Phase 005: Formal Proofs, QEMU SMP Gate & Report"]
```

## Phase Index

| Phase | Title | Link | Covered Regions | Assigned Deltas | Depends On |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `001` | `Model-First SysML Contracts, Target Profile, and Driver Flag Parity` | [Phase 001: Model-First SysML Contracts, Target Profile, and Driver Flag Parity](./phases/phase-001.MD) | `R1` | `REQ-SYSV-3.5.1-02`, `REQ-SYSV-3.5.1-02-L01..L02`, `REQ-ARCH-DRV-02`, `REQ-ARCH-DRV-02-L01..L03` | `None` |
| `002` | `C++23 Kernel Frontend Semantics` | [Phase 002: C++23 Kernel Frontend Semantics](./phases/phase-002.MD) | `R2` | `REQ-CPP23-13.8-02`, `REQ-CPP23-13.8-02-L01..L04`, `REQ-CPP23-9.4-01`, `REQ-CPP23-9.4-01-L01..L02` | `001` |
| `003` | `Freestanding Static Locals, Builtin Suppression, and Atomic Fetch Builtins` | [Phase 003: Freestanding Static Locals, Builtin Suppression, and Atomic Fetch Builtins](./phases/phase-003.MD) | `R3` | `REQ-ITAN-3.3.2-01`, `REQ-ITAN-3.3.2-01-L01..L02`, `REQ-CPP23-33.5-01`, `REQ-CPP23-33.5-01-L01..L02` | `002` |
| `004` | `Ring-0 x86-64 Hardening: Global Stack Canaries and Strict No-SSE Enforcement` | [Phase 004: Ring-0 x86-64 Hardening: Global Stack Canaries and Strict No-SSE Enforcement](./phases/phase-004.MD) | `R4` | `REQ-SYSV-3.2.2-03`, `REQ-SYSV-3.2.2-03-L01..L02`, `REQ-SDM-2.2-03`, `REQ-SDM-2.2-03-L01..L02` | `003` |
| `005` | `Formal Proofs, Cross-Repository Kernel QEMU Gate, and Vanguard Closure` | [Phase 005: Formal Proofs, Cross-Repository Kernel QEMU Gate, and Vanguard Closure](./phases/phase-005.MD) | `R5` | `REQ-CPP23-4.1-05`, `REQ-CPP23-4.1-05-L01..L02` | `004` |

## Master Requirements Delta Registry

| Action | Requirement ID | Parent | Region | Normative `shall` Statement | Target File (`new`/`modified`) | Verification | Phase |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `ADD` | `REQ-SYSV-3.5.1-02` | `None` | `R1` | `TargetInfo shall record freestanding SSE prohibition, static-guard suppression, builtin suppression, and global stack-protector flags.` | `include/compiler/target, src/compiler/target (modified)` | `unit`, `smoke`, `SMT`, `BMC` | `001` |
| `ADD` | `REQ-SYSV-3.5.1-02-L01` | `REQ-SYSV-3.5.1-02` | `R1` | `TargetInfo.hpp shall declare boolean target fields controlling SSE, static guards, builtins, and global stack canaries.` | `include/compiler/target/TargetInfo.hpp (modified)` | `unit`, `BMC` | `001` |
| `ADD` | `REQ-SYSV-3.5.1-02-L02` | `REQ-SYSV-3.5.1-02` | `R1` | `TargetInfo.cpp shall initialise default SSE, static-guard, builtin, and global stack-protector flags across target profiles.` | `src/compiler/target/TargetInfo.cpp (modified)` | `unit`, `SMT`, `BMC` | `001` |
| `ADD` | `REQ-ARCH-DRV-02` | `None` | `R1` | `CompilerDriver shall parse Victorios kernel flags, emit dependency files, and locate sibling Victorios sysroots.` | `include/compiler/driver, src/compiler/driver (modified)` | `unit`, `integration`, `smoke`, `BMC` | `001` |
| `ADD` | `REQ-ARCH-DRV-02-L01` | `REQ-ARCH-DRV-02` | `R1` | `CompileOptions in CompilerDriver.hpp shall store kernel hardening flags and optional dependency output paths.` | `include/compiler/driver/CompilerDriver.hpp (modified)` | `unit`, `BMC` | `001` |
| `ADD` | `REQ-ARCH-DRV-02-L02` | `REQ-ARCH-DRV-02` | `R1` | `CompilerDriver.cpp shall propagate kernel hardening flags to TargetInfo, locate sibling Victorios roots, and write dependency files.` | `src/compiler/driver/CompilerDriver.cpp (modified)` | `unit`, `integration`, `BMC` | `001` |
| `ADD` | `REQ-ARCH-DRV-02-L03` | `REQ-ARCH-DRV-02` | `R1` | `The driver entry in main.cpp shall accept freestanding kernel flags, PIE flags, and dependency-generation options.` | `src/compiler/driver/main.cpp (modified)` | `unit`, `smoke`, `BMC` | `001` |
| `ADD` | `REQ-CPP23-13.8-02` | `None` | `R2` | `SemaModule shall resolve struct-field concept constraints, empty-angle default NTTPs, and enclosing class NTTPs.` | `src/compiler/sema (modified)` | `unit`, `integration`, `resilience`, `SMT`, `BMC` | `002` |
| `ADD` | `REQ-CPP23-13.8-02-L01` | `REQ-CPP23-13.8-02` | `R2` | `SemaCoreAnalyse1.cpp shall defer struct-field concept checks until member and alias signatures register.` | `src/compiler/sema/SemaCoreAnalyse1.cpp (modified)` | `unit`, `resilience`, `BMC` | `002` |
| `ADD` | `REQ-CPP23-13.8-02-L02` | `REQ-CPP23-13.8-02` | `R2` | `SemaConcepts.cpp shall resolve member signatures without caching provisional incomplete-pass constraint failures.` | `src/compiler/sema/SemaConcepts.cpp (modified)` | `unit`, `resilience`, `SMT`, `BMC` | `002` |
| `ADD` | `REQ-CPP23-13.8-02-L03` | `REQ-CPP23-13.8-02` | `R2` | `SemaTemplateInstantiateLookup.cpp shall bind default NTTP arguments when class templates specify empty angle brackets.` | `src/compiler/sema/SemaTemplateInstantiateLookup.cpp (modified)` | `unit`, `integration`, `BMC` | `002` |
| `ADD` | `REQ-CPP23-13.8-02-L04` | `REQ-CPP23-13.8-02` | `R2` | `SemaTemplateInstantiate.cpp shall propagate enclosing class template NTTP values during member template instantiation.` | `src/compiler/sema/SemaTemplateInstantiate.cpp (modified)` | `unit`, `integration`, `BMC` | `002` |
| `ADD` | `REQ-CPP23-9.4-01` | `None` | `R2` | `ParseModule and SemaModule shall deduce direct-brace array bounds and preserve pointer-member pointee mutability.` | `src/compiler/parse, src/compiler/sema (modified)` | `unit`, `integration`, `resilience`, `BMC` | `002` |
| `ADD` | `REQ-CPP23-9.4-01-L01` | `REQ-CPP23-9.4-01` | `R2` | `ParserStmtVar.cpp shall deduce unsized array bounds from direct-list-initialiser brace element counts.` | `src/compiler/parse/ParserStmtVar.cpp (modified)` | `unit`, `integration`, `fuzz`, `BMC` | `002` |
| `ADD` | `REQ-CPP23-9.4-01-L02` | `REQ-CPP23-9.4-01` | `R2` | `SemaCoreCall3.cpp shall determine arrow-call receiver constness from pointee qualification rather than top-level pointer constness.` | `src/compiler/sema/SemaCoreCall3.cpp (modified)` | `unit`, `resilience`, `BMC` | `002` |
| `ADD` | `REQ-ITAN-3.3.2-01` | `None` | `R3` | `HirModule shall emit guardless static-local initialisation when threadsafe statics are disabled and honour builtin suppression.` | `include/compiler/hir, src/compiler/hir (modified)` | `unit`, `integration`, `smoke`, `BMC` | `003` |
| `ADD` | `REQ-ITAN-3.3.2-01-L01` | `REQ-ITAN-3.3.2-01` | `R3` | `HIRStmtStatic.cpp shall emit direct byte-flag static initialisation without __cxa_guard runtime calls when noThreadsafeStatics is active.` | `src/compiler/hir/HIRStmtStatic.cpp (modified)` | `unit`, `smoke`, `BMC` | `003` |
| `ADD` | `REQ-ITAN-3.3.2-01-L02` | `REQ-ITAN-3.3.2-01` | `R3` | `ABIInfo.hpp shall expose target threadsafe-static and builtin-suppression queries to HIR lowering units.` | `include/compiler/hir/ABIInfo.hpp (modified)` | `unit`, `BMC` | `003` |
| `ADD` | `REQ-CPP23-33.5-01` | `None` | `R3` | `SemaModule and HirModule shall validate and lower post-operation atomic fetch builtins returning updated values.` | `src/compiler/sema, src/compiler/hir (modified)` | `unit`, `integration`, `SMT`, `BMC` | `003` |
| `ADD` | `REQ-CPP23-33.5-01-L01` | `REQ-CPP23-33.5-01` | `R3` | `SemaCoreCall1.cpp shall type-check __atomic_add_fetch, __atomic_sub_fetch, __atomic_and_fetch, __atomic_or_fetch, and __atomic_xor_fetch calls.` | `src/compiler/sema/SemaCoreCall1.cpp (modified)` | `unit`, `resilience`, `BMC` | `003` |
| `ADD` | `REQ-CPP23-33.5-01-L02` | `REQ-CPP23-33.5-01` | `R3` | `HIRExprBuiltins.cpp shall lower post-operation __atomic_*_fetch calls to atomic read-modify-write sequences returning the updated result.` | `src/compiler/hir/HIRExprBuiltins.cpp (modified)` | `unit`, `integration`, `SMT`, `BMC` | `003` |
| `ADD` | `REQ-SYSV-3.2.2-03` | `None` | `R4` | `X64Module shall emit global stack-protector canary checks around protected stack frames while preserving 16-byte stack alignment.` | `include/compiler/x64, src/compiler/x64 (modified)` | `unit`, `security`, `smoke`, `SMT`, `BMC` | `004` |
| `ADD` | `REQ-SYSV-3.2.2-03-L01` | `REQ-SYSV-3.2.2-03` | `R4` | `X64Machine.hpp shall declare stack-protector frame metadata on X64Function descriptors.` | `include/compiler/x64/X64Machine.hpp (modified)` | `unit`, `security`, `BMC` | `004` |
| `ADD` | `REQ-SYSV-3.2.2-03-L02` | `REQ-SYSV-3.2.2-03` | `R4` | `X64Machine.cpp shall load global __stack_chk_guard canaries in prologues, verify them before returns, and trap via __stack_chk_fail.` | `src/compiler/x64/X64Machine.cpp (modified)` | `unit`, `security`, `smoke`, `SMT`, `BMC` | `004` |
| `ADD` | `REQ-SDM-2.2-03` | `None` | `R4` | `X64Module shall suppress XMM register emission and reject SSE operands when target SSE generation is disabled.` | `src/compiler/x64 (modified)` | `unit`, `security`, `smoke`, `SMT`, `BMC` | `004` |
| `ADD` | `REQ-SDM-2.2-03-L01` | `REQ-SDM-2.2-03` | `R4` | `X64Machine.cpp shall omit variadic XMM register saves and reject floating-point SSE lowering when disableSse is active.` | `src/compiler/x64/X64Machine.cpp (modified)` | `unit`, `smoke`, `BMC` | `004` |
| `ADD` | `REQ-SDM-2.2-03-L02` | `REQ-SDM-2.2-03` | `R4` | `MIRVerifier.cpp shall reject any XMM operand or SSE mnemonic when TargetInfo::disableSse is active.` | `src/compiler/x64/MIRVerifier.cpp (modified)` | `unit`, `security`, `resilience`, `SMT`, `BMC` | `004` |
| `ADD` | `REQ-CPP23-4.1-05` | `None` | `R5` | `CompilerSystem shall compile all freestanding Victorios microkernel units at O2 into bootable ELF64 objects.` | `src/compiler/driver, src/compiler/x64 (modified)` | `smoke`, `integration`, `system`, `performance`, `SMT`, `BMC` | `005` |
| `ADD` | `REQ-CPP23-4.1-05-L01` | `REQ-CPP23-4.1-05` | `R5` | `CompilerDriverPipeline.cpp shall lower freestanding kernel translation units through verified HIR, SSA, and MIR stages.` | `src/compiler/driver/CompilerDriverPipeline.cpp (modified)` | `smoke`, `integration`, `performance`, `SMT`, `BMC` | `005` |
| `ADD` | `REQ-CPP23-4.1-05-L02` | `REQ-CPP23-4.1-05` | `R5` | `ELF64Writer.cpp shall emit kernel-model relocatable ELF64 objects compatible with ld.lld higher-half kernel scripts.` | `src/compiler/x64/ELF64Writer.cpp (modified)` | `smoke`, `integration`, `system`, `SMT`, `BMC` | `005` |

## Model-First and Vanguard Verification Handoff

Update `models/sysml/*.sysml` before editing source files. Then run:

```bash
python3 tools/vanguard/vanguard.py format .
python3 tools/vanguard/vanguard.py dag .
python3 tools/vanguard/vanguard.py doxygen .
python3 tools/vanguard/vanguard.py ste100 .
python3 tools/vanguard/vanguard.py code-standards .
python3 tools/vanguard/vanguard.py test-matrix . build
python3 tools/vanguard/vanguard.py sysml-verify . build
python3 tools/verify_victorios_kernel.py --require-victorios
python3 tools/vanguard/vanguard.py commit-report . --init --staged --slug victorios-kernel-bringup
```
