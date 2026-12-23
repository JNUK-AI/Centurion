# Centurion — Sovereign C++23 x86-64 Compiler (`cc23`)

**Centurion** (`cc23`) is a sovereign, clean-room **C++23** (`ISO/IEC 14882:2024`) compiler targeting the **x86-64** architecture (`x86_64-unknown-victorios`), developed in a **`linux-amd64`** host environment for the clean-sheet operating system in `../victorios`.

**Current Status:** Phases 0–18 + Zero-ICE & Core C++23 Waves 1–2 Complete — Deterministic 3-Stage Self-Hosting, Zero Compiler ICEs Across `16,456` External Conformance Tests, Zero Layer 1 Runtime Crashes, Pure-ISO C++23 Scorecard, & `SysML` v2 Formal Verification (`107` total requirements: `103` verified, `4` audited TCB, `0` planned across `20` `.sysml` files, `320` enum values + `11` LP64 constants, bit-for-bit fixed point `SHA-256(cc23-stage2) == SHA-256(cc23-stage3)` across `37/37` Centurion C++23 TUs at `-O2`, `4,798 / 16,456` (`29.16%`) strict upstream pass rate, `2,409 / 9,286` (`25.94%`) Pure-ISO C++23 (`cc23`) pass rate with Layer 1 `1,390 / 2,630` (`52.85%`), **`0` compiler ICEs**, **`0` Layer 1 runtime crashes** (`47` total runtime crashes: `40` `libcxx-stdlib[cc23]`, `7` `host-header-audit`), `0` regressions, and in-repo freestanding higher-half QEMU boot smoke passing under both `build/cc23` and `cc23-stage3`). See [PLAN.md](PLAN.md).

*Roadmap Closure:* All Phases 0–18 are complete with `0` planned requirements remaining in [PLAN.md](PLAN.md), and all compiler ICEs plus all Layer 1 (`clang-cxx` + `gcc-cpp23`) runtime crashes across the external conformance suites have been eliminated (`0` ICEs, `0` Layer 1 runtime crashes). Remaining XFAILs, Layer 2 runtime crashes, and excluded non-ISO vendor-extension/warning-only checks (`359` on `cc23` suites) are tracked transparently in [docs/dashboard/conformance_scorecard.md](docs/dashboard/conformance_scorecard.md).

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

Latest verified gate metrics (Phases 0–18 + Zero-ICE & Core C++23 Waves 1–2 Complete, Deterministic 3-Stage Self-Hosting Passing):
* **Sovereign Standard Library:** `106` freestanding/hosted C++23 headers + `23` Annex D C `.h` headers in [stdlib/](stdlib/)
* **Deterministic 3-Stage Self-Hosting:** `37/37` Centurion C++23 TUs compiled at `-O2` across Stage 1 -> Stage 2 -> Stage 3 with bit-for-bit fixed point `SHA-256(cc23-stage2) == SHA-256(cc23-stage3)` verified in `selfhost.three_stage_bootstrap`
* **Doxygen Coverage:** `2,973 / 2,973` entities (`100.00%`, `WARN_AS_ERROR=YES`, `560` UML SVGs across `65` compiler files)
* **ASD-STE100 Linter:** `0` violations across `333` XML files, `5,313` descriptions, and `41` diagnostics
* **Test Coverage (GCC `gcov`):** `60.66%` lines (`41,230/67,970`), `77.82%` functions (`1,105/1,420`), `52.82%` logical branches (`32,587/61,694`)
* **CTest Suite:** `61 / 61` passed on Clang (`unit.*`, `clauses.iso14882_2024`, `differential.clang_gcc_oracle`, `freestanding.victorios_kernel_smoke`, `selfhost.three_stage_bootstrap`, `conformance.runner_unit`, and `formal.sysml_verify`)
* **Freestanding & VictoriOS Status:** In-repo freestanding kernel build (`-mno-red-zone -mcmodel=kernel`) and higher-half QEMU boot smoke (`tests/freestanding/test_freestanding_smoke.py`, `exit=33, COM1 verified`) pass under both `build/cc23` and `cc23-stage3`. In Phase 10, `../victorios` built `43/43` C++23 TUs and passed `3/3` QEMU suites; the external sibling `../victorios/` repository is not present in this workspace, so the live VictoriOS rebuild was not re-executed in Phase 18.
* **Open-Source C++23 Conformance Scorecard (Wave 2 Baseline `3cb6280`):**
  * **Strict Upstream:** `4,798 / 16,456` (`29.16%`; `+263` vs Phase 18, `+93` vs Zero-ICE baseline; `3,732 / 14,319` positive `26.06%`, `1,066 / 2,137` strict negative `49.88%`, `11,658` XFAIL, `0` regressions, **`0` compiler ICEs**, `47` runtime crashes, `231` skipped):
    * `clang-cxx`: `333 / 872` (`38.19%`, `0` regressions, `0` ICEs, `0` runtime crashes)
    * `gcc-cpp23`: `964 / 1,962` (`49.13%`, `0` regressions, `0` ICEs, **`0` runtime crashes**)
    * `libcxx-stdlib[cc23]`: `1,049 / 6,811` (`15.40%`, `0` regressions, `0` ICEs, `40` runtime crashes)
    * `libcxx-stdlib[host-header-audit]`: `2,452 / 6,811` (`36.00%`, `0` regressions, `0` ICEs, `7` runtime crashes)
  * **Pure-ISO C++23 (`cc23`, ISO §4.1/2 negative grading):** `2,409 / 9,286` (`25.94%`; `1,516 / 7,651` positive `19.81%`, `893 / 1,635` negative `54.62%`, **`0` ICEs**, `40` runtime crashes, `359` non-ISO vendor/warning tests excluded; **Layer 1 `1,390 / 2,630` = `52.85%`, `0` ICEs, `0` runtime crashes**):
    * `clang-cxx`: `401 / 797` (`50.31%`, `0` ICEs, `0` runtime crashes, `75` excluded)
    * `gcc-cpp23`: `989 / 1,833` (`53.96%`, `0` ICEs, **`0` runtime crashes**, `129` excluded)
    * `libcxx-stdlib[cc23]`: `1,019 / 6,656` (`15.31%`, `0` ICEs, `40` runtime crashes, `155` excluded)
    * `libcxx-stdlib[host-header-audit]`: `2,427 / 6,656` (`36.46%`, `0` ICEs, `4` runtime crashes, `155` excluded)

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
