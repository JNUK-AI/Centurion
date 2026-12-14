# Sovereign C++23 x86-64 Compiler (`posixos`)

A sovereign, clean-room **C++23** (`ISO/IEC 14882:2024`) compiler targeting the **x86-64** architecture (`x86_64-unknown-posixos`), developed in a **`linux-amd64`** host environment for the clean-sheet operating system in `../posixos`.

**Current Status:** Phase 4 Complete — IEEE-754 SSE2 Floating-Point, Full System V AMD64 ABI, Control Flow, RAII, Overloading, Lambdas, and Function-Like Preprocessor delivered: native SSE2 `float`/`double` arithmetic and NaN-safe comparisons, >6 integer / >8 FP `[RSP+off]` stack argument passing with `AL = fpRegUsed` and `XMM0` return, `switch`/`case`/`default` (with fallthrough), `do`-`while`, `goto`/labels, range-based `for`, deterministic reverse-order RAII destructors (`~T()`), `new`/`delete`/`new[]`/`delete[]`, 3-tier ISO overload resolution with operator overloading and Itanium ABI operator mangling, closures/lambdas (`[]`, `[x]`, `[&x]`, `[=]`, `[&]`, `mutable`, auto-deduced return types), function-like `#`/`##`/`__VA_ARGS__` macros, and recursive-descent `#if` evaluation. See [docs/reports/phase4-engineering-report.pdf](docs/reports/phase4-engineering-report.pdf).

*Remaining Phase 5+ Roadmap:* Dynamic shared libraries (`.so`), DWARF `.debug_info`, full `std::string`/`std::vector` dynamic containers, exceptions unwinding table runtime, and multi-TU static archive tooling.

---

## Architecture Decision

This project uses **Option C — Sovereign Full Clean-Room Vertical Stack**:
* **Zero Third-Party Compiler Dependencies:** Owned C++23 front-end, SSA optimizer, native x86-64 machine encoder, ELF64 emitter, and freestanding/hosted C++23 runtime.
* **Target Contract:** `x86_64-unknown-posixos` using **System V AMD64 ABI**, **LP64**, **Itanium C++ ABI**, and **ELF64**, supporting both freestanding kernel builds (`-mno-red-zone`, `-mcmodel=kernel`, inline assembly) and hosted userspace binaries.
* **Full Analysis:** Read [docs/reports/cpp23-compiler-proposal.pdf](docs/reports/cpp23-compiler-proposal.pdf).

---

## Technical Requirements (`GOAL.md`)

Every artifact in this repository must satisfy all mandates in [GOAL.md](GOAL.md):

| Requirement | Enforcement Gate |
| :--- | :--- |
| **ASD-STE100** | Automated 53-rule STE linter run against Doxygen XML output and diagnostics |
| **UML First** | Approved UML 2.5 models in `docs/uml/` required before implementation |
| **TDD Workflow** | Clause-based tests + `linux-amd64` Clang/GCC differential oracle + QEMU kernel tests |
| **Doxygen** | `WARN_IF_UNDOCUMENTED=YES`, `WARN_AS_ERROR=YES`, `UML_LOOK=YES`, `-Wdocumentation` |
| **C++23** | `-std=c++23 -Wall -Wextra -Wpedantic -Werror` |
| **WebKit Style** | `clang-format -style=WebKit` (4-space indent, K&R braces, no `using namespace`) |
| **Cited Comments** | High-value inline comments citing exact ISO, SysV ABI, Itanium ABI, or Intel SDM sections |

---

## Agentic Execution Model

Development runs under a two-tier LLM workflow governed by [AGENTS.md](AGENTS.md):
* **Orchestrator (`Gemini 4 Neon High`):** Owns UML 2.5 contracts, global invariants, C++23 Sema/template/ABI rules, IR verifier specifications, and escalations.
* **Executor (`Gemini 4 Hydrogen High`):** Implements bounded local modules, TDD suites, Doxygen documentation, WebKit formatting, and ASD-STE100 compliance under strict escalation rules.

---

## Project Documents

* [GOAL.md](GOAL.md) — Authoritative project goal and technical requirements.
* [ARCHITECTURE.md](ARCHITECTURE.md) — Sovereign Option C blueprint, UML dependency graph, dual kernel/user modes, and IR verification strategy.
* [AGENTS.md](AGENTS.md) — Mandatory rules, gates, and escalation protocol for Neon High and Hydrogen High.
* [CONTRIBUTING.md](CONTRIBUTING.md) — Git commit convention, traceability trailers, and atomicity rules.
* [docs/reports/cpp23-compiler-proposal.pdf](docs/reports/cpp23-compiler-proposal.pdf) — 2-page A4 architectural complexity proposal evaluating Options A, B, and C.
* [docs/reports/phase0-engineering-report.pdf](docs/reports/phase0-engineering-report.pdf) — 2-page A4 Phase 0 technical engineering report detailing the delivered vertical slice and verification results.
* [docs/reports/phase1-engineering-report.pdf](docs/reports/phase1-engineering-report.pdf) — 2-page A4 Phase 1 technical engineering report detailing freestanding kernel bring-up, `stdlib/` headers, QEMU boot audit, and telemetry dashboard.
* [docs/reports/phase2-engineering-report.pdf](docs/reports/phase2-engineering-report.pdf) — 2-page A4 Phase 2 technical engineering report detailing core C++23 front-end, Itanium C++ ABI vtables/RTTI/`.eh_frame`, `22/22` oracle parity, and telemetry dashboard.
* [docs/reports/phase3-engineering-report.pdf](docs/reports/phase3-engineering-report.pdf) — 2-page A4 Phase 3 technical engineering report detailing the multi-pass SSA optimizer (`-O2`), `.pcm` modules, stackless coroutines, hosted `stdlib/`, reproducible Stage-2 self-hosting, and telemetry dashboard.
* [docs/reports/phase4-engineering-report.pdf](docs/reports/phase4-engineering-report.pdf) — 2-page A4 Phase 4 technical engineering report detailing IEEE-754 SSE2 floating-point, full SysV stack/XMM ABI, control flow, RAII destructors, overloading, lambdas, function-like preprocessor macros, `72/72` oracle parity, and telemetry dashboard.
* [docs/dashboard/index.html](docs/dashboard/index.html) — Interactive Doxygen documentation coverage and GCC `gcov` test coverage dashboard (data in [docs/dashboard/metrics.json](docs/dashboard/metrics.json)).

---

## Verification & Coverage Dashboard

Run all 9 engineering gates (WebKit style, DAG check, Clang + GCC C++23 builds, CTest, Doxygen UML, ASD-STE100 linter, GCC `gcov` coverage, and dashboard generation):

```bash
bash tools/check_gates.sh
```

Latest verified gate metrics (Phase 4):
* **Doxygen Coverage:** `1420 / 1420` entities (`100.00%`, `WARN_AS_ERROR=YES`)
* **ASD-STE100 Linter:** `0` violations across `1,771` descriptions and `29` diagnostics
* **Test Coverage (GCC `gcov`):** `83.07%` lines (`13053/15713`), `99.29%` functions (`422/425`), `69.16%` logical branches (`8975/12978`)
* **CTest Suite:** `20 / 20` passed (unit tests, SSE2 floating-point suite, core C++23 suite, `21` ISO C++23 clauses, `36/36` differential oracle cases across `-O0` and `-O2`, `ET_REL` `double` 8-arg SysV ABI cross-link, higher-half QEMU `x86-64` kernel boot)

---

## License

This project uses the MIT License. See [LICENSE](LICENSE).
