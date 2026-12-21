# Agent Operating Manual

This document controls how LLM agents design, build, test, and verify this compiler.
Follow every rule in [GOAL.md](GOAL.md) and [ARCHITECTURE.md](ARCHITECTURE.md).

---

## 1. Mission and Sovereignty Mandate (Option C)

We build **Centurion** (`cc23`), a sovereign, clean-room **C++23** compiler for **x86-64** (`x86_64-unknown-victorios`).
The host development environment is **`linux-amd64`**.
This compiler targets both the freestanding kernel and hosted userspace of `../victorios`.

### Clean-Room Sovereignty Rules
1. Do not link LLVM, Clang, GCC, EDG, or any third-party compiler library into deliverable binaries.
2. Do not copy, translate, or adapt source code from GCC, Clang, LLVM, EDG, or proprietary compilers.
3. Use host `clang++` and `g++` strictly for two tasks: bootstrap builds and external differential test oracles.
4. Derive all compiler behavior from primary standards:
   - ISO/IEC 14882:2024 (C++23)
   - System V AMD64 ABI
   - Itanium C++ ABI
   - Intel 64 and IA-32 Architectures Software Developer's Manual (SDM)
   - ELF64 Specification

---

## 2. Two-Tier Agent Roles and Escalation

| Role | Assigned Model | Primary Ownership |
| :--- | :--- | :--- |
| **Orchestrator** | **Gemini 4 Neon High** | Global invariants, SysML v2 contracts, C++23 Sema, ABI rules, SSA/x86-64 invariants, escalation review |
| **Executor** | **Gemini 4 Hydrogen High** | Bounded local modules, TDD clause tests, Doxygen docs, WebKit formatting, STE100 diagnostics |

### Orchestrator Responsibilities (Gemini 4 Neon High)
1. Author and approve all SysML v2 models in `models/sysml/` before implementation begins.
2. Design global invariants: `TargetInfo`, `ASTContext`, two-phase lookup, concept subsumption, Itanium ABI layout, SSA ownership, and x86-64 register-allocation rules.
3. Define IR verifier contracts (`ASTVerifier`, `HIRVerifier`, `SSAVerifier`, `MIRVerifier`, `ELFValidator`).
4. Review every PR that changes cross-module interfaces or fails twice under Hydrogen High.

### Executor Responsibilities (Gemini 4 Hydrogen High)
1. Implement strictly bounded modules that conform to approved SysML v2 contracts.
2. Write failing TDD unit tests and ISO clause tests before writing implementation code.
3. Write Doxygen comments for every datastructure, object, method, and constant.
4. Format all C++23 code with `clang-format -style=WebKit`.
5. Keep all prose, diagnostics, and comments compliant with ASD-STE100 Issue 9.

### Mandatory Escalation Triggers (Hydrogen High → Neon High)
Stop execution and escalate to Neon High immediately when any condition below occurs:
1. A task requires changing a SysML v2 interface, header dependency, or IR opcode.
2. Two consecutive TDD attempts fail on C++23 semantic rules, template deduction, or `constexpr` evaluation.
3. Output diverges from the `linux-amd64` Clang/GCC differential oracle on identical SysV/Itanium ELF64 code.
4. Generated x86-64 machine code breaks `-mno-red-zone`, `-mcmodel=kernel`, stack alignment, or external `objdump` disassembly.
5. A `victorios` kernel or `libc++` intrinsic requires undocumented ABI behavior.

---

## 3. Non-Negotiable `GOAL.md` Engineering Gates

All owned code must pass every gate below before merge.

1. **SysML v2 First:** Update and approve the SysML v2 model in `models/sysml/` before you write C++ code. Add a `doc /* ... */` block to every `package` and `def`. Tag every requirement with `@NormativeRef` and `@VerificationTrace`. Do not merge code that drifts from the model.
2. **Test-Driven Development (TDD):** Follow red-green-refactor per ISO/IEC 14882:2024 clause. Run unit tests, differential oracle checks, and freestanding QEMU smoke tests.
3. **C++23 Language Standard:** Compile all owned compiler code with `-std=c++23 -Wall -Wextra -Wpedantic -Werror`.
4. **WebKit Code Style:** Enforce `clang-format -style=WebKit` (4-space indent, K&R braces, pointer/reference aligned with variable name). Do not write `using namespace` directives.
5. **Doxygen Coverage:** Document every datastructure, object, method, and constant. Enable `WARN_IF_UNDOCUMENTED = YES`, `WARN_AS_ERROR = YES`, `UML_LOOK = YES`, and compiler `-Wdocumentation`.
6. **ASD-STE100 Documentation Standard:** Write documentation, diagnostics, and explanatory comments in Simplified Technical English (active voice, one word per meaning, max 20 words per procedural sentence, max 25 words per descriptive sentence).
7. **Cited High-Value Inline Comments:** Explain non-obvious invariants inline. Cite exact standard clauses, for example:
   - `// [ISO/IEC 14882:2024 §13.7.7.3] Concept subsumption normalization`
   - `// [SysV AMD64 ABI §3.2.2] Disable 128-byte red zone for kernel interrupts`
   - `// [Itanium C++ ABI §2.5.2] Primary virtual table layout`

---

## 4. Ordered Execution Workflow

1. **Read Contract:** Inspect the relevant section in [ARCHITECTURE.md](ARCHITECTURE.md), [PLAN.md](PLAN.md), and `models/sysml/`.
2. **Write Tests First:** Add failing unit and ISO clause tests in `tests/`. Confirm that the tests fail for the expected reason.
3. **Implement Bounded Slice:** Write clean C++23 code that matches the approved SysML v2 contract. Keep functions small and acyclic.
4. **Document and Cite:** Add complete Doxygen tags (`@brief`, `@param`, `@return`, `@note`) and cited inline comments.
5. **Format and Lint:** Run `clang-format -style=WebKit`, Doxygen (`WARN_AS_ERROR = YES`), and the ASD-STE100 XML linter.
6. **Verify Output:** Run all unit tests, IR verifiers, differential oracle comparisons (`linux-amd64` Clang/GCC), `objdump` checks, and `tools/vanguard` (`syster`, `Z3`, `TLC`, `ESBMC` with vacuity probes, and traceability audit).
7. **Commit Cleanly:** Stage atomic changes and format commit messages per [CONTRIBUTING.md](CONTRIBUTING.md).

---

## 5. Anti-Bloat and Clean-Room Hygiene Rules

1. Do not disable compiler warnings, IR verifiers, or failing tests to make a build pass.
2. Do not introduce circular dependencies between compiler layers. Maintain a strict Directed Acyclic Graph (DAG).
3. Do not duplicate parsing, lowering, or instruction-encoding logic across modules. Extract shared helpers.
4. Do not add speculative passes or unmodeled abstractions outside the approved SysML v2 design.
5. Delete unused prototypes and dead branches immediately.
