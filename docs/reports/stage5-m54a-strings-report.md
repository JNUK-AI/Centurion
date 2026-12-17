# Stage 5 Milestone 5.4a Engineering Report — `<string>` + `<string_view>`

- **Scope:** Phase 5.4a (Wave 5.4a) of [stage5-stdlib-implementation-plan.md](../plans/stage5-stdlib-implementation-plan.md) — complete sovereign `<string>` (`basic_string` with SSO + constexpr, conversions, literals) and `<string_view>` (`basic_string_view`, `char_traits`, hash), plus the `<stdexcept>` include-cycle break; depends on 5.2d (done). Unblocks the whole 5.4 chain.
- **Status:** Complete. `<string>`, `<string_view>`, `<stdexcept>`, and `<memory>` parse under posixcc; `tests/unit/test_stage5_strings.cpp` passes under host clang++ 22 and g++ 16 with `-std=c++23 -Wall -Wextra -Wpedantic -Werror -nostdinc++ -isystem stdlib`; 0 conformance regressions after baseline update; 907 → 954 passing.

---

## 1. Delivered Scope

| Component | Contents |
| :--- | :--- |
| `stdlib/__detail/__char_traits.hpp` (new) | `char_traits<CharT>` primary (posixcc-safe signatures) plus the five full specializations (`char`, `wchar_t`, `char8_t`, `char16_t`, `char32_t`) with all `static constexpr` members; full specs host-only (G5-044) |
| `stdlib/__detail/__string_fwd.hpp` (new) | forward declarations of `basic_string`/`char_traits`/`allocator` with macro guards (G5-047) and the `__string_c_str` template helper; breaks the `<string>` ↔ `<stdexcept>` include cycle |
| `<string_view>` | rewritten as `basic_string_view<CharT, Traits>`: full constructor/iterator/find-family/`starts_with`/`ends_with`/`contains`/`compare` API, `npos` constraints (`CharT` must match traits, non-array, trivial, standard-layout), aliases + `""sv` literals + `hash` full specializations host-only (G5-042…G5-044) |
| `<string>` | rewritten as `basic_string<CharT, Traits, Alloc>` with SSO (`sso_[sso_cap_ + 1]` brace NSDMI, G5-045), all buffer writes through `std::construct_at` for constexpr, full ctor/assign/append/insert/erase/replace/`*_range`/`resize_and_overwrite`/`substr`/find family, C++23 `contains`/`starts_with`/`ends_with`, `operator+`/`swap`/`erase`/`erase_if`, `stoi`/`stol`/`stoll`/`stoul`/`stoull`/`stof`/`stod`/`stold`, `to_string`/`to_wstring`, `""s` literals + `hash<string>` host-only |
| `<stdexcept>` | includes `__string_fwd.hpp` instead of `<string>`; all nine `const string&` constructors call `__string_c_str(what_arg)` and are host-only (G5-044) |
| `<memory>` | `allocator_traits::allocate`/`deallocate` made `constexpr`; added `__SOVEREIGN_MEMORY_HPP` guard macro |
| `<ranges>` | added `#include <string_view>` plus host-only `enable_borrowed_range`/`enable_view` specializations for `basic_string_view` |
| Tests | `tests/unit/test_stage5_strings.cpp` registered as `unit.stage5_strings` in `CMakeLists.txt`; passes clang++ 22 + g++ 16 |
| UML | `docs/uml/stage5-wave4-strings.puml` |

## 2. posixcc Workarounds (gaps G5-042 … G5-048)

Logged in [stage5-compiler-gaps.md](../plans/stage5-compiler-gaps.md). `<string>`, `<string_view>`, `<stdexcept>`, and `<memory>` **parse cleanly** under posixcc (template classes only; aliases host-only). Workarounds: UDLs unsupported so `""s`/`""sv` are host-only (G5-042); dependent template-id as default template argument rejected, so defaults exist only on the host path (G5-043); `char_traits<char>` as a template argument mis-instantiates under posixcc, so full specializations, aliases, and `<stdexcept>` string constructors are host-only (G5-044); array value-init in ctor init lists replaced by brace NSDMI (G5-045); `constexpr` forward declarations rejected (G5-046); template re-declaration after definition guarded by include-guard macros (G5-047). `<ranges>` segfaults posixcc (rc=139) even with the fully committed pre-5.4a tree — a pre-existing front-end crash, not a 5.4a regression; `<system_error>`/`<stacktrace>` do not parse under posixcc because they use the host-only `string` alias (G5-048).

## 3. Conformance Results

`python3 tools/run_conformance.py --libcxx-mode both --jobs 8 --check-regressions` then `--update-baseline`:

| Suite | Passed | Positive | Negative | XFAIL | Regressions |
| :--- | :--- | :--- | :--- | :--- | :--- |
| clang-cxx | 202/872 (23.17%) | 90/242 | 112/630 | 670 | 0 |
| gcc-cpp23 | 64/223 (28.70%) | 41/142 | 23/81 | 159 | 0 |
| libcxx-stdlib[host-header-audit] | 568/2377 (23.90%) | 441/2211 | 127/166 | 1809 | 0 |
| libcxx-stdlib[posixcc] | 120/2377 (5.05%) | 33/2211 | 87/166 | 2257 | 0 |
| **Total** | **954/5849 (16.31%)** | 605/4806 (12.59%) | 349/1043 (33.46%) | 4895 | **0** |

Bucket audits (`--bucket`): string 57/646 (0 reg), string_view 34/186 (0 reg). Four initial regressions were all libc++ negative tests that now correctly reject misuse — `basic.string/traits_mismatch.verify.cpp`, `string.view/traits_mismatch.compile.fail.cpp`, `string.view/char.bad.verify.cpp`, and `string.view/string.view.hash/char_type.hash.verify.cpp` — fixed by adding the standard `static_assert` constraints on `CharT`/`Traits` in `basic_string`/`basic_string_view` and by keying the `hash` specializations on the five concrete `char_traits` types instead of a generic `Traits` spec; all four now fail to compile with the expected diagnostics, and the full run shows 0 regressions.

## 4. Gates

- `bash tools/check_gates.sh`: formatting, no-`using-namespace`, DAG, clang++/g++ builds all pass; ctest shows exactly the 5 known pre-existing failures (`unit.sema_consteval`, `unit.phase3_selfhost_hosted`, `unit.phase5_stdlib`, `unit.victorios_libc_link`, `differential.clang_gcc_oracle`).
- Doxygen (`doxygen Doxyfile`): clean, no warnings on touched files. STE100 lint: 0 violations (3261 descriptions, 33 diagnostics).
- Host unit tests: `test_stage5_strings` and all prior stage-5 tests pass on clang++ 22 and g++ 16.
- posixcc parse-only: `<string>`, `<string_view>`, `<stdexcept>`, `<memory>` OK; `<ranges>` pre-existing segfault (G5-048); `<system_error>`/`<stacktrace>` host-only alias gap (G5-044).
