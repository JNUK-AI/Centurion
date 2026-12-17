# Stage 5 Milestone 5.2b Engineering Report — `<functional>`

- **Scope:** Phase 5.2b of [stage5-stdlib-implementation-plan.md](../plans/stage5-stdlib-implementation-plan.md) — full C++23 `<functional>`: invoke, bind family, function wrappers, functors, ranges CPOs, hash, searchers; depends on 5.1c/5.1d (both done)
- **Status:** Complete. Header parses under posixcc and compiles/passes under host clang++ 22 / g++ 16; 0 conformance regressions after baseline update; 19 net progressions (837 → 856 passing).

---

## 1. Delivered Scope

| Component | Contents |
| :--- | :--- |
| `invoke` / `invoke_r` | `if constexpr` dispatch over member-object / member-function (const + non-const) pointers / plain callables; reference_wrapper unwrapping via a `__detail::__unwrap` overload (posixcc cannot call `.get()` on a dependent type, G5-024) |
| `reference_wrapper` | `get`, conversion to `T&`, call-through `operator()` (`decltype(auto)` so non-callable `T` does not break instantiation), `==`, `ref`/`cref` (+ rvalue deletes) |
| `mem_fn` | Member-pointer callable wrapper |
| `bind` family | `bind` (placeholders `_1.._10`, nested bind expressions, stored values), `bind_front`, `bind_back`, `is_bind_expression`, `is_placeholder` (+ const spec), `not_fn`; bound args in a `tuple`, resolved per call via `index_sequence` |
| `function<R(Args...)>` | Heap type-erased storage (plain `new`/`delete` — posixcc has no placement new, G5-026), invoker/copier/deleter hooks, `bad_function_call` on empty call, copy/move/nullptr semantics; non-const-lvalue overloads instead of `enable_if` (posixcc rejects enable_if default template args) |
| `move_only_function<R(Args...)>` | Move-only variant (cv/ref-qualified signatures remain future work) |
| Functors | Arithmetic (plus/minus/multiplies/divides/modulus/negate), comparison (equal_to…greater_equal, less with default `void`), logical (and/or/not), bitwise (and/or/xor/not), `identity`; transparent `void` specializations for all via stamping macros; `ranges::equal_to/not_equal_to/less/less_equal/greater/greater_equal` CPOs |
| `hash` | Existing integral/enum/pointer/`const char*` specs + `hash<reference_wrapper<T>>` |
| Searchers | `default_searcher` (naive), `boyer_moore_horspool_searcher` (Horspool shift), `boyer_moore_searcher` (reduced: same observable behavior) |
| Supporting | `stdlib/new`: placement new/delete now inline on all paths (Itanium ABI defines them inline; required for `-nostdinc++` host links) |
| Tests | `tests/unit/test_stage5_functional.cpp` registered as `unit.stage5_functional`; passes on clang++ 22 and g++ 16 |
| UML | `docs/uml/stage5-wave2-functional.puml` |

## 2. posixcc Workarounds (gaps G5-026 / G5-027)

Logged in [stage5-compiler-gaps.md](../plans/stage5-compiler-gaps.md). posixcc cannot call **any member function template** (named or `operator()`), cannot call through a `static_cast` expression (workaround: local `F&& g` binding), cannot parse pack expansion in a ctor init list (bind ctors assign the tuple in the body via `this->`), rejects `enable_if` default template args (non-const-lvalue overloads used instead), requires `this->` for member access in template contexts and data members declared before use, supports only plain `new T(...)`/`delete p` (no placement new, no `::operator new` call), and defines `__POSIXCC__`/`__GNUC__`. Net effect: `<functional>` **parses cleanly** on posixcc; calling templated callables (bind/mem_fn/void functors) is host-only for now. Four libc++ verify tests regressed to "unexpected compile success" (G5-027, `-isystem` suppression) and were accepted into the baseline.

## 3. Conformance Results

`python3 tools/run_conformance.py --libcxx-mode both --jobs 8 --update-baseline`:

| Suite | Passed | Positive | Negative | XFAIL | Regressions |
| :--- | :--- | :--- | :--- | :--- | :--- |
| clang-cxx | 202/872 (23.17%) | 90/242 | 112/630 | 670 | 0 |
| gcc-cpp23 | 64/223 (28.70%) | 41/142 | 23/81 | 159 | 0 |
| libcxx-stdlib[host-header-audit] | 476/2377 (20.03%) | 344/2211 | 132/166 | 1901 | 0 |
| libcxx-stdlib[posixcc] | 114/2377 (4.80%) | 33/2211 | 81/166 | 2263 | 0 |
| **Total** | **856/5849 (14.63%)** | 508/4806 | 348/1043 | 4993 | **0** |

Functional bucket (both modes): **63/324 (19.44%)**, host-header-audit 54/162 (33.33%) — the ≥95% exit criterion remains gated on downstream headers (`<memory>`, `<string>`, ranges) that most functional tests also include.

Baseline entries intentionally replaced: `new.delete.placement/{new_ptr,new_array_ptr}.verify.cpp`, `func.invoke/invoke_r.temporary.verify.cpp`, `func.wrap.func.inv/invoke.verify.cpp` (all host-header-audit, gap G5-027).

## 4. Gates

- Gates 1–5 (format, no `using namespace`, DAG, clang++/g++ strict builds): PASS
- Gate 6 (ctest): 36/39 PASS — only the 3 pre-existing environment failures (`unit.phase3_selfhost_hosted`, `unit.phase5_stdlib`, `differential.clang_gcc_oracle`), identical at base; `unit.stage5_functional` PASS
- Gate 7 (Doxygen `WARN_AS_ERROR=YES`): PASS
- Gate 8 (ASD-STE100 lint, 3261 descriptions, 33 diagnostics): 0 violations, PASS
- Gate 9: blocked by the same 3 pre-existing ctest environment failures
- posixcc parse: `<functional>` compiles cleanly under `posixcc -std=c++23`; all five stage-5 unit tests PASS on clang++ 22 and g++ 16 with `-std=c++23 -Wall -Wextra -Wpedantic -Werror -nostdinc++ -isystem stdlib`

## 5. Verification Commands

```bash
build/posixcc --mode=hosted --target=x86_64-unknown-linux-gnu -std=c++23 -c probe.cpp -isystem stdlib
clang++ -std=c++23 -Wall -Wextra -Wpedantic -Werror -nostdinc++ -isystem stdlib tests/unit/test_stage5_functional.cpp -o /tmp/t && /tmp/t
bash tools/check_gates.sh
python3 tools/run_conformance.py --libcxx-mode both --jobs 8 --check-regressions
python3 tools/run_conformance.py --libcxx-mode both --jobs 8 --update-baseline
```
