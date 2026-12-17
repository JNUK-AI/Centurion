# Stage 5 Milestone 5.3a Engineering Report — Vocabulary Types (`<optional>`, `<expected>`, `<variant>`, `<any>`, `<bitset>`)

- **Scope:** Phase 5.3a (Wave 5.3a) of [stage5-stdlib-implementation-plan.md](../plans/stage5-stdlib-implementation-plan.md) — complete sovereign `<optional>` and `<expected>`, and add `<variant>`, `<any>`, `<bitset>`; depends on 5.1c (done).
- **Status:** Complete. All five headers parse under posixcc; `tests/unit/test_stage5_vocab.cpp` passes under host clang++ 22 and g++ 16 with `-std=c++23 -Wall -Wextra -Wpedantic -Werror -nostdinc++ -isystem stdlib`; 0 conformance regressions after baseline update; 954 → 979 passing.

---

## 1. Delivered Scope

| Component | Contents |
| :--- | :--- |
| `<optional>` | rewritten as `optional<T>` over a conditional-triviality storage base (`__detail::optional_base<T, is_trivially_destructible_v<T>>` + `optional_union<T, Trivial>`): union storage with `construct_at`/`destroy_at`, constexpr throughout, full ctor/assign/`emplace`/`swap`, C++23 monadic `and_then`/`transform`/`or_else`, comparisons (+`<=>` host-only), `bad_optional_access`, `make_optional`, `hash<optional<T>>` (host-only) |
| `<expected>` | rewritten as `expected<T, E>` + `expected<void, E>` specialization over a named-union storage: `unexpected<E>`, `unexpect_t`/`unexpect`, `bad_expected_access<E>` deriving from a new `bad_expected_access<void>` base, full ctor/assign/`emplace`/`swap`, monadic `and_then`/`or_else`/`transform`/`transform_error`, `operator==` with expected and unexpected |
| `<variant>` (new) | `variant<Types...>` over a recursive union (`__detail::var_storage`) with per-level constexpr union activation (`activate`/`deactivate`), `index`/`valueless_by_exception`/`emplace`/`swap`/`==` (+`<=>` host-only), `monostate`, `bad_variant_access`, `variant_size`/`variant_alternative`, `holds_alternative`, `get`/`get_if`, single- and multi-variant `visit` (constexpr if-chain dispatch; multi-variant accumulates bound args in a tuple), free `swap`, `hash<variant>` (host-only) |
| `<any>` (new) | `any` with SBO (`3 * sizeof(void*)` buffer + heap fallback) and type erasure via a virtual ops table (`__detail::any_ops_base`/`any_ops<T>`), `bad_any_cast`, `make_any`, all `any_cast` overloads, `type()`/`has_value`/`reset`/`emplace`/`swap` |
| `<bitset>` (new) | `constexpr bitset<N>` over `unsigned long long` words: all ctors (ull, char ptr, basic_string), `reference` proxy, `set`/`reset`/`flip`/`test`/`count`/`all`/`any`/`none`/`size`, `to_string`/`to_ulong`/`to_ullong`, `&=`/`|=`/`^=`/`~`/`<<`/`>>` (+assign forms), `==`, free `&`/`|`/`^`, `hash<bitset<N>>` (host-only) |
| Tests | `tests/unit/test_stage5_vocab.cpp` registered as `unit.stage5_vocab` in `CMakeLists.txt`; passes clang++ 22 + g++ 16 |
| UML | `docs/uml/stage5-wave3-vocab.puml` |

## 2. posixcc Workarounds (gaps G5-049 … G5-054)

Logged in [stage5-compiler-gaps.md](../plans/stage5-compiler-gaps.md). All five headers **parse cleanly** under posixcc. Workarounds: `<any>` uses a virtual ops table because posixcc cannot take the address of a free function (G5-049); `return typeid(void)` is bound to a local because posixcc's HIR verifier rejects the direct return (G5-050); brace NSDMI on array members, functional init of dependent union/base members in template ctor init lists, class template parameters inside member templates, and qualified-bound array arguments are avoided (G5-051); variant constexpr construction activates the union chain level by level (G5-052); posixcc cannot constant-evaluate `is_base_of_v` on the new `bad_expected_access<void>` hierarchy, so libc++ `expected.bad/base.compile.pass.cpp` is accepted into the posixcc baseline (G5-053); parenthesized dependent `requires (...)` clauses use the bare `requires ...` form (G5-054).

## 3. Conformance Results

`python3 tools/run_conformance.py --libcxx-mode both --jobs 8 --check-regressions` then `--update-baseline`:

| Suite | Passed | Positive | Negative | XFAIL | Regressions |
| :--- | :--- | :--- | :--- | :--- | :--- |
| clang-cxx | 202/872 (23.17%) | 90/242 | 112/630 | 670 | 0 |
| gcc-cpp23 | 64/223 (28.70%) | 41/142 | 23/81 | 159 | 0 |
| libcxx-stdlib[host-header-audit] | 594/2377 (24.99%) | 466/2211 | 128/166 | 1783 | 0 |
| libcxx-stdlib[posixcc] | 119/2377 (5.01%) | 32/2211 | 87/166 | 2258 | 0 |
| **Total** | **979/5849 (16.74%)** | 629/4806 (13.09%) | 350/1043 (33.56%) | 4870 | **0** |

Bucket audits (`--bucket`): optional 35/172 (0 reg), expected 15/174 (0 reg); no variant/any/bitset buckets exist in the fetched libc++ cache. Three regressions seen mid-phase were fixed properly: `gh_101960_internal_ctor` (constrained the in-place ctor with `requires is_constructible_v<T, Args...>`), `dtor.pass` (conditional trivial destructibility via the storage base), and `expected.bad/base.compile.pass` (added the `bad_expected_access<void>` base; the posixcc remainder is the G5-053 constexpr-eval gap, accepted into the baseline).

## 4. Gates

- `bash tools/check_gates.sh`: formatting, no-`using-namespace`, DAG, clang++/g++ builds all pass; ctest shows exactly the 5 known pre-existing failures (`unit.sema_consteval`, `unit.phase3_selfhost_hosted`, `unit.phase5_stdlib`, `unit.victorios_libc_link`, `differential.clang_gcc_oracle`); `unit.stage5_vocab` passes.
- Doxygen (`doxygen Doxyfile`): clean, no warnings on touched files. STE100 lint: 0 violations.
- Host unit tests: `test_stage5_vocab` and all prior stage-5 tests pass on clang++ 22 and g++ 16.
- posixcc parse-only: `<optional>`, `<expected>`, `<variant>`, `<any>`, `<bitset>` all OK.
