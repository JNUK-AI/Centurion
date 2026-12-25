# Centurion Compiler Architecture

This document defines the architecture of **Centurion** (`ccc`), a sovereign **C++23** compiler for **x86-64** (`x86_64-unknown-victorios`).
Every design choice enforces [GOAL.md](GOAL.md), [AGENTS.md](AGENTS.md), and Vanguard v1.3.0 rules.

---

## 1. Architectural Decision Record

* **Decision:** Build a full clean-room vertical stack (front-end, SSA optimiser, native x86-64 back-end, and runtime).
* **Context:** Centurion supports the clean-sheet operating system in `../victorios` with zero third-party compiler dependencies.
* **Evidence:** [PLAN.md](PLAN.md) defines the `SysML` v2 formal verification roadmap using `syster`, `Z3`, `TLA+`/`TLC`, and `ESBMC`.
* **Consequence:** Strict `SysML` v2 boundaries, IR verifiers, formal proofs, and `linux-amd64` differential oracles prevent silent miscompilations.

---

## 2. Host, Target Triple, and Compilation Modes

* **Host Environment:** `linux-amd64` (`x86_64-unknown-linux-gnu`).
* **Target Triple:** `x86_64-unknown-victorios`.
* **ABI Contract:** System V AMD64 ABI, LP64, Itanium C++ ABI, and ELF64.

Sharing this contract with `linux-amd64` lets host `clang++` and `g++` act as exact differential oracles.

| Property | Freestanding Kernel Mode | Hosted Userspace Mode |
| :--- | :--- | :--- |
| **Target Flags** | `-ffreestanding -mno-red-zone -mcmodel=kernel -ffunction-sections` | `-mcmodel=small`, optional `-fPIC -ffunction-sections` |
| **Runtime Subset** | `-fno-exceptions -fno-rtti` (configurable) | Full Itanium EH (`.eh_frame`) and RTTI |
| **Machine Features** | Privileged inline asm, FPU, and SSE2 control registers | Scalar and floating-point SSE2 and x87 codegen |
| **Standard Library** | Freestanding C++23 core headers | Sovereign C++23 stdlib, sysroot, `libc`, and `libm` |
| **Output Artefact** | ELF64 relocatable objects and static kernel images | ELF64 executables, shared libraries, and startup objects |

---

## 3. End-to-End Compiler Pipeline

Each stage ends with a mandatory structural verifier before the next stage executes.

```mermaid
flowchart TD
    Src["C++23 Source + victorios Sysroot"] --> Drv["Driver & TargetInfo (x86_64-unknown-victorios)"]
    Drv --> Lex["Preprocessor & Lexer (Phases 1–4)"]
    Lex --> Par["Recursive-Descent Parser & AST"]
    Par --> V1["ASTVerifier"]
    V1 --> Sema["Sema, Templates, Concepts & ConstEval"]
    Sema --> HIR["Sovereign HIR (Itanium ABI, Lifetime, EH)"]
    HIR --> V2["HIRVerifier"]
    V2 --> SSA["SSA Optimiser (Mem2Reg, Alias, Inliner, DCE)"]
    SSA --> V3["SSAVerifier"]
    V3 --> MIR["x86-64 MIR (ISel, RegAlloc, -mno-red-zone Prologue)"]
    MIR --> V4["MIRVerifier"]
    V4 --> Enc["Native x86-64 Machine Encoder (REX/VEX/ModR/M/SIB)"]
    Enc --> ELF["ELF64 Object & Executable Writer (.text, .eh_frame, relocs)"]
```

---

## 4. Module Dependency DAG and Namespaces

Module dependencies form a strict Directed Acyclic Graph (DAG).
Every directory under `include/compiler/<mod>` and `src/compiler/<mod>` maps directly to `namespace compiler::<mod>` (`MISRA-M23-022`, `ARCH-001`).

```mermaid
flowchart LR
    target["compiler::target"]
    diag["compiler::diag"]
    lex["compiler::lex"] --> diag
    parse["compiler::parse"] --> lex
    parse --> diag
    sema["compiler::sema"] --> parse
    sema --> target
    sema --> diag
    hir["compiler::hir"] --> parse
    hir --> target
    hir --> diag
    ssa["compiler::ssa"] --> hir
    ssa --> diag
    x64["compiler::x64"] --> ssa
    x64 --> target
    x64 --> diag
    driver["compiler::driver"] --> x64
    driver --> sema
```

---

## 5. Complexity Containment Strategy

Five defences prevent silent miscompilations across the vertical stack:

1. **IR Boundary Verifiers:** `ASTVerifier`, `HIRVerifier`, `SSAVerifier`, and `MIRVerifier` check types, dominance, SSA rules, and ABI invariants.
2. **Differential Oracle:** Hosted tests compare `ccc` outputs against host `clang++` and `g++`.
3. **Static Kernel Invariants:** `MIRVerifier` forbids negative `RSP` red-zone accesses under `-mno-red-zone` and invalid kernel relocations.
4. **Machine-Byte Audit:** Tests disassemble emitted ELF64 objects with `objdump -d -M intel` against the Intel SDM.
5. **Two-Tier Design:** Neon High owns global contracts; Hydrogen High implements bounded modules under TDD.

---

## 6. Repository Structure

```text
Centurion/
├── GOAL.md                         # Project goal and technical requirements
├── README.md                       # Overview, metrics, and quick-start guide
├── AGENTS.md                       # Operating rules and Vanguard gates
├── ARCHITECTURE.md                 # Sovereign vertical-stack architecture
├── PLAN.md                         # SysML v2 formal verification roadmap
├── vanguard.toml                   # Declarative Vanguard v1.3.0 manifest
├── Doxyfile                        # Strict Doxygen configuration
├── .clang-format                   # WebKit style with aligned assignments
├── .clang-tidy                     # MISRA C++:2023 static analysis profile
├── models/sysml/                   # Authoritative SysML v2 models and leaves
├── verification/                   # toolchain.lock, TCB, SMT, TLA+, and BMC
├── docs/dashboard/                 # Coverage and conformance dashboards
├── include/compiler/<mod>/         # Public module headers
├── src/compiler/<mod>/             # Module implementations
├── runtime/                        # Sovereign Itanium C++ ABI runtime
├── stdlib/                         # Sovereign freestanding and hosted C++23 headers
├── tests/                          # Unit, clause, differential, and QEMU tests
└── tools/                          # Vanguard submodule, hooks, and scripts
```

---

## 7. Bring-Up Phases

1. **Phase 0 — Foundation:** Locked `TargetInfo`, initial `SysML` v2 models, CI gates, and lexer-to-ELF64 slice.
2. **Phase 1 — Kernel Bring-Up:** Delivered freestanding C++23, inline asm, and QEMU kernel boot tests.
3. **Phase 2 — Core Front-End:** Delivered two-phase lookup, concepts, `constexpr`, and Itanium ABI layout.
4. **Phase 3 — Optimiser and Userspace:** Delivered SSA passes, modules, coroutines, and sovereign `stdlib/`.
5. **Phases 4–10 — Verification and ISO Closure:** Verified all baseline requirements, `../victorios` builds, and ISO clauses.
6. **Phases 11–18 and Compliance Waves:** Reached `37/37` three-stage self-hosting, zero compiler ICEs, and zero Layer 1 runtime crashes.
