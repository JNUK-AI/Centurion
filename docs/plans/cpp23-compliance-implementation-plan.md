# C++23 Compliance Implementation Plan

This document captures the end-to-end implementation plan to take `posixcc` from its Phase 5 baseline to 100% ISO/IEC 14882:2024 (C++23) compliance while preserving every gate in [GOAL.md](../../GOAL.md), [ARCHITECTURE.md](../../ARCHITECTURE.md), and [AGENTS.md](../../AGENTS.md).

The sequence is strictly dependency-ordered so foundational refactors (measurement fidelity and a canonical recursive type system) land before higher-level Sema, ABI, and `stdlib/` work, avoiding cascading rewrites.

---

## Baseline Snapshot (Layer 1 + Layer 2 Conformance Split)

Splitting [baseline.json](../../tests/conformance/baseline.json) by test kind establishes the current baseline:

| Suite | Positive Compile | Positive Run | Negative (`rc == 1`) |
| :--- | ---: | ---: | ---: |
| `clang-cxx` | **34 / 242 (14.0%)** | — | 592 / 630 (94.0%) |
| `gcc-cpp23` | **15 / 93 (16.1%)** | **0 / 47 (0.0%)** | 77 / 83 (92.8%) |
| `libcxx-stdlib[host-header-audit]` (`clang++` + our `stdlib/`) | **5 / 181 (2.8%)** | **111 / 1,948 (5.7%)** | 150 / 166 (90.4%) |
| `libcxx-stdlib[posixcc]` (`posixcc` + our `stdlib/`) | **4 / 181 (2.2%)** | **24 / 1,948 (1.2%)** | 128 / 166 (77.1%) |

---

## Global Per-Milestone Workflow (Non-Negotiable Gates)

Every milestone below follows the exact order required by [AGENTS.md](../../AGENTS.md):

1. **UML First:** Author/update the PlantUML 2.5 contract in `docs/uml/` before editing C++.
2. **DAG Integrity:** Preserve the strict module DAG enforced by [check_dag.py](../../tools/check_dag.py) (`target`/`diag` → `lex` → `parse` → `sema`/`hir` → `ssa` → `x64` → `driver`).
3. **TDD Red-Green-Refactor:** Add failing unit + ISO clause tests in `tests/unit/` and `tests/clauses/` (plus differential oracle cases in `tests/differential/run_differential.py`) before implementing.
4. **All 9 Engineering Gates:** Pass `bash tools/check_gates.sh` (WebKit style, zero `using namespace`, DAG, Clang `-Wdocumentation`, GCC C++23, CTest, Doxygen `WARN_AS_ERROR=YES`, `0` ASD-STE100 violations, gcov dashboard).
5. **Conformance Ratchet:** Run `python3 tools/run_conformance.py --check-regressions`, verify `0` crashes and `0` regressions, then lock gains with `--update-baseline`.

---

## Stage 1 — Measurement Fidelity & Conformance Harness Hardening

*Goal: Make conformance metrics truthful before chasing pass rates.*

### Milestone 1.1: Strict Negative-Test Verification & Positive/Negative Split
* **UML Contract:** Update [conformance-harness.puml](../uml/conformance-harness.puml).
* **Files & Symbols:**
  * [run_conformance.py](../../tools/run_conformance.py): Parse expected diagnostic line numbers/phases from Clang `// expected-error`, GCC `dg-error`, and `libc++` `.verify.cpp`; distinguish *lexical/syntax rejection of unsupported features* from *expected semantic diagnostics* in `classify_process_result()`; report `positive_compile`, `positive_run`, and `negative` pass rates separately in `build_report()`.
  * [generate_conformance_report.py](../../tools/generate_conformance_report.py) and [generate_dashboard.py](../../tools/generate_dashboard.py): Surface positive pass rates as primary KPIs.
  * [test_conformance_runner.py](../../tests/conformance/test_conformance_runner.py): Add unit tests verifying that wrong-line or syntax-only `rc == 1` failures do not pass negative tests.
* **Pitfall:** Re-baselining [baseline.json](../../tests/conformance/baseline.json) will intentionally drop the inflated negative-test headline number so future ratchets measure real progress.
* **Exit Criteria:** `ctest --test-dir build -R conformance.runner_unit` passes; scorecard reports positive vs. negative separately with honest baseline locked.

### Milestone 1.2: Expand External Suite Discovery
* **Files & Symbols:**
  * [run_conformance.py](../../tools/run_conformance.py): Wire in the already-fetched GCC subdirectories (`cpp2a`, `cpp2b`, `concepts`, `coroutines`) as optional/full suite buckets; add `split-file` and `dg-additional-sources` multi-file test support; generalize `map_libcxx_header_bucket()` so newly added `stdlib/` headers automatically enter Layer 2 tracking.
* **Exit Criteria:** Multi-file and C++20/23 concept/coroutine suites execute cleanly with `0` crashes.

---

## Stage 2 — Front-End Foundations (Lexer/Preprocessor + Canonical Type Graph)

*Goal: Eliminate structural bottlenecks in lexical phases and flat type representation.*

### Milestone 2.1: Complete ISO C++23 Lexer & Preprocessor (Phases 1–4)
* **UML Contract:** `docs/uml/stage2-lex-pp.puml`.
* **Files & Symbols:**
  * [Token.hpp](../../include/compiler/lex/Token.hpp), [Lexer.hpp](../../include/compiler/lex/Lexer.hpp), [Lexer.cpp](../../src/lex/Lexer.cpp): Add missing C++23 keywords (`union`, `protected`, `friend`, `mutable`, `explicit`, `constinit`, `thread_local`, `alignas`, `char8_t`, `char16_t`, `char32_t`, `wchar_t`), operators (`<=>`, `.*`, `->*`), alternative tokens (`and`, `or`, `not`, `bitand`, etc.), raw string literals `R"(...)"`, `u8`/`u`/`U`/`L` string & char literals, user-defined literal suffixes, digit separators `'`, hex floats, `z`/`uz` suffixes, and UTF-8 / `\N{...}` / UCN identifiers (P1949).
  * [Preprocessor.hpp](../../include/compiler/lex/Preprocessor.hpp), [Preprocessor.cpp](../../src/lex/Preprocessor.cpp): Implement Phases 1–3 line splicing, `#elifdef`/`#elifndef`, `#warning`, `#error`, `#line`, `_Pragma`, `__VA_OPT__`, `__has_cpp_attribute`, full `#`/`##` pasting & blue-paint macro rescanning.
* **Exit Criteria:** `unit.lexer_parser`, `unit.preprocessor`, and `clang-cxx` `lex`/`cpp` positive compile tests ratchet to ≥85%.

### Milestone 2.2: Canonical Recursive Type System (`TypeSystem` / `QualType`)
* **UML Contract:** `docs/uml/stage2-type-system.puml`.
* **Files & Symbols:**
  * [Type.hpp](../../include/compiler/parse/Type.hpp) + new `src/parse/TypeSystem.cpp` (inside `compiler_parse`, preserving the DAG): Replace the flat `Type` struct with an arena-interned canonical type graph (`QualType` = `{TypeId, CVQualifiers}` over node kinds: `BuiltinType`, `PointerType`, `LValueRefType`, `RValueRefType`, `ArrayType`, `FunctionType`, `MemberPointerType`, `RecordType`, `EnumType`, `DependentType`, `PackExpansionType`, `AutoType`, `DecltypeType`, `TemplateSpecType`).
  * Keep lightweight transition helpers (`isPointer()`, `pointee()`, `scalarSizeBytes()`) so `Parser`, `Sema`, `HIR`, and `ABIInfo` migrate cleanly without breaking existing tests.
* **Pitfall:** Do not attempt full Sema templates or SysV aggregate ABI before this lands—every downstream module depends on multi-level cv-qualifiers, function pointers, member pointers, and multi-dimensional arrays.
* **Exit Criteria:** All 22 existing CTest suites pass on the new `TypeSystem`; new unit tests verify multi-level cv pointers, `int (*p)[4]`, function pointers, and member pointers.

### Milestone 2.3: Complete C++23 Declarator, Statement & Expression Grammar
* **UML Contract:** `docs/uml/stage2-parser-cpp23.puml`.
* **Files & Symbols:**
  * [AST.hpp](../../include/compiler/parse/AST.hpp), [Parser.hpp](../../include/compiler/parse/Parser.hpp), [Parser.cpp](../../src/parse/Parser.cpp), [ASTVerifier.cpp](../../src/parse/ASTVerifier.cpp):
    * Full recursive declarator parser (pointers-to-arrays, function pointers, trailing return types, member pointers, abstract declarators).
    * `union`, bit-fields, `friend`, `protected`, `mutable`, `explicit(expr)`, `alignas(...)`, `[[...]]` attributes (including `[[no_unique_address]]`, `[[assume]]`), `using`-declarations & `using namespace` directives, inline & anonymous namespaces.
    * Structured bindings (`auto [a, b] = ...`), `if`/`switch`/range-`for` init-statements, `if constexpr`, multidimensional `operator[]` (`SubscriptExpr` holding `std::vector<Expr*>`), `static operator()`/`operator[]`, `auto(x)`/`auto{x}`, fold expressions, lambda template parameter lists / attributes / omitted `()`, `operator<=>`, `.*`/`->*`, and multi-handler `TryStmt`.
* **Exit Criteria:** Parse-level failures on valid C++23 syntax eliminated across `clang-cxx` (`dcl.dcl`, `dcl.decl`, `expr`, `stmt.stmt`) and `gcc-cpp23`.

---

## Stage 3 — Core C++23 Semantic Engine (`compiler_sema`)

*Goal: Bring core language semantics (`clang-cxx` + `gcc-cpp23` positive compile/run) to full ISO fidelity. Split `src/sema/Sema.cpp` (6,419 LOC) into focused compilation units inside `compiler_sema` (`SemaLookup.cpp`, `SemaOverload.cpp`, `SemaClass.cpp`, `SemaTemplate.cpp`, `SemaConstEval.cpp`) to keep modules small and maintainable.*

### Milestone 3.1: Scope Graph, ADL, Conversions & Overload Resolution
* **UML Contract:** `docs/uml/stage3-lookup-overload.puml`.
* **Files & Symbols:** `src/sema/SemaLookup.cpp`, `src/sema/SemaOverload.cpp`, [Sema.hpp](../../include/compiler/sema/Sema.hpp).
* **Scope:**
  * Lexical/namespace/class scope graph with `using`-declarations, `using`-directives, inline/anonymous namespaces, and Argument-Dependent Lookup (ADL, ISO §6.5.4).
  * Full Implicit Conversion Sequence (ICS) builder & ranking: Standard → User-Defined (`explicit` aware) → Ellipsis, reference binding & qualification conversions, list-initialization & `std::initializer_list` ranking, default arguments.
  * Rewritten & synthesized comparison candidates from `operator<=>` and `operator==` (ISO §12.2.2.3).
* **Exit Criteria:** `clang-cxx` `basic`, `conv`, `over` positive compile ≥85%; differential oracle verifies ADL, user-defined conversions, and `<=>` synthesis.

### Milestone 3.2: Complete Class Object Model, Multiple/Virtual Inheritance & Access Control
* **UML Contract:** `docs/uml/stage3-class-model.puml`.
* **Files & Symbols:** `src/sema/SemaClass.cpp`, [AST.hpp](../../include/compiler/parse/AST.hpp).
* **Scope:**
  * Replace single `baseStructName` with `std::vector<BaseSpecifier>` (access + `virtual` flag).
  * Itanium class layout engine: Empty Base Optimization (EBO), `[[no_unique_address]]`, non-virtual/virtual base subobject offsets, primary/secondary vtables, VTT, bit-field allocation, `union` layout & active-member semantics.
  * Enforce `public`/`protected`/`private` and `friend` access checks; implement full ISO §11.4 special-member implicit declaration/definition/deletion rules (Rule of 0/3/5), delegating & inheriting constructors, and nested/local classes.
* **Exit Criteria:** `clang-cxx` `class`, `class.access`, `class.derived`, `special` positive compile ≥85%; `sizeof`/`offsetof` differential oracle matches `clang++`/`g++` on diamond/virtual/EBO/bit-field layouts.

### Milestone 3.3: Full Template Engine, SFINAE, Variadics & C++20/23 Concepts
* **UML Contract:** `docs/uml/stage3-templates-concepts.puml`.
* **Files & Symbols:** `src/sema/SemaTemplate.cpp`.
* **Scope:**
  * True two-phase lookup (Phase 1 non-dependent binding vs. Phase 2 dependent instantiation + ADL).
  * Full template argument deduction (forwarding references, pack deduction, non-type template parameters including class-type NTTPs, template-template parameters, CTAD with deduction guides).
  * Partial ordering of function templates & class template partial specializations (ISO §13.7.7.2).
  * Non-fatal SFINAE substitution-failure trapping across immediate contexts (ISO §13.10.3).
  * Fold expressions (`(pack + ...)`), pack expansions in all contexts (bases, captures, mem-initializers, `using`), and `static_assert(false)` in uninstantiated templates (P2593).
  * Complete Concepts: `requires`-expressions (simple, type, compound with `noexcept`/return-type-requirement, nested), atomic constraint identity & parameter-mapping subsumption (ISO §13.7.7.3), constrained `auto` / abbreviated function templates.
* **Exit Criteria:** `clang-cxx` `temp` and GCC `concepts` positive suites ≥85%.

### Milestone 3.4: Full `constexpr` / `consteval` Object-Model Interpreter (`ConstEvalVM`)
* **UML Contract:** `docs/uml/stage3-consteval-vm.puml`.
* **Files & Symbols:** `src/sema/SemaConstEval.cpp`, [Sema.hpp](../../include/compiler/sema/Sema.hpp).
* **Scope:**
  * Replace `int64_t`-only `evalConstExpr` with `APValue`-based evaluator supporting integers, IEEE-754 floats, structs, unions (active member tracking), arrays, pointers/references/subobject paths, member pointers, virtual dispatch, loops/mutations, and transient `constexpr` `new`/`delete` (verifying all allocations are freed before constant evaluation ends).
  * Implement `if constexpr` (discarded statement suppression), full `if consteval` / `if !consteval` (P1938), `constinit`, immediate function escalation (P2564), and ISO §7.7 UB trapping (signed overflow, out-of-bounds, dangling/null deref, uninitialized reads).
* **Exit Criteria:** `gcc-cpp23` positive compile ≥80%; `constexpr` `std::vector`/`std::string`/virtual/allocation clause tests pass against host oracle.

---

## Stage 4 — Full x86-64 ABI, Runtime Mechanics, Coroutines, Modules & Backend

*Goal: Generate fully ABI-compliant ELF64 code and runtime support for every C++23 language feature.*

### Milestone 4.1: System V AMD64 Aggregate/Variadic ABI & Full Itanium C++ ABI
* **UML Contract:** `docs/uml/stage4-sysv-itanium-abi.puml`.
* **Files & Symbols:** [ABIInfo.hpp](../../include/compiler/hir/ABIInfo.hpp), [ABIInfo.cpp](../../src/hir/ABIInfo.cpp), [HIR.cpp](../../src/hir/HIR.cpp), [X64Machine.cpp](../../src/x64/X64Machine.cpp).
* **Scope:**
  * Full SysV AMD64 eightbyte struct classification (`INTEGER`, `SSE`, `X87`, `MEMORY`, hidden `sret` for >16-byte or non-trivial aggregates) and `va_list` variadic call ABI (`AL` XMM count + register save area).
  * Complete Itanium C++ ABI mangling: substitutions (`S_`, `S0_`, `St`, etc.), template args (`I...E`), return types on function templates, constructors (`C1`/`C2`), destructors (`D0`/`D1`/`D2`), non-virtual/virtual thunks, VTT, and `__vmi_class_type_info` / `__dynamic_cast`.
  * ELF COMDAT section groups (`SHT_GROUP`) for inline/template deduplication, `.init_array` + `__cxa_atexit` (provided by `../victorios/build/libc/libc.a`) for dynamic global initialization/destruction, and upgrading [runtime/cxxabi_runtime.cpp](../../runtime/cxxabi_runtime.cpp) (`posixcc_cxxabi.o`) static-local guards (`__cxa_guard_acquire`/`release`/`abort`) to atomic/thread-safe synchronization.
* **Exit Criteria:** Cross-linking `posixcc` `.o` files with host `clang++`/`g++` passes `abidiff` and differential runtime oracle on structs (1–64 bytes), variadics, diamond inheritance, and `dynamic_cast`.

### Milestone 4.2: Zero-Cost Exception Unwinding Runtime (`.eh_frame` + LSDA)
* **UML Contract:** `docs/uml/stage4-exceptions-unwind.puml`.
* **Files & Symbols:** [HIR.hpp](../../include/compiler/hir/HIR.hpp), [SSA.hpp](../../include/compiler/ssa/SSA.hpp), [X64Machine.cpp](../../src/x64/X64Machine.cpp), [ELF64Writer.cpp](../../src/x64/ELF64Writer.cpp), plus clean-room C++ ABI runtime in [runtime/cxxabi_runtime.cpp](../../runtime/cxxabi_runtime.cpp) (owned by `standard`, not `libc`).
* **Scope:**
  * Extend `HIRTryStmt` and SSA invoke/landing-pad edges to support multiple ordered `catch` handlers, rethrow, function-try-blocks, and `noexcept` termination.
  * Emit DWARF CFI `.eh_frame` FDEs + `.gcc_except_table` LSDA call-site/action tables.
  * Implement sovereign Itanium Level I/II unwinder (`_Unwind_RaiseException`, `__gxx_personality_v0`, `__cxa_allocate_exception`, `__cxa_throw`, `__cxa_begin_catch`, `__cxa_end_catch`, `std::exception_ptr`) with full cross-frame RAII destructor unwinding.
* **Exit Criteria:** `clang-cxx` `except` and `libc++` `exception` tests pass; cross-frame stack unwinding matches `clang++` oracle in `-O0` and `-O2`.

### Milestone 4.3: Stackless Coroutines & Binary Module BMIs
* **UML Contract:** `docs/uml/stage4-coroutines-modules.puml`.
* **Files & Symbols:** [HIR.cpp](../../src/hir/HIR.cpp), [CompilerDriver.cpp](../../src/driver/CompilerDriver.cpp).
* **Scope:**
  * **Coroutines:** Lower `co_await`/`co_yield`/`co_return` into heap-allocated coroutine state frames (split resume/destroy functions, live-across-suspend spill slots, `promise_type` protocol, symmetric transfer, `unhandled_exception`).
  * **Modules:** Replace text-stripping `PCM0` in [CompilerDriver.cpp](../../src/driver/CompilerDriver.cpp#L42-L360) with binary AST/symbol BMI serialization supporting global module fragments (`module;`), private module fragments (`module :private;`), module partitions (`:part`), header units (`import <header>;`), and module-linkage ODR isolation.
* **Exit Criteria:** `clang-cxx` `module` and GCC `coroutines` positive suites ≥85%; `libc++` `<coroutine>` tests pass on `posixcc`.

### Milestone 4.4: x86-64 Codegen, Atomics, TLS, Register Allocator & Toolchain
* **UML Contract:** `docs/uml/stage4-x64-backend-toolchain.puml`.
* **Files & Symbols:** [X64Machine.hpp](../../include/compiler/x64/X64Machine.hpp), [X64Encoder.hpp](../../include/compiler/x64/X64Encoder.hpp), [ELF64Writer.hpp](../../include/compiler/x64/ELF64Writer.hpp), [MIRVerifier.cpp](../../src/x64/MIRVerifier.cpp).
* **Scope:**
  * Hosted allocation already delegates via [runtime/cxxabi_runtime.cpp](../../runtime/cxxabi_runtime.cpp) (`_Znwm`/`_Znam`/`_ZdlPv`/`_ZdaPv`) to `../victorios/build/libc/libc.a` (`VmMap=13`; no `brk`); eliminate the remaining 64 KiB `__posixcc_coro_pool` in [HIR.cpp](../../src/hir/HIR.cpp) once Milestone 4.3 moves coroutine frames to `operator new` (retaining freestanding override hooks for `../victorios`).
  * Encode x86-64 atomic instructions (`LOCK CMPXCHG`, `LOCK XADD`, `XCHG`, `MFENCE`/`LFENCE`/`SFENCE`) and prepare `FS:`-relative TLS relocations (`R_X86_64_TPOFF32`) for `thread_local` alongside `../victorios`'s `%fs:0` `ThreadControlBlock` (noting `victorios` has no ELF `PT_TLS` loader yet).
  * Add linear-scan / graph-coloring register allocation (preserving `../victorios`'s `-mno-red-zone -fno-pie -fno-pic -fno-stack-protector` userspace ABI and `-mcmodel=kernel` kernel invariants in `MIRVerifier`), x87 `long double` instructions, `-fPIC` / `ET_DYN` (`.so`) emission where supported, DWARF `.debug_info`, and extend the existing `ld.lld` link pipeline (`crti.o crt0.o <objs...> posixcc_cxxabi.o --start-group libc.a libm.a --end-group crtn.o`, zero `libgcc.a`) with `.a` archive support.
* **Exit Criteria:** `objdump -d -M intel` audit passes on all new encodings; `gcc-cpp23` positive runtime passes ≥85%; `../victorios` QEMU kernel boot remains green.

---

## Stage 5 — Sovereign C++23 Standard Library (`stdlib/`) in Dual-Audit Waves

*Goal: Expand `stdlib/` from ~30 minimal headers to the full ISO/IEC 14882:2024 library (~105+ headers), keeping `stdlib/` strictly a pure C++23 STL + compiler-builtin header layer (`stddef.h`, `stdint.h`, `stdarg.h`) with `<c*>` headers wrapping `../victorios/libc/include/*.h` into `namespace std`. Each wave first targets ≥95% positive pass rate in `libcxx-stdlib[host-header-audit]` (verifying header conformance independently under `clang++`), then ratchets `libcxx-stdlib[posixcc]` to match.*

> **Detailed Execution Runbook (22 Micro-Phases for `Qwen4-35B-A3B`):** See [stage5-stdlib-implementation-plan.md](stage5-stdlib-implementation-plan.md).

* **Wave 5.1 — Language Support & Metaprogramming:**
  Complete `<type_traits>`, `<concepts>`, `<compare>`, `<utility>`, `<limits>`, `<new>`, `<exception>`, `<stdexcept>`, `<typeinfo>`, `<initializer_list>`, `<version>`; add `<tuple>`, `<source_location>`, `<system_error>`, `<typeindex>`, `<stacktrace>`, `<stdfloat>`, and wrap remaining `../victorios/libc/include/*.h` headers into `namespace std` (`<cctype>`, `<cfenv>`, `<cinttypes>`, `<clocale>`, `<csetjmp>`, `<csignal>`, `<cstdarg>`, `<ctime>`, `<cuchar>`, `<cwchar>`, `<cwctype>`).
* **Wave 5.2 — Iterators, Ranges, Memory & Algorithms:**
  Complete `<iterator>`, `<memory>`, `<algorithm>`, `<numeric>`, `<functional>`; add `<ranges>` (all C++20/23 range adaptors, views, `ranges::to`, `views::zip`/`enumerate`/`chunk`/`slide`/`cartesian_product`), `<memory_resource>`, `<scoped_allocator>`.
* **Wave 5.3 — Vocabulary Types & Containers:**
  Complete `<optional>`, `<expected>`, `<array>`, `<vector>`, `<span>`; add `<variant>`, `<any>`, `<bitset>`, `<deque>`, `<list>`, `<forward_list>`, `<map>`, `<set>`, `<unordered_map>`, `<unordered_set>`, `<stack>`, `<queue>`, `<flat_map>`, `<flat_set>`, `<mdspan>`.
* **Wave 5.4 — Strings, Formatting, Regex, I/O & Filesystem:**
  Complete `<string>`, `<string_view>`; add `<charconv>`, `<format>`, `<print>`, `<regex>`, `<ios>`, `<streambuf>`, `<istream>`, `<ostream>`, `<iostream>`, `<fstream>`, `<sstream>`, `<iomanip>`, `<spanstream>`, `<syncstream>`, `<locale>`, `<filesystem>`.
* **Wave 5.5 — Numerics, Chrono, Concurrency & Standard Library Modules:**
  Complete `<bit>`, `<cmath>`, `<coroutine>`; add `<complex>`, `<random>`, `<valarray>`, `<numbers>`, `<ratio>`, `<chrono>` (clocks, calendars, time zones), `<atomic>`, `<thread>`, `<mutex>`, `<shared_mutex>`, `<condition_variable>`, `<future>`, `<semaphore>`, `<latch>`, `<barrier>`, `<stop_token>`, `<execution>`, and C++23 `std` / `std.compat` modules.

---

## Stage 6 — 100% Compliance Certification (Layers 1–4 + Self-Hosting)

* **Layer 1 & 2 Closure:** Drive `clang-cxx`, `gcc-cpp23`/`cpp2a`/`cpp2b`/`concepts`/`coroutines`, and full `libc++` `test/std` suites to full positive + verified-negative compliance (`0` crashes, `0` timeouts).
* **Layer 3 — Differential Fuzzing:** Integrate **YARPGen** UB-free random C++23 program generation comparing `posixcc -O0`/`-O2` against host `clang++` and `g++`.
* **Layer 4 — Binary ABI Certification:** Run `libabigail` (`abidiff`) on emitted ELF64 `.o` and `.so` artifacts against `clang++`/`g++` builds.
* **Full Self-Hosting & OS Verification:** Compile `posixcc` itself using `posixcc` + sovereign `stdlib/` (Stage-2/Stage-3 bit-for-bit reproducibility) and boot both freestanding kernel and hosted userspace workloads in `../victorios`.
