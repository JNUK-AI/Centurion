# Sovereign C++23 x86-64 Compiler (`victorios`)

A sovereign, clean-room **C++23** (`ISO/IEC 14882:2024`) compiler targeting the **x86-64** architecture (`x86_64-unknown-victorios`), developed in a **`linux-amd64`** host environment for the clean-sheet operating system in `../victorios`.

**Current Status:** Phase 1 SysML v2 Specification & Architecture Baseline Complete — Full `SysML` v2 model across all 9 compiler modules, `runtime/cxxabi_runtime.cpp`, and all 59 `stdlib/` headers (`18` `.sysml` files, `46` requirements, `18` refined enums + `11` LP64 constants, `113/113` implementation files traced with `0` orphans) using the three-layer verification stack (`syster`, `Z3`, `TLA+`/`TLC`, `ESBMC`) orchestrated by `tools/vanguard`. See [PLAN.md](PLAN.md) for Phases 2–5.

*Remaining Roadmap:* Stage 3 Semantic Engine (Scope Graph / ADL / Overload Resolution, Multiple/Virtual Inheritance & Access, Full Templates & Concepts, `ConstEvalVM`), Stage 4 SysV/Itanium ABI + Exceptions + Coroutines + Binary BMIs, and Stage 5 Full `stdlib/`.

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
* **Orchestrator (`Gemini 4 Neon High`):** Owns UML 2.5 contracts, global invariants, C++23 Sema/template/ABI rules, IR verifier specifications, and escalations.
* **Executor (`Gemini 4 Hydrogen High`):** Implements bounded local modules, TDD suites, Doxygen documentation, WebKit formatting, and ASD-STE100 compliance under strict escalation rules.

---

## Project Documents

* [GOAL.md](GOAL.md) — Authoritative project goal and technical requirements.
* [PLAN.md](PLAN.md) — `SysML` v2 formal verification roadmap (Phases 0–5).
* [ARCHITECTURE.md](ARCHITECTURE.md) — Sovereign Option C blueprint, dependency DAG, dual kernel/user modes, and IR verification strategy.
* [AGENTS.md](AGENTS.md) — Mandatory rules, gates, and escalation protocol for Neon High and Hydrogen High.
* [CONTRIBUTING.md](CONTRIBUTING.md) — Git commit convention, traceability trailers, and atomicity rules.
* [verification/tcb_assumptions.md](verification/tcb_assumptions.md) — Explicit Trusted Computing Base assumptions outside automated proofs.
* [verification/toolchain.lock](verification/toolchain.lock) — SHA-256 and version pins for `clang`, `clang++`, `ld.lld`, `syster`, `Z3`, `ESBMC`, and `TLC`.
* [docs/dashboard/index.html](docs/dashboard/index.html) — Interactive Doxygen documentation coverage and GCC `gcov` test coverage dashboard (data in [docs/dashboard/metrics.json](docs/dashboard/metrics.json)).

---

## Verification & Coverage Dashboard

Run all 9 engineering gates (WebKit style, DAG check, Clang + GCC C++23 builds, CTest, Doxygen UML, ASD-STE100 linter, GCC `gcov` coverage, and dashboard generation):

```bash
bash tools/check_gates.sh
```

Latest verified gate metrics (Stage 2 Complete — Milestone 2.3):
* **Sovereign Standard Library:** `30+` freestanding/hosted headers in [stdlib/](stdlib/) (`algorithm`, `array`, `bit`, `cassert`, `cmath`, `compare`, `concepts`, `coroutine`, `cstddef`, `cstdint`, `cstdio`, `cstdlib`, `cstring`, `exception`, `expected`, `functional`, `initializer_list`, `iterator`, `limits`, `memory`, `new`, `numeric`, `optional`, `victorios/syscall.hpp`, `span`, `stdexcept`, `string`, `string_view`, `typeinfo`, `type_traits`, `utility`, `vector`, `version`, plus Annex D C headers)
* **Doxygen Coverage:** `1729 / 1729` entities (`100.00%`, `WARN_AS_ERROR=YES`, `440` UML SVGs across `45` compiler files)
* **ASD-STE100 Linter:** `0` violations across `2,289` descriptions and `31` diagnostics
* **Test Coverage (GCC `gcov`):** `81.00%` lines (`16700/20617`), `97.11%` functions (`537/553`), `68.34%` logical branches (`12182/17825`)
* **CTest Suite:** `24 / 24` passed (`unit.lexer_parser`, `unit.type_system`, `unit.parser_cpp23`, `unit.preprocessor`, `conformance.runner_unit`, Phase 0–5 suites, `21` ISO C++23 clauses, `86` differential oracle passes across `-O0`/`-O2` and `ET_REL` cross-links, higher-half QEMU `x86-64` kernel boot)
* **Open-Source C++23 Conformance Baseline:** `564 / 5,685` (`9.92%`, `243/4642` positive, `321/1043` strict negative, `0` crashes, `0` timeouts)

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
