# Centurion — Sovereign C++23 x86-64 Compiler (`cc23`)

**Centurion** (`cc23`) is a sovereign, clean-room **C++23** (`ISO/IEC 14882:2024`) compiler targeting the **x86-64** architecture (`x86_64-unknown-victorios`), developed in a **`linux-amd64`** host environment for the clean-sheet operating system in `../victorios`.

**Current Status:** Phases 0–18 Complete — Deterministic 3-Stage Self-Hosting, Expanded ISO C++23 Conformance, & `SysML` v2 Formal Verification (`107` total requirements: `103` verified, `4` audited TCB, `0` planned across `20` `.sysml` files, `320` enum values + `11` LP64 constants, bit-for-bit fixed point `SHA-256(cc23-stage2) == SHA-256(cc23-stage3)` across `37/37` Centurion C++23 TUs at `-O2`, `4,535 / 16,456` (`27.56%`) external conformance pass rate with `0` regressions, and in-repo freestanding higher-half QEMU boot smoke passing under both `build/cc23` and `cc23-stage3`). See [PLAN.md](PLAN.md).

*Roadmap Closure:* All Phases 0–18 are complete with `0` planned requirements remaining in [PLAN.md](PLAN.md). External conformance XFAILs and remaining compiler crashes stay tracked honestly in [docs/dashboard/conformance_scorecard.md](docs/dashboard/conformance_scorecard.md) for future hardening.

---

## Architecture Decision

This project uses **Option C — Sovereign Full Clean-Room Vertical Stack**:
* **Zero Third-Party Compiler Dependencies:** Owned C++23 front-end, SSA optimizer, native x86-64 machine encoder, ELF64 emitter, and freestanding/hosted C++23 runtime.
* **Target Contract:** `x86_64-unknown-victorios` using **System V AMD64 ABI**, **LP64**, **Itanium C++ ABI**, and **ELF64**, supporting both freestanding kernel builds (`-mno-red-zone`, `-mcmodel=kernel`, inline assembly) and hosted userspace binaries.
* **Full Roadmap:** Read [PLAN.md](PLAN.md).

---

## Technical Requirements (`GOAL.md`)

Every artifact in this repository must satisfy all mandates in [GOAL.md](GOAL.md):

| Requirement | Enforcement Gate |
| :--- | :--- |
| **ASD-STE100** | Automated 53-rule STE linter run against Doxygen XML output and diagnostics |
| **SysML v2 First** | Approved `SysML` v2 models in `models/sysml/` validated by `syster` with `@NormativeRef` and `@VerificationTrace` |
| **TDD Workflow** | Clause-based tests + `linux-amd64` Clang/GCC differential oracle + QEMU kernel tests |
| **Doxygen** | `WARN_IF_UNDOCUMENTED=YES`, `WARN_AS_ERROR=YES`, `UML_LOOK=YES`, `-Wdocumentation` |
| **C++23** | `-std=c++23 -Wall -Wextra -Wpedantic -Werror` |
| **WebKit Style** | `clang-format -style=WebKit` (4-space indent, K&R braces, no `using namespace`) |
| **Cited Comments** | High-value inline comments citing exact ISO, SysV ABI, Itanium ABI, or Intel SDM sections |

---

## Agentic Execution Model

Development runs under a two-tier LLM workflow governed by [AGENTS.md](AGENTS.md):
* **Orchestrator (`Gemini 4 Neon High`):** Owns `SysML` v2 contracts, global invariants, C++23 Sema/template/ABI rules, IR verifier specifications, and escalations.
* **Executor (`Gemini 4 Hydrogen High`):** Implements bounded local modules, TDD suites, Doxygen documentation, WebKit formatting, and ASD-STE100 compliance under strict escalation rules.

---

## Project Documents

* [GOAL.md](GOAL.md) — Authoritative project goal and technical requirements.
* [PLAN.md](PLAN.md) — `SysML` v2 formal verification and conformance roadmap (Phases 0–18).
* [ARCHITECTURE.md](ARCHITECTURE.md) — Sovereign Option C blueprint, dependency DAG, dual kernel/user modes, and IR verification strategy.
* [AGENTS.md](AGENTS.md) — Mandatory rules, gates, and escalation protocol for Neon High and Hydrogen High.
* [CONTRIBUTING.md](CONTRIBUTING.md) — Git commit convention, traceability trailers, and atomicity rules.
* [verification/tcb_assumptions.md](verification/tcb_assumptions.md) — Explicit Trusted Computing Base assumptions outside automated proofs.
* [verification/toolchain.lock](verification/toolchain.lock) — SHA-256 and version pins for `clang`, `clang++`, `ld.lld`, `syster`, `Z3`, `ESBMC`, and `TLC`.
* [docs/dashboard/index.html](docs/dashboard/index.html) — Interactive Doxygen documentation coverage and GCC `gcov` test coverage dashboard (data in [docs/dashboard/metrics.json](docs/dashboard/metrics.json)).

---

## Verification & Coverage Dashboard

Run all 11 engineering gates (WebKit style, DAG check, Clang + GCC C++23 builds, CTest, Doxygen UML, ASD-STE100 linter, GCC `gcov` coverage, dashboard generation, `SysML` v2 formal verification, and host `ASan`/`UBSan` + bounded `libFuzzer` smoke tests):

```bash
bash tools/check_gates.sh
```

Latest verified gate metrics (Phases 0–18 Complete, Deterministic 3-Stage Self-Hosting Passing):
* **Sovereign Standard Library:** `106` freestanding/hosted C++23 headers + `23` Annex D C `.h` headers in [stdlib/](stdlib/)
* **Deterministic 3-Stage Self-Hosting:** `37/37` Centurion C++23 TUs compiled at `-O2` across Stage 1 -> Stage 2 -> Stage 3 with exact bit-for-bit fixed point `SHA-256(cc23-stage2) == SHA-256(cc23-stage3) == b3907516adb37a4ccc53c9e276539c5095545fe4f5a45be2947575caddbfd358` (`26,550,720` bytes); `cc23-stage3` matches `build/cc23` on `clang-cxx` (`324/872`, `37.16%`, `0` regressions, `0` crashes)
* **Doxygen Coverage:** `2,962 / 2,962` entities (`100.00%`, `WARN_AS_ERROR=YES`, `560` UML SVGs across `65` compiler files)
* **ASD-STE100 Linter:** `0` violations across `333` XML files, `5,284` descriptions, and `41` diagnostics
* **Test Coverage (GCC `gcov`):** `62.64%` lines (`41,253/65,862`), `78.08%` functions (`1,083/1,387`), `54.67%` logical branches (`32,693/59,799`)
* **CTest Suite:** `61 / 61` passed on both Clang and GCC (`unit.*`, `clauses.iso14882_2024`, `differential.clang_gcc_oracle`, `freestanding.victorios_kernel_smoke`, `selfhost.three_stage_bootstrap`, `conformance.runner_unit`, and `formal.sysml_verify`)
* **Freestanding & VictoriOS Status:** In-repo freestanding kernel build (`-mno-red-zone -mcmodel=kernel`) and higher-half QEMU boot smoke (`tests/freestanding/test_freestanding_smoke.py`, `exit=33, COM1 verified`) pass under both `build/cc23` and `cc23-stage3`. In Phase 10, `../victorios` built `43/43` C++23 TUs and passed `3/3` QEMU suites; the external sibling `../victorios/` repository is not present in this workspace, so the live VictoriOS rebuild was not re-executed in Phase 18.
* **Open-Source C++23 Conformance Scorecard (Phase 18):** `4,535 / 16,456` (`27.56%`; `3,516 / 14,319` positive `24.55%`, `1,019 / 2,137` strict negative `47.68%`, `11,921` XFAIL, `0` regressions, `99` progressions vs Phase 16 baseline `4,436 / 16,456`, `69` crashes, `6` timeouts, `231` skipped):
  * `clang-cxx`: `324 / 872` (`37.16%`, `0` regressions, `1` crash on `build/cc23`; `0` crashes on `cc23-stage3`)
  * `gcc-cpp23`: `842 / 1,962` (`42.92%`, `0` regressions, `11` crashes)
  * `libcxx-stdlib[cc23]`: `948 / 6,811` (`13.92%`, `0` regressions, `49` crashes)
  * `libcxx-stdlib[host-header-audit]`: `2,421 / 6,811` (`35.55%`, `0` regressions, `8` crashes)

### Open-Source C++23 Conformance (Layer 1 + Layer 2)

Fetch pinned external Clang `test/CXX`, GCC `g++.dg/cpp23`, and `libc++` test suites into the git-ignored `.conformance-cache/` boundary, then run black-box regression checks against [tests/conformance/baseline.json](tests/conformance/baseline.json):

```bash
python3 tools/fetch_conformance_suites.py --suites all
python3 tools/run_conformance.py --check-regressions
```

See [docs/dashboard/conformance_scorecard.md](docs/dashboard/conformance_scorecard.md) (and the embedded section in [docs/dashboard/index.html](docs/dashboard/index.html)) for the baseline scorecard across ISO C++23 clauses and `stdlib/` headers.

---

## License

This project uses the MIT License. See [LICENSE](LICENSE).

---

## Why Centurion?

**Centurion** is named after **HMS *Centurion***, a Royal Navy *King George V*-class dreadnought battleship (1911). It continues the Royal Navy battleship naming lineage used across this ecosystem:

* **VictoriOS** (*HMS Victory*) — POSIX-compliant operating system
* **Vanguard** (*HMS Vanguard*) — Formal compliance tool
* **Herald** (*HMS Herald*) — Inference server
* **Orion** (*HMS Orion*) — 3D graphics engine
* **Centurion** (*HMS Centurion*) — Sovereign C++23 compiler (`cc23`)

The name reflects the strict discipline and standards enforcement required of a clean-room ISO C++23 compiler, with a subtle nod to **C** / C++ and the concise `cc23` executable.
