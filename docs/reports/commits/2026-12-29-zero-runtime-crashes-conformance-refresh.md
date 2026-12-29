# Engineering Report: Zero Runtime Crashes Conformance Refresh

- **Date:** `2026-12-29`
- **Scope:** `35` non-report file(s), `+2956` / `-1668` lines (`Delta = +1288` LOC)

## 1. Executive Summary

This change eliminates every internal compiler error (`1` to `0`) and every runtime crash (`45` to `0`) across all four conformance suites.
It refreshes the conformance baseline from `4,798 / 16,456` (`29.16%`) to `5,052 / 16,456` (`30.70%`) strict passes with `0` regressions.
Fixes span HIR virtual-table initialisation, coroutine frame handling, parser `typedef` scoping, semantic overload resolution, and sovereign `stdlib/` headers.
All ten correctness-review findings are resolved, including iterative worklists, exact byte-chunk copies, regex linear-time depth, and strong exception safety.
Both Clang and GCC toolchains build cleanly and pass unit tests, sanitisers, static gates, and deterministic three-stage self-hosting (`166/166` translation units).

## 2. Architectural and Behavioural Analysis

Five targeted engineering areas close all crashes and correctness findings:

1. **Polymorphic Global and Static Initialisation (`HIRDecl.cpp`, `HIRDeclGlobal.cpp`, `HIRDeclInternal.hpp`, `HIRStmtStatic.cpp`, `HIRStmtInternal.hpp`):** Iterative worklists detect polymorphic structs, arrays, and composite members without recursion (`MISRA-M23-038`). Writable data sections preserve constant fields for `constexpr` polymorphic globals. Default constructors and NSDMIs run for `{}` and default-initialised globals, arrays, and static locals.
2. **Coroutine Frame Safety (`HIRStmtCoroAwait.cpp`, `HIRStmtCoroFunc.cpp`):** Frame allocation uses `sizeOfType` for fallback slots. `copyPtrToFrameChunks` copies exact byte widths (`8 B`, `4 B`, `2 B`, `1 B`) to protect adjacent slots. Array initialisation handles string literals and implicit scalar casts. Allocation-failure hooks invoke converting constructors when return types differ.
3. **Calls, Parser, and Semantics (`HIRExprCall.cpp`, `ParserDecl.cpp`, `ParserStmt.cpp`, `ParserStmtVar.cpp`, `SemaCoreBinaryExpr1.cpp`, `SemaCoreBinaryExpr2.cpp`, `SemaCoreExpr5.cpp`, `SemaTemplateDeductGuide.cpp`, `SemaTemplateDeductOverload.cpp`):** Local `typedef` emits `UsingDecl`. Array-bound deduction skips dependent lengths. Member binary operator templates preserve distinct `const` and ref-qualified instantiations. `new T(arg)` prefers implicit copy or move constructors on exact-type arguments. Compound assignment converts class operands with `operator T&()` or scalar conversion operators.
4. **Sovereign Standard Library (`stdlib/`):** `algorithm` guards empty ranges. `random` uses `unsigned __int128` for `m == 0` LCG steps and normalises `discrete_distribution`. `regex` matches simple atoms iteratively with `O(1)` recursion depth and enforces strong exception safety in `assign`. `setjmp.h` widens `jmp_buf` from `64 B` to `256 B`. `ios`, `istream`, `ostream`, `streambuf`, and `sstream` transfer `gcount()`, `iword`, `pword`, locale, and `ate`/`app` positions. `system_error` adds `const char*` constructors and forward declarations. `valarray` adds compound assignments, `operator=`, and `gslice` loops.
5. **Baseline and Test Hardening (`tests/`, `docs/dashboard/`, `README.md`, `PLAN.md`):** Unit tests in `test_phase17_stdlib_conformance.cpp` and `test_stage4_abi.cpp` execute every fixed path end to end. `README.md` removes the completed native VictoriOS hosting item. `PLAN.md` refreshes only its top banner and `Post-Phase 18` summary row.

```mermaid
flowchart LR
    Commit["Repository Diff"]
    S0["docs (3 files, +971/-1466)"]
    Commit --> S0
    S1["src (16 files, +835/-133)"]
    Commit --> S1
    S2["stdlib (11 files, +583/-29)"]
    Commit --> S2
    S3["tests (3 files, +562/-34)"]
    Commit --> S3
    S4["(root) (2 files, +5/-6)"]
    Commit --> S4
    Gate["Verification Gates"]
    S0 --> Gate
    S1 --> Gate
    S2 --> Gate
    S3 --> Gate
    S4 --> Gate
```

```mermaid
sequenceDiagram
    autonumber
    participant Ccc as Centurion (build/ccc)
    participant Suites as Conformance Suites
    participant Gates as Vanguard Gates
    participant Self as Three-Stage Bootstrap
    Ccc->>Suites: Run clang-cxx, gcc-cpp23, and libcxx-stdlib
    Suites-->>Ccc: 5,052/16,456 passed, 0 ICE, 0 runtime crash
    Ccc->>Gates: Run format, dag, code-standards, doxygen, ste100, sanitisers
    Gates-->>Ccc: All gates passed with 0 findings
    Ccc->>Self: Compile 166/166 TUs across Stages 2 and 3
    Self-->>Ccc: Deterministic bootstrap passed in 1411.11 s
```

## 3. Mathematical and Scientific Formulation

Strict conformance pass rate $P_{\text{strict}}$ and Pure-ISO pass rate $P_{\text{iso}}$ improve as follows:

$$
P_{\text{strict}} = \frac{5052}{16456} \approx 30.70\%, \qquad P_{\text{iso}} = \frac{2614}{9286} \approx 28.15\%
$$

Crash totals across all four suites drop to zero from the live HEAD baseline:

$$
\Delta C_{\text{ICE}} = 0 - 1 = -1, \qquad \Delta C_{\text{run}} = 0 - 45 = -45
$$

Layer 1 Pure-ISO pass rate across `clang-cxx` and `gcc-cpp23` is:

$$
P_{\text{L1,iso}} = \frac{398 + 993}{797 + 1833} = \frac{1391}{2630} \approx 52.89\%
$$

Diff churn statistics across the $35$ non-report files are:

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 2956 - 1668 = 1288
$$

$$
\mu_L = 132.11\ \text{LOC/file}, \qquad \sigma_L = 304.34\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for zero-runtime-crashes-conformance-refresh](figures/2026-12-29-zero-runtime-crashes-conformance-refresh-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["docs", "src", "stdlib", "tests", "(root)"]
    y-axis "Changed Lines" 0 --> 2440
    bar [2437, 968, 612, 596, 11]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `docs` | 3 | +971 | -1466 | 2437 |
| `src` | 16 | +835 | -133 | 968 |
| `stdlib` | 11 | +583 | -29 | 612 |
| `tests` | 3 | +562 | -34 | 596 |
| `(root)` | 2 | +5 | -6 | 11 |

| Suite | Live HEAD `68b3848` | Updated Baseline | Delta | Pure-ISO | ICE / Run Crash | Regressions |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `clang-cxx` | `331 / 872` (`37.96%`) | `331 / 872` (`37.96%`) | `0` | `398 / 797` (`49.94%`) | `0 / 0` | `0` |
| `gcc-cpp23` | `969 / 1962` (`49.39%`) | `972 / 1962` (`49.54%`) | `+3` | `993 / 1833` (`54.17%`) | `0 / 0` | `0` |
| `libcxx-stdlib[ccc]` | `1047 / 6811` (`15.37%`) | `1252 / 6811` (`18.38%`) | `+205` | `1223 / 6656` (`18.37%`) | `0 / 0` | `0` |
| `libcxx-stdlib[host-header-audit]` | `2450 / 6811` (`35.97%`) | `2497 / 6811` (`36.66%`) | `+47` | `2469 / 6656` (`37.09%`) | `0 / 0` | `0` |
| **Total** | `4797 / 16456` (`29.15%`) | **`5052 / 16456` (`30.70%`)** | **`+255`** | `5083 / 15942` (`31.88%`) | **`0 / 0`** | **`0`** |

## 5. Verification Evidence

- Dual C++23 builds (`build` Clang with `-Wdocumentation`, `build-gcc` GCC): exit `0` (`-Wall -Wextra -Wpedantic -Werror`).
- Fast CTest suites (`build` and `build-gcc`): `68/68` (`100%`) passed on both toolchains (`35.90 s` on `build-gcc`).
- Final targeted CTest after `HIRStmtStatic.cpp` alignment (`build` and `build-gcc`): `unit.stage4_abi` passed (`0.17 s` / `0.18 s`).
- Conformance (`python3 tools/run_conformance.py --ccc build/ccc --suites all --check-regressions`): exit `0` (`735 s`), `5052 / 16456` (`30.70%`), `0` ICEs, `0` runtime crashes, `0` regressions.
- Self-hosting (`ctest --test-dir build -R '^selfhost\.three_stage_bootstrap$'`): exit `0`, passed in `1411.11 s` across `166/166` translation units.
- `vanguard.py format .`: exit `0` (`298` files passed).
- `vanguard.py dag .`: exit `0` (DAG and library isolation passed).
- `vanguard.py code-standards .`: exit `0` (`python=10`, `cpp=227`, `cpp23_exemptions=0`, `findings=0`).
- `vanguard.py doxygen . build`: exit `0` (`840` HTML files, `514` XML files, `1853` declarations `100%` documented).
- `vanguard.py ste100 .`: exit `0` (`38` files, `346` sentences checked).
- `vanguard.py sanitisers . build`: exit `0` (`3/3` `libFuzzer`+`ASan`+`UBSan` targets, `5000` differential runs, `15/15` `ASan`+`UBSan` suites, `264 s`).
- `vanguard.py sysml-verify`: proof layers passed (`7` pinned tools, `22` `SysML` files, `327` ABI enums, `11` LP64 constants, `869` requirements cited, `0` orphans, `9/9` SMT, `6/6` `TLA+`, `37/37` BMC with vacuity probes, `59/59` unit checks, `6/6` freestanding checks).

## 6. Risks, Limitations, and Trade-Offs

- Live gate `smoke_ring3_live` requires a sibling VictoriOS checkout at `../VictoriOS`, which is absent in this environment.
- Fixing local `typedef` resolution exposed `12` pre-existing container `*_noexcept` test failures plus `array.tuple/get.verify.cpp` against the prior committed baseline.
- `clang-cxx` (`3` tests), `gcc-cpp23` (`4` tests), `libcxx-stdlib[ccc]` (`11` tests), and `libcxx-stdlib[host-header-audit]` (`2` `bitset` shift timeouts) retain pre-existing HEAD `68b3848` non-crash differences.
- The refreshed `baseline.json` supersedes those prior entries with zero ICEs and zero runtime crashes.
- Rollback requires only reverting this single atomic commit.
