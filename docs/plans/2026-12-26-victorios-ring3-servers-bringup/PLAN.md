# VictoriOS Freestanding Ring-3 PIE Servers Bring-Up — Multi-Phase Change Plan

## Metadata

| Field | Value |
| :--- | :--- |
| Feature Title | `VictoriOS Freestanding Ring-3 PIE Servers Bring-Up` |
| Slug | `victorios-ring3-servers-bringup` |
| Change Type | `feature` |
| Date | `2026-12-26` |
| Baseline Commit / Tag | `b062f38` |
| Capture Status | `LOCKED` |
| Total Regions | `5` |
| Requirement Deltas | `ADD: 31, MODIFY: 0, DEPRECATE: 0` |
| Total Phases | `5` |

## Concept Brief

Centurion (`ccc`) already compiles all `11` VictoriOS Ring-0 kernel translation units and `16/17` freestanding Ring-3 C++23 server translation units at `-O2`. Three gaps remain across constrained non-type template instantiation, weak-function static local linkage, and Ring-3 stack-protector handling. This feature closes those gaps so `ccc` compiles all `17` Ring-3 translation units into `8` bootable position-independent ELF64 servers (`init.elf`, `client.elf`, `drv.elf`, `blk.elf`, `vfs.elf`, `net.elf`, `posix.elf`, and `m5client.elf`). A read-only cross-repository verifier then injects the `ccc`-built kernel and all `8` servers into a temporary `/tmp` ESP image and executes UEFI, SMP, and XCU QEMU suites without modifying `../VictoriOS`.

### Baseline Context and Compatibility Policy

- **Existing Subsystems Affected:** `compiler::target`, `compiler::driver`, `compiler::parse`, `compiler::sema`, `compiler::hir`, `compiler::ssa`, `compiler::x64`, `models/sysml/`, `verification/`, `tests/`, and `tools/`.
- **Downstream Consumers:** Sibling `../VictoriOS` freestanding Ring-0 and Ring-3 builds (`11` kernel and `17` server translation units), Centurion three-stage self-hosting bootstrap, and external ISO C++23 conformance runners.
- **Compatibility Policy:** Backwards-compatible extension with explicit opt-in controls. Freestanding targets (`target.isFreestanding`) default `-fstack-protector-strong` to global `__stack_chk_guard` unless callers pass `-mstack-protector-guard=tls`. Hosted targets keep `%fs:0x28` TLS defaults unless callers pass `-mstack-protector-guard=global`. The compiler parses `__attribute__((no_stack_protector))`, `__attribute__((__no_stack_protector__))`, and `[[gnu::no_stack_protector]]` to suppress canary instrumentation and block cross-attribute inlining. Opt-in `-mstack-protector-guard=tls` emits `%fs:0x28` loads via `MovFromFsDisp` for Stage 3 readiness.
- **`TCB` Impact:** None. `CENTURION-TCB-001` through `CENTURION-TCB-004` in `verification/tcb_assumptions.md` remain unchanged, and `../VictoriOS` stays `100%` read-only.

### Constraints (`SI` Units)

- Compile wall-clock time per VictoriOS server translation unit stays at or below `15 s` at `-O2`.
- Peak compiler resident memory (`RSS`) per translation unit stays at or below `512 MB` (`524288 kB`).
- Emitted Ring-3 objects use `0 B` stack red zone, preserve `16 B` call-site stack alignment, and emit `0` `XMM` or `SSE` instructions under `-mno-sse2`.
- Functions marked `no_stack_protector` emit zero stack-canary stores or checks and do not inline into or out of mismatched callers.
- Every modified C++23 source and header file stays at or below `800` lines (`CC-009`), with functions at or below `50` lines, `5` parameters, `4` nesting levels, and `12` cyclomatic complexity.

### Explicit Non-Goals

- Compiling Stage 3 C runtime targets (`libc.a`, `libm.a`, `libc.so`, `ld-victorios.so`, or C99 `ports/xcu/*.c`).
- Compiling Stage 4 hosted C++23 libraries under `userspace/libs/`.
- Self-hosting `ccc` inside VictoriOS (Stage 5).
- Assembling `kernel/arch/x86_64/*.S` files or compiling the PE/COFF UEFI bootloader `BOOTX64.EFI`.
- Modifying any tracked file inside `../VictoriOS`.

## Regions of Effort and Impact Matrix

| Region ID | Title | Owning Files / Components | Impacted Existing IDs | New ID Range | Delta Count |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `R1` | `Target Stack-Protector Guard Modes, Driver CLI Flags, and no_stack_protector Parsing` | `include/compiler/target/TargetInfo.hpp`, `src/compiler/target/TargetInfo.cpp`, `include/compiler/driver/CompilerDriver.hpp`, `src/compiler/driver/CompilerDriver.cpp`, `src/compiler/driver/main.cpp`, `include/compiler/parse/ASTDecl.hpp`, `include/compiler/parse/Parser.hpp`, `src/compiler/parse/ParserDeclAttr.cpp` | `None` | `REQ-SYSV-3.5.1-03` (`L01..L02`), `REQ-ARCH-DRV-03` (`L01..L03`), `REQ-CPP23-9.12-01` (`L01..L03`) | `11` (`3` parents, `8` leaves) |
| `R2` | `Constrained Class Template NTTP Instantiation and Canonical Record Refresh` | `src/compiler/sema/SemaTemplateInstantiateHelpers.cpp`, `src/compiler/sema/SemaCoreType3.cpp` | `None` | `REQ-CPP23-13.8-03` (`L01..L02`) | `3` (`1` parent, `2` leaves) |
| `R3` | `Weak-Function Static Local COMDAT Linkage and HIR/SSA Attribute Propagation` | `src/compiler/hir/HIRStmtStatic.cpp`, `include/compiler/hir/HIR.hpp`, `src/compiler/hir/HIRDeclFunc.cpp`, `include/compiler/ssa/SSA.hpp`, `src/compiler/ssa/SSA.cpp`, `src/compiler/ssa/SSAOptimizerMem2RegInline.cpp` | `None` | `REQ-ITAN-3.3.2-02` (`L01..L03`), `REQ-ARCH-SSA-02` (`L01..L03`) | `8` (`2` parents, `6` leaves) |
| `R4` | `Ring-3 PIE Stack Canaries, no_stack_protector Suppression, and %fs:0x28 TLS Guard` | `include/compiler/x64/X64Machine.hpp`, `src/compiler/x64/X64Machine.cpp`, `src/compiler/x64/X64EncoderInsts.cpp`, `src/compiler/x64/MIRVerifier.cpp` | `None` | `REQ-SYSV-3.2.2-04` (`L01..L02`), `REQ-SDM-2.2-04` (`L01..L02`) | `6` (`2` parents, `4` leaves) |
| `R5` | `Formal Proofs, Combined Ring-0 and Ring-3 PIE QEMU Gate, and Vanguard Closure` | `src/compiler/driver/CompilerDriverPipeline.cpp`, `src/compiler/x64/ELF64Writer.cpp`, `verification/smt/mir_red_zone_proof.py`, `verification/bmc/mir_verifier_bmc.cpp`, `tests/unit/test_victorios_ring3_servers.cpp`, `tools/verify_victorios_ring3.py` | `None` | `REQ-CPP23-4.1-06` (`L01..L02`) | `3` (`1` parent, `2` leaves) |

## Phase Dependency Graph

```mermaid
flowchart LR
    P001["Phase 001: SysML Contracts, Guard Modes & Attr Parsing"] --> P002["Phase 002: Constrained NTTP & Canonical Record Refresh"]
    P002 --> P003["Phase 003: Weak Static Locals & HIR/SSA Propagation"]
    P003 --> P004["Phase 004: Ring-3 Canaries & %fs:0x28 TLS Guard"]
    P004 --> P005["Phase 005: Proofs, Combined QEMU Gate & Report"]
```

## Phase Index

| Phase | Title | Link | Covered Regions | Assigned Deltas | Depends On |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `001` | `Model-First SysML Contracts, Stack-Protector Guard Modes, and no_stack_protector Parsing` | [Phase 001: Model-First SysML Contracts, Stack-Protector Guard Modes, and no_stack_protector Parsing](./phases/phase-001.MD) | `R1` | `REQ-SYSV-3.5.1-03`, `REQ-SYSV-3.5.1-03-L01..L02`, `REQ-ARCH-DRV-03`, `REQ-ARCH-DRV-03-L01..L03`, `REQ-CPP23-9.12-01`, `REQ-CPP23-9.12-01-L01..L03` | `None` |
| `002` | `Constrained Class Template NTTP Instantiation and Canonical Record Refresh` | [Phase 002: Constrained Class Template NTTP Instantiation and Canonical Record Refresh](./phases/phase-002.MD) | `R2` | `REQ-CPP23-13.8-03`, `REQ-CPP23-13.8-03-L01..L02` | `001` |
| `003` | `Weak-Function Static Local COMDAT Linkage and HIR/SSA Attribute Propagation` | [Phase 003: Weak-Function Static Local COMDAT Linkage and HIR/SSA Attribute Propagation](./phases/phase-003.MD) | `R3` | `REQ-ITAN-3.3.2-02`, `REQ-ITAN-3.3.2-02-L01..L03`, `REQ-ARCH-SSA-02`, `REQ-ARCH-SSA-02-L01..L03` | `002` |
| `004` | `Ring-3 PIE Stack Canaries, no_stack_protector Suppression, and %fs:0x28 TLS Guard` | [Phase 004: Ring-3 PIE Stack Canaries, no_stack_protector Suppression, and %fs:0x28 TLS Guard](./phases/phase-004.MD) | `R4` | `REQ-SYSV-3.2.2-04`, `REQ-SYSV-3.2.2-04-L01..L02`, `REQ-SDM-2.2-04`, `REQ-SDM-2.2-04-L01..L02` | `003` |
| `005` | `Formal Proofs, Combined Ring-0 and Ring-3 PIE QEMU Gate, and Vanguard Closure` | [Phase 005: Formal Proofs, Combined Ring-0 and Ring-3 PIE QEMU Gate, and Vanguard Closure](./phases/phase-005.MD) | `R5` | `REQ-CPP23-4.1-06`, `REQ-CPP23-4.1-06-L01..L02` | `004` |

## Master Requirements Delta Registry

| Action | Requirement ID | Parent | Region | Normative `shall` Statement | Target File (`new`/`modified`) | Verification | Phase |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `ADD` | `REQ-SYSV-3.5.1-03` | `None` | `R1` | `TargetInfo shall record thread-local stack-protector guard selection and resolve freestanding default global guard behaviour.` | `include/compiler/target, src/compiler/target (modified)` | `unit`, `smoke` | `001` |
| `ADD` | `REQ-SYSV-3.5.1-03-L01` | `REQ-SYSV-3.5.1-03` | `R1` | `TargetInfo.hpp shall declare the stackProtectorTlsGuard boolean field on TargetInfo descriptors.` | `include/compiler/target/TargetInfo.hpp (modified)` | `unit` | `001` |
| `ADD` | `REQ-SYSV-3.5.1-03-L02` | `REQ-SYSV-3.5.1-03` | `R1` | `TargetInfo.cpp shall initialise stackProtectorTlsGuard to false across freestanding and hosted target profiles.` | `src/compiler/target/TargetInfo.cpp (modified)` | `unit` | `001` |
| `ADD` | `REQ-ARCH-DRV-03` | `None` | `R1` | `CompilerDriver shall parse stack-protector guard mode flags and resolve freestanding global versus thread-local canary modes.` | `include/compiler/driver, src/compiler/driver (modified)` | `unit`, `smoke`, `resilience` | `001` |
| `ADD` | `REQ-ARCH-DRV-03-L01` | `REQ-ARCH-DRV-03` | `R1` | `CompileOptions in CompilerDriver.hpp shall store explicit thread-local stack-protector guard selection flags.` | `include/compiler/driver/CompilerDriver.hpp (modified)` | `unit` | `001` |
| `ADD` | `REQ-ARCH-DRV-03-L02` | `REQ-ARCH-DRV-03` | `R1` | `CompilerDriver.cpp shall enable global stack-protector guards on freestanding targets unless thread-local guard mode is active.` | `src/compiler/driver/CompilerDriver.cpp (modified)` | `unit`, `smoke` | `001` |
| `ADD` | `REQ-ARCH-DRV-03-L03` | `REQ-ARCH-DRV-03` | `R1` | `The driver entry in main.cpp shall accept -mstack-protector-guard=tls, -fpie, -fno-pie, and -fno-pic options.` | `src/compiler/driver/main.cpp (modified)` | `unit`, `resilience` | `001` |
| `ADD` | `REQ-CPP23-9.12-01` | `None` | `R1` | `ParseModule shall record GNU and standard no_stack_protector function attributes on parsed AST declarations.` | `include/compiler/parse, src/compiler/parse (modified)` | `unit`, `resilience` | `001` |
| `ADD` | `REQ-CPP23-9.12-01-L01` | `REQ-CPP23-9.12-01` | `R1` | `FunctionDecl in ASTDecl.hpp shall declare the noStackProtector boolean attribute flag.` | `include/compiler/parse/ASTDecl.hpp (modified)` | `unit` | `001` |
| `ADD` | `REQ-CPP23-9.12-01-L02` | `REQ-CPP23-9.12-01` | `R1` | `Parser.hpp shall declare pending no_stack_protector attribute state for function declaration parsing.` | `include/compiler/parse/Parser.hpp (modified)` | `unit` | `001` |
| `ADD` | `REQ-CPP23-9.12-01-L03` | `REQ-CPP23-9.12-01` | `R1` | `ParserDeclAttr.cpp shall recognise GNU and standard no_stack_protector attributes during declaration attribute parsing.` | `src/compiler/parse/ParserDeclAttr.cpp (modified)` | `unit`, `resilience` | `001` |
| `ADD` | `REQ-CPP23-13.8-03` | `None` | `R2` | `SemaModule shall instantiate concept-constrained class templates carrying concrete non-type arguments and refresh canonical record types.` | `src/compiler/sema (modified)` | `unit`, `integration` | `002` |
| `ADD` | `REQ-CPP23-13.8-03-L01` | `REQ-CPP23-13.8-03` | `R2` | `SemaTemplateInstantiateHelpers.cpp shall classify concrete evaluated non-type template arguments as non-dependent during constrained class instantiation.` | `src/compiler/sema/SemaTemplateInstantiateHelpers.cpp (modified)` | `unit`, `integration` | `002` |
| `ADD` | `REQ-CPP23-13.8-03-L02` | `REQ-CPP23-13.8-03` | `R2` | `SemaCoreType3.cpp shall refresh canonicalType to the instantiated record node when resolving concrete class template specialisations.` | `src/compiler/sema/SemaCoreType3.cpp (modified)` | `unit`, `integration` | `002` |
| `ADD` | `REQ-ITAN-3.3.2-02` | `None` | `R3` | `HIRModule shall assign weak COMDAT linkage to static locals in weak functions and lower no_stack_protector function attributes.` | `include/compiler/hir, src/compiler/hir (modified)` | `unit`, `integration` | `003` |
| `ADD` | `REQ-ITAN-3.3.2-02-L01` | `REQ-ITAN-3.3.2-02` | `R3` | `HIRStmtStatic.cpp shall emit weak COMDAT linkage for static local storage and guards declared inside weak functions.` | `src/compiler/hir/HIRStmtStatic.cpp (modified)` | `unit`, `integration` | `003` |
| `ADD` | `REQ-ITAN-3.3.2-02-L02` | `REQ-ITAN-3.3.2-02` | `R3` | `HIRFunction in HIR.hpp shall declare the noStackProtector boolean attribute field.` | `include/compiler/hir/HIR.hpp (modified)` | `unit` | `003` |
| `ADD` | `REQ-ITAN-3.3.2-02-L03` | `REQ-ITAN-3.3.2-02` | `R3` | `HIRDeclFunc.cpp shall propagate FunctionDecl::noStackProtector onto lowered HIRFunction descriptors.` | `src/compiler/hir/HIRDeclFunc.cpp (modified)` | `unit` | `003` |
| `ADD` | `REQ-ARCH-SSA-02` | `None` | `R3` | `SSAModule shall preserve no_stack_protector function attributes on lowered SSA functions and block unsafe cross-attribute inlining.` | `include/compiler/ssa, src/compiler/ssa (modified)` | `unit`, `security` | `003` |
| `ADD` | `REQ-ARCH-SSA-02-L01` | `REQ-ARCH-SSA-02` | `R3` | `SSAFunction in SSA.hpp shall declare the noStackProtector boolean attribute field.` | `include/compiler/ssa/SSA.hpp (modified)` | `unit` | `003` |
| `ADD` | `REQ-ARCH-SSA-02-L02` | `REQ-ARCH-SSA-02` | `R3` | `SSA.cpp shall copy HIRFunction::noStackProtector onto lowered SSAFunction descriptors.` | `src/compiler/ssa/SSA.cpp (modified)` | `unit` | `003` |
| `ADD` | `REQ-ARCH-SSA-02-L03` | `REQ-ARCH-SSA-02` | `R3` | `SSAOptimizerMem2RegInline.cpp shall reject inlining when caller and callee noStackProtector attributes differ.` | `src/compiler/ssa/SSAOptimizerMem2RegInline.cpp (modified)` | `unit`, `security` | `003` |
| `ADD` | `REQ-SYSV-3.2.2-04` | `None` | `R4` | `X64Module shall suppress stack canaries on no_stack_protector functions and support thread-local %fs:0x28 stack-protector guards.` | `include/compiler/x64, src/compiler/x64 (modified)` | `unit`, `security` | `004` |
| `ADD` | `REQ-SYSV-3.2.2-04-L01` | `REQ-SYSV-3.2.2-04` | `R4` | `X64Machine.hpp shall declare MovFromFsDisp and record noStackProtector metadata on X64Function descriptors.` | `include/compiler/x64/X64Machine.hpp (modified)` | `unit`, `abi` | `004` |
| `ADD` | `REQ-SYSV-3.2.2-04-L02` | `REQ-SYSV-3.2.2-04` | `R4` | `X64Machine.cpp shall suppress canaries when noStackProtector is true and emit thread-local %fs:0x28 canary checks when selected.` | `src/compiler/x64/X64Machine.cpp (modified)` | `unit`, `security` | `004` |
| `ADD` | `REQ-SDM-2.2-04` | `None` | `R4` | `X64Module shall encode FS-segment displacement loads and verify stack-canary frame invariants in MIR.` | `src/compiler/x64 (modified)` | `unit`, `security`, `SMT`, `BMC` | `004` |
| `ADD` | `REQ-SDM-2.2-04-L01` | `REQ-SDM-2.2-04` | `R4` | `X64EncoderInsts.cpp shall encode MovFromFsDisp with FS prefix 0x64, REX.W, SIB addressing, and 32-bit displacement.` | `src/compiler/x64/X64EncoderInsts.cpp (modified)` | `unit`, `security` | `004` |
| `ADD` | `REQ-SDM-2.2-04-L02` | `REQ-SDM-2.2-04` | `R4` | `MIRVerifier.cpp shall reject stack canaries on noStackProtector functions and invalid MovFromFsDisp instructions.` | `src/compiler/x64/MIRVerifier.cpp (modified)` | `unit`, `security`, `SMT`, `BMC` | `004` |
| `ADD` | `REQ-CPP23-4.1-06` | `None` | `R5` | `CompilerSystem shall compile all freestanding VictoriOS Ring-3 PIE servers at -O2 into bootable ELF64 executables.` | `src/compiler/driver, src/compiler/x64 (modified)` | `smoke`, `integration`, `system`, `performance`, `SMT`, `BMC` | `005` |
| `ADD` | `REQ-CPP23-4.1-06-L01` | `REQ-CPP23-4.1-06` | `R5` | `CompilerDriverPipeline.cpp shall lower freestanding Ring-3 PIE server translation units through HIR, SSA, and MIR without diagnostics.` | `src/compiler/driver/CompilerDriverPipeline.cpp (modified)` | `smoke`, `integration`, `performance`, `SMT`, `BMC` | `005` |
| `ADD` | `REQ-CPP23-4.1-06-L02` | `REQ-CPP23-4.1-06` | `R5` | `ELF64Writer.cpp shall emit position-independent ELF64 relocatable objects compatible with ld.lld PIE linking for VictoriOS Ring-3 servers.` | `src/compiler/x64/ELF64Writer.cpp (modified)` | `smoke`, `integration`, `system`, `SMT`, `BMC` | `005` |

## Model-First and Vanguard Verification Handoff

Apply Vanguard `ef3c1d3` proof and traceability hygiene across every Stage 2 phase:

- Bind every `status = "verified"` parent and leaf to a real `SMT`, `TLA+`, or `BMC` proof (`allow_proofless_verified = false`).
- Reference at least one declared symbol from every traced `.hpp` leaf inside its bound `verification/bmc/*_bmc.cpp` harness (`_check_row_bmc_linkage`).
- Enforce `vanguard/smt_hygiene.py` (`REQ-VG-005-07`) across every `Z3` proof script (non-tautological claim and feasible or relaxed-domain mutant).
- Maintain `strict_symbol_component_match` in Doxygen XML (`<= 10` symbols per leaf, zero component mismatches).
- Satisfy `11/11` testing matrix disciplines with `0` waivers (`usability_ccc_cli`, `accessibility_ccc_cli` on `{build_dir}/ccc`, and `require_fuzz_assertions = true`).

Update `models/sysml/*.sysml` before editing source files. Then run:

```bash
python3 tools/vanguard/vanguard.py format .
python3 tools/vanguard/vanguard.py dag .
python3 tools/vanguard/vanguard.py doxygen .
python3 tools/vanguard/vanguard.py ste100 .
python3 tools/vanguard/vanguard.py code-standards .
python3 tools/vanguard/vanguard.py test-matrix . build
python3 tools/vanguard/vanguard.py sysml-verify . build
python3 tools/verify_victorios_ring3.py --ccc build/ccc --require-victorios
python3 tools/vanguard/vanguard.py commit-report . --init --staged --slug victorios-ring3-servers-bringup
```
