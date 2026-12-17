# Sovereign C++23 x86-64 Compiler (`victorios`)

A sovereign, clean-room **C++23** (`ISO/IEC 14882:2024`) compiler targeting the **x86-64** architecture (`x86_64-unknown-victorios`), developed in a **`linux-amd64`** host environment for the clean-sheet operating system in `../victorios`.

**Current Status:** Stage 1 & Stage 2 Complete — Honest C++23 Conformance Harness (`split-file`, line/phase negative verification, dynamic `stdlib/` buckets), Complete ISO C++23 Phases 1–4 Lexer & Preprocessor, Arena-Interned Canonical Recursive `TypeSystem` / `QualType`, and Complete C++23 Declarator, Record, Namespace, Statement, Expression, Fold & Lambda Grammar (`564 / 5,685` open-source C++23 conformance tests passing with `0` crashes, `24 / 24` CTest suites, `9 / 9` engineering gates). Built atop the 30-header sovereign `stdlib/` foundation from Phase 5. See [docs/reports/stage2-m23-cpp23-grammar-report.pdf](docs/reports/stage2-m23-cpp23-grammar-report.pdf) and the [C++23 Compliance Implementation Plan](docs/plans/cpp23-compliance-implementation-plan.md).

*Remaining Roadmap:* Stage 3 Semantic Engine (Scope Graph / ADL / Overload Resolution, Multiple/Virtual Inheritance & Access, Full Templates & Concepts, `ConstEvalVM`), Stage 4 SysV/Itanium ABI + Exceptions + Coroutines + Binary BMIs, and Stage 5 Full `stdlib/`.

---

## Architecture Decision

This project uses **Option C — Sovereign Full Clean-Room Vertical Stack**:
* **Zero Third-Party Compiler Dependencies:** Owned C++23 front-end, SSA optimizer, native x86-64 machine encoder, ELF64 emitter, and freestanding/hosted C++23 runtime.
* **Target Contract:** `x86_64-unknown-victorios` using **System V AMD64 ABI**, **LP64**, **Itanium C++ ABI**, and **ELF64**, supporting both freestanding kernel builds (`-mno-red-zone`, `-mcmodel=kernel`, inline assembly) and hosted userspace binaries.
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
* [docs/reports/stage5-m50-foundation-report.md](docs/reports/stage5-m50-foundation-report.md) — Stage 5 Milestone 5.0 engineering report detailing the `stdlib/__detail/` internal foundation, conformance harness bucket wiring for all remaining C++23 headers, `unit.stage5_foundation` + runner bucket tests, the compiler gap log (G5-001/G5-003), the `659/5,847` baseline ratchet, and 9/9 gate metrics.
* [docs/reports/stage5-m51b-metaprog-report.md](docs/reports/stage5-m51b-metaprog-report.md) — Stage 5 Milestone 5.1b engineering report detailing the sovereign `<type_traits>`/`<concepts>`/`<compare>`/`<version>`/`<stdfloat>` metaprogramming headers, the dual host/posixcc path design, the G5-004…G5-019 compiler gap log, and the `787/5,847` conformance state with 0 regressions.
* [docs/reports/stage5-m51c-utility-tuple-report.md](docs/reports/stage5-m51c-utility-tuple-report.md) — Stage 5 Milestone 5.1c engineering report detailing the sovereign `<utility>`/`<tuple>`/`<initializer_list>`/`<source_location>` headers, the member-based tuple storage that sidesteps posixcc pack-cast gaps (G5-020…G5-022), and the `807/5,849` conformance state with 0 regressions.
* [docs/reports/stage5-m52a-iterator-report.md](docs/reports/stage5-m52a-iterator-report.md) — Stage 5 Milestone 5.2a engineering report detailing the sovereign `<iterator>` concepts/traits/CPOs/adaptors, the `common_reference` extension and bool-dispatch `iterator_traits` that keep posixcc parsing (G5-023), and the `825/5,849` conformance state with 0 regressions.
* [docs/reports/stage5-m51d-lang-support-report.md](docs/reports/stage5-m51d-lang-support-report.md) — Stage 5 Milestone 5.1d engineering report detailing the sovereign `<limits>`/`<new>`/`<exception>`/`<stdexcept>`/`<typeinfo>` completion plus new `<typeindex>`/`<system_error>`/`<stacktrace>`, the stamping-macro limits and complete-class-context workarounds (G5-024/G5-025), and the `837/5,849` conformance state with 0 regressions.
* [docs/reports/stage5-m52b-functional-report.md](docs/reports/stage5-m52b-functional-report.md) — Stage 5 Milestone 5.2b engineering report detailing the sovereign `<functional>` (invoke, bind family, function/move_only_function, functors + void specs, ranges CPOs, searchers), the member-template-call and placement-new posixcc workarounds (G5-026/G5-027), and the `856/5,849` conformance state with 0 regressions.
* [docs/reports/stage5-m52c-memory-report.md](docs/reports/stage5-m52c-memory-report.md) — Stage 5 Milestone 5.2c engineering report detailing the sovereign `<memory>` (unique_ptr/shared_ptr on a type-erased control block, allocator, uninitialized_*, pointer_traits), new `<memory_resource>` and `<scoped_allocator>`, the dependent-rebind/array-spec/instantiation posixcc workarounds (G5-028/G5-029), and the `878/5,849` conformance state with 0 regressions.
* [docs/reports/stage5-m52d-algorithm-report.md](docs/reports/stage5-m52d-algorithm-report.md) — Stage 5 Milestone 5.2d engineering report detailing the sovereign `<algorithm>` (classic constexpr + 27 ranges:: CPOs) and `<numeric>` (reduce/scans/transform_reduce), the `typename iterator_traits` posixcc workaround (G5-030/G5-031), and the `883/5,849` conformance state with 0 regressions.
* [docs/reports/stage5-m52e-ranges-p1-report.md](docs/reports/stage5-m52e-ranges-p1-report.md) — Stage 5 Milestone 5.2e engineering report detailing the sovereign `<ranges>` Part 1 (range access CPOs, range concepts, subrange, C++20 views/adaptors + pipeline), the dependent-operator/NSDMI/NTTP-spec posixcc workarounds (G5-032/G5-033), and the `884/5,849` conformance state with 0 regressions.
* [docs/reports/stage5-m53b-contiguous-report.md](docs/reports/stage5-m53b-contiguous-report.md)
* [docs/reports/stage5-m54a-strings-report.md](docs/reports/stage5-m54a-strings-report.md)
* [docs/reports/stage5-m53a-vocab-report.md](docs/reports/stage5-m53a-vocab-report.md) — Stage 5 Milestone 5.3a engineering report detailing the sovereign vocabulary types `<optional>`/`<expected>` (constexpr union storage, monadic ops, conditional triviality), new `<variant>`/`<any>`/`<bitset>`, the free-function-pointer/virtual-ops and constexpr-union-activation posixcc workarounds (G5-049…G5-054), and the `979/5,849` conformance state with 0 regressions. — Stage 5 Milestone 5.4a engineering report detailing the sovereign `<string>` (`basic_string` with SSO + constexpr) and `<string_view>` (`basic_string_view`, `char_traits`), the UDL/alias/char_traits-specialization posixcc workarounds (G5-042…G5-048), and the `954/5,849` conformance state with 0 regressions. — Stage 5 Milestone 5.3b engineering report detailing the sovereign `<array>`/`<vector>` (+`vector<bool>`)/`<span>`/new `<mdspan>`, the `::template`/default-NTTP/noexcept-in-freestanding posixcc workarounds (G5-034…G5-041), and the `907/5,849` conformance state with 0 regressions.
* [docs/plans/cpp23-compliance-implementation-plan.md](docs/plans/cpp23-compliance-implementation-plan.md) — Stage 1–6 dependency-ordered roadmap to 100% ISO/IEC 14882:2024 compliance.
* [docs/reports/stage1-conformance-fidelity-report.pdf](docs/reports/stage1-conformance-fidelity-report.pdf) — 2-page A4 Stage 1 engineering report detailing strict line/phase negative verification, positive/negative separation, `split-file`, dynamic `stdlib/` discovery, and the honest `449/5685` baseline recalibration.
* [docs/reports/stage2-m21-lexer-preprocessor-report.pdf](docs/reports/stage2-m21-lexer-preprocessor-report.pdf) — 2-page A4 Stage 2 Milestone 2.1 engineering report detailing ISO C++23 Phases 1–4 Lexer & Preprocessor (raw-string-safe splicing, UTF-8/UCN, C++23 tokens/digraphs, hex floats, UDLs, `#warning`/`#line`/`_Pragma`/`__VA_OPT__`).
* [docs/reports/stage2-m22-type-system-report.pdf](docs/reports/stage2-m22-type-system-report.pdf) — 2-page A4 Stage 2 Milestone 2.2 engineering report detailing the arena-interned canonical recursive `TypeSystem`/`QualType` graph, multi-level cv pointers, ISO §7.3.6/§9.3.4.3/§7.3.2 rules, `ABIInfo` layout/mangling, and P2362R3 char literals.
* [docs/reports/stage2-m23-cpp23-grammar-report.pdf](docs/reports/stage2-m23-cpp23-grammar-report.pdf) — 2-page A4 Stage 2 Milestone 2.3 engineering report detailing recursive declarators, `union`/bases/bit-fields, namespaces/`using`, init-statements, structured bindings, `<=>`, folds, C++23 lambdas, `+108` conformance surge (`564/5685`), and 9/9 gates.
* [docs/reports/cpp23-conformance-baseline-report.pdf](docs/reports/cpp23-conformance-baseline-report.pdf) — 2-page A4 Layer 1 + Layer 2 open-source C++23 conformance baseline report covering Clang `test/CXX`, GCC `g++.dg/cpp23`, dual-mode `libc++` `stdlib/` audit, gap analysis, and Layer 3+4 verification roadmap.
* [docs/reports/victorios-libc-integration-report.pdf](docs/reports/victorios-libc-integration-report.pdf) — 2-page A4 platform runtime milestone report detailing the `../victorios/libc/` single C/POSIX runtime boundary, pure C++23 STL `<c*>` wrappers, `runtime/cxxabi_runtime.cpp`, Itanium `new`/`delete` lowering, `-mno-red-zone` target ABI, `ld.lld` link contract, and ELF64 symbol audit.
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
