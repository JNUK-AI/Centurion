# Stage 5 — Sovereign C++23 Standard Library (`stdlib/`) Implementation Plan

**Target Executor:** `Qwen4-35B-A3B` (35B MoE, 3B active — optimized for bounded context windows and focused single-session execution)  
**Parent Plan:** [cpp23-compliance-implementation-plan.md](cpp23-compliance-implementation-plan.md)  
**Verified Entry Baseline (`97dca67`):**
- **Total Conformance:** `644 / 5,685` (`pos = 285 / 4,642` [6.14%], `neg = 359 / 1,043` [34.42%], `0` regressions, `0` crashes)
- **`libcxx-stdlib[host-header-audit]` (`clang++` + `stdlib/`):** `264 / 2,295` (`pos = 122 / 2,129` [5.7%], `neg = 142 / 166` [85.5%])
- **`libcxx-stdlib[posixcc]` (`posixcc` + `stdlib/`):** `114 / 2,295` (`pos = 32 / 2,129` [1.5%], `neg = 82 / 166` [49.4%])
- **Engineering Gates:** `9 / 9` passing (`33 / 33` CTest, `2,337 / 2,337` Doxygen, `0` STE100 violations)

---

## 1. Purpose & Scope

Expand [stdlib/](../../stdlib) from its current **39 files (~8,534 LOC)** to the complete **ISO/IEC 14882:2024 (C++23)** standard library (**~105+ headers + `std` and `std.compat` modules**) across **22 strictly dependency-ordered micro-phases**.

Each micro-phase is sized so `Qwen4-35B-A3B` can complete it in **one fresh session** without context rot: 2–6 headers (~600–2,000 LOC), one UML contract, one unit test file, and bucket-scoped dual-audit verification.

---

## 2. Qwen4-35B-A3B Operating Protocol (Context-Efficiency Rules)

Follow these 7 rules in every Stage 5 session without exception:

1. **One Micro-Phase = One Fresh Session:** Never combine two micro-phases in a single context window. Finish, verify, ratchet, and commit one micro-phase before starting the next.
2. **Strict Read-Only Context Budget:** Read **only** the files listed in that micro-phase's **Read First** block. Do not run broad `grep` or read unrelated files in `src/` or `stdlib/`.
3. **Two-Pass Verification Loop (Host First, `posixcc` Second):**
   - **Pass A — Host Header Audit (`clang++`):** Verify header syntax, SFINAE, `constexpr`, `noexcept`, and ISO APIs fast without compiler-backend noise:
     ```bash
     python3 tools/run_conformance.py --suites libcxx-stdlib --libcxx-mode host-header-audit --bucket <header> --out-json /tmp/s5.json --out-md /tmp/s5.md
     ```
   - **Pass B — `posixcc` Integration + Unit Tests:**
     ```bash
     ctest --test-dir build --output-on-failure -R unit.stage5_<phase>
     python3 tools/run_conformance.py --suites libcxx-stdlib --libcxx-mode posixcc --bucket <header> --out-json /tmp/s5.json --out-md /tmp/s5.md
     ```
4. **Never Weaken Headers for `posixcc` Bugs:** If a header passes `host-header-audit` under `clang++` cleanly, **do not** hack, simplify, or distort standard C++23 code to work around a `posixcc` Sema/Codegen bug. Log a minimal ≤10-line reproducer in `docs/plans/stage5-compiler-gaps.md` and escalate.
5. **Sovereignty & Clean-Room Invariants:**
   - `stdlib/` is strictly a pure C++23 STL + compiler-builtin header layer (`stddef.h`, `stdint.h`, `stdarg.h`).
   - All `<c*>` headers wrap `../victorios/libc/include/*.h` and re-export symbols into `namespace std` via `using ::sym;`. Never add duplicate C headers or raw Linux syscalls to `stdlib/`.
   - Never copy or translate code from `.conformance-cache/`, `libc++`, `libstdc++`, or MSVC STL. Inspect `.conformance-cache/` tests **only** to check expected ISO behavior.
6. **Standard 7-Step Per-Phase Checklist:**
   1. Read only the phase's **Read First** files + relevant ISO/IEC 14882:2024 clauses.
   2. Create or update the phase's PlantUML 2.5 contract in `docs/uml/stage5-*.puml`.
   3. Write failing unit/clause tests in `tests/unit/test_stage5_<phase>.cpp` and register the executable in [CMakeLists.txt](../../CMakeLists.txt).
   4. Implement the phase's headers in `stdlib/` using WebKit style (`clang-format -style=WebKit`), zero `using namespace` directives, Doxygen tags (`@brief`, `@param`, `@return`), ASD-STE100 comments, and ISO clause citations (`// [ISO/IEC 14882:2024 §...]`).
   5. Run **Pass A** (`host-header-audit --bucket <header>`) and iterate until ≥95% positive pass rate (unless blocked by an explicitly documented OS/libc gap).
   6. Run **Pass B** (`ctest`, `posixcc --bucket <header>`, and `bash tools/check_gates.sh`).
   7. Run `python3 tools/run_conformance.py --check-regressions`, verify `0` regressions and `0` crashes, lock gains with `--update-baseline`, refresh the dashboard, and commit atomically.
7. **Stop & Escalate Triggers:**

| Trigger Condition | Required Action |
| :--- | :--- |
| 2 consecutive failures on the same SFINAE, concept subsumption, or `constexpr` rule | Stop and escalate to Orchestrator |
| `posixcc` crashes or miscompiles a header that already passes `host-header-audit` | Log minimal reproducer in `docs/plans/stage5-compiler-gaps.md` and escalate |
| Missing C symbol, header, or syscall in `../victorios/libc/` | Stop and report the exact missing `../victorios/libc` symbol |
| Any regression or crash in `run_conformance.py --check-regressions` | Do not update baseline; diagnose or escalate immediately |

---

## 3. Dependency DAG & Master Phase Table

```mermaid
flowchart TD
    P50["Phase 5.0: Harness & __detail/"] --> P51a["Phase 5.1a: <c*> Wrappers"]
    P50 --> P51b["Phase 5.1b: type_traits, concepts, compare, version, stdfloat"]
    P51b --> P51c["Phase 5.1c: utility, tuple, initializer_list, source_location"]
    P51a --> P51d["Phase 5.1d: limits, new, exception, stdexcept, typeinfo, typeindex, system_error, stacktrace"]
    P51b --> P51d

    P51c --> P52a["Phase 5.2a: iterator"]
    P51c --> P52b["Phase 5.2b: functional"]
    P51d --> P52b
    P52a --> P52c["Phase 5.2c: memory, memory_resource, scoped_allocator"]
    P52b --> P52c
    P52a --> P52d["Phase 5.2d: algorithm, numeric"]
    P52b --> P52d
    P52c --> P52e["Phase 5.2e: ranges Core & C++20 Views"]
    P52d --> P52e
    P52e --> P52f["Phase 5.2f: ranges C++23 Views & ranges::to"]

    P51c --> P53a["Phase 5.3a: optional, expected, variant, any, bitset"]
    P52c --> P53b["Phase 5.3b: array, vector, span, mdspan"]
    P52e --> P53b
    P52c --> P53c["Phase 5.3c: deque, list, forward_list, stack, queue"]
    P52c --> P53d["Phase 5.3d: map, set, flat_map, flat_set"]
    P53b --> P53d
    P52c --> P53e["Phase 5.3e: unordered_map, unordered_set"]

    P52d --> P54a["Phase 5.4a: string, string_view"]
    P51b --> P54b["Phase 5.4b: charconv"]
    P54a --> P54c["Phase 5.4c: format, print"]
    P54b --> P54c
    P54a --> P54d["Phase 5.4d: regex"]
    P54a --> P54e["Phase 5.4e: ios, streambuf, istream, ostream, iostream, iomanip, locale"]
    P54b --> P54e
    P54e --> P54f["Phase 5.4f: fstream, sstream, spanstream, syncstream, filesystem"]

    P51b --> P55a["Phase 5.5a: bit, cmath, numbers, ratio, complex, valarray"]
    P54e --> P55a
    P55a --> P55b["Phase 5.5b: random, chrono"]
    P54c --> P55b
    P51d --> P55c["Phase 5.5c: coroutine, atomic, thread, mutex, future, execution"]
    P55b --> P55c
    P52f --> P55d["Phase 5.5d: std & std.compat Modules"]
    P53e --> P55d
    P54f --> P55d
    P55c --> P55d
```

| Phase | Scope / Headers | Depends On | Primary Test Target | Est. LOC |
| :--- | :--- | :--- | :--- | ---: |
| **5.0** | `run_conformance.py` buckets, `stdlib/__detail/*`, `stage5-compiler-gaps.md` | Stage 4 (`97dca67`) | `conformance.runner_unit` | ~500 |
| **5.1a** | `<cctype>`, `<cfenv>`, `<cinttypes>`, `<clocale>`, `<csetjmp>`, `<csignal>`, `<ctime>`, `<cuchar>`, `<cwchar>`, `<cwctype>` + existing `<c*>` audit | 5.0 | `unit.stage5_c_wrappers` | ~700 |
| **5.1b** | `<type_traits>`, `<concepts>`, `<compare>`, `<version>`, `<stdfloat>` | 5.0 | `unit.stage5_metaprog` | ~1,600 |
| **5.1c** | `<utility>`, `<initializer_list>`, `<tuple>`, `<source_location>` | 5.1b | `unit.stage5_utility_tuple` | ~1,200 |
| **5.1d** | `<limits>`, `<new>`, `<exception>`, `<stdexcept>`, `<typeinfo>`, `<typeindex>`, `<system_error>`, `<stacktrace>` | 5.1a, 5.1b | `unit.stage5_lang_support` | ~1,500 |
| **5.2a** | `<iterator>` | 5.1c | `unit.stage5_iterator` | ~1,400 |
| **5.2b** | `<functional>` | 5.1c, 5.1d | `unit.stage5_functional` | ~1,400 |
| **5.2c** | `<memory>`, `<memory_resource>`, `<scoped_allocator>` | 5.2a, 5.2b | `unit.stage5_memory` | ~2,000 |
| **5.2d** | `<algorithm>`, `<numeric>` | 5.2a, 5.2b | `unit.stage5_algorithms` | ~2,500 |
| **5.2e** | `<ranges>` (Part 1: CPOs, concepts, C++20 views) | 5.2c, 5.2d | `unit.stage5_ranges_p1` | ~2,200 |
| **5.2f** | `<ranges>` (Part 2: C++23 views, `ranges::to`, fold/shift/contains) | 5.2e | `unit.stage5_ranges_p2` | ~1,800 |
| **5.3a** | `<optional>`, `<expected>`, `<variant>`, `<any>`, `<bitset>` | 5.1c | `unit.stage5_vocab` | ~2,200 |
| **5.3b** | `<array>`, `<vector>`, `<span>`, `<mdspan>` | 5.2c, 5.2e | `unit.stage5_contiguous` | ~2,000 |
| **5.3c** | `<deque>`, `<list>`, `<forward_list>`, `<stack>`, `<queue>` | 5.2c | `unit.stage5_sequences` | ~2,000 |
| **5.3d** | `<map>`, `<set>`, `<flat_map>`, `<flat_set>` (+ `__rb_tree.hpp`) | 5.2c, 5.3b | `unit.stage5_ordered_assoc` | ~2,200 |
| **5.3e** | `<unordered_map>`, `<unordered_set>` (+ `__hash_table.hpp`) | 5.2c | `unit.stage5_unordered_assoc` | ~1,800 |
| **5.4a** | `<string>`, `<string_view>` | 5.2d | `unit.stage5_strings` | ~2,000 |
| **5.4b** | `<charconv>` | 5.1b | `unit.stage5_charconv` | ~2,000 |
| **5.4c** | `<format>`, `<print>` | 5.4a, 5.4b | `unit.stage5_format` | ~2,500 |
| **5.4d** | `<regex>` | 5.4a | `unit.stage5_regex` | ~2,500 |
| **5.4e** | `<ios>`, `<streambuf>`, `<istream>`, `<ostream>`, `<iostream>`, `<iomanip>`, `<locale>` | 5.4a, 5.4b | `unit.stage5_iostream_locale` | ~3,000 |
| **5.4f** | `<fstream>`, `<sstream>`, `<spanstream>`, `<syncstream>`, `<filesystem>` | 5.4e | `unit.stage5_streams_fs` | ~2,500 |
| **5.5a** | `<bit>`, `<cmath>`, `<numbers>`, `<ratio>`, `<complex>`, `<valarray>` | 5.1b, 5.4e | `unit.stage5_numerics` | ~2,000 |
| **5.5b** | `<random>`, `<chrono>` | 5.5a, 5.4c | `unit.stage5_random_chrono` | ~2,800 |
| **5.5c** | `<coroutine>`, `<atomic>`, `<thread>`, `<stop_token>`, `<mutex>`, `<shared_mutex>`, `<condition_variable>`, `<semaphore>`, `<latch>`, `<barrier>`, `<future>`, `<execution>` | 5.1d, 5.5b | `unit.stage5_concurrency` | ~2,800 |
| **5.5d** | `stdlib/std.cppm`, `stdlib/std.compat.cppm` | 5.2f, 5.3e, 5.4f, 5.5c | `unit.stage5_std_modules` | ~800 |

---

## 4. Micro-Phase Specifications

### Phase 5.0 — Stage 5 Harness & Internal Foundation (`stdlib/__detail/`)
* **Goal:** Wire all ~105+ Stage 5 header buckets into [run_conformance.py](../../tools/run_conformance.py), create shared internal helpers under `stdlib/__detail/` to prevent circular dependencies, and establish the `posixcc` gap log.
* **Depends On:** Stage 4 (`97dca67`).
* **Read First (Context Budget):** [tools/run_conformance.py](../../tools/run_conformance.py#L417-L520), [stdlib/cstddef](../../stdlib/cstddef), [stdlib/type_traits](../../stdlib/type_traits).
* **UML Contract:** `docs/uml/stage5-foundation.puml` (layering of `stdlib/__detail/`, `<c*>` wrappers, and C++23 headers).
* **Implementation Scope:**
  * Update `map_libcxx_header_bucket()` in [tools/run_conformance.py](../../tools/run_conformance.py) so `available_headers` maps all remaining C++23 headers (`print`, `spanstream`, `syncstream`, `stop_token`, `execution`, `stdfloat`, `typeindex`, `memory_resource`, `cctype`, `cfenv`, `cinttypes`, `clocale`, `csetjmp`, `csignal`, `cstdarg`, `ctime`, `cuchar`, `cwchar`, `cwctype`, `initializer_list`, `stdexcept`, `version`).
  * Create `stdlib/__detail/__config.hpp` (feature macros, `[[nodiscard]]`/`_LIBCPP`-free clean-room internal macros, `__POSIXCC__` guards), `stdlib/__detail/__type_traits_core.hpp` (`integral_constant`, `bool_constant`, `type_identity`, `enable_if`, `conditional`, `void_t`, `declval`, `is_same`, `remove_cvref`), `stdlib/__detail/__compressed_pair.hpp` (`[[no_unique_address]]` EBO pair), and `stdlib/__detail/__addressof.hpp`.
  * Create `docs/plans/stage5-compiler-gaps.md` with an empty table (`Gap ID | Phase | Header | Minimal Reproducer | Host Status | posixcc Error`).
* **Unit Test File:** Update [tests/conformance/test_conformance_runner.py](../../tests/conformance/test_conformance_runner.py) to test new bucket mappings; add `tests/unit/test_stage5_foundation.cpp` (`unit.stage5_foundation`).
* **Verification:** `ctest --test-dir build -R "conformance.runner_unit|unit.stage5_foundation"` and `bash tools/check_gates.sh`.
* **Exit Criteria:** `conformance.runner_unit` and `unit.stage5_foundation` pass; `0` regressions on `run_conformance.py --check-regressions`.

---

### Wave 5.1 — Language Support, Metaprogramming & `<c*>` Wrappers

#### Phase 5.1a — Complete `<c*>` Wrappers
* **Goal:** Wrap all remaining `../victorios/libc/include/*.h` headers into `namespace std` and bring existing `<c*>` wrappers to full C++23 signatures.
* **Depends On:** Phase 5.0.
* **Read First (Context Budget):** [stdlib/cstdio](../../stdlib/cstdio), [stdlib/cstdlib](../../stdlib/cstdlib), [stdlib/cstring](../../stdlib/cstring), [stdlib/cstdint](../../stdlib/cstdint), [stdlib/cstddef](../../stdlib/cstddef).
* **UML Contract:** `docs/uml/stage5-wave1-cwrappers.puml`.
* **Headers & ISO Requirements:**
  * Add: `<cctype>`, `<cfenv>`, `<cinttypes>`, `<clocale>`, `<csetjmp>`, `<csignal>`, `<ctime>`, `<cuchar>`, `<cwchar>`, `<cwctype>`.
  * Audit & complete: `<cassert>`, `<cerrno>`, `<cfloat>`, `<climits>`, `<cstdarg>`, `<cstddef>`, `<cstdint>`, `<cstdio>`, `<cstdlib>`, `<cstring>` (`std::byte` + bitwise ops, `std::nullptr_t`, `std::size_t`, `std::ptrdiff_t`, `std::max_align_t`, `std::abs` overloads, `std::strchr`/`strstr`/`memchr` const-preserving overloads per ISO §27.5).
* **Unit Test File:** `tests/unit/test_stage5_c_wrappers.cpp` (`unit.stage5_c_wrappers`).
* **Verification:** Pass A & Pass B on `--bucket cstdint`, `--bucket cstddef`, `--bucket cstdlib`, `--bucket cstring`, `--bucket cstdio`, `--bucket cassert`, `--bucket cwchar`, `--bucket ctime`.
* **Exit Criteria:** ≥95% on `host-header-audit` for all `<c*>` buckets that have matching `../victorios/libc` headers; `unit.stage5_c_wrappers` passes.

#### Phase 5.1b — Metaprogramming, Concepts, Compare & Feature Macros
* **Goal:** Complete C++23 `<type_traits>`, `<concepts>`, `<compare>`, `<version>`, and `<stdfloat>`.
* **Depends On:** Phase 5.0.
* **Read First (Context Budget):** [stdlib/type_traits](../../stdlib/type_traits), [stdlib/concepts](../../stdlib/concepts), [stdlib/compare](../../stdlib/compare), [stdlib/version](../../stdlib/version).
* **UML Contract:** `docs/uml/stage5-wave1-metaprog.puml`.
* **Headers & ISO Requirements:**
  * `<type_traits>`: Every ISO §21.3 trait and `_v`/`_t` alias (`is_scoped_enum`, `is_implicit_lifetime`, `reference_constructs_from_temporary`, `reference_converts_from_temporary`, `common_reference`, `basic_common_reference`, `invoke_result`, `is_nothrow_invocable*`, `is_layout_compatible`, `is_pointer_interconvertible_base_of`, `is_constant_evaluated`, `is_within_lifetime`, `unwrap_reference`, `unwrap_ref_decay`).
  * `<concepts>`: All ISO §18 concepts (`same_as`, `derived_from`, `convertible_to`, `common_reference_with`, `common_with`, `integral`/`signed_integral`/`unsigned_integral`/`floating_point`, `assignable_from`, `swappable`/`swappable_with`, `destructible`, `constructible_from`, `default_initializable`, `move_constructible`, `copy_constructible`, `boolean-testable`, `equality_comparable*`, `totally_ordered*`, `three_way_comparable*`, `movable`, `copyable`, `semiregular`, `regular`, `invocable`, `regular_invocable`, `predicate`, `relation`, `equivalence_relation`, `strict_weak_order`).
  * `<compare>`: `partial_ordering`, `weak_ordering`, `strong_ordering`, `compare_three_way`, `compare_three_way_result`, `common_comparison_category`, `strong_order`/`weak_order`/`partial_order`/`compare_*_order_fallback` CPOs, `is_eq`/`is_neq`/`is_lt`/`is_lteq`/`is_gt`/`is_gteq`.
  * `<version>`: All ISO §17.3.2 `__cpp_lib_*` feature-test macros matching implemented facilities.
  * `<stdfloat>`: `float16_t`, `float32_t`, `float64_t`, `float128_t`, `bfloat16_t` (guarded by compiler `__STDCPP_FLOAT*__` support).
* **Unit Test File:** `tests/unit/test_stage5_metaprog.cpp` (`unit.stage5_metaprog`).
* **Verification:** Pass A & Pass B on `--bucket type_traits`, `--bucket concepts`, `--bucket compare`, `--bucket version`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `type_traits`, `concepts`, `compare`; `unit.stage5_metaprog` passes.

#### Phase 5.1c — Core Utilities, Tuple & Source Location
* **Goal:** Complete `<utility>`, `<initializer_list>`, `<tuple>`, and `<source_location>`.
* **Depends On:** Phase 5.1b.
* **Read First (Context Budget):** [stdlib/utility](../../stdlib/utility), [stdlib/initializer_list](../../stdlib/initializer_list), [stdlib/__detail/__type_traits_core.hpp](../../stdlib/__detail/__type_traits_core.hpp).
* **UML Contract:** `docs/uml/stage5-wave1-utility-tuple.puml`.
* **Headers & ISO Requirements:**
  * `<utility>`: `swap` (array + scalar), `exchange`, `forward`, `forward_like`, `move`, `move_if_noexcept`, `as_const`, `declval`, `to_underlying`, `unreachable`, `cmp_equal`/`cmp_not_equal`/`cmp_less`/`cmp_greater`/`cmp_less_equal`/`cmp_greater_equal`, `in_range`, `integer_sequence`, `make_integer_sequence`, `index_sequence`, `pair` (all C++23 `constexpr` + proxy-reference `basic_common_reference` + piecewise construct), `piecewise_construct`, `in_place*`.
  * `<initializer_list>`: Full `constexpr` ISO §17.10 conformance.
  * `<tuple>`: `tuple` (EBO / `[[no_unique_address]]`, `constexpr`, `allocator_arg_t` constructors, C++23 `basic_common_reference` / `common_type` for tuple-like), `tuple_size`, `tuple_element`, `get`, `tie`, `make_tuple`, `forward_as_tuple`, `tuple_cat`, `apply`, `make_from_tuple`, `ignore`, `uses_allocator` hook.
  * `<source_location>`: `std::source_location::current()` over `__builtin_FILE()`, `__builtin_FUNCTION()`, `__builtin_LINE()`, `__builtin_COLUMN()`.
* **Unit Test File:** `tests/unit/test_stage5_utility_tuple.cpp` (`unit.stage5_utility_tuple`).
* **Verification:** Pass A & Pass B on `--bucket utility`, `--bucket tuple`, `--bucket source_location`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `utility`, `tuple`, `source_location`; `unit.stage5_utility_tuple` passes.

#### Phase 5.1d — Runtime Support, Exceptions, RTTI, System Error & Stacktrace
* **Goal:** Complete language runtime headers (`<limits>`, `<new>`, `<exception>`, `<stdexcept>`, `<typeinfo>`) and add `<typeindex>`, `<system_error>`, `<stacktrace>`.
* **Depends On:** Phases 5.1a, 5.1b.
* **Read First (Context Budget):** [stdlib/limits](../../stdlib/limits), [stdlib/new](../../stdlib/new), [stdlib/exception](../../stdlib/exception), [stdlib/stdexcept](../../stdlib/stdexcept), [stdlib/typeinfo](../../stdlib/typeinfo), [runtime/cxxabi_runtime.cpp](../../runtime/cxxabi_runtime.cpp).
* **UML Contract:** `docs/uml/stage5-wave1-lang-support.puml`.
* **Headers & ISO Requirements:**
  * `<limits>`: Full `numeric_limits<T>` specializations for all cv-qualified arithmetic types including `char8_t`, `char16_t`, `char32_t`, `wchar_t`, `long double`.
  * `<new>`: `nothrow_t`, `align_val_t`, `destroying_delete_t`, `hardware_destructive_interference_size`, `hardware_constructive_interference_size`, `launder`, placement/aligned/nothrow `operator new`/`delete` declarations.
  * `<exception>`: `exception`, `bad_exception`, `nested_exception`, `exception_ptr`, `make_exception_ptr`, `current_exception`, `rethrow_exception`, `throw_with_nested`, `rethrow_if_nested`, `uncaught_exceptions`, `terminate`/`set_terminate`.
  * `<stdexcept>`: All 9 standard exception classes (`logic_error`, `domain_error`, `invalid_argument`, `length_error`, `out_of_range`, `runtime_error`, `range_error`, `overflow_error`, `underflow_error`) with reference-counted or copyable `what()` storage.
  * `<typeinfo>` & `<typeindex>`: `type_info`, `bad_cast`, `bad_typeid`, `type_index` + `hash<type_index>`.
  * `<system_error>`: `errc`, `error_category`, `generic_category()`, `system_category()`, `error_code`, `error_condition`, `system_error`, `is_error_code_enum`, `is_error_condition_enum`.
  * `<stacktrace>`: `stacktrace_entry`, `basic_stacktrace`, `stacktrace`, `to_string`, `hash<stacktrace_entry>`, `hash<basic_stacktrace>` backed by `.eh_frame` / frame-pointer unwinding.
* **Unit Test File:** `tests/unit/test_stage5_lang_support.cpp` (`unit.stage5_lang_support`).
* **Verification:** Pass A & Pass B on `--bucket limits`, `--bucket new`, `--bucket exception`, `--bucket typeinfo`, `--bucket system_error`, `--bucket stacktrace`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `limits`, `new`, `exception`, `typeinfo`, `system_error`; `unit.stage5_lang_support` passes.

---

### Wave 5.2 — Iterators, Ranges, Memory & Algorithms

#### Phase 5.2a — Complete `<iterator>`
* **Goal:** Implement full C++23 `<iterator>` concepts, CPOs, traits, and adaptors.
* **Depends On:** Phase 5.1c.
* **Read First (Context Budget):** [stdlib/iterator](../../stdlib/iterator), [stdlib/concepts](../../stdlib/concepts), [stdlib/utility](../../stdlib/utility).
* **UML Contract:** `docs/uml/stage5-wave2-iterator.puml`.
* **Headers & ISO Requirements:**
  * `ranges::iter_move`, `ranges::iter_swap`, `iter_value_t`, `iter_reference_t`, `iter_const_reference_t`, `iter_difference_t`, `iter_rvalue_reference_t`, `iter_common_reference_t`.
  * Concepts: `indirectly_readable`, `indirectly_writable`, `weakly_incrementable`, `incrementable`, `input_or_output_iterator`, `sentinel_for`, `sized_sentinel_for`, `input_iterator`, `output_iterator`, `forward_iterator`, `bidirectional_iterator`, `random_access_iterator`, `contiguous_iterator`, `indirectly_unary_invocable`, `indirectly_regular_unary_invocable`, `indirect_unary_predicate`, `indirect_binary_predicate`, `indirect_equivalence_relation`, `indirect_strict_weak_order`, `indirectly_movable*`, `indirectly_copyable*`, `indirectly_swappable`, `indirectly_comparable`, `permutable`, `mergeable`, `sortable`.
  * `iterator_traits`, `incrementable_traits`, `indirectly_readable_traits`, `reverse_iterator`, `move_iterator`, `move_sentinel`, `counted_iterator`, `common_iterator`, `basic_const_iterator` / `const_iterator` / `make_const_iterator`, `back_insert_iterator`, `front_insert_iterator`, `insert_iterator`, `default_sentinel_t`, `unreachable_sentinel_t`, `advance`/`distance`/`next`/`prev`, `ranges::advance`/`distance`/`next`/`prev`, `size`/`ssize`/`empty`/`data`.
* **Unit Test File:** `tests/unit/test_stage5_iterator.cpp` (`unit.stage5_iterator`).
* **Verification:** Pass A & Pass B on `--bucket iterator`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `iterator`; `unit.stage5_iterator` passes.

#### Phase 5.2b — Complete `<functional>`
* **Goal:** Implement full C++23 `<functional>` callables, wrappers, searchers, and transparent functors.
* **Depends On:** Phases 5.1c, 5.1d.
* **Read First (Context Budget):** [stdlib/functional](../../stdlib/functional), [stdlib/tuple](../../stdlib/tuple), [stdlib/type_traits](../../stdlib/type_traits).
* **UML Contract:** `docs/uml/stage5-wave2-functional.puml`.
* **Headers & ISO Requirements:**
  * `invoke`, `invoke_r`, `reference_wrapper`, `ref`, `cref`, `unwrap_reference` integration.
  * `bind`, `bind_front`, `bind_back`, `placeholders::_1.._N`, `is_bind_expression`, `is_placeholder`, `not_fn`, `mem_fn`.
  * `bad_function_call`, `function` (small-buffer optimization + allocator-free/type-erased), `move_only_function` (C++23 cv/ref/noexcept qualifiers).
  * `identity`, arithmetic/comparison/logical/bitwise functors (including `void` transparent specializations), `ranges::equal_to`, `ranges::not_equal_to`, `ranges::less`, `ranges::less_equal`, `ranges::greater`, `ranges::greater_equal`.
  * `hash` specializations, `default_searcher`, `boyer_moore_searcher`, `boyer_moore_horspool_searcher`.
* **Unit Test File:** `tests/unit/test_stage5_functional.cpp` (`unit.stage5_functional`).
* **Verification:** Pass A & Pass B on `--bucket functional`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `functional`; `unit.stage5_functional` passes.

#### Phase 5.2c — Memory, PMR & Scoped Allocator
* **Goal:** Complete `<memory>`, add `<memory_resource>` and `<scoped_allocator>`.
* **Depends On:** Phases 5.2a, 5.2b.
* **Read First (Context Budget):** [stdlib/memory](../../stdlib/memory), [stdlib/new](../../stdlib/new), [stdlib/iterator](../../stdlib/iterator).
* **UML Contract:** `docs/uml/stage5-wave2-memory.puml`.
* **Headers & ISO Requirements:**
  * `<memory>`: `pointer_traits`, `to_address`, `allocator_traits`, `allocator` (`constexpr`, `allocate_at_least`), `uses_allocator`, `uses_allocator_construction_args`, `make_obj_using_allocator`, `uninitialized_construct_using_allocator`, `construct_at`/`destroy_at`/`destroy`/`destroy_n`, `uninitialized_*` (classic + `ranges::uninitialized_*`), `unique_ptr` (scalar + `T[]`, custom deleters, `make_unique`, `make_unique_for_overwrite`), `shared_ptr` + `weak_ptr` (atomic reference count control blocks, aliasing constructor, `allocate_shared`, `make_shared`, `enable_shared_from_this`, `owner_less`, `*_pointer_cast`, `atomic<shared_ptr<T>>` hook), `assume_aligned`, `out_ptr`, `inout_ptr`, `start_lifetime_as`.
  * `<memory_resource>`: `memory_resource`, `polymorphic_allocator`, `new_delete_resource`, `null_memory_resource`, `get_default_resource`/`set_default_resource`, `pool_options`, `synchronized_pool_resource`, `unsynchronized_pool_resource`, `monotonic_buffer_resource`.
  * `<scoped_allocator>`: `scoped_allocator_adaptor`.
* **Unit Test File:** `tests/unit/test_stage5_memory.cpp` (`unit.stage5_memory`).
* **Verification:** Pass A & Pass B on `--bucket memory`, `--bucket memory_resource`, `--bucket scoped_allocator`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `memory`, `memory_resource`, `scoped_allocator`; `unit.stage5_memory` passes.

#### Phase 5.2d — Complete `<algorithm>` & `<numeric>`
* **Goal:** Implement all C++23 classic (`constexpr`) and constrained `ranges::*` algorithms in `<algorithm>` and `<numeric>`.
* **Depends On:** Phases 5.2a, 5.2b.
* **Read First (Context Budget):** [stdlib/algorithm](../../stdlib/algorithm), [stdlib/numeric](../../stdlib/numeric), [stdlib/iterator](../../stdlib/iterator), [stdlib/functional](../../stdlib/functional).
* **UML Contract:** `docs/uml/stage5-wave2-algorithms.puml`.
* **Headers & ISO Requirements:**
  * `<algorithm>`: Non-modifying (`all_of`, `any_of`, `none_of`, `for_each`, `find*`, `adjacent_find`, `count*`, `mismatch`, `equal`, `search*`, `starts_with`, `ends_with`, `contains*`), modifying (`copy*`, `move*`, `swap_ranges`, `transform`, `replace*`, `fill*`, `generate*`, `remove*`, `unique*`, `reverse*`, `rotate*`, `sample`, `shuffle`, `shift_left`, `shift_right`), partitioning, sorting (`sort`, `stable_sort`, `partial_sort*`, `nth_element`, `is_sorted*`), binary search (`lower_bound`, `upper_bound`, `equal_range`, `binary_search`), merge/set ops, heap ops, min/max/clamp/minmax, permutation (`next_permutation`, `prev_permutation`, `is_permutation`), `lexicographical_compare*`, plus `ranges::*` return types (`in_fun_result`, `in_out_result`, `min_max_result`, etc.) and projected overloads.
  * `<numeric>`: `accumulate`, `reduce`, `transform_reduce`, `inclusive_scan`, `exclusive_scan`, `transform_inclusive_scan`, `transform_exclusive_scan`, `inner_product`, `adjacent_difference`, `partial_sum`, `iota`, `ranges::iota`, `gcd`, `lcm`, `midpoint`.
* **Unit Test File:** `tests/unit/test_stage5_algorithms.cpp` (`unit.stage5_algorithms`).
* **Verification:** Pass A & Pass B on `--bucket algorithm`, `--bucket numeric`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `algorithm`, `numeric`; `unit.stage5_algorithms` passes.

#### Phase 5.2e — `<ranges>` Core & C++20 Views
* **Goal:** Build the `<ranges>` CPO infrastructure, range concepts, adaptor closure pipeline, and all C++20 views.
* **Depends On:** Phases 5.2c, 5.2d.
* **Read First (Context Budget):** [stdlib/iterator](../../stdlib/iterator), [stdlib/memory](../../stdlib/memory), [stdlib/algorithm](../../stdlib/algorithm).
* **UML Contract:** `docs/uml/stage5-wave2-ranges-p1.puml`.
* **Headers & ISO Requirements:**
  * Range access CPOs: `ranges::begin`, `end`, `cbegin`, `cend`, `rbegin`, `rend`, `crbegin`, `crend`, `size`, `ssize`, `empty`, `data`, `cdata` (with `enable_borrowed_range` and `disable_sized_range`).
  * Range concepts: `range`, `borrowed_range`, `sized_range`, `view`, `enable_view`, `viewable_range`, `input_range`, `output_range`, `forward_range`, `bidirectional_range`, `random_access_range`, `contiguous_range`, `common_range`, `constant_range`.
  * `view_base`, `view_interface`, `dangling`, `borrowed_iterator_t`, `borrowed_subrange_t`, `range_adaptor_closure` (`operator|`).
  * C++20 views & adaptors: `subrange`, `ref_view`, `owning_view`, `empty_view`, `single_view`, `iota_view`, `basic_istream_view` (stub/hook completed in 5.4e), `filter_view`, `transform_view`, `take_view`, `take_while_view`, `drop_view`, `drop_while_view`, `join_view`, `split_view`, `lazy_split_view`, `reverse_view`, `elements_view`, `keys_view`, `values_view`, `common_view`, `views::all`, `views::counted`.
* **Unit Test File:** `tests/unit/test_stage5_ranges_p1.cpp` (`unit.stage5_ranges_p1`).
* **Verification:** Pass A & Pass B on `--bucket ranges` (C++20 tests).
* **Exit Criteria:** ≥95% on `host-header-audit` for C++20 `ranges` tests; `unit.stage5_ranges_p1` passes.

#### Phase 5.2f — `<ranges>` C++23 Views & `ranges::to`
* **Goal:** Complete C++23 range adaptors, `ranges::to`, and C++23 range algorithms (`fold_*`, `contains*`, `starts_with`, `ends_with`).
* **Depends On:** Phase 5.2e.
* **Read First (Context Budget):** `stdlib/ranges` (from 5.2e), [stdlib/algorithm](../../stdlib/algorithm).
* **UML Contract:** `docs/uml/stage5-wave2-ranges-p2.puml`.
* **Headers & ISO Requirements:**
  * C++23 views: `zip_view`, `zip_transform_view`, `adjacent_view`, `adjacent_transform_view`, `views::pairwise`, `views::pairwise_transform`, `enumerate_view`, `chunk_view`, `chunk_by_view`, `slide_view`, `stride_view`, `cartesian_product_view`, `as_rvalue_view`, `as_const_view`, `repeat_view`, `join_with_view`.
  * `ranges::to` (all container/nested-range/CTAD overloads) and `from_range_t` / `from_range` tag.
  * `<algorithm>` C++23 range-only algorithms: `ranges::fold_left`, `ranges::fold_left_first`, `ranges::fold_right`, `ranges::fold_right_last`, `ranges::fold_left_with_iter`, `ranges::fold_left_first_with_iter`, `ranges::contains`, `ranges::contains_subrange`, `ranges::starts_with`, `ranges::ends_with`, `ranges::find_last*`, `ranges::iota`.
* **Unit Test File:** `tests/unit/test_stage5_ranges_p2.cpp` (`unit.stage5_ranges_p2`).
* **Verification:** Pass A & Pass B on `--bucket ranges` and `--bucket algorithm`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `ranges`; `unit.stage5_ranges_p2` passes.

---

### Wave 5.3 — Vocabulary Types & Containers

#### Phase 5.3a — Vocabulary Types (`<optional>`, `<expected>`, `<variant>`, `<any>`, `<bitset>`)
* **Goal:** Complete `<optional>` and `<expected>`, and add `<variant>`, `<any>`, `<bitset>`.
* **Depends On:** Phase 5.1c.
* **Read First (Context Budget):** [stdlib/optional](../../stdlib/optional), [stdlib/expected](../../stdlib/expected), [stdlib/utility](../../stdlib/utility).
* **UML Contract:** `docs/uml/stage5-wave3-vocab.puml`.
* **Headers & ISO Requirements:**
  * `<optional>`: Conditional triviality of copy/move/destructor, `constexpr`, monadic `and_then`/`transform`/`or_else`, `bad_optional_access`, `hash<optional<T>>`, relational ops.
  * `<expected>`: `expected<T, E>` and `expected<void, E>`, `unexpected<E>`, `bad_expected_access<E>`, `unexpect_t`, monadic ops (`and_then`, `or_else`, `transform`, `transform_error`), strong exception guarantee on `emplace`/`operator=`.
  * `<variant>`: `variant`, `monostate`, `bad_variant_access`, `variant_size`, `variant_alternative`, `holds_alternative`, `get`, `get_if`, `visit`, `visit<R>` (multi-variant `constexpr` jump-table dispatch), conditional triviality.
  * `<any>`: `any`, `bad_any_access`, `make_any`, `any_cast` (with SBO).
  * `<bitset>`: `bitset<N>` (`constexpr` in C++23, bit ops, string/ullong conversions, `hash<bitset<N>>`).
* **Unit Test File:** `tests/unit/test_stage5_vocab.cpp` (`unit.stage5_vocab`).
* **Verification:** Pass A & Pass B on `--bucket optional`, `--bucket expected`, `--bucket variant`, `--bucket any`, `--bucket bitset`.
* **Exit Criteria:** ≥95% on `host-header-audit` for all 5 buckets; `unit.stage5_vocab` passes.

#### Phase 5.3b — Contiguous Containers & Views (`<array>`, `<vector>`, `<span>`, `<mdspan>`)
* **Goal:** Complete `<array>`, `<vector>`, `<span>`, and add `<mdspan>`.
* **Depends On:** Phases 5.2c, 5.2e.
* **Read First (Context Budget):** [stdlib/array](../../stdlib/array), [stdlib/vector](../../stdlib/vector), [stdlib/span](../../stdlib/span), [stdlib/memory](../../stdlib/memory).
* **UML Contract:** `docs/uml/stage5-wave3-contiguous.puml`.
* **Headers & ISO Requirements:**
  * `<array>`: `constexpr` ops, `to_array`, `get`, `tuple_size`/`tuple_element`, `operator<=>`, zero-size `array<T, 0>`.
  * `<vector>`: Full `constexpr` `vector<T, Alloc>` with `POCCA`/`POCMA`/`POCS`, strong exception safety, `assign_range`/`insert_range`/`append_range`/`from_range`, `erase`/`erase_if`, `vector<bool>` + `hash<vector<bool>>`.
  * `<span>`: Static & dynamic extent `span<T, Extent>`, `as_bytes`, `as_writable_bytes`, `enable_borrowed_range`, `enable_view`.
  * `<mdspan>`: `extents`, `dextents`, `layout_left`, `layout_right`, `layout_stride`, `default_accessor`, `mdspan`, `full_extent`/`submdspan` helpers.
* **Unit Test File:** `tests/unit/test_stage5_contiguous.cpp` (`unit.stage5_contiguous`).
* **Verification:** Pass A & Pass B on `--bucket array`, `--bucket vector`, `--bucket span`, `--bucket mdspan`.
* **Exit Criteria:** ≥95% on `host-header-audit` for all 4 buckets; `unit.stage5_contiguous` passes.

#### Phase 5.3c — Node & Segmented Sequences + Adaptors (`<deque>`, `<list>`, `<forward_list>`, `<stack>`, `<queue>`)
* **Goal:** Implement `<deque>`, `<list>`, `<forward_list>`, `<stack>`, and `<queue>`.
* **Depends On:** Phase 5.2c.
* **Read First (Context Budget):** [stdlib/memory](../../stdlib/memory), [stdlib/iterator](../../stdlib/iterator), [stdlib/vector](../../stdlib/vector).
* **UML Contract:** `docs/uml/stage5-wave3-sequences.puml`.
* **Headers & ISO Requirements:**
  * `<deque>`: Segmented block-map `deque<T, Alloc>`, O(1) front/back push/pop, random-access iterators, `from_range`, `erase`/`erase_if`, full allocator propagation.
  * `<list>` & `<forward_list>`: Doubly/singly linked lists with sentinel nodes, `splice`/`splice_after`, `merge`, `sort`, `reverse`, `unique`, `remove*`, `from_range`, `erase`/`erase_if`.
  * `<stack>` & `<queue>`: `stack`, `queue`, `priority_queue` with `uses_allocator`, `from_range`, `push_range`, and C++23 range constructors.
* **Unit Test File:** `tests/unit/test_stage5_sequences.cpp` (`unit.stage5_sequences`).
* **Verification:** Pass A & Pass B on `--bucket deque`, `--bucket list`, `--bucket forward_list`, `--bucket stack`, `--bucket queue`.
* **Exit Criteria:** ≥95% on `host-header-audit` for all 5 buckets; `unit.stage5_sequences` passes.

#### Phase 5.3d — Ordered Associative & Flat Containers (`<map>`, `<set>`, `<flat_map>`, `<flat_set>`)
* **Goal:** Implement clean-room red-black tree in `stdlib/__detail/__rb_tree.hpp`, `<map>`, `<set>`, `<flat_map>`, and `<flat_set>`.
* **Depends On:** Phases 5.2c, 5.3b.
* **Read First (Context Budget):** [stdlib/memory](../../stdlib/memory), [stdlib/vector](../../stdlib/vector), [stdlib/functional](../../stdlib/functional).
* **UML Contract:** `docs/uml/stage5-wave3-ordered-assoc.puml`.
* **Headers & ISO Requirements:**
  * `stdlib/__detail/__rb_tree.hpp`: Shared clean-room RB-tree backing `map`/`multimap`/`set`/`multiset` (unique + multi insertion, hint insertion, `extract`/`merge` node handles, heterogeneous `is_transparent` lookup, allocator propagation).
  * `<map>` & `<set>`: `map`, `multimap`, `set`, `multiset`, `try_emplace`, `insert_or_assign`, `contains`, `erase_if`, `from_range`.
  * `<flat_map>` & `<flat_set>`: C++23 `flat_map`, `flat_multimap`, `flat_set`, `flat_multiset` over underlying sequence containers (`sorted_unique_t` / `sorted_equivalent_t`, `extract`/`replace`, `keys()`/`values()`).
* **Unit Test File:** `tests/unit/test_stage5_ordered_assoc.cpp` (`unit.stage5_ordered_assoc`).
* **Verification:** Pass A & Pass B on `--bucket map`, `--bucket set`, `--bucket flat_map`, `--bucket flat_set`.
* **Exit Criteria:** ≥95% on `host-header-audit` for all 4 buckets; `unit.stage5_ordered_assoc` passes.

#### Phase 5.3e — Unordered Associative Containers (`<unordered_map>`, `<unordered_set>`)
* **Goal:** Implement clean-room hash table in `stdlib/__detail/__hash_table.hpp`, `<unordered_map>`, and `<unordered_set>`.
* **Depends On:** Phase 5.2c.
* **Read First (Context Budget):** [stdlib/memory](../../stdlib/memory), [stdlib/functional](../../stdlib/functional), [stdlib/__detail/__rb_tree.hpp](../../stdlib/__detail/__rb_tree.hpp) (for node handle / allocator patterns).
* **UML Contract:** `docs/uml/stage5-wave3-unordered-assoc.puml`.
* **Headers & ISO Requirements:**
  * `stdlib/__detail/__hash_table.hpp`: Separate-chaining prime-bucket hash table with max load factor, rehash/reserve, `extract`/`merge` node handles, transparent hash/eq lookup (`is_transparent`).
  * `<unordered_map>` & `<unordered_set>`: `unordered_map`, `unordered_multimap`, `unordered_set`, `unordered_multiset`, `try_emplace`, `insert_or_assign`, `contains`, `erase_if`, `from_range`, bucket interface (`bucket_count`, `bucket_size`, `bucket`).
* **Unit Test File:** `tests/unit/test_stage5_unordered_assoc.cpp` (`unit.stage5_unordered_assoc`).
* **Verification:** Pass A & Pass B on `--bucket unordered_map`, `--bucket unordered_set`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `unordered_map`, `unordered_set`; `unit.stage5_unordered_assoc` passes.

---

### Wave 5.4 — Strings, Formatting, Regex, I/O & Filesystem

#### Phase 5.4a — Strings & String Views (`<string>`, `<string_view>`)
* **Goal:** Complete `char_traits`, `basic_string` (SSO + `constexpr`), and `basic_string_view`.
* **Depends On:** Phase 5.2d.
* **Read First (Context Budget):** [stdlib/string](../../stdlib/string), [stdlib/string_view](../../stdlib/string_view), [stdlib/cstring](../../stdlib/cstring).
* **UML Contract:** `docs/uml/stage5-wave4-strings.puml`.
* **Headers & ISO Requirements:**
  * `<string_view>`: `basic_string_view<CharT, Traits>`, `string_view`, `wstring_view`, `u8string_view`, `u16string_view`, `u32string_view`, `starts_with`/`ends_with`/`contains`, `""sv` literals, `hash` specializations, `enable_borrowed_range`, `enable_view`.
  * `<string>`: `char_traits<char|wchar_t|char8_t|char16_t|char32_t>`, `basic_string` (SSO, `constexpr`, `resize_and_overwrite`, `contains`, `starts_with`, `ends_with`, `assign_range`/`append_range`/`insert_range`/`replace_with_range`), `stoi`/`stol`/`stoll`/`stoul`/`stoull`/`stof`/`stod`/`stold`, `to_string`/`to_wstring`, `erase`/`erase_if`, `""s` literals, `hash` specializations.
* **Unit Test File:** `tests/unit/test_stage5_strings.cpp` (`unit.stage5_strings`).
* **Verification:** Pass A & Pass B on `--bucket string`, `--bucket string_view`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `string`, `string_view`; `unit.stage5_strings` passes.

#### Phase 5.4b — Low-Level Conversions (`<charconv>`)
* **Goal:** Implement clean-room `to_chars` and `from_chars` for integers (bases 2–36) and IEEE-754 floating-point numbers.
* **Depends On:** Phase 5.1b.
* **Read First (Context Budget):** [stdlib/type_traits](../../stdlib/type_traits), [stdlib/limits](../../stdlib/limits), [stdlib/cstdint](../../stdlib/cstdint).
* **UML Contract:** `docs/uml/stage5-wave4-charconv.puml`.
* **Headers & ISO Requirements:**
  * `chars_format` (`scientific`, `fixed`, `hex`, `general`), `to_chars_result`, `from_chars_result`.
  * Integral `to_chars` / `from_chars` for all signed/unsigned integer types across bases 2–36 (`constexpr` in C++23).
  * Floating-point `to_chars` / `from_chars` for `float`, `double`, `long double`: shortest round-trip representation using clean-room Dragonbox/Ryu (`to_chars`) and Eisel-Lemire + big-integer fallback (`from_chars`), plus exact `fixed`/`scientific`/`hex`/precision modes.
* **Unit Test File:** `tests/unit/test_stage5_charconv.cpp` (`unit.stage5_charconv`).
* **Verification:** Pass A & Pass B on `--bucket charconv`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `charconv`; `unit.stage5_charconv` passes.

#### Phase 5.4c — Formatting & Printing (`<format>`, `<print>`)
* **Goal:** Implement C++20/23 `<format>` (compile-time format validation + range formatters) and C++23 `<print>`.
* **Depends On:** Phases 5.4a, 5.4b.
* **Read First (Context Budget):** [stdlib/string](../../stdlib/string), [stdlib/charconv](../../stdlib/charconv), [stdlib/cstdio](../../stdlib/cstdio).
* **UML Contract:** `docs/uml/stage5-wave4-format.puml`.
* **Headers & ISO Requirements:**
  * `<format>`: `basic_format_string`, `format_string`/`wformat_string`, `format_error`, `basic_format_parse_context`, `basic_format_context`, `basic_format_args`, `make_format_args`, `formatter` specializations for `bool`, `char`/`wchar_t`, integers, floats, strings, `const void*`/`nullptr_t`, `range_formatter`, tuple/pair/container formatters, `format`, `format_to`, `format_to_n`, `formatted_size`, `vformat`, `vformat_to`, Unicode grapheme cluster & display-width estimation (ISO §22.14.2.2).
  * `<print>`: `print`, `println`, `vprint_unicode`, `vprint_nonunicode` (both `FILE*` and `stdout` overloads, wired to `../victorios/libc` `FILE*`).
* **Unit Test File:** `tests/unit/test_stage5_format.cpp` (`unit.stage5_format`).
* **Verification:** Pass A & Pass B on `--bucket format`, `--bucket print`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `format`, `print`; `unit.stage5_format` passes.

#### Phase 5.4d — Regular Expressions (`<regex>`)
* **Goal:** Implement clean-room ISO §32 `<regex>` engine supporting ECMAScript, POSIX BRE/ERE, `awk`, and `grep` grammars.
* **Depends On:** Phase 5.4a.
* **Read First (Context Budget):** [stdlib/string](../../stdlib/string), [stdlib/vector](../../stdlib/vector), [stdlib/stdexcept](../../stdlib/stdexcept).
* **UML Contract:** `docs/uml/stage5-wave4-regex.puml`.
* **Headers & ISO Requirements:**
  * `regex_constants` (`syntax_option_type`, `match_flag_type`, `error_type`), `regex_error`, `regex_traits<char|wchar_t>`, `basic_regex`, `sub_match`, `match_results`, `regex_match`, `regex_search`, `regex_replace`, `regex_iterator`, `regex_token_iterator`.
  * Clean-room regex AST compiler + NFA/backtracking VM supporting capture groups, backreferences, lookahead assertions, character classes, and POSIX collation hooks.
* **Unit Test File:** `tests/unit/test_stage5_regex.cpp` (`unit.stage5_regex`).
* **Verification:** Pass A & Pass B on `--bucket regex`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `regex`; `unit.stage5_regex` passes.

#### Phase 5.4e — Core I/O & Locale (`<ios>`, `<streambuf>`, `<istream>`, `<ostream>`, `<iostream>`, `<iomanip>`, `<locale>`)
* **Goal:** Implement the virtual `<locale>` facet hierarchy and core `<iostream>` stream classes.
* **Depends On:** Phases 5.4a, 5.4b.
* **Read First (Context Budget):** [stdlib/string](../../stdlib/string), [stdlib/charconv](../../stdlib/charconv), [stdlib/cstdio](../../stdlib/cstdio), [stdlib/clocale](../../stdlib/clocale).
* **UML Contract:** `docs/uml/stage5-wave4-iostream-locale.puml`.
* **Headers & ISO Requirements:**
  * `<locale>`: `locale`, `locale::facet`, `locale::id`, `ctype`, `ctype_byname`, `codecvt`, `num_get`, `num_put`, `numpunct`, `collate`, `time_get`, `time_put`, `money_get`, `money_put`, `moneypunct`, `messages`, `wstring_convert`/`wbuffer_convert` (or C++23 surface), `isspace`/`isalpha`/etc. convenience wrappers.
  * `<ios>` & `<streambuf>`: `ios_base` (`Init`, `failure`, `fmtflags`, `iostate`, `openmode`, `seekdir`, `xalloc`/`iword`/`pword`, `register_callback`), `basic_ios`, `fpos`, `basic_streambuf`, manipulators (`boolalpha`, `hex`, `fixed`, `left`, etc.).
  * `<istream>`, `<ostream>`, `<iostream>`, `<iomanip>`: `basic_istream`, `basic_iostream`, `basic_ostream`, `cin`/`cout`/`cerr`/`clog` + `wcin`/`wcout`/`wcerr`/`wclog` (backed by `../victorios/libc` `stdin`/`stdout`/`stderr`), `<iomanip>` (`setw`, `setprecision`, `setfill`, `setbase`, `quoted`, `put_money`, `get_money`, `put_time`, `get_time`), plus `ranges::basic_istream_view` completion.
* **Unit Test File:** `tests/unit/test_stage5_iostream_locale.cpp` (`unit.stage5_iostream_locale`).
* **Verification:** Pass A & Pass B on `--bucket ios`, `--bucket streambuf`, `--bucket iostream`, `--bucket iomanip`, `--bucket locale`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `ios`, `streambuf`, `iostream`, `iomanip`, `locale`; `unit.stage5_iostream_locale` passes.

#### Phase 5.4f — File, String, Span, Sync Streams & Filesystem (`<fstream>`, `<sstream>`, `<spanstream>`, `<syncstream>`, `<filesystem>`)
* **Goal:** Implement specialized stream buffers/streams and `<filesystem>` over `../victorios/libc`.
* **Depends On:** Phase 5.4e.
* **Read First (Context Budget):** `stdlib/ios`, `stdlib/streambuf`, `stdlib/istream`, `stdlib/ostream`, [stdlib/cstdio](../../stdlib/cstdio).
* **UML Contract:** `docs/uml/stage5-wave4-streams-fs.puml`.
* **Headers & ISO Requirements:**
  * `<fstream>`: `basic_filebuf`, `basic_ifstream`, `basic_ofstream`, `basic_fstream` (using `FILE*` / POSIX fd from `../victorios/libc`).
  * `<sstream>`: `basic_stringbuf`, `basic_istringstream`, `basic_ostringstream`, `basic_stringstream` (with C++20 `view()` and move-string extraction).
  * `<spanstream>`: C++23 `basic_spanbuf`, `basic_ispanstream`, `basic_ospanstream`, `basic_spanstream`.
  * `<syncstream>`: C++20 `basic_syncbuf`, `basic_osyncstream`.
  * `<filesystem>`: `path`, `filesystem_error`, `file_status`, `space_info`, `directory_entry`, `directory_iterator`, `recursive_directory_iterator`, and free functions (`exists`, `status`, `create_directory*`, `remove*`, `rename`, `copy*`, `current_path`, `temp_directory_path`, `file_size`, `last_write_time`) over `../victorios/libc/include/dirent.h`, `sys/stat.h`, `unistd.h`.
* **Unit Test File:** `tests/unit/test_stage5_streams_fs.cpp` (`unit.stage5_streams_fs`).
* **Verification:** Pass A & Pass B on `--bucket fstream`, `--bucket sstream`, `--bucket spanstream`, `--bucket syncstream`, `--bucket filesystem`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `fstream`, `sstream`, `spanstream`, `syncstream`, `filesystem`; `unit.stage5_streams_fs` passes.

---

### Wave 5.5 — Numerics, Chrono, Concurrency & Standard Library Modules

#### Phase 5.5a — Numerics Core (`<bit>`, `<cmath>`, `<numbers>`, `<ratio>`, `<complex>`, `<valarray>`)
* **Goal:** Complete `<bit>` and `<cmath>`, and add `<numbers>`, `<ratio>`, `<complex>`, `<valarray>`.
* **Depends On:** Phases 5.1b, 5.4e.
* **Read First (Context Budget):** [stdlib/bit](../../stdlib/bit), [stdlib/cmath](../../stdlib/cmath), `stdlib/ios`.
* **UML Contract:** `docs/uml/stage5-wave5-numerics.puml`.
* **Headers & ISO Requirements:**
  * `<bit>`: `bit_cast`, `byteswap`, `has_single_bit`, `bit_ceil`, `bit_floor`, `bit_width`, `rotl`, `rotr`, `countl_zero`, `countl_one`, `countr_zero`, `countr_one`, `popcount`, `endian` (all `constexpr`).
  * `<cmath>`: All `float`/`double`/`long double`/integral overloads, `lerp`, `hypot(x, y, z)`, and ISO §28.7.5 special math functions (`assoc_laguerre`, `assoc_legendre`, `beta`, `comp_ellint_1/2/3`, `cyl_bessel_*`, `ellint_1/2/3`, `expint`, `hermite`, `laguerre`, `legendre`, `riemann_zeta`, `sph_bessel`, `sph_legendre`, `sph_neumann`).
  * `<numbers>`: All mathematical constants (`e`, `log2e`, `pi`, `inv_pi`, `sqrt2`, `phi`, etc.).
  * `<ratio>`: Compile-time rational arithmetic (`ratio`, `ratio_add`, `ratio_subtract`, `ratio_multiply`, `ratio_divide`, comparisons, SI prefixes `quecto`..`quetta`).
  * `<complex>` & `<valarray>`: Full `constexpr` `complex<T>` + `""i`/`""if`/`""il` literals + stream ops; `valarray`, `slice`, `slice_array`, `gslice`, `mask_array`, `indirect_array`.
* **Unit Test File:** `tests/unit/test_stage5_numerics.cpp` (`unit.stage5_numerics`).
* **Verification:** Pass A & Pass B on `--bucket bit`, `--bucket cmath`, `--bucket numbers`, `--bucket ratio`, `--bucket complex`, `--bucket valarray`.
* **Exit Criteria:** ≥95% on `host-header-audit` for all 6 buckets; `unit.stage5_numerics` passes.

#### Phase 5.5b — Random & Chrono (`<random>`, `<chrono>`)
* **Goal:** Implement full ISO §28.5 `<random>` and ISO §29 `<chrono>` (clocks, calendars, time zones).
* **Depends On:** Phases 5.5a, 5.4c.
* **Read First (Context Budget):** [stdlib/ratio](../../stdlib/ratio) (from 5.5a), [stdlib/ctime](../../stdlib/ctime), `stdlib/format`.
* **UML Contract:** `docs/uml/stage5-wave5-random-chrono.puml`.
* **Headers & ISO Requirements:**
  * `<random>`: `linear_congruential_engine`, `mersenne_twister_engine` (`mt19937`, `mt19937_64`), `subtract_with_carry_engine`, `discard_block_engine`, `independent_bits_engine`, `shuffle_order_engine`, `random_device`, `seed_seq`, `generate_canonical`, all standard distributions (`uniform_*`, `bernoulli_*`, `binomial_*`, `geometric_*`, `negative_binomial_*`, `poisson_*`, `exponential_*`, `gamma_*`, `weibull_*`, `extreme_value_*`, `normal_*`, `lognormal_*`, `chi_squared_*`, `cauchy_*`, `fisher_f_*`, `student_t_*`, `discrete_*`, `piecewise_constant_*`, `piecewise_linear_*`).
  * `<chrono>`: `duration`, `time_point`, `treat_as_floating_point`, `duration_values`, `system_clock`, `steady_clock`, `high_resolution_clock`, `utc_clock`, `tai_clock`, `gps_clock`, `file_clock`, `local_t`, C++20 civil calendars (`year`, `month`, `day`, `weekday*`, `year_month_day*`, `hh_mm_ss`, `is_am`/`is_pm`), `tzdb` / `time_zone` / `zoned_time` (parsing `/usr/share/zoneinfo` TZif when present + UTC fallback), `formatter` specializations + `parse`/`to_stream`/`from_stream`.
* **Unit Test File:** `tests/unit/test_stage5_random_chrono.cpp` (`unit.stage5_random_chrono`).
* **Verification:** Pass A & Pass B on `--bucket random`, `--bucket chrono`.
* **Exit Criteria:** ≥95% on `host-header-audit` for `random`, `chrono`; `unit.stage5_random_chrono` passes.

#### Phase 5.5c — Coroutines, Atomics & Concurrency
* **Goal:** Complete `<coroutine>` and implement `<atomic>`, threading, synchronization, futures, and `<execution>` over `../victorios/libc` `pthread.h` / `semaphore.h`.
* **Depends On:** Phases 5.1d, 5.5b.
* **Read First (Context Budget):** [stdlib/coroutine](../../stdlib/coroutine), [stdlib/exception](../../stdlib/exception), `../victorios/libc/include/pthread.h` (signatures only).
* **UML Contract:** `docs/uml/stage5-wave5-concurrency.puml`.
* **Headers & ISO Requirements:**
  * `<coroutine>`: Full ISO §17.12 `coroutine_traits`, `coroutine_handle`, `noop_coroutine`, `suspend_never`, `suspend_always`.
  * `<atomic>`: `memory_order`, `atomic<T>`, `atomic_ref<T>`, `atomic_flag`, `atomic_thread_fence`, `atomic_signal_fence`, `wait`/`notify_one`/`notify_all` (built on compiler `__atomic_*` intrinsics + futex/condvar wait table).
  * `<thread>` & `<stop_token>`: `thread`, `jthread`, `this_thread::yield`/`sleep_for`/`sleep_until`/`get_id`, `stop_token`, `stop_source`, `stop_callback`.
  * `<mutex>`, `<shared_mutex>`, `<condition_variable>`: `mutex`, `recursive_mutex`, `timed_mutex`, `recursive_timed_mutex`, `shared_mutex`, `shared_timed_mutex`, `lock_guard`, `unique_lock`, `scoped_lock`, `shared_lock`, `once_flag`/`call_once`, `lock`/`try_lock`, `condition_variable`, `condition_variable_any`, `notify_all_at_thread_exit`.
  * `<semaphore>`, `<latch>`, `<barrier>`: `counting_semaphore`, `binary_semaphore`, `latch`, `barrier`.
  * `<future>` & `<execution>`: `promise`, `future`, `shared_future`, `packaged_task`, `async`, `future_error`, `future_errc`, `launch`; `<execution>` (`sequenced_policy`, `parallel_policy`, `parallel_unsequenced_policy`, `unsequenced_policy`, `is_execution_policy`).
* **Unit Test File:** `tests/unit/test_stage5_concurrency.cpp` (`unit.stage5_concurrency`).
* **Verification:** Pass A & Pass B on `--bucket coroutine`, `--bucket atomic`, `--bucket thread`, `--bucket mutex`, `--bucket condition_variable`, `--bucket future`, `--bucket semaphore`, `--bucket latch`, `--bucket barrier`, `--bucket stop_token`.
* **Exit Criteria:** ≥95% on `host-header-audit` for all concurrency buckets; `unit.stage5_concurrency` passes.

#### Phase 5.5d — C++23 Standard Library Modules (`std`, `std.compat`)
* **Goal:** Author `stdlib/std.cppm` and `stdlib/std.compat.cppm` (ISO §16.4.2.3) and verify BMI compilation and `import std;` / `import std.compat;` end-to-end.
* **Depends On:** Phases 5.2f, 5.3e, 5.4f, 5.5c.
* **Read First (Context Budget):** [src/driver/CompilerDriver.cpp](../../src/driver/CompilerDriver.cpp) (BMI module resolution), [CMakeLists.txt](../../CMakeLists.txt).
* **UML Contract:** `docs/uml/stage5-wave5-modules.puml`.
* **Implementation Scope:**
  * Author `stdlib/std.cppm` (`export module std;`) exporting all standard `namespace std` entities across all C++23 headers.
  * Author `stdlib/std.compat.cppm` (`export module std.compat; export import std;`) exporting global-namespace C library symbols from `<c*>`.
  * Add CMake custom target building `std.pcm` / `std.compat.pcm` with `posixcc --emit-bmi`.
* **Unit Test File:** `tests/unit/test_stage5_std_modules.cpp` (`unit.stage5_std_modules`).
* **Verification:** `ctest --test-dir build -R unit.stage5_std_modules`, `bash tools/check_gates.sh`, and `python3 tools/run_conformance.py --check-regressions`.
* **Exit Criteria:** `import std;` and `import std.compat;` compile and execute cleanly on `posixcc` and `clang++`; Stage 5 exits with `0` regressions, `0` crashes, and ≥95% `libcxx-stdlib[host-header-audit]`.
