# Centurion C++23 Full Conformance & 3-Stage Self-Hosting Plan (PLAN2)

This document defines the **Phases 11–18** engineering and formal verification runbook for **Centurion** (`cc23`).
It closes the empirical gap between the Phase 10 baseline in [PLAN.md](PLAN.md) and true `ISO/IEC 14882:2024` (C++23) conformance plus deterministic 3-stage `cc23` self-hosting on `linux-amd64` and `x86_64-unknown-victorios`.

Every phase in this plan follows [GOAL.md](GOAL.md), [ARCHITECTURE.md](ARCHITECTURE.md), [AGENTS.md](AGENTS.md), and [CONTRIBUTING.md](CONTRIBUTING.md).
**Orchestrator (`Gemini 4 Neon High`)** executes the model, interface, proof, and review actions.
**Executor (`Gemini 4 Hydrogen High`)** executes bounded TDD, implementation, documentation, formatting, and BMC slices.

---

## 1. Empirical Gap Baseline (Post-Phase 10 Audit)

The Phase 10 gate in [PLAN.md](PLAN.md) locks `0` regressions and `0` crashes against the `1,115`-test baseline in [tests/conformance/baseline.json](tests/conformance/baseline.json) and compiles one leaf translation unit (`src/target/TargetInfo.cpp`).
It does not prove full upstream C++23 conformance or full compiler self-hosting.

### 1.1 Measured Baseline Metrics

Data below comes from [docs/dashboard/conformance_scorecard.md](docs/dashboard/conformance_scorecard.md) (`git` SHA `45b3ecb`), [tests/conformance/baseline.json](tests/conformance/baseline.json), and direct `build/cc23` compilation of all `28` Centurion translation units (`27` files under `src/` plus `runtime/cxxabi_runtime.cpp`).

| Metric / Upstream Suite | Passed / Evaluated | Pass % | Positive Pass | Negative Pass | Notes |
| :--- | ---: | ---: | ---: | ---: | :--- |
| **External Conformance Overall** | `1,115 / 5,861` | **19.02%** | `733 / 4,816` (`15.22%`) | `382 / 1,045` (`36.56%`) | `4,746` `XFAIL`, `0` crashes, `0` timeouts |
| **`clang-cxx`** (`llvmorg-20.1.0` `clang/test/CXX`) | `253 / 872` | **29.01%** | `112 / 242` (`46.28%`) | `141 / 630` (`22.38%`) | Lowest buckets listed below |
| **`gcc-cpp23`** (`releases/gcc-15.2.0` `g++.dg/cpp23`) | `76 / 221` | **34.39%** | `52 / 142` (`36.62%`) | `24 / 79` (`30.38%`) | `cpp2b`, `cpp2a`, `concepts`, `coroutines` not yet scored |
| **`libcxx-stdlib[cc23]`** (`cc23` + sovereign `stdlib/`) | `125 / 2,384` | **5.24%** | `39 / 2,216` (`1.76%`) | `86 / 168` (`51.19%`) | Measures frontend + `stdlib/` end-to-end |
| **`libcxx-stdlib[host-header-audit]`** (host `clang++ -nostdinc++ -isystem stdlib`) | `661 / 2,384` | **27.73%** | `530 / 2,216` (`23.92%`) | `131 / 168` (`77.98%`) | Isolates sovereign `stdlib/` completeness |
| **Self-Host TU Compilation** (`cc23 -c` on `src/` + `runtime/`) | `2 / 28` | **7.14%** | `2 / 28` | — | Passes: `runtime/cxxabi_runtime.cpp`, `src/target/TargetInfo.cpp` |

Lowest `clang-cxx` buckets at baseline:
* `except`: `9.52%` (`2 / 21`)
* `temp`: `20.29%` (`42 / 207`)
* `module`: `21.05%` (`4 / 19`, `11` skipped)
* `dcl.decl`: `21.43%` (`15 / 70`)
* `class`: `24.53%` (`13 / 53`)
* `dcl.dcl`: `26.53%` (`26 / 98`)
* `basic`: `28.81%` (`17 / 59`)
* `special`: `28.89%` (`13 / 45`)
* `over`: `29.82%` (`17 / 57`)
* `expr`: `33.00%` (`33 / 100`)

### 1.2 Root-Cause Failure Taxonomy

Direct failure inspection across the `26/28` failing self-host TUs and conformance runner rules identifies seven root blockers.

| # | Blocker Class | Primary Files | Concrete Audit Evidence |
| :--- | :--- | :--- | :--- |
| 1 | **Flattened preprocessor source locations** | `src/lex/Preprocessor.cpp`, `src/diag/SourceManager.cpp` | `#include` expansion flattens text without `FileID` or `#line` remapping (for example, `src/diag/Diagnostics.cpp:12445` on a `145`-line file). Negative tests in [tools/run_conformance.py](tools/run_conformance.py) require `abs(ln - exp) <= 1`. |
| 2 | **Unmeasured upstream suites** | [tools/fetch_conformance_suites.py](tools/fetch_conformance_suites.py), [tools/run_conformance.py](tools/run_conformance.py) | `LIBCXX_SPARSE_PATHS` fetches only `22` `libcxx/test/std/` paths and omits `48` mapped buckets (`ranges`, `format`, `charconv`, `tuple`, `variant`, `flat_map`, `mdspan`, `atomic`, `thread`, `chrono`, `filesystem`, `regex`). The runner defaults `--gcc-subdirs` to `cpp23` only and skips multi-TU module `split-file` tests. |
| 3 | **Missing hosted C/POSIX sysroot search** | `src/driver/CompilerDriver.cpp`, `src/lex/Preprocessor.cpp` | `-isystem stdlib` has no fallback search for hosted C/POSIX headers (`dirent.h`, `unistd.h`, `sys/stat.h`, `sys/wait.h`). This blocks `3/28` self-host TUs: `CompilerDriver.cpp`, `Preprocessor.cpp`, and `ELF64Writer.cpp`. |
| 4 | **Parser braced-initializer grammar & syntax bailout** | `src/parse/Parser.cpp` | Fails with `Parser requires the expected token. Detail: }.` on `5/28` self-host TUs (`main.cpp`, `TypeSystem.cpp`, `SemaTemplate.cpp`, `SSAOptimizer.cpp`, `X64Machine.cpp`). Negative semantic tests fail when the parser emits syntax diagnostics instead of semantic diagnostics. |
| 5 | **Lookup, implicit special members & operator overloading** | `src/sema/SemaLookup.cpp`, `src/sema/SemaClass.cpp`, `src/sema/SemaOverload.cpp`, `src/sema/Sema.cpp` | Fails on implicit/aggregate constructors (`compiler::SourceFile::__ctor`), nested scoped enum/static constants (`DeclaratorChunkKind::Pointer`, `TranslationLimits::kMaxConstEvalSteps`), user-defined binary operators (`Detail: binary operand` in `6/28` TUs), and `operator->` chaining (`Detail: member on non-struct` in `Sema.cpp`). |
| 6 | **Template instantiation & type-trait intrinsics** | `src/sema/SemaTemplate.cpp`, `src/sema/Sema.cpp` | Drops member overload sets and default arguments on instantiated templates (`std::vector<T>::push_back`, `resize`, `assign` in `4/28` TUs), misses static members on template aliases (`std::string::npos` in `2/28` TUs), misses `<algorithm>` templates (`std::max`, `std::lower_bound` in `2/28` TUs), and lacks full `__is_*` / `__builtin_*` intrinsics required by `libc++` (`5.24%` vs `27.73%`). |
| 7 | **`ConstEval` VM & sovereign `stdlib/` completeness** | `src/sema/SemaConstEval.cpp`, `stdlib/` | `libc++` tests execute full container and algorithm logic inside `static_assert(test())`. This requires transient `constexpr` heap allocation, pointer provenance checking, and complete Clauses 16–33 `stdlib/` APIs. |

---

## 2. Operating Protocol for Gemini 4 Neon High & Hydrogen High

Follow every rule below before starting Phase 11.

1. **Clean-Room Sovereignty ([AGENTS.md](AGENTS.md) §1):**
   Derive all compiler and library behavior strictly from `ISO/IEC 14882:2024`, `System V AMD64 ABI`, `Itanium C++ ABI`, `Intel SDM`, and `ELF64`.
   Treat `.conformance-cache/` (`llvm-project` and `gcc`) strictly as black-box test inputs.
   Do not read, copy, or translate `clang`, `gcc`, or `libcxx/include` implementation code into `include/`, `src/`, `runtime/`, or `stdlib/`.

2. **Vanguard Phase Registration Prerequisite:**
   Before adding any `status = "planned"` entry for Phases 11–18 in `models/sysml/verification/traceability.sysml`, append `"Phase 11"` through `"Phase 18"` to `[traceability].valid_planned_phases` in [vanguard.toml](vanguard.toml).
   `tools/vanguard/vanguard/traceability.py` rejects any unlisted phase string.

3. **SysML v2 & Enum Refinement First:**
   Author every new `REQ-CPP23-*` requirement with `@NormativeRef` (`'standard'`, `volume`, `clause`, `normType`), a `doc /* ... */` block, and a 1-to-1 `@VerificationTrace` entry in `models/sysml/verification/traceability.sysml`.
   When adding values to any refined enum (`DiagnosticId`, `CastKind`, `APValueKind`, `SSAOpcode`, `X64Mnemonic`), update the matching `models/sysml/` part definition checked by `vanguard.toml` `[[abi.enums]]`.
   Register `DiagnosticId` in `[[abi.enums]]` during Phase 12.

4. **Monolith Decomposition & Strict DAG Rule:**
   Five implementation files carry the bulk of complexity: `src/hir/HIR.cpp` (`12,112` lines), `src/sema/Sema.cpp` (`8,737`), `src/parse/Parser.cpp` (`8,039`), `src/sema/SemaTemplate.cpp` (`6,297`), and `src/sema/SemaConstEval.cpp` (`3,964`).
   Split `.cpp` units **inside the same module directory** to keep slices small and acyclic.
   Preserve the 9-module DAG (`target` -> `diag` -> `lex` -> `parse` -> `sema` -> `hir` -> `ssa` -> `x64` -> `driver`) in `models/sysml/architecture/pipeline.sysml`.
   Whenever you split a `.cpp` file in `diag`, `lex`, or `parse`, update `CMakeLists.txt`, `traceability.sysml` `component` lists, Doxygen `@file`/`@satisfies` tags, **and** `[[sanitizers.fuzz_targets]]` / `[[sanitizers.test_suites]]` in [vanguard.toml](vanguard.toml).

5. **Monotonic Conformance Ratchet:**
   After every functional slice, run `python3 tools/run_conformance.py --check-regressions`.
   Confirm `0` regressions, `0` crashes, and `0` timeouts.
   Promote newly passing tests into [tests/conformance/baseline.json](tests/conformance/baseline.json) only after all `11/11` gates in [tools/check_gates.sh](tools/check_gates.sh) pass.

6. **Two-Tier Role Split & Escalation ([AGENTS.md](AGENTS.md) §2):**
   * **Neon High (Orchestrator):** Authors `models/sysml/` contracts, `verification/smt/` (`Z3`) proofs, `verification/tla/` (`TLC`) specs, cross-module headers in `include/compiler/`, IR verifier invariants, and phase-boundary reviews.
   * **Hydrogen High (Executor):** Writes failing TDD tests (`tests/unit/`, `tests/clauses/`) first, implements bounded `.cpp` and `stdlib/` slices, maintains 100% Doxygen coverage (`WARN_AS_ERROR = YES`), keeps prose and diagnostics ASD-STE100 compliant, formats with `clang-format -style=WebKit`, and adds vacuity-probed `ESBMC` harnesses in `verification/bmc/`.
   * **Escalation:** Stop and escalate from Hydrogen High to Neon High on any of the five mandatory triggers in [AGENTS.md](AGENTS.md) §2.

---

## 3. Phase Dependency Graph

```mermaid
flowchart TD
    P11["Phase 11: Unblinding, Source Maps & Hosted Sysroot"] --> P12["Phase 12: Lex, Parser Recovery & Diagnostics"]
    P12 --> P13["Phase 13: Lookup, Overloads & Class Model"]
    P13 --> P14["Phase 14: Templates, Concepts & Type-Trait Builtins"]
    P14 --> P15["Phase 15: ConstEval VM & Lifetime Checks"]
    P14 --> P16["Phase 16: EH, Coroutines, Modules & ABI"]
    P15 --> P17A["Phase 17A: Stdlib Clauses 16-22"]
    P15 --> P17B["Phase 17B: Stdlib Clauses 23-26"]
    P16 --> P17C["Phase 17C: Stdlib Clauses 27-33 & Annex D"]
    P17A --> P18["Phase 18: 3-Stage Self-Host & VictoriOS Closure"]
    P17B --> P18
    P17C --> P18
```

---

## 4. Summary Roadmap (Phases 11–18)

| Phase | ISO / ABI Clauses | Primary Modules / Files | New `SysML` v2 Reqs | Quantitative Exit Target |
| :--- | :--- | :--- | :--- | :--- |
| **Phase 11** | Clause 4.1, 15 | `vanguard.toml`, `tools/`, `diag/`, `lex/`, `driver/` | `REQ-CPP23-15-03`, `REQ-CPP23-4.1-03` | Exact `#include` source-map line numbers (`±0` drift); `3/28` `dirent.h` failures gone; full suite baseline recorded |
| **Phase 12** | Clause 5, 7, 9 | `diag/`, `lex/`, `parse/`, `models/sysml/ir/` | `REQ-CPP23-5-03`, `REQ-CPP23-7-03`, `REQ-CPP23-9-03` | `0` syntax errors across `28/28` self-host TUs; `lex`, `cpp`, `stmt.stmt`, `dcl*` ≥ `75%` |
| **Phase 13** | Clause 6, 11, 12 | `sema/` (`Lookup`, `Class`, `Overload`, `Sema`) | `REQ-CPP23-6-03`, `REQ-CPP23-11-03`, `REQ-CPP23-12-03` | `basic`, `class*`, `conv`, `over`, `special` ≥ `80%`; non-template self-host errors gone |
| **Phase 14** | Clause 13, 21.3 | `sema/` (`Template`, `Concepts`, `Builtins`), `parse/` | `REQ-CPP23-13-03`, `REQ-CPP23-13.7-03`, `REQ-CPP23-21.3-01` | **`28/28` self-host TUs compile (`cc23 -c`)**; `temp` ≥ `80%`; `libcxx[cc23]` ≥ `85%` of host-audit |
| **Phase 15** | Clause 7.7 | `sema/` (`ConstEval`) | `REQ-CPP23-7.7-03` | `expr` ≥ `85%`; `drs` ≥ `85%`; `gcc-cpp23` ≥ `88%`; `constexpr` `vector`/`string` pass |
| **Phase 16** | Clause 4.6, 9.5.4, 10, 14, Itanium/SysV | `hir/`, `ssa/`, `x64/`, `runtime/`, `tools/` | `REQ-CPP23-10-03`, `REQ-CPP23-14-03`, `REQ-ABI-ITANIUM-03` | `except` ≥ `85%`; `module` ≥ `85%`; `clang-cxx` ≥ `85%`; `gcc-cpp23`+ ≥ `90%`; `100%` oracle |
| **Phase 17** | Clauses 16–33, Annex D | `stdlib/` (`17A`, `17B`, `17C`) | `REQ-CPP23-STDLIB-17A`, `17B`, `17C` | `host-header-audit` ≥ `90%`; `libcxx[cc23]` ≥ `85%`; `0` ASan/UBSan findings |
| **Phase 18** | Clause 4.1 | `tests/selfhost/`, `docs/`, `models/sysml/` | `REQ-CPP23-4.1-04` | **`SHA-256(stage2) == SHA-256(stage3)`**; overall ≥ `85%`; `11/11` gates; `3/3` QEMU suites |

---

## 5. Detailed Phase Specifications

### Phase 11: Measurement Unblinding, Preprocessor Source-Map Fidelity & Hosted Sysroot

* **Goal:** Eliminate blind spots in upstream conformance testing, restore exact file/line diagnostics across `#include` chains, and resolve hosted POSIX C headers without compromising `stdlib/` sovereignty.
* **Neon High Orchestrator Actions:**
  1. Add `"Phase 11"` through `"Phase 18"` to `[traceability].valid_planned_phases` in [vanguard.toml](vanguard.toml).
  2. Author `REQ-CPP23-15-03` (preprocessor line-map fidelity) and `REQ-CPP23-4.1-03` (hosted C/POSIX sysroot search order) with `@NormativeRef` and `@VerificationTrace` entries in `models/sysml/`.
  3. Define the `FileID` line-map contract in `include/compiler/diag/SourceManager.hpp` and `include/compiler/lex/Preprocessor.hpp`.
  4. Update `verification/smt/source_diag_proof.py` to prove `FileID` lookup monotonicity and zero offset overflow.
* **Hydrogen High Executor Slices:**
  1. Expand `LIBCXX_SPARSE_PATHS` in [tools/fetch_conformance_suites.py](tools/fetch_conformance_suites.py) to include all mapped `stdlib/` directories: `ranges`, `utilities/format`, `utilities/charconv`, `utilities/tuple`, `utilities/variant`, `utilities/any`, `utilities/ratio`, `utilities/bitset`, `utilities/memory.resource`, `containers/associative`, `containers/unord`, `containers/container.adaptors`, `containers/sequences/deque`, `containers/sequences/list`, `containers/sequences/forwardlist`, `containers/views/views.mdspan`, `atomics`, `thread`, `time`, `input.output`, `localization`, `re`, `diagnostics/syserr`, `diagnostics/stacktrace`, `numerics/complex.number`, `numerics/numarray`, `numerics/numbers`, and `numerics/rand`.
  2. Update [tools/run_conformance.py](tools/run_conformance.py) to evaluate `g++.dg/{cpp23,cpp2b,cpp2a,concepts,coroutines}`, classify failures (`syntax_error`, `wrong_diag_line`, `missing_diag`, `sema_reject`, `codegen_link_fail`, `runtime_abort`), and write histograms to `docs/dashboard/conformance_failures.json`.
  3. Implement `FileID` and `#line` directive tracking in `src/diag/SourceManager.cpp` and `src/lex/Preprocessor.cpp` so every `Token::location` maps back to its exact origin file, line, and column.
  4. Add hosted C/POSIX sysroot discovery (`--sysroot`, `/usr/include/x86_64-linux-gnu`, `/usr/include`, compiler builtin C headers) in `src/driver/CompilerDriver.cpp` strictly **after** `-isystem stdlib`. Keep freestanding mode isolated from host headers.
  5. Update `verification/bmc/source_manager_bmc.cpp` and add TDD tests in `tests/unit/test_preprocessor.cpp` and `tests/unit/test_driver.cpp`.
* **Exit Gate:**
  * Nested `#include` diagnostics report exact origin file and line (`Diagnostics.cpp:12445` bug eliminated).
  * `dirent.h` failures (`3/28` self-host TUs: `CompilerDriver.cpp`, `Preprocessor.cpp`, `ELF64Writer.cpp`) resolved.
  * Expanded conformance suite runs with `0` crashes and records a fresh [tests/conformance/baseline.json](tests/conformance/baseline.json).
  * `bash tools/check_gates.sh` (`11/11`) passes.

---

### Phase 12: Lexer Edge Cases, Parser Error Recovery, Declarators & Modern Initialization

* **Goal:** Eliminate all parser syntax bailouts on valid C++23 grammar and replace coarse syntax errors with granular ASD-STE100 semantic diagnostics.
* **Neon High Orchestrator Actions:**
  1. Author `REQ-CPP23-5-03`, `REQ-CPP23-7-03`, and `REQ-CPP23-9-03` in `models/sysml/`.
  2. Refine `DiagnosticId` in `models/sysml/ir/compiler_ir.sysml`, add `DiagnosticId` to `[[abi.enums]]` in [vanguard.toml](vanguard.toml), and approve new diagnostic codes: narrowing conversion, incomplete type, invalid cast, non-const lvalue binding, constexpr evaluation failure, SFINAE/deduction note, ODR redefinition, and pack arity mismatch.
  3. Approve splitting `src/parse/Parser.cpp` (`8,039` lines) into `ParserDecl.cpp`, `ParserExpr.cpp`, `ParserStmt.cpp`, and `ParserInit.cpp` inside `src/parse/`.
* **Hydrogen High Executor Slices:**
  1. Update `include/compiler/diag/Diagnostics.hpp` and `src/diag/Diagnostics.cpp` with the new ASD-STE100 templates and verify `0` violations via `vanguard.py ste100`.
  2. Harden `src/lex/Lexer.cpp` and `src/lex/Preprocessor.cpp` for C++23 Universal Character Names (`\u{...}`, `\N{...}`), raw string literals in macro arguments, `#elifdef`/`#elifndef`, `__VA_OPT__`, trigraph/digraph rules, and extended float suffixes (`f16`, `f32`, `f64`, `f128`, `bf16`).
  3. Decompose `src/parse/Parser.cpp` and update `CMakeLists.txt`, `traceability.sysml`, and `[[sanitizers.fuzz_targets]]` / `[[sanitizers.test_suites]]` in [vanguard.toml](vanguard.toml).
  4. Implement complete grammar support for:
     * Nested braced-init-lists, designated initializers (`.field = val`), C++20 parenthesized aggregate init, and C++23 `auto(x)` / `auto{x}` decay-copy (`§7.6.1.3`).
     * Complex declarators (pointers/references to arrays and functions, member pointers, trailing return types, abbreviated function templates, `[[...]]` attributes in all grammar slots, structured bindings with qualifiers).
     * Synchronization-point recovery (`;`, `}`, `)`) producing `ErrorExpr`/`ErrorStmt` nodes without cascading false syntax errors.
  5. Add TDD clause tests in `tests/unit/test_parser_cpp23.cpp` and `tests/clauses/test_iso_clauses.cpp`.
* **Exit Gate:**
  * `0` parser syntax errors across all `28/28` Centurion self-host TUs (`5/28` `Detail: }.` failures eliminated).
  * `clang-cxx` buckets `lex`, `cpp`, `stmt.stmt`, `dcl`, `dcl.dcl`, and `dcl.decl` each reach ≥ `75%` pass rate.
  * `bash tools/check_gates.sh` (`11/11`) passes, including `fuzz_lexer_parser` and `fuzz_preprocessor`.

---

### Phase 13: Name Lookup, Overload Resolution, Operator Rewriting & Class Object Model

* **Goal:** Make C++23 name lookup, special member synthesis, operator rewriting, and overload ranking conform to Clauses 6, 11, and 12.
* **Neon High Orchestrator Actions:**
  1. Author `REQ-CPP23-6-03`, `REQ-CPP23-11-03`, and `REQ-CPP23-12-03` in `models/sysml/`.
  2. Define complete-class delayed lookup and `ScopeGraph` invariants in `include/compiler/sema/ScopeGraph.hpp` and `include/compiler/sema/Overload.hpp`.
  3. Add `Z3` proof obligations in `verification/smt/` verifying strict weak ordering and antisymmetry of standard conversion sequence ranking.
* **Hydrogen High Executor Slices:**
  1. Fix `src/sema/SemaLookup.cpp`:
     * Qualified lookup into nested `enum class` enumerators (`DeclaratorChunkKind::Pointer`) and `static constexpr` class members (`TranslationLimits::kMaxConstEvalSteps`).
     * Lookup through `using` type aliases and derived-to-base subobjects.
     * Argument-dependent lookup (ADL) associated namespace/class sets (`§6.5.4`) and friend visibility.
     * Delayed complete-class lookup for member bodies, default member initializers, and `noexcept` specifiers.
  2. Fix `src/sema/SemaClass.cpp`:
     * Implicit/defaulted default, copy, and move constructors and assignments.
     * Aggregate initialization rules (resolving `compiler::SourceFile::__ctor`).
     * Inheriting constructors (`using Base::Base`), constrained triviality/standard-layout computation, and explicit object member functions (`deducing this`, `§11.4.3`).
  3. Fix `src/sema/SemaOverload.cpp` and `src/sema/Sema.cpp`:
     * Standard conversion sequence ranking, reference binding (`const T&` vs `T&&`), qualification conversions, pointer-to-base conversions, and user-defined conversion sequences (`§12.2.4`).
     * Iterative `operator->` chaining (`std::unique_ptr<T>::operator->`, custom iterators; resolves `member on non-struct` in `Sema.cpp`).
     * User-defined unary/binary operators plus C++20/23 `<=>` and `==` rewritten and reversed candidates (`§12.2.2.3`; resolves `binary operand` errors in `6/28` self-host TUs).
  4. Add TDD tests in `tests/unit/test_sema_lookup_overload.cpp` and `tests/unit/test_sema_class_model.cpp`.
* **Exit Gate:**
  * `clang-cxx` buckets `basic`, `class`, `class.access`, `class.derived`, `conv`, `over`, and `special` each reach ≥ `80%` pass rate.
  * All non-template lookup, constructor, and operator errors on Centurion self-host TUs are eliminated.
  * `bash tools/check_gates.sh` (`11/11`) passes.

---

### Phase 14: Templates, Concepts, SFINAE & Compiler Type-Trait Intrinsics

* **Goal:** Reach full C++23 template/concept correctness and implement the compiler type-trait intrinsics required by `stdlib/` and `libc++`.
* **Neon High Orchestrator Actions:**
  1. Author `REQ-CPP23-13-03`, `REQ-CPP23-13.7-03`, and `REQ-CPP23-21.3-01` in `models/sysml/`.
  2. Approve splitting `src/sema/SemaTemplate.cpp` (`6,297` lines) into `SemaTemplateDeduct.cpp`, `SemaTemplateInstantiate.cpp`, and `SemaConcepts.cpp` inside `src/sema/`.
  3. Update `verification/smt/concept_subsumption_proof.py` and `verification/tla/template_termination.tla` for parameter mapping and normalized atomic constraint identity (`§13.7.7.3`).
* **Hydrogen High Executor Slices:**
  1. Decompose `src/sema/SemaTemplate.cpp` and update `CMakeLists.txt` and `traceability.sysml`.
  2. Fix template instantiation and overload preservation:
     * Instantiate complete class template member overload sets (`std::vector<T>::push_back(const T&)` and `push_back(T&&)`), default arguments (`vector::resize`), and partial/explicit specializations (`std::vector<bool>::assign`).
     * Resolve `static constexpr` members through template aliases (`std::string::npos` -> `std::basic_string<char>::npos`).
     * Complete function template deduction (`std::max`, `std::lower_bound`), non-deduced contexts, pack expansion (parameters, initializers, base specifiers, fold expressions), partial ordering (`§13.7.7.2`), structural class NTTPs, alias/variable templates, and C++23 inherited CTAD.
     * Enforce strict SFINAE transaction isolation via `DiagnosticsEngine::snapshot()` / `restore()` and two-phase dependent name lookup (`typename`, `.template`).
  3. Implement required compiler magic intrinsics in `src/parse/`, `src/sema/`, and `src/sema/SemaConstEval.cpp`:
     * Type relations/properties: `__is_same`, `__is_base_of`, `__is_convertible`, `__is_nothrow_convertible`, `__is_layout_compatible`, `__is_pointer_interconvertible_base_of`, `__is_scoped_enum`, `__underlying_type`, `__reference_binds_to_temporary`, `__reference_converts_from_temporary`.
     * Special-member traits: `__is_constructible`, `__is_trivially_constructible`, `__is_nothrow_constructible`, `__is_assignable`, `__is_trivially_assignable`, `__is_nothrow_assignable`, `__is_destructible`, `__is_trivially_destructible`, `__is_nothrow_destructible`.
     * Class layout traits: `__is_trivially_copyable`, `__is_trivial`, `__is_standard_layout`, `__is_empty`, `__is_polymorphic`, `__is_abstract`, `__is_final`, `__is_aggregate`.
     * Core builtins/feature queries: `__builtin_bit_cast`, `__builtin_launder`, `__builtin_addressof`, `__builtin_constant_p`, `__builtin_is_constant_evaluated`, `__builtin_source_location`, `__builtin_unreachable`, `__builtin_assume`, `__has_builtin`, `__has_cpp_attribute`.
  4. Add TDD tests in `tests/unit/test_sema_templates_concepts.cpp` and `tests/unit/test_stage5_metaprog.cpp`.
* **Exit Gate:**
  * **All `28/28` Centurion `.cpp` translation units compile cleanly to ELF64 `.o` using `Stage-1 cc23 -c`.**
  * `clang-cxx` `temp` bucket reaches ≥ `80%` pass rate.
  * `libcxx-stdlib[cc23]` reaches ≥ `85%` of the `libcxx-stdlib[host-header-audit]` pass count.
  * `bash tools/check_gates.sh` (`11/11`) passes.

---

### Phase 15: Full `constexpr` / `consteval` Virtual Machine & Constant Lifetime Checking

* **Goal:** Execute full C++23 `constexpr` containers, algorithms, and diagnostics inside `ConstEval` per Clause 7.7.
* **Neon High Orchestrator Actions:**
  1. Author `REQ-CPP23-7.7-03` in `models/sysml/`.
  2. Specify the `APValue` object-graph, heap-allocation ID, and subobject provenance model in `include/compiler/sema/ConstEval.hpp`.
  3. Update `models/sysml/ir/compiler_ir.sysml` if `APValueKind` gains new kinds.
* **Hydrogen High Executor Slices:**
  1. Upgrade `src/sema/SemaConstEval.cpp` (`3,964` lines) to support:
     * Transient `constexpr` dynamic allocation (`operator new`/`delete`, `std::allocator<T>::allocate`/`deallocate`, `std::construct_at`, `std::destroy_at`) with compile-time leak and double-free rejection (`§7.7`).
     * Subobject pointer provenance, one-past-the-end pointer arithmetic, bounds checks, uninitialized read detection, signed overflow traps, and active union member tracking.
     * `constexpr` virtual dispatch, `dynamic_cast`, `typeid`, `std::bit_cast`, `if consteval` / `!consteval`, non-literal variables in unreached `constexpr` branches (P2242R3), and immediate-escalating functions (P2564R3).
  2. Emit granular `DiagnosticId` semantic errors (not syntax errors) for every rejected constant expression rule.
  3. Add TDD tests in `tests/unit/test_sema_consteval.cpp`.
* **Exit Gate:**
  * `clang-cxx` `expr` ≥ `85%` and `drs` ≥ `85%`; `gcc-cpp23` ≥ `88%`.
  * `constexpr` `std::vector` and `std::string` evaluation tests pass end-to-end in `cc23`.
  * `bash tools/check_gates.sh` (`11/11`) passes.

---

### Phase 16: Exceptions, Coroutines, Multi-TU Modules & Middle-End/x86-64 ABI Hardening

* **Goal:** Close the remaining core-language conformance gaps in exceptions, coroutines, multi-TU modules, and HIR/SSA/x86-64 ABI lowering.
* **Neon High Orchestrator Actions:**
  1. Author `REQ-CPP23-10-03`, `REQ-CPP23-14-03`, and `REQ-ABI-ITANIUM-03` in `models/sysml/`.
  2. Approve splitting `src/hir/HIR.cpp` (`12,112` lines) into `HIRDecl.cpp`, `HIRExpr.cpp`, `HIRStmt.cpp`, and `HIRClassABI.cpp` inside `src/hir/`.
  3. Extend Alive2-style `Z3` translation validation in `verification/smt/ssa_translation_validation.py` across all SSA optimization passes run at `-O2`.
* **Hydrogen High Executor Slices:**
  1. **Exceptions (`Clause 14` / Itanium EH ABI):** Complete `noexcept(expr)` evaluation, `noexcept` function pointer types, override checking, RAII cleanups on all `throw`/early-return paths (temporaries, partial array ctors, delegating/base ctors), `try`/`catch` RTTI matching, rethrow, `std::exception_ptr`, and `.eh_frame`/LSDA CFI verification in `src/hir/`, `src/x64/`, and `runtime/cxxabi_runtime.cpp`.
  2. **Coroutines (`Clause 9.5.4`):** Complete `coroutine_traits` lookup, cross-suspend temporary frame storage, symmetric transfer (`await_suspend` returning `coroutine_handle<P>`), `noop_coroutine`, and unhandled-exception/allocation-failure paths.
  3. **Modules (`Clause 10`):** Complete serialized `.bmi` interface files for `export module M;`, partitions (`M:part`), global module fragment reachability vs visibility, header units, and `import std;` / `import std.compat;`. Update [tools/run_conformance.py](tools/run_conformance.py) to execute multi-step `split-file` module tests.
  4. **HIR / SSA / x86-64 ABI:** Decompose `src/hir/HIR.cpp`, enforce C++23 evaluation sequencing (`§4.6`), fix SysV AMD64 eightbyte struct classification edge cases, and enforce Itanium tail-padding reuse.
  5. Add TDD tests in `tests/unit/test_stage4_exceptions.cpp`, `tests/unit/test_stage4_coroutines_modules.cpp`, and `tests/unit/test_stage4_abi.cpp`.
* **Exit Gate:**
  * `clang-cxx` `except` ≥ `85%`, `module` ≥ `85%`, and overall `clang-cxx` ≥ `85%`.
  * `gcc-cpp23` (plus `cpp2b`, `concepts`, `coroutines`) ≥ `90%`.
  * `tests/differential/run_differential.py` passes `100%` across `-O0` and `-O2`.
  * `bash tools/check_gates.sh` (`11/11`) passes.

---

### Phase 17: Sovereign C++23 Standard Library Full Conformance (`stdlib/` Clauses 16–33)

* **Goal:** Raise sovereign `stdlib/` conformance across every mapped `libc++` header bucket without leaking host C++ headers.
* **Neon High Orchestrator Actions:**
  1. Author `REQ-CPP23-STDLIB-17A`, `REQ-CPP23-STDLIB-17B`, and `REQ-CPP23-STDLIB-17C` in `models/sysml/`.
  2. Audit `<version>` feature-test macros so every `__cpp_lib_*` macro matches the exact implemented `ISO/IEC 14882:2024` `YYYYMML` value.
* **Hydrogen High Executor Slices (Parallelizable Sub-Phases):**
  1. **Phase 17A — Language Support, Metaprogramming & Utilities (Clauses 16–22):**
     `<version>`, `<limits>`, `<cstddef>` (`std::byte`), `<new>`, `<typeinfo>`, `<source_location>`, `<exception>`, `<compare>`, `<concepts>`, `<type_traits>`, `<utility>` (`unreachable`, `to_underlying`, `forward_like`), `<tuple>` (C++23 tuple-like ctors/comparisons), `<optional>` (monadic ops), `<expected>`, `<variant>`, `<any>`, `<bitset>`, `<memory>` (`unique_ptr`, `shared_ptr`, `weak_ptr`, `out_ptr`, `inout_ptr`, `allocate_at_least`), `<memory_resource>`, `<functional>` (`move_only_function`, `invoke_r`, `bind_back`), `<ratio>`, `<charconv>` (exact int and shortest round-trip float), `<format>`.
  2. **Phase 17B — Strings, Containers, Iterators, Ranges & Algorithms (Clauses 23–26):**
     Full `constexpr` `<string>` & `<string_view>` (`contains`, `resize_and_overwrite`, range ctors), `<array>`, `constexpr` `<vector>` & `vector<bool>`, `<deque>`, `<list>`, `<forward_list>`, `<map>`/`<set>`, `<unordered_map>`/`<unordered_set>`, `<flat_map>`/`<flat_set>`, `<mdspan>`, `<span>`, full `<iterator>` concepts/sentinels/adaptors (`move_sentinel`, `const_iterator`), `<ranges>` (`ranges::to`, `views::zip`, `enumerate`, `chunk`, `chunk_by`, `slide`, `stride`, `cartesian_product`, `repeat`, `as_rvalue`, `as_const`, `join_with`), `<generator>`, `constexpr` `<algorithm>` + `ranges::*`, `<numeric>`.
  3. **Phase 17C — Numerics, Time, Localization, I/O, Filesystem, Regex & Concurrency (Clauses 27–33 & Annex D):**
     `<cmath>` (`constexpr` math), `<bit>` (`byteswap`), `<numbers>`, `<complex>`, `<valarray>`, `<random>`, `<chrono>`, `<locale>`, `<ios>`/`<streambuf>`/`<istream>`/`<ostream>`/`<sstream>`/`<fstream>`/`<spanstream>`/`<syncstream>`/`<print>`, `<filesystem>`, `<regex>`, `<atomic>` (`atomic_ref`, `wait`/`notify`), `<thread>` (`jthread`), `<stop_token>`, `<mutex>`, `<shared_mutex>`, `<condition_variable>`, `<semaphore>`, `<latch>`, `<barrier>`, `<future>`, and all `23` Annex D C headers.
  4. Expand `[[sanitizers.test_suites]]` in [vanguard.toml](vanguard.toml) to cover every updated `stdlib/` subsystem under `ASan`/`UBSan`.
* **Exit Gate:**
  * `libcxx-stdlib[host-header-audit]` reaches ≥ `90%`.
  * `libcxx-stdlib[cc23]` reaches ≥ `85%`.
  * `0` `ASan`/`UBSan` findings across all `stdlib/` sanitizer suites.
  * `bash tools/check_gates.sh` (`11/11`) passes.

---

### Phase 18: Deterministic 3-Stage Self-Hosting Bootstrap, VictoriOS Validation & Closure

* **Goal:** Prove bit-for-bit deterministic 3-stage `cc23` self-hosting, full external conformance closure, and zero regression on `../victorios`.
* **Neon High Orchestrator Actions:**
  1. Author `REQ-CPP23-4.1-04` in `models/sysml/` and review all remaining `@VerificationTrace` entries for `0` `planned` requirements.
  2. Sign off final documentation alignment across [README.md](README.md), [PLAN.md](PLAN.md), [docs/dashboard/conformance_scorecard.md](docs/dashboard/conformance_scorecard.md), and `docs/dashboard/index.html`.
* **Hydrogen High Executor Slices:**
  1. Add `tests/selfhost/test_three_stage_bootstrap.py` and wire it into `CMakeLists.txt` CTest and `tests/unit/test_phase10_selfhost_conformance.cpp`:
     * **Stage 1:** Host `clang++` builds `cc23-stage1`.
     * **Stage 2:** `cc23-stage1` compiles all Centurion C++23 source files (`src/*/*.cpp` including split units + `runtime/cxxabi_runtime.cpp`) at `-O2` with `-isystem stdlib` and links `cc23-stage2`.
     * **Stage 3:** `cc23-stage2` compiles the exact same source list with identical flags and links `cc23-stage3`.
     * **Fixed-Point Proof:** Assert `SHA-256(cc23-stage2) == SHA-256(cc23-stage3)`.
  2. Run the full CTest suite and `python3 tools/run_conformance.py --cc23 cc23-stage3 --check-regressions`.
  3. Rebuild all `43/43` `../victorios` C++23 translation units (`22/22` linked targets) with `cc23-stage3` and run live QEMU suites (`test_boot.py`, `test_smp_boot.py`, `test_xcu_utilities.py`).
  4. Update [docs/dashboard/conformance_scorecard.md](docs/dashboard/conformance_scorecard.md), [tests/conformance/baseline.json](tests/conformance/baseline.json), [README.md](README.md), and [PLAN.md](PLAN.md) with verified final numbers.
* **Exit Gate:**
  * `SHA-256(cc23-stage2) == SHA-256(cc23-stage3)` across `100%` of Centurion compiler TUs.
  * External conformance: `clang-cxx` ≥ `85%`, `gcc-cpp23` ≥ `90%`, `libcxx-stdlib[host-header-audit]` ≥ `90%`, `libcxx-stdlib[cc23]` ≥ `85%`, overall ≥ `85%`, with `0` regressions, `0` crashes, and `0` timeouts.
  * `bash tools/check_gates.sh` (`11/11`) green and `../victorios` `3/3` live QEMU suites green under `cc23-stage3`.

---

## 6. Pitfalls & Mandatory Guardrails for Gemini Neon

1. **Register Phases First:** Never add `status = "planned"` for `Phase 11`–`Phase 18` in `models/sysml/verification/traceability.sysml` before adding them to `[traceability].valid_planned_phases` in [vanguard.toml](vanguard.toml).
2. **Sync Sanitizer Sources on Splits:** Never split a `.cpp` file in `diag`, `lex`, or `parse` without updating `[[sanitizers.fuzz_targets]]` and `[[sanitizers.test_suites]]` in [vanguard.toml](vanguard.toml), `CMakeLists.txt`, `traceability.sysml`, and Doxygen `@file`/`@satisfies` tags.
3. **No Syntax-Error Cheating on Negative Tests:** Never satisfy negative conformance tests with parser syntax errors (`CC23_SYNTAX_TEMPLATES`). [tools/run_conformance.py](tools/run_conformance.py) rejects syntax errors on semantic negative tests and verifies error lines within `±1` line.
4. **Honest `<version>` Feature-Test Macros:** Never define a `__cpp_lib_*` or `__cpp_*` macro before the feature passes its tests. Upstream `libc++` tests branch on these macros and fail immediately when a macro over-claims support.
5. **Preserve Sovereign `stdlib/` Isolation:** Never leak host `/usr/include/c++` or `libc++` headers into `cc23`. Hosted sysroot search permits only C/POSIX headers strictly after `-isystem stdlib`.
6. **Protect `x86_64-unknown-victorios` Freestanding Invariants:** After every backend, driver, or ABI change, confirm `-ffreestanding`, `-mno-red-zone`, `-mcmodel=kernel`, zero `R_X86_64_32` kernel relocations, and passing `tests/freestanding/test_freestanding_smoke.py`.
