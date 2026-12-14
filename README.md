# Sovereign C++23 x86-64 Compiler (`posixos`)

A sovereign, clean-room **C++23** (`ISO/IEC 14882:2024`) compiler targeting the **x86-64** architecture (`x86_64-unknown-posixos`), developed in a **`linux-amd64`** host environment for the clean-sheet operating system in `../posixos`.

**Current Status:** Phase 5 Complete — Sovereign C++23 Standard Library Expansion (`stdlib/` grown from 14 to 30 clean-room headers): dynamic containers (`<vector>`, `<string>`), smart pointers & allocators (`<memory>`: `unique_ptr`, `shared_ptr`, `make_unique`, `make_shared`, `allocator`), vocabulary sum types (`<optional>`, `<expected>`), algorithms & numerics (`<algorithm>`, `<numeric>`, `<functional>`), IEEE-754 math (`<cmath>`), C strings & limits (`<cstring>`, `<limits>`), foundational runtime (`<new>`, `<exception>`, `<compare>`, `<iterator>`, `<cassert>`), and a 256 KiB coalescing free-list `.bss` allocator (`<cstdlib>`), backed by template default parameters, `operator=`/`operator!`/`operator bool`, contextual struct-to-bool conversion, copy-vs-move rvalue-reference overload ranking, and array decay in Sema/HIR. See [docs/reports/phase5-engineering-report.pdf](docs/reports/phase5-engineering-report.pdf).

*Remaining Phase 6+ Roadmap:* Dynamic shared libraries (`.so`), DWARF `.debug_info`, exceptions unwinding table runtime, and multi-TU static archive tooling.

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
* [docs/reports/phase5-engineering-report.pdf](docs/reports/phase5-engineering-report.pdf) — 2-page A4 Phase 5 technical engineering report detailing the 30-header sovereign C++23 standard library expansion, 256 KiB coalescing free-list allocator, 8-byte `memory`/`string` handles, template/rvalue/operator enablers, live `<memory>`/`<vector>` disassembly audit, `86` differential oracle passes, and 9/9 gate metrics.
* [docs/reports/cpp23-conformance-baseline-report.pdf](docs/reports/cpp23-conformance-baseline-report.pdf) — 2-page A4 Layer 1 + Layer 2 open-source C++23 conformance baseline report covering Clang `test/CXX`, GCC `g++.dg/cpp23`, dual-mode `libc++` `stdlib/` audit, gap analysis, and Layer 3+4 verification roadmap.
* [docs/dashboard/index.html](docs/dashboard/index.html) — Interactive Doxygen documentation coverage and GCC `gcov` test coverage dashboard (data in [docs/dashboard/metrics.json](docs/dashboard/metrics.json)).

---

## Verification & Coverage Dashboard

Run all 9 engineering gates (WebKit style, DAG check, Clang + GCC C++23 builds, CTest, Doxygen UML, ASD-STE100 linter, GCC `gcov` coverage, and dashboard generation):

```bash
bash tools/check_gates.sh
```

Latest verified gate metrics (Phase 5):
* **Sovereign Standard Library:** `30` freestanding/hosted headers in [stdlib/](stdlib/) (`algorithm`, `array`, `bit`, `cassert`, `cmath`, `compare`, `concepts`, `coroutine`, `cstddef`, `cstdint`, `cstdio`, `cstdlib`, `cstring`, `exception`, `expected`, `functional`, `iterator`, `limits`, `memory`, `new`, `numeric`, `optional`, `posixos/syscall.hpp`, `span`, `string`, `string_view`, `typeinfo`, `type_traits`, `utility`, `vector`)
* **Doxygen Coverage:** `1424 / 1424` entities (`100.00%`, `WARN_AS_ERROR=YES`)
* **ASD-STE100 Linter:** `0` violations across `1,778` descriptions and `29` diagnostics
* **Test Coverage (GCC `gcov`):** `84.17%` lines (`13628/16192`), `99.30%` functions (`424/427`), `71.00%` logical branches (`9579/13491`)
* **CTest Suite:** `21 / 21` passed (unit tests, Phase 5 stdlib end-to-end suite, SSE2 floating-point suite, core C++23 suite, `21` ISO C++23 clauses, `86` differential oracle passes across `-O0`/`-O2` and `ET_REL` cross-links, higher-half QEMU `x86-64` kernel boot)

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
