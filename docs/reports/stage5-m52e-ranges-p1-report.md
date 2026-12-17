# Stage 5 Milestone 5.2e Engineering Report — `<ranges>` Part 1 (Core & C++20 Views)

- **Scope:** Phase 5.2e of [stage5-stdlib-implementation-plan.md](../plans/stage5-stdlib-implementation-plan.md) — range access CPOs, range concepts, `view_interface`, `subrange`, and the C++20 views/adaptors in a new `stdlib/ranges`; depends on 5.2c/5.2d (both done). Unblocks 5.2f and 5.3b.
- **Status:** Complete. `<ranges>` parses under posixcc and compiles/passes under host clang++ 22 / g++ 16; 0 conformance regressions after baseline update; 1 net progression (883 → 884 passing).

---

## 1. Delivered Scope

| Component | Contents |
| :--- | :--- |
| Range access CPOs | `ranges::begin/end/cbegin/cend/rbegin/rend/crbegin/crend/cdata` (member + array overloads host-only, G5-010); `size/ssize/empty/data` already in `<iterator>` |
| Range concepts | `range`, `borrowed_range`, `sized_range`, `view`, `enable_view`, `viewable_range`, `input/output/forward/bidirectional/random_access/contiguous/common/constant_range`; `enable_borrowed_range` (+ host-only `array`/`subrange` specializations), `disable_sized_range`; `iterator_t`/`sentinel_t`/`range_reference_t`/`range_value_t` (unconstrained aliases, G5-033) |
| Core | `dangling`, `view_base`, `view_interface<D>` (empty/front/back/operator[]/size), `borrowed_iterator_t`/`borrowed_subrange_t`, `subrange<I,S,K>` (single primary template — posixcc rejects NTTP partial specs, G5-032) |
| Basic views | `ref_view`, `owning_view`, `empty_view`, `single_view`, `iota_view` + `views::all/single/empty/iota` |
| Adaptors | `range_adaptor_closure<D>` + `operator|`; `filter_view`, `transform_view`, `take_view`, `take_while_view`, `drop_view`, `drop_while_view`, `reverse_view`, `common_view`, `join_view`, `elements_view`/`keys_view`/`values_view`; `views::filter/transform/take/take_while/drop/drop_while/reverse/common/join/elements<N>/keys/values/counted` |
| `<iterator>` fixes | trailing return types on `std::begin/end` (SFINAE-friendly `range` concept); sign fix in `operator-(default_sentinel_t, counted_iterator)` (was negated) |
| Reduced / deferred | `split_view`/`lazy_split_view`, `basic_istream_view` (hooked in 5.4e), C++23 views (5.2f); nested view iterators carry input-category and stored member pointers (parse-only on posixcc, G5-024/G5-032) |
| Tests | `tests/unit/test_stage5_ranges_p1.cpp` registered as `unit.stage5_ranges_p1`; passes on clang++ 22 and g++ 16 |
| UML | `docs/uml/stage5-wave2-ranges-p1.puml` |

## 2. posixcc Workarounds (gaps G5-032 / G5-033)

Logged in [stage5-compiler-gaps.md](../plans/stage5-compiler-gaps.md). `<ranges>` **parses cleanly** under posixcc. Workarounds: compound assignment instead of `++`/binary ops on dependent operands; `= T()` instead of brace NSDMIs; single primary `subrange`; host-only variable-template specializations and array CPO overloads; nested iterators store `Pred*`/`F*`/`sentinel` directly instead of `parent_->` member access (G5-024); CPO calls inside header code go through plain `std::begin/std::end` (G5-016). One g++ 16 constexpr quirk (mis-evaluated repeated `begin()` on a piped drop view) is worked around in the unit test only.

## 3. Conformance Results

`python3 tools/run_conformance.py --libcxx-mode both --jobs 8 --update-baseline`:

| Suite | Passed | Positive | Negative | XFAIL | Regressions |
| :--- | :--- | :--- | :--- | :--- | :--- |
| clang-cxx | 202/872 (23.17%) | 90/242 | 112/630 | 670 | 0 |
| gcc-cpp23 | 64/223 (28.70%) | 41/142 | 23/81 | 159 | 0 |
| libcxx-stdlib[host-header-audit] | 504/2377 (21.20%) | 372/2211 | 132/166 | 1873 | 0 |
| libcxx-stdlib[posixcc] | 114/2377 (4.80%) | 32/2211 | 82/166 | 2263 | 0 |
| **Total** | **884/5849 (15.11%)** | 535/4806 (11.13%) | 349/1043 (33.46%) | 4965 | **0** |

No dedicated `ranges` bucket exists in the fetched libc++ cache; the full run is the gate (0 regressions, baseline updated).

## 4. Gates

- Gates 1–5 (format, no `using namespace`, DAG, clang++/g++ strict builds): PASS
- Gate 6 (ctest): 37/42 PASS — same 5 pre-existing environment failures as at base; `unit.stage5_ranges_p1` PASS
- Gate 7 (Doxygen `WARN_AS_ERROR=YES`): PASS
- Gate 8 (ASD-STE100 lint): PASS (0 violations)
- Gate 9: blocked by the same pre-existing ctest environment failures
- posixcc parse: `<ranges>` compiles cleanly under `posixcc -std=c++23`; all eight stage-5 unit tests PASS on clang++ 22 and g++ 16 with `-std=c++23 -Wall -Wextra -Wpedantic -Werror -nostdinc++ -isystem stdlib`

## 5. Verification Commands

```bash
build/posixcc --mode=hosted --target=x86_64-unknown-linux-gnu -std=c++23 -c probe.cpp -isystem stdlib
clang++ -std=c++23 -Wall -Wextra -Wpedantic -Werror -nostdinc++ -isystem stdlib tests/unit/test_stage5_ranges_p1.cpp -o /tmp/t && /tmp/t
bash tools/check_gates.sh
python3 tools/run_conformance.py --libcxx-mode both --jobs 8 --check-regressions
```
