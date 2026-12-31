# Commit Convention

This document defines the Git commit convention for Centurion.
Every contributor must follow these rules, [AGENTS.md](AGENTS.md), and `tools/vanguard/rules/`.

---

## 1. Commit Message Format

Use Conventional Commits 1.0.0 with a mandatory scope and optional trailers:

```text
<type>(<scope>): <imperative summary>

[optional body: concise active-voice explanation]

[optional trailers: Spec, SysML, Report-Exempt, Agent]
```

### Header Rules
1. Use `<type>(<scope>): <summary>`.
2. Write `<summary>` in imperative mood.
3. Start `<summary>` with a lowercase letter.
4. Do not end `<summary>` with a period.
5. Keep headers at 72 characters or fewer.

---

## 2. Allowed Types and Scopes

| Type | Meaning |
| :--- | :--- |
| `feat` | Implement compiler, runtime, or library behaviour |
| `fix` | Correct a semantic, optimisation, encoding, or ABI defect |
| `sysml` | Update `SysML` v2 models in `models/sysml/` |
| `test` | Update unit, clause, oracle, or QEMU tests |
| `refactor` | Restructure code without observable behaviour changes |
| `docs` | Update documentation, reports, or Doxygen prose |
| `style` | Apply `clang-format` or whitespace fixes |
| `chore` | Update build scripts, tooling, or metadata |

Use one module scope: `driver`, `diag`, `lex`, `parse`, `ast`, `sema`, `hir`, `ssa`, `x64`, `elf`, `stdlib`, `victorios`, `sysml`, `docs`, `ci`, or `repo`.

---

## 3. Body, Reports, and Traceability Trailers

* Wrap body lines at 72 characters.
* Write active-voice sentences in British English with metric SI units.
* Keep sentences at 25 words or fewer (20 words for procedures).
* Include a commit engineering report at `docs/reports/commits/YYYY-MM-DD-<slug>.md` for substantive commits.
* Add `Report-Exempt: <rationale>` (at least three words) only for justified trivial exceptions.
* Include `Spec:` and `SysML:` trailers when relevant.

---

## 4. Atomicity and Gate Rules

1. Commit in workflow order: `sysml` changes first, `test` cases before or with `feat`.
2. Do not commit code that fails `format`, `dag`, `ste100`, `code-standards`, `test-matrix`, or `sysml-verify`.
3. Keep `style` reformatting commits separate from functional commits.
4. Run `tools/check_gates.sh merge` before merging. Require all 14 gates to pass on the candidate revision.
