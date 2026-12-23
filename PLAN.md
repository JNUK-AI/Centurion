# Centurion SysML v2 Formal Verification Plan

This document defines the phased roadmap to make the sovereign **C++23** (`ISO/IEC 14882:2024`) compiler **model-driven in `SysML` v2**, **fully traceable**, and **formally verified** where automated proofs apply. It reuses the exact three-layer verification architecture and pinned toolchain from `../victorios`.

See [ARCHITECTURE.md](ARCHITECTURE.md) for system layering and [AGENTS.md](AGENTS.md) for mandatory contributor rules.

> **Current Verification Status:** Phases 0–18 + Zero-ICE & Core C++23 Waves 1–2 are **complete** (`103` verified, `4` audited TCB, `0` planned across `107` total requirements in `20` `SysML` v2 files, `320` enum values + `11` LP64 constants), with `61/61` CTest tests passing on Clang, Clang/GCC/coverage builds clean, `0` ASD-STE100 violations (`333` XML files, `5,313` descriptions, `41` diagnostics), bit-for-bit deterministic 3-stage `cc23` self-hosting (`37/37` TUs at `-O2`, `SHA-256(cc23-stage2) == SHA-256(cc23-stage3)`), `4,798 / 16,456` (`29.16%`, `0` regressions, `+263` vs Phase 18 / `+93` vs Zero-ICE baseline) across all 4 strict upstream conformance suites, `2,409 / 9,286` (`25.94%`) on Pure-ISO C++23 (`cc23`, Layer 1 `1,390 / 2,630` = `52.85%`), **`0` compiler ICEs**, **`0` Layer 1 runtime crashes**, `47` total runtime crashes (`40` `libcxx-stdlib[cc23]`, `7` `host-header-audit`, `0` `clang-cxx`, `0` `gcc-cpp23`), and in-repo freestanding higher-half QEMU boot smoke (`exit=33, COM1 verified`) passing under both `build/cc23` and `cc23-stage3`. Note: the external sibling `../victorios/` repository is not present in this workspace, so Phase 10's 43-TU live VictoriOS rebuild and `3/3` QEMU suites were not re-executed during Phase 18. External suites retain `11,658` strict XFAILs and `47` Layer 2 runtime crashes for future hardening.

---

## Goal and Verification Strategy

`SysML` v2 textual models (`models/sysml/`) act as the single source of truth. `syster` (or `syside` when licensed) validates the `.sysml` files. `tools/vanguard/vanguard.py` (configured by `vanguard.toml` and `tools/centurion_verify_hooks.py`) verifies `verification/toolchain.lock`, checks model-to-code ABI/IR refinement, audits two-way traceability, and executes three verification layers:

1. **Layer 1 — Model-level formal verification (`verification/tla/`, `verification/smt/`):**
   - `TLA+` (`TLC`) checks pipeline DAG acyclicity, preprocessor macro-hiding termination, template instantiation cycle/depth bounds, module import DAG acyclicity, and coroutine state-machine invariants.
   - `Z3` SMT checks LP64 layout invariants, `SourceManager` clamping, `DiagnosticsEngine` error-count monotonicity, `x64` encoding bijectivity, ELF64 relocation bounds, Itanium ABI layout, concept subsumption, and Alive2-style SSA translation validation.
2. **Layer 2 — Code-level formal verification (`verification/bmc/`, `tools/vanguard/vanguard.py`):**
   - `ESBMC` (`--z3 --clang-cpp-irep2-adjust-only --std c++23`) verifies pure C++23 state-transition logic for memory safety, overflow freedom, and contract invariants.
   - Every `ESBMC` harness runs a mandatory negative vacuity probe (`-DCENTURION_BMC_VACUITY_PROBE`) that must return `VERIFICATION FAILED`.
   - `tools/vanguard/vanguard.py` cross-checks `SysML` v2 `part def` integer constants against C++ enums, `constexpr` values, and `DataLayout::lp64` (via `tools/centurion_verify_hooks.py`).
3. **Layer 3 — Runtime evidence, sanitizers, and traceability (`tests/`, `tools/`):**
   - `CTest` runs unit suites, ISO clause tests, `linux-amd64` Clang/GCC differential oracle checks, `objdump` byte audits, and freestanding QEMU smoke tests.
   - Doxygen XML binds every documented class, struct, enum, method, and function in ratcheted modules to `@satisfies <REQ-ID>`.
   - Phase 5 adds `ASan`/`UBSan` host sanitizer checks and bounded `libFuzzer` smoke targets.

---

## Normative Citations (`@NormativeRef`) and Two-Way Traceability

Every `SysML` v2 `requirement` carries `@NormativeRef` (`'standard'`, `volume`, `clause`, `normType`) defined in `models/sysml/requirements/normative_ref.sysml`:

- **C++23 language & library:** `ISO/IEC 14882:2024`
- **Calling conventions, layout, code model:** `System V AMD64 ABI`
- **Object layout, mangling, EH:** `Itanium C++ ABI`
- **Machine encodings:** `Intel SDM`
- **Object and relocation format:** `ELF64`
- **Internal compiler invariants:** `CENTURION-ARCH`
- **Explicit unverified boundary:** `CENTURION-TCB`

Every `requirement` maps to a unique `@VerificationTrace` entry in `models/sysml/verification/traceability.sysml`. In C++ code, `@satisfies <REQ-ID>` links implementation symbols back to requirements, and `@verifies <REQ-ID>` links tests back to requirements.

---

## Explicit Trusted Computing Base (TCB)

Only the minimum external boundary sits outside automated proofs. Record every assumption in `verification/tcb_assumptions.md` and `models/sysml/verification/assumptions.sysml`:

- `CENTURION-TCB-001`: Host bootstrap compiler, linker, and OS/libc.
- `CENTURION-TCB-002`: Target `x86-64` hardware execution semantics and QEMU emulation.
- `CENTURION-TCB-003`: External differential oracle compilers (`clang++`/`g++`) and `objdump`.
- `CENTURION-TCB-004`: Normative prose-to-model translation fidelity (ISO/IEC 14882:2024 English prose to formal predicates).

---

## Phased Roadmap

| Phase | Scope | Key Deliverables | Exit Gate |
| :--- | :--- | :--- | :--- |
| **Phase 0: Foundation & `target`/`diag` Slice** | Historical cleanup + `target/` + `diag/` | Delete historical `.puml`, reports, plans, and report scripts. Populate local `.cache/verify-tools/` and `verification/toolchain.lock`. Author `models/sysml/` foundation (`normative_ref`, `target_abi`, `pipeline`, `target_diag_reqs`, `assumptions`, `traceability`). Onboard onto `tools/vanguard/vanguard.py` (`vanguard.toml` + `tools/centurion_verify_hooks.py`) for DAG checks, `sysml-verify`, and STE100 lint. Add `Z3`, `TLA+`, and `ESBMC` (+ vacuity probe) proofs for `target`/`diag`. | `check_gates.sh` (10/10) green; `target` and `diag` at 100% file and symbol traceability. |
| **Phase 1: Full SysML v2 Baseline** | All 9 modules + `runtime/` + `stdlib/` | Model all requirements, ABI/IR constants, architecture components, and `traceability.sysml` entries (`verified` for Phase 0, `planned` for Phases 2–5). | `syster` passes with 0 errors; 100% of requirements cited; 100% of files traced. |
| **Phase 2: Backend, ABI & Driver** | `x64/`, `driver/` | Symbol-level `@satisfies`, `Z3` encoding/ELF64/red-zone proofs, `ESBMC` harnesses for `MIRVerifier`, `X64Encoder`, `ELF64Writer`, and driver options. | `x64` and `driver` verified with 100% symbol traceability. |
| **Phase 3: HIR, SSA & Optimizer** | `hir/`, `ssa/` | Symbol-level `@satisfies`, Itanium ABI `Z3` proofs, Alive2-style SSA translation validation, `TLA+` dominance check, `ESBMC` harnesses. | `hir` and `ssa` verified with 100% symbol traceability. |
| **Phase 4: Frontend** | `lex/`, `parse/`, `sema/` | Extract pure verifiable cores; `TLA+` macro-hiding, template-depth, module DAG, and coroutine specs; `Z3` concept subsumption & overload proofs; `ESBMC` harnesses. | 100% of compiler core (`include/compiler/`, `src/`) verified and traced. |
| **Phase 5: Runtime, Stdlib & Closure** | `runtime/`, `stdlib/`, fuzzing | Verify `cxxabi_runtime.cpp` and `stdlib/` cores; add `ASan`/`UBSan` and `libFuzzer` smoke gates. | All 49 baseline requirements verified/TCB; all gates green. |
| **Phase 6: Compliance Modes, Lex, Parse & Lookup** | Clause 4.1, 5, 6.3–6.5, 7–9, 15 | Conformance modes/diagnostics, Unicode identifiers/literals, `#elifdef`/`#warning`/intrinsics, full expression/declaration grammar, statements, CTAD/structured bindings, ODR, complete-class lookup (`8` reqs). | All Phase 6 requirements verified; `[gap G5-*]` lex/parse/lookup workarounds removed. |
| **Phase 7: Core Semantics, Templates, Coroutines, Modules & EH** | Clause 4.6, 6.6–6.9, 7.2/7.7, 9.5.4, 10–14 | Sequencing order, linkage/lifetimes, value categories/`noexcept(expr)`, full `constexpr`/`consteval`, `deducing this`/defaulted `<=>`, overload rewriting, partial specs/packs/NTTPs, two-phase lookup, coroutine transfer, module partitions/header units, `exception_ptr` (`11` reqs). | All Phase 7 requirements verified; core C++23 semantics pass external suites. |
| **Phase 8: Stdlib Clauses 16–28 Full Conformance** | Clauses 16–28 | Truthful `<version>` macros, `<csetjmp>`/`<csignal>`, full `<compare>`/`<concepts>`/`<stacktrace>`/`<memory>`/`<type_traits>`/`<ratio>`, `<charconv>`/`<format>`, strings/UDLs, associative/unordered/flat containers, full ranges/`<generator>`, `<execution>`/numerics (`11` reqs). | All Phase 8 requirements verified against `libc++` conformance tests. |
| **Phase 9: Memory Model, Annex D & Hosted Stdlib (Clauses 29–33)** | Clause 4.7, 29–33, Annex D | Multi-threaded memory model and x86-64 atomics, remaining Annex D C headers, `<chrono>`/`<ctime>`, `<locale>`, iostreams/`<print>`/`<spanstream>`/`<syncstream>`, `<filesystem>`, `<regex>`, concurrency/atomics/threads/sync (`8` reqs). | All Phase 9 requirements verified; full hosted C++23 library complete. |
| **Phase 10: External Conformance & Self-Host Closure** | Clause 4.1 | Full black-box pass across Clang `test/CXX`, GCC `g++.dg/cpp23`, and `libc++` suites, differential oracle parity, and full `cc23` self-hosting (`1` req). | Zero `planned` requirements remain across all 88 requirements. |
| **Phase 11: Lex, Preprocessor & Conformance Modes** | Clauses 4–5, 15 | Conformance diagnostics, Unicode/raw-string edge cases, `#elifdef`/`#elifndef`/`#warning`, macro-expansion determinism. | `100%` targeted lex/PP unit tests and zero regressions. |
| **Phase 12: Full C++23 Parser** | Clauses 7–9 | Full expression, declaration, template-id, lambda, attribute, and structured-binding grammar coverage. | Zero regressions; parser tests green on Clang & GCC. |
| **Phase 13: Lookup, Overload & Class ABI** | Clauses 6.5, 11–12 | Unified member/ADL binary operator ranking, Itanium virtual-base subobject pointer adjustment, complete-class lookup, reference qualifiers. | Zero regressions; differential oracle and Itanium ABI tests pass. |
| **Phase 14: Templates, Concepts & Type Traits** | Clause 13 | Partial specialization deduction, pack expansion, NTTP matching, concept subsumption, generic lambda constraints, `34/34` self-host compile. | Zero regressions; `unit.sema_templates_concepts` green. |
| **Phase 15: ConstEval VM, Lifetimes & P2564R3** | Clause 7.7 | Full `constexpr`/`consteval` VM, `if consteval`, `constinit`, lifetime checks, and P2564R3 immediate-function escalation. | Zero regressions; `unit.sema_consteval` green. |
| **Phase 16: HIR Split, Z3 `-O2`, EH, Coroutines & Modules** | Clauses 9.5, 10, 14 | 4-way HIR split, Alive2/Z3 `-O2` validation, Itanium EH, symmetric coroutine transfer, and C++23 module partitions/BMIs. | Zero regressions; `formal.sysml_verify` and EH/coroutine/module tests pass. |
| **Phase 17: Sovereign C++23 Stdlib Conformance** | Clauses 16–33 | Hardened sovereign `stdlib/` headers (`106` C++23 + `23` Annex D headers) and frontend unblockers verified against `libc++`. | `unit.phase17_stdlib_conformance` green; zero regressions. |
| **Phase 18: 3-Stage Self-Hosting & Conformance Closure** | Clause 4.1 | Deterministic 3-stage `cc23` self-hosting fixed point (`37/37` TUs at `-O2`, `SHA-256(stage2) == SHA-256(stage3)`), `cc23-stage3` freestanding/QEMU & `clang-cxx` parity, `4,535/16,456` conformance (`0` regressions), and 11/11 gates green. | `107` reqs (`103` verified, `4` TCB, `0` planned); `ALL ENGINEERING GATES PASSED.` |
| **Post-Phase 18: Zero-ICE & Pure-ISO Hardening** | Clauses 4.1, 7.6, 9.5.4, 12.2, 13.5–13.10 | `RLIMIT_CORE=0` test-runner hygiene, coroutine/template/HIR zero-ICE closure (`10 -> 0` ICEs across `16,456` tests, `+170` strict passes to `4,705/16,456`), `-fno-exceptions` `std::from_chars` cleanup, and Pure-ISO C++23 scorecard (`2,302/9,286` `cc23`, `359` excluded non-ISO). | `0` compiler ICEs, `0` regressions, `61/61` CTest, `0` STE100 violations. |
| **Post-Phase 18: Core C++23 Compliance Waves 1–2** | Clauses 5–15 (P0960R3, P1975R0, P2589R1, §7.7, §9.5.4) | Wave 1: `void()` casts, `decltype(expr)::member`/`(...)`, conversion operator templates, chained template-heads, static anonymous unions, and C++23 `static operator[]`. Wave 2: coroutine handle copy/move preference and non-trivial GRO hidden-pointer ABI (`0` Layer 1 runtime crashes, `+28` coroutine torture passes), P0960R3/P1975R0 aggregate/array init and `__is_constructible`, `constexpr` virtual PMF dispatch, multi-dim array peeling/decay, global `dynamic_cast`, initialized `new T[N]{...}`, inherited `constexpr`/`consteval` ctors, immediate-context `consteval` default args, `sema_.globals_` ref binding, and ISO §7.7/5.14 `void*` cast rejection. | `4,798/16,456` strict (`+93` vs Zero-ICE), Pure-ISO Layer 1 `1,390/2,630` (`52.85%`), `0` ICEs, `0` Layer 1 runtime crashes, `0` regressions, `61/61` CTest. |
