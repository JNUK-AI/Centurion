# Commit Convention

This document defines the Git commit convention for this repository.
Every human and LLM contributor must follow these rules and [AGENTS.md](AGENTS.md).

---

## 1. Commit Message Format

Use Conventional Commits 1.0.0 with mandatory scope and optional traceability trailers:

```text
<type>(<scope>): <imperative summary>

[optional body: concise active-voice explanation]

[optional trailers: Spec, SysML, Agent]
```

### Header Rules
1. Use the exact syntax `<type>(<scope>): <summary>`.
2. Write `<summary>` in imperative mood (`add`, `fix`, `model`, `verify`).
3. Start `<summary>` with a lowercase letter.
4. Do not end `<summary>` with a period.
5. Keep the header at 72 characters or fewer.
6. Do not write vague headers such as `wip`, `misc`, or `update files`.

---

## 2. Allowed Types and Scopes

### Types (`<type>`)
| Type | Meaning |
| :--- | :--- |
| `feat` | Implement compiler, runtime, or standard-library behavior |
| `fix` | Correct a semantic, optimization, encoding, or ABI defect |
| `sysml` | Add or update `SysML` v2 models in `models/sysml/` |
| `test` | Add or update TDD unit, ISO clause, oracle, or QEMU tests |
| `refactor` | Restructure code without changing observable behavior |
| `docs` | Add or update documentation, reports, or Doxygen prose |
| `style` | Apply `clang-format -style=WebKit` or whitespace fixes |
| `chore` | Update build scripts, CI linters, or repository metadata |

### Scopes (`<scope>`)
Use one primary module scope from [ARCHITECTURE.md](ARCHITECTURE.md):
`driver`, `diag`, `lex`, `parse`, `ast`, `sema`, `hir`, `ssa`, `x64`, `elf`, `stdlib`, `victorios`, `sysml`, `docs`, `ci`, `repo`.

---

## 3. Body and Traceability Trailers

### Body Rules (ASD-STE100 Aligned)
* Wrap body lines at 72 characters.
* Write in active voice and present tense.
* Keep procedural sentences at 20 words or fewer, and descriptive sentences at 25 words or fewer.
* Explain why the change is necessary and how it preserves architectural invariants.

### Traceability Trailers
Include relevant trailers at the bottom of the commit message:
* `Spec:` Exact clause citation (e.g., `ISO/IEC 14882:2024 §13.7.7.3`, `SysV AMD64 ABI §3.2.2`, `Itanium C++ ABI §2.5.2`).
* `SysML:` Approved model path in `models/sysml/` when code implements a modeled contract.
* `Agent:` Model role that authored the commit (`Orchestrator (Gemini 4 Neon High)` or `Executor (Gemini 4 Hydrogen High)`).

---

## 4. Atomicity and Gate Rules

1. Commit in workflow order: `sysml` changes first, `test` cases before or with `feat`, and never mix unrelated modules.
2. Never commit code that fails `-std=c++23 -Wall -Wextra -Wpedantic -Werror`, `clang-format -style=WebKit`, Doxygen `WARN_AS_ERROR`, IR verifiers, or the ASD-STE100 linter.
3. Keep `style` reformatting commits separate from functional `feat` or `fix` commits.

---

## 5. Examples

```text
sysml(sema): model concept subsumption normalization contract

Define AST and Sema interfaces for normalized atomic constraints.

Spec: ISO/IEC 14882:2024 §13.7.7.3
SysML: models/sysml/requirements/cpp23_sema_reqs.sysml
Agent: Orchestrator (Gemini 4 Neon High)
```

```text
test(x64): add red-zone invariant check for kernel mode

Verify that MIRVerifier rejects negative RSP offsets under -mno-red-zone.

Spec: SysV AMD64 ABI §3.2.2
Agent: Executor (Gemini 4 Hydrogen High)
```

```text
feat(elf): emit ELF64 relocatable section headers

Write section header string table and x86-64 relocation entries.
Verify encoded bytes against external objdump disassembly.

Spec: ELF64 Specification §1.2
SysML: models/sysml/abi/x64_elf64.sysml
Agent: Executor (Gemini 4 Hydrogen High)
```
