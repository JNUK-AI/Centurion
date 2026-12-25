# Agent Operating Manual

This document controls how coding agents design, build, test, and verify Centurion.
Follow every rule in [GOAL.md](GOAL.md), [ARCHITECTURE.md](ARCHITECTURE.md), and `tools/vanguard/rules/`.

---

## 1. Mission and Sovereignty Mandate

Centurion (`ccc`) is a sovereign, clean-room **C++23** compiler for **x86-64** (`x86_64-unknown-victorios`).
The host development environment is `linux-amd64`.
The compiler targets both the freestanding kernel and hosted userspace of `../victorios`.

### Clean-Room Sovereignty Rules
1. Do not link LLVM, Clang, GCC, EDG, or third-party compiler libraries into deliverable binaries.
2. Do not copy or adapt source code from GCC, Clang, LLVM, EDG, or proprietary compilers.
3. Use host `clang++` and `g++` strictly for bootstrap builds and external differential test oracles.
4. Derive compiler behaviour from primary standards:
   - ISO/IEC 14882:2024 (C++23)
   - System V AMD64 ABI
   - Itanium C++ ABI
   - Intel 64 and Intel Architecture 32-bit Software Developer's Manual (SDM)
   - ELF64 Specification

---

## 2. Two-Tier Agent Roles

| Role | Assigned Model | Primary Ownership |
| :--- | :--- | :--- |
| **Orchestrator** | **Gemini 4 Neon High** | Global invariants, `SysML` v2 contracts, Sema, ABI rules, IR verifiers, escalations |
| **Executor** | **Gemini 4 Hydrogen High** | Bounded modules, TDD tests, Doxygen docs, formatting, STE100 compliance |

### Mandatory Escalation Triggers
Stop and escalate to Neon High immediately when any condition below occurs:
1. A task changes a `SysML` v2 interface, header dependency, or IR opcode.
2. Two consecutive TDD attempts fail on semantic rules, template deduction, or `constexpr` evaluation.
3. Output diverges from the `linux-amd64` Clang or GCC differential oracle.
4. Generated machine code breaks `-mno-red-zone`, `-mcmodel=kernel`, stack alignment, or `objdump` disassembly.

---

## 3. Non-Negotiable Vanguard Engineering Gates

All owned code must pass every Vanguard v1.3.0 gate before merge.

1. **`SysML` v2 First and Proof Hygiene:** Update `models/sysml/` before changing code. Add `doc /* ... */` to every package and definition. Use `VanguardNormative`, `strict_hygiene`, and full requirement granularity (`<= 25` words, one `shall`, leaf-only bindings). Reject proofless `verified` traces, unlinked `BMC` headers, returning assume macros, and tautological `TLA+` invariants.
2. **Test-Driven Development:** Follow red-green-refactor per ISO/IEC 14882:2024 clause. Run unit, oracle, and QEMU smoke tests.
3. **C++23 Standard:** Compile owned compiler code with `-std=c++23 -Wall -Wextra -Wpedantic -Werror`.
4. **WebKit Formatting:** Run `clang-format -style=file` matching `.clang-format` with `AlignConsecutiveAssignments: Consecutive`. Do not write `using namespace`.
5. **Directory-Aligned Namespaces:** Mirror `include/compiler/<mod>` and `src/compiler/<mod>` paths with `namespace compiler::<mod>` (`MISRA-M23-022`, `ARCH-001`).
6. **Clean Code and MISRA C++:2023:** Keep functions within `<= 50` lines, `<= 5` parameters, `<= 4` nesting levels, and `<= 12` complexity. Keep source files within `<= 800` lines (`CC-009`). Enforce `tools/vanguard/rules/CODING_STANDARDS.md` via `vanguard.py code-standards`.
7. **Doxygen Coverage:** Document every struct, class, enum, enumerator, field, method, function, template, concept, type alias, and constant. Add `@satisfies <LEAF-REQ-ID>` tags. Enable `WARN_IF_UNDOCUMENTED = YES`, `WARN_AS_ERROR = YES`, and `-Wdocumentation`.
8. **Simplified Technical English:** Write prose, diagnostics, and comments in STE100 (Simplified Technical English). Use active voice, British English, metric SI units, and short sentences (`<= 25` words, `<= 20` procedural).
9. **Commit Engineering Reports:** Add a report at `docs/reports/commits/YYYY-MM-DD-<slug>.md` for every substantive commit. Include an Executive Summary, diagrams, charts, and LaTeX equations.
10. **Manifest Schema Compliance:** Keep `vanguard.toml` free of unknown sections, unrecognised keys, alias conflicts, and invalid types. Place downstream metadata inside `[custom]`.

---

## 4. Ordered Execution Workflow

1. **Read Contract:** Inspect [ARCHITECTURE.md](ARCHITECTURE.md), [PLAN.md](PLAN.md), and `models/sysml/`.
2. **Write Tests First:** Add failing unit and ISO clause tests in `tests/`.
3. **Implement Slice:** Write clean C++23 code matching the `SysML` v2 contract and MISRA C++:2023 rules.
4. **Document and Cite:** Add Doxygen tags, `@satisfies`, and exact standard clause comments.
5. **Verify Gates:** Run `format`, `dag`, `doxygen`, `ste100`, `code-standards`, `test-matrix`, `sysml-verify`, and `commit-report`. Verify acyclic imports and `[[dag.library_isolation]]` rules.
6. **Commit Cleanly:** Stage atomic changes and follow [CONTRIBUTING.md](CONTRIBUTING.md).

---

## 5. Agent Skills

Discover Vanguard skills under `tools/vanguard/.agents/skills/*/SKILL.md`:

- **Greenfield Requirements Capture (`greenfield-requirements-capture`):** Read `tools/vanguard/.agents/skills/greenfield-requirements-capture/SKILL.md` when scoping greenfield requirements or building a phased plan.
- **Feature Requirements Capture (`feature-requirements-capture`):** Read `tools/vanguard/.agents/skills/feature-requirements-capture/SKILL.md` when adding a feature or improvement to Centurion.
