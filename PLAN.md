# Centurion SysML v2 Formal Verification Plan

This document defines the phased roadmap to make the sovereign **C++23** (`ISO/IEC 14882:2024`) compiler **model-driven in `SysML` v2**, **fully traceable**, and **formally verified** where automated proofs apply. It reuses the exact three-layer verification architecture and pinned toolchain from `../victorios`.

See [ARCHITECTURE.md](ARCHITECTURE.md) for system layering and [AGENTS.md](AGENTS.md) for mandatory contributor rules.

> **Current Verification Status:** Phases 0–7 are **complete** (`64` verified, `4` audited TCB, `20` planned across Phases 8–10) in `20` `SysML` v2 files, with `20` refined enums (`279` enum values) + `11` LP64 constants, `121/121` files and `604` symbols traced, `47/47` CTest tests passing, and full `../victorios` compilation plus `3/3` live QEMU test suites (`test_boot.py`, `test_smp_boot.py`, `test_xcu_utilities.py`) passing. All `8/8` Phase 6 requirements (`REQ-CPP23-15-02`, `REQ-CPP23-6.5-02`, `REQ-CPP23-6.3-01`, `REQ-CPP23-5-02`, `REQ-CPP23-8-01`, `REQ-CPP23-7-02`, `REQ-CPP23-9-01`, and `REQ-CPP23-4.1-01`) and all `11/11` Phase 7 requirements (`REQ-CPP23-4.6-01`, `REQ-CPP23-6.6-01`, `REQ-CPP23-7.2-01`, `REQ-CPP23-7.7-02`, `REQ-CPP23-9.5.4-02`, `REQ-CPP23-10-02`, `REQ-CPP23-11-02`, `REQ-CPP23-12-01`, `REQ-CPP23-13.7-01`, `REQ-CPP23-13.8-01`, and `REQ-CPP23-14-02`) are verified (sequencing/volatile/`extern const`/TLS lifetimes, guaranteed copy elision, over-aligned and destroying `operator new`/`delete`, `std::is_constant_evaluated()`, P2647R1 `static constexpr` locals, P2242R3 `constexpr goto`, ref-qualified overloads, rewritten/reversed comparisons, `deducing this`, defaulted `<=>`/`==`, out-of-line static members, virtual base diamond ctors, friend templates, constrained destructor triviality, partial/explicit class and variable template specializations including `T[]`/`T[N]`/`R (C::*)()`, class/float/auto NTTPs, explicit instantiations, two-phase lookup with Phase-1 visibility filtering and Phase-2 ADL, constraint satisfaction caching, coroutine `await_transform` and promise `operator new`/`delete` hooks, `import std`/`import std.compat`, and `-fno-exceptions`/freestanding EH omission).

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
