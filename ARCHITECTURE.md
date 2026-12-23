# Centurion Compiler Architecture (Sovereign Option C)

This document defines the architecture of **Centurion** (`cc23`), a sovereign **C++23** compiler for **x86-64** (`x86_64-unknown-victorios`).
Every design choice enforces [GOAL.md](GOAL.md) and aligns with [AGENTS.md](AGENTS.md).

---

## 1. Architectural Decision Record: ADR-001 (Sovereign Vertical Stack)

* **Decision:** Build **Option C — Full Clean-Room Vertical Stack** (Front-End + SSA Optimizer + Native x86-64 Back-End + Freestanding/Hosted Runtime).
* **Context:** This compiler supports the clean-sheet operating system in `../victorios`. Both projects require full supply-chain and technical sovereignty with zero third-party compiler dependencies.
* **Evidence Base:** See [PLAN.md](PLAN.md) for the `SysML` v2 formal verification roadmap reusing the `../victorios` three-layer verification stack (`syster`, `Z3`, `TLA+`/`TLC`, `ESBMC`).
* **Consequence:** We absorb full cross-layer complexity across C++23 semantics, SSA optimization, and x86-64 code generation. To prevent silent miscompilations and architectural bloat, we enforce strict `SysML` v2 boundaries, mandatory IR verifiers at every stage, formal proof gates, and `linux-amd64` differential oracles.

---

## 2. Host, Target Triple, and Dual Compilation Modes

* **Host Environment:** `linux-amd64` (`x86_64-unknown-linux-gnu`)
* **Target Triple:** `x86_64-unknown-victorios`
* **ABI Contract:** **System V AMD64 ABI** + **LP64** + **Itanium C++ ABI** + **ELF64**

Sharing System V AMD64, LP64, Itanium C++ ABI, and ELF64 with `linux-amd64` allows host `clang++` and `g++` to act as exact external differential oracles for user-mode semantics and object layout.

| Property | Freestanding Kernel Mode (`../victorios` kernel) | Hosted Userspace Mode (`../victorios` apps) |
| :--- | :--- | :--- |
| **Target Flags** | `-ffreestanding -mno-red-zone -mcmodel=kernel -ffunction-sections` | Hosted default (`-mcmodel=small`, optional `-fPIC -ffunction-sections`) |
| **Runtime Subset** | `-fno-exceptions -fno-rtti` (configurable) | Full Itanium EH (`.eh_frame`) + RTTI |
| **Machine Features** | Privileged inline asm (`CR3`, `MSR`, `IDT`, `LGDT`, `INVLPG`, `XGETBV`/`XSETBV`, `FXSAVE`/`FXRSTOR`, `MXCSR`, x87 FPU) | Full SSE2/x87 scalar and floating-point codegen |
| **Standard Library** | Freestanding C++23 core (`<cstdint>`, `<type_traits>`, `<bit>`, `<span>`) | Sovereign C++23 stdlib + `victorios` sysroot + `libc` / `libm` |
| **Output Artifact** | ELF64 relocatable objects & static kernel image (`STB_LOCAL`, `STB_WEAK`, weak-undef `GotPcRel`, `.data` relocs) | ELF64 static/dynamic executables, shared libraries (`libc.so`, `ld-victorios.so`, `dlfcn`), and CRT |

---

## 3. End-to-End Compiler Pipeline

Every stage below is self-contained and ends with a mandatory structural verifier before the next stage runs.

```mermaid
flowchart TD
    Src["C++23 Source + victorios Sysroot"] --> Drv["Driver & TargetInfo (x86_64-unknown-victorios)"]
    Drv --> Lex["Preprocessor & Lexer (Phases 1–4)"]
    Lex --> Par["Recursive-Descent Parser & AST"]
    Par --> V1["ASTVerifier"]
    V1 --> Sema["Sema, Templates, Concepts & ConstEval"]
    Sema --> HIR["Sovereign HIR (Itanium ABI, Lifetime, EH)"]
    HIR --> V2["HIRVerifier"]
    V2 --> SSA["SSA Optimizer (Mem2Reg, Alias, Inliner, DCE)"]
    SSA --> V3["SSAVerifier"]
    V3 --> MIR["x86-64 MIR (ISel, RegAlloc, -mno-red-zone Prologue)"]
    MIR --> V4["MIRVerifier"]
    V4 --> Enc["Native x86-64 Machine Encoder (REX/VEX/ModR/M/SIB)"]
    Enc --> ELF["ELF64 Object & Executable Writer (.text, .eh_frame, relocs)"]
```

---

## 4. Core Component UML Dependency Graph

Dependencies form a strict Directed Acyclic Graph (DAG). Lower layers never depend on upper layers.

```mermaid
classDiagram
    class TargetInfo {
        +Triple arch_os_abi
        +bool is_freestanding
        +bool disable_red_zone
        +bool function_sections
        +CodeModel code_model
        +DataLayout lp64_layout()
    }
    class Diagnostics {
        +emit_ste100_error(SourceLoc, DiagId)
        +uint32_t error_count()
    }
    class SourceManager {
        +load_file(Path)
        +resolve_loc(SourceLoc)
    }
    class Lexer {
        +next_token() Token
    }
    class ASTContext {
        +allocate_node()
    }
    class Parser {
        +parse_translation_unit()
    }
    class Sema {
        +resolve_two_phase_lookup()
        +check_concept_subsumption()
        +evaluate_constexpr()
    }
    class ABIInfo {
        +target() TargetInfo
        +compute_itanium_layout()
        +mangle_itanium_symbol()
        +classify_sysv_arg()
    }
    class HIRModule {
        +lower_from_ast()
        +verify() bool
    }
    class SSAModule {
        +construct_ssa()
        +run_passes()
        +verify() bool
    }
    class X64Machine {
        +select_instructions()
        +allocate_registers()
        +verify_red_zone_invariant() bool
    }
    class X64Encoder {
        +encode_instruction()
    }
    class ELF64Writer {
        +emit_object_or_executable()
    }

    Lexer --> SourceManager
    Lexer --> Diagnostics
    Parser --> Lexer
    Parser --> ASTContext
    Sema --> ASTContext
    Sema --> TargetInfo
    Sema --> Diagnostics
    ABIInfo --> TargetInfo
    HIRModule --> ASTContext
    HIRModule --> ABIInfo
    SSAModule --> HIRModule
    X64Machine --> SSAModule
    X64Machine --> TargetInfo
    X64Encoder --> X64Machine
    ELF64Writer --> X64Encoder
```

---

## 5. Complexity Containment and Anti-Double-Debugging Strategy

Option C absorbs full-stack complexity across C++23 semantics, SSA optimization, and x86-64 code generation. Without strict barriers, a subtle x86-64 miscompilation looks identical to a `victorios` kernel fault. We enforce five mandatory defenses:

1. **Mandatory IR Boundary Verifiers:** `ASTVerifier`, `HIRVerifier`, `SSAVerifier`, and `MIRVerifier` run in all debug and CI builds. Each verifier asserts type consistency, dominance, SSA single-definition rules, and calling-convention invariants.
2. **`linux-amd64` Differential Oracle:** Run hosted C++23 test programs through both our compiler and host `clang++`/`g++` (`-std=c++23`). Compare runtime outputs, return codes, and ABI layouts automatically.
3. **Static Kernel-Invariant Verification:** `MIRVerifier` statically asserts that `-mno-red-zone` functions never address negative stack offsets below `RSP` before frame allocation, and that `-mcmodel=kernel` emits valid 32-bit sign-extended relocations.
4. **Independent Machine-Byte Audit:** Disassemble emitted `.o` and ELF64 binaries using an external disassembler (`objdump -d -M intel`) inside CI tests to verify exact opcode, ModR/M, SIB, and REX/VEX encodings against the Intel SDM.
5. **Two-Tier Cognitive Partition:** Gemini 4 Neon High designs all global `SysML` v2 contracts, Sema invariants, and IR verifiers; Gemini 4 Hydrogen High implements isolated modules under TDD and escalates on any semantic or ABI mismatch.

---

## 6. Planned Repository Structure

```text
Centurion/
├── GOAL.md                         # Authoritative project goal & technical requirements
├── README.md                       # Project overview, standards & quick-start guide
├── AGENTS.md                       # Operating rules for Neon High & Hydrogen High
├── ARCHITECTURE.md                 # Sovereign Option C blueprint & UML seeds
├── PLAN.md                         # SysML v2 formal verification roadmap (Phases 0–18)
├── vanguard.toml                   # Declarative SysML, ABI, DAG, STE100, and sanitizer config
├── Doxyfile                        # Strict Doxygen config (WARN_AS_ERROR, UML_LOOK, @satisfies/@verifies)
├── .clang-format                   # WebKit style configuration
├── models/
│   └── sysml/                      # Authoritative SysML v2 requirements, ABI, architecture, and traceability
├── verification/
│   ├── toolchain.lock              # SHA-256 and version pins for formal verification tools
│   ├── tcb_assumptions.md          # Explicit Trusted Computing Base assumptions
│   ├── smt/                        # Z3 SMT proofs and translation validation
│   ├── tla/                        # TLA+ / TLC state-machine specs
│   └── bmc/                        # ESBMC C++23 harnesses (with vacuity probes)
├── docs/
│   └── dashboard/                  # Live Doxygen, coverage, and conformance dashboard
├── include/compiler/               # Public module headers (Doxygen-documented)
├── src/
│   ├── driver/                     # CLI, TargetInfo (victorios), pipeline runner
│   ├── diag/                       # ASD-STE100 diagnostics & SourceManager
│   ├── lex/                        # Preprocessor & C++23 lexer
│   ├── parse/                      # Recursive-descent parser & AST
│   ├── sema/                       # Two-phase lookup, concepts, templates, ConstEval
│   ├── hir/                        # ABIInfo (SysV/Itanium) & AST-to-HIR lowering
│   ├── ssa/                        # SSA IR, SSAVerifier, Mem2Reg & optimization passes
│   └── x64/                        # x86-64 ISel, RegAlloc, Encoder & ELF64Writer
├── runtime/                        # Sovereign Itanium C++ ABI runtime (cxxabi_runtime.cpp)
├── stdlib/                         # Sovereign freestanding & hosted C++23 headers
├── tests/
│   ├── unit/                       # Component-level TDD & VictoriOS regression suites
│   ├── clauses/                    # ISO/IEC 14882:2024 clause-by-clause tests
│   ├── differential/               # linux-amd64 Clang/GCC oracle comparison tests
│   └── freestanding/               # QEMU x86-64 kernel-mode smoke tests
└── tools/                          # Vanguard submodule (tools/vanguard), hooks & CI scripts
```

---

## 7. Bring-Up Phases

1. **Phase 0 — Architecture & Governance Spike:** Lock `x86_64-unknown-victorios` `TargetInfo`, approve initial `SysML` v2 models, enforce WebKit/Doxygen/STE100 CI gates, and verify a vertical slice from lexer to `objdump`-audited ELF64 binary.
2. **Phase 1 — Freestanding `victorios` Kernel Bring-Up:** Deliver C++23 core subset, `-ffreestanding`, `-mno-red-zone`, `-mcmodel=kernel`, inline assembly, freestanding headers, and QEMU `../victorios` kernel boot tests.
3. **Phase 2 — Full Core C++23 Front-End & Itanium ABI:** Deliver two-phase template lookup, C++20/23 concepts subsumption, `deducing this`, `if consteval`, full `constexpr` evaluation, and Itanium vtables/RTTI/unwinding.
4. **Phase 3 — SSA Optimizer, Modules, and Hosted Self-Hosting:** Deliver full SSA optimization passes, C++20/23 modules and coroutines, sovereign hosted C++23 standard library, and `victorios` userspace compilation.
5. **Phase 4–5 — Formal Verification Closure & Full `victorios` Validation:** Close all `49` `SysML` v2 requirements (`45` verified, `4` audited TCB, `0` planned), compile all `43/43` `../victorios` C++23 translation units (`22/22` linked targets), and pass `test_boot.py`, `test_smp_boot.py`, and `test_xcu_utilities.py` (`89` XCU utilities) in live QEMU.
6. **Phase 6–10 — Full ISO/IEC 14882:2024 Compliance:** All Phases 0–10 are complete (`84` verified, `4` audited TCB, `0` planned across `88` total `SysML` v2 requirements; **Phases 6–10 complete: `8/8` Phase 6, `11/11` Phase 7, `11/11` Phase 8, `8/8` Phase 9, and `1/1` Phase 10 verified**).
7. **Phases 11–18, Zero-ICE & Core C++23 Waves 1–2:** Closed all `107` `SysML` v2 requirements (`103` verified, `4` audited TCB, `0` planned), expanded sovereign `stdlib/` (`106` C++23 + `23` Annex D headers), achieved deterministic 3-stage `cc23` self-hosting across `37/37` TUs at `-O2`, eliminated all compiler ICEs and all Layer 1 runtime crashes across external conformance (`0` ICEs, `0` Layer 1 runtime crashes, `47` total runtime crashes, `0` regressions, `4,798 / 16,456` strict), and advanced Pure-ISO C++23 compliance to `2,409 / 9,286` (`25.94%`, Layer 1 `1,390 / 2,630` = `52.85%`, `359` non-ISO vendor/warning checks excluded).
