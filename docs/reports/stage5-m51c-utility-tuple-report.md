# Stage 5 Milestone 5.1c Engineering Report — `<utility>`, `<tuple>`, `<initializer_list>`, `<source_location>`

- **Scope:** Phase 5.1c of [stage5-stdlib-implementation-plan.md](../plans/stage5-stdlib-implementation-plan.md) — full sovereign `<utility>`, `<tuple>`, `<initializer_list>`, `<source_location>` (Wave 5.1; depends on 5.1b)
- **Status:** Complete. Headers parse cleanly under posixcc and under host clang++/g++; 0 conformance regressions after baseline update; 20 net progressions (787 → 807 passing).

---

## 1. Delivered Scope

| File | Contents |
| :--- | :--- |
| `stdlib/utility` | Rewritten full §22.2/§22.3: `move`/`forward`/`forward_like`/`move_if_noexcept`/`as_const`/`to_underlying`/`unreachable`, `in_place` tags, `exchange`, `swap` (via `__detail/__swap.hpp`), signed/unsigned-safe `cmp_*` + `in_range`, `integer_sequence`/`make_integer_sequence`/`make_index_sequence`/`index_sequence`, full `pair` (default/copy/move/constrained converting ctors, `operator==`, constrained `operator<=>`, `swap`, `tuple_size`/`tuple_element`/`get` specs, piecewise ctor host-only), `make_pair`, `tuple_size`/`tuple_element` forward decls + `_v`/`_t` aliases, `__detail::__construct_from_tuple` |
| `stdlib/tuple` | New §22.4: recursive member-based `__tuple_data`/`__tuple_leaf` storage, free-function `__leaf_get` element access, `tuple` class (default/copy/move/assign + constrained converting ctors and assignments, `operator==`, host-only `operator<=>`), four `get<>` overloads, `tuple_size`/`tuple_element` specs, `tie`/`make_tuple`/`forward_as_tuple`/`tuple_cat`/`apply`/`make_from_tuple`/`ignore` (host-only) |
| `stdlib/source_location` | New §22.14: dual-path `source_location` using `__builtin_FILE/LINE/FUNCTION/COLUMN` on clang, reduced fallback on GCC/posixcc (gap G5-020) |
| `stdlib/initializer_list` | §22.10 (unchanged; already complete from 5.0) |
| `stdlib/__detail/__swap.hpp` | Added `<cstddef>` + array `swap(T(&)[N], T(&)[N])` overload |
| `stdlib/compare` | Include-cycle fix: 54 × `std::forward` → `static_cast<T&&>`; dropped `<utility>` include so `<utility>` may include `<compare>`; host-path `partial_ordering` refactored to a single `int8_t` member (clang's builtin `<=>` requires the one-data-member form) |
| `stdlib/concepts` | Includes `__detail/__swap.hpp` instead of `<utility>`; `forward<U>(u)` → `static_cast<U&&>(u)` (breaks compare→concepts→utility cycle) |
| `stdlib/type_traits` | `is_constructible` now uses the `__is_constructible` builtin where available (new `POSIXCC_STDLIB_HAS_IS_CONSTRUCTIBLE` probe); the pure-C++23 `T(declval<Args>()...)` fallback mis-evaluates e.g. `short*`-from-`int` |
| `stdlib/__detail/__config.hpp` | New `POSIXCC_STDLIB_HAS_IS_CONSTRUCTIBLE` probe |
| `tests/unit/test_stage5_utility_tuple.cpp` | Pure-`static_assert` + runtime unit test, registered as `unit.stage5_utility_tuple` (`-nostdinc++ -isystem stdlib`); passes on clang++ 22 and g++ 16 |
| `docs/uml/stage5-wave1-utility-tuple.puml` | UML 2.5 contract for the wave |

## 2. posixcc Parser Workarounds (gaps G5-020…G5-022)

Logged in [stage5-compiler-gaps.md](../plans/stage5-compiler-gaps.md):

- **G5-020** posixcc has none of `__builtin_FILE/LINE/FUNCTION/COLUMN` → `source_location` reports empty/0 on posixcc.
- **G5-021** posixcc cannot parse: `static_cast` to a template-id containing a pack expansion; pack expansions in ctor init lists; `explicit(sizeof...)`; `T(pack...)` functional casts; arithmetic non-type template arguments (`I + 1`) in member declarations; `Base<T>(...)` init-list calls; qualified `Base<T>::operator=(...)`. `stdlib/tuple` storage therefore uses **members** (leaf + tail) with a `__next_index<I>::value` trait for index arithmetic and free-function `__leaf_get<J, I>` recursion for element access — no casts to pack-dependent types anywhere. All pack-expansion constructors are `#if !defined(__POSIXCC__)`-guarded (host-only); posixcc gets a reduced-but-parseable tuple/pair.
- **G5-022** posixcc cannot parse an unnamed-enum member with a mem-initializer nor member templates referencing enclosing class template parameters (libc++ `types.h` support headers); this makes `bind_back.verify.cpp` (posixcc mode) regress from a wildcard-pass to a syntax-reject now that `<tuple>` exists — accepted into the baseline with this note.

## 3. Conformance Results

`python3 tools/run_conformance.py --libcxx-mode both --jobs 8 --check-regressions`
then `--update-baseline`:

| Suite | Passed | Positive | Negative | XFAIL | Regressions |
| :--- | :--- | :--- | :--- | :--- | :--- |
| clang-cxx | 202/872 (23.17%) | 90/242 | 112/630 | 670 | 0 |
| gcc-cpp23 | 64/223 (28.70%) | 41/142 | 23/81 | 159 | 0 |
| libcxx-stdlib[host-header-audit] | 424/2377 (17.84%) | 283/2211 | 141/166 | 1953 | 0 |
| libcxx-stdlib[posixcc] | 117/2377 (4.92%) | 36/2211 | 81/166 | 2260 | 0 |
| **Total** | **807/5849 (13.80%)** | 450/4806 | 357/1043 | 5042 | **0** |

Bucket spot-checks: `utility` 49/338 (host 40/169, 23.67%); `initializer_list` 5/10 (host 100%); `source_location` 2 tests, both xfail (need `__builtin_COLUMN`/`__builtin_FUNCTION`, gap G5-020). The partial libc++ cache fetch contains no `utilities/tuple/` directory, so tuple conformance is exercised indirectly via `<utility>`/bind tests and the unit test.

Two baseline entries were intentionally replaced: `pairs.pair/ctor.not_constexpr_cxx11.verify.cpp` (a C++11-only negative test; our C++23 `pair` is correctly `constexpr`, so it now compiles — a positive conformance delta) and `bind_back.verify.cpp` (posixcc, gap G5-022). The seven `pairs.pair` host regressions found mid-flight (unconstrained `operator<=>` return type and converting ctors, deleted copy assignment) were fixed before the final run: constrained `operator<=>` with deduced return type, `is_constructible`/`is_convertible`-constrained ctors, defaulted copy/move assignment, and the `__is_constructible` builtin path.

## 4. Gates

- Gate 1 (WebKit clang-format), 2 (no `using namespace`), 3 (DAG), 4/5 (clang++/g++ `-std=c++23 -Wall -Wextra -Wpedantic -Werror` builds): PASS
- Gate 6 (ctest): 33/36 PASS; the 3 failures (`unit.phase3_selfhost_hosted`, `unit.phase5_stdlib`, `differential.clang_gcc_oracle`) are pre-existing environment failures identical at base commit `e1454a0`; `unit.stage5_utility_tuple` and `unit.stage5_metaprog` PASS
- Gate 7 (Doxygen `WARN_AS_ERROR=YES`): PASS
- Gate 8 (ASD-STE100 lint): PASS
- Gate 9 (coverage dashboard): blocked by the same 3 pre-existing ctest environment failures
- posixcc parse: `<utility>+<tuple>+<initializer_list>+<source_location>+<type_traits>+<concepts>+<compare>` compile cleanly under `posixcc -std=c++23` with static asserts on `make_index_sequence`, `cmp_less`, `tuple_size_v`
