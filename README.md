# Centurion — Sovereign C++23 x86-64 Compiler (`cc23`)

**Centurion** (`cc23`) is a sovereign, clean-room **C++23** (`ISO/IEC 14882:2024`) compiler targeting the **x86-64** architecture (`x86_64-unknown-victorios`), developed in a **`linux-amd64`** host environment for the clean-sheet operating system in `../victorios`.

**Current Status:** Phase 4 Frontend Verification Complete — `29` verified, `4` audited TCB, `13` planned requirements (`18` `.sysml` files, `18` refined enums + `11` LP64 constants, `113/113` implementation files traced with `0` orphans, `589` Doxygen symbols traced across `target`, `diag`, `x64`, `driver`, `hir`, `ssa`, `lex`, `parse`, `sema`, `9` Z3 SMT proofs incl. SSA translation validation, overload ranking, and concept subsumption, `6` TLA+ specs, `23` ESBMC harnesses + vacuity probes). See [PLAN.md](PLAN.md) for Phase 5.

*Remaining Roadmap:* Phases 0–4 are formally verified in `SysML` v2 (`100%` of compiler core `include/compiler/` and `src/`); Phase 5 (`runtime/` and `stdlib/` formal verification plus sanitizers/fuzzing) remains. See [PLAN.md](PLAN.md) for details.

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

Run all 10 engineering gates (WebKit style, DAG check, Clang + GCC C++23 builds, CTest, Doxygen UML, ASD-STE100 linter, GCC `gcov` coverage, dashboard generation, and `SysML` v2 formal verification):

```bash
bash tools/check_gates.sh
```

Latest verified gate metrics (Phase 4 Formal Verification & Sovereign `stdlib/` Passing):
* **Sovereign Standard Library:** `49` freestanding/hosted C++23 headers + `3` Annex D C headers (`stdarg.h`, `stddef.h`, `stdint.h`) in [stdlib/](stdlib/) (`algorithm`, `any`, `array`, `bit`, `bitset`, `cassert`, `cerrno`, `cfloat`, `climits`, `cmath`, `compare`, `concepts`, `coroutine`, `cstdarg`, `cstddef`, `cstdint`, `cstdio`, `cstdlib`, `cstring`, `exception`, `expected`, `functional`, `initializer_list`, `iterator`, `limits`, `mdspan`, `memory`, `memory_resource`, `new`, `numeric`, `optional`, `ranges`, `scoped_allocator`, `source_location`, `span`, `stacktrace`, `stdexcept`, `stdfloat`, `string`, `string_view`, `system_error`, `tuple`, `typeindex`, `typeinfo`, `type_traits`, `utility`, `variant`, `vector`, `version`)
* **Doxygen Coverage:** `2,372 / 2,372` entities (`100.00%`, `WARN_AS_ERROR=YES`, `509` UML SVGs across `53` compiler files)
* **ASD-STE100 Linter:** `0` violations across `3,562` descriptions and `33` diagnostics
* **Test Coverage (GCC `gcov`):** `81.74%` lines (`28,800/35,232`), `96.61%` functions (`855/885`), `66.96%` logical branches (`21,197/31,655`)
* **CTest Suite:** `46 / 46` passed on both Clang and GCC (`unit.*`, `clauses.iso14882_2024`, `differential.clang_gcc_oracle` across `-O0`/`-O2` and `ET_REL` cross-links, `freestanding.victorios_kernel_smoke`, `conformance.runner_unit`, and `formal.sysml_verify`)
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

---

## Why Centurion?

**Centurion** is named after **HMS *Centurion***, a Royal Navy *King George V*-class dreadnought battleship (1911). It continues the Royal Navy battleship naming lineage used across this ecosystem:

* **VictoriOS** (*HMS Victory*) — POSIX-compliant operating system
* **Vanguard** (*HMS Vanguard*) — Formal compliance tool
* **Herald** (*HMS Herald*) — Inference server
* **Orion** (*HMS Orion*) — 3D graphics engine
* **Centurion** (*HMS Centurion*) — Sovereign C++23 compiler (`cc23`)

The name reflects the strict discipline and standards enforcement required of a clean-room ISO C++23 compiler, with a subtle nod to **C** / C++ and the concise `cc23` executable.
