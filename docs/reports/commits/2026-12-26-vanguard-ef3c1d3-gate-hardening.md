# Vanguard ef3c1d3 Upgrade and Hardened Gate Closure

## Executive Summary

This engineering report documents the upgrade of the `tools/vanguard` submodule from `2291316` (`v1.3.0`) to `ef3c1d3` and the remediation of every hardened gate finding across Centurion. Upgrading Vanguard introduced `smt_hygiene.py`, strict Doxygen `@satisfies` component matching, semantic `BMC` header symbol-reference audits, `TLA+` `TypeOK`-duplicate detection, mandatory fuzz assertions, and native executable `cli_ux_a11y` probes. All `33` Doxygen component mismatches, `48` `BMC` header-linkage findings (`23` pairs across `12` harnesses), `1` `TLA+` `TypeOK` duplicate (`TemplateDepth.tla`), and `2` assertion-free fuzz targets are closed. Adding `--help` support in `main.cpp` retires both legacy `cli_ux_a11y` waivers, delivering an `11/11` zero-waiver test matrix across `30` non-report files (`+154` / `-58` lines, `Delta = +96` LOC).

## Architecture and Remediation Flow

The remediation updates `tools/vanguard` first, aligns `SysML` v2 parent and leaf component paths before source annotations, strengthens formal models and fuzzers, and aligns the Stage 2 plan files with `ef3c1d3` proof-hygiene rules.

```mermaid
flowchart LR
    Sub["tools/vanguard 2291316 -> ef3c1d3"] --> Dox["33 Doxygen @satisfies Component Mismatches Fixed"]
    Sub --> Proof["TemplateDepth.tla + 12 BMC Harnesses Hardened"]
    Sub --> Fuzz["2 Fuzzers Asserted + require_fuzz_assertions = true"]
    Sub --> Cli["main.cpp --help + Native cli_ux_a11y (0 Waivers)"]
    Sub --> Plan["Stage 2 Plan Aligned with ef3c1d3 Rules"]
    Dox --> Gate["11/11 Test Matrix & sysml-verify Pass"]
    Proof --> Gate
    Fuzz --> Gate
    Cli --> Gate
    Plan --> Gate
```

## Mathematical and Formal Invariant Summary

In `verification/tla/TemplateDepth.tla`, the former `MemoValid` invariant duplicated a conjunct of `TypeOK`. It now enforces disjointness between completed memoised templates $M$ and active instantiation stack elements $S$:

$$
\operatorname{MemoValid} \;\equiv\; M \cap \operatorname{Range}(S) = \emptyset
$$

Under Vanguard `ef3c1d3`, every verified requirement $r$ referencing a header $h$ and `BMC` harness $b$ satisfies transitive inclusion and non-empty declared symbol usage $U(b, h)$, while the non-report line delta across $n = 30$ files equals:

$$
\operatorname{inc}^*(b, h) \;\land\; \bigl(U(b, h) \cap \operatorname{Decl}(h) \neq \emptyset\bigr), \qquad \Delta L = 154 - 58 = 96\ \text{LOC}
$$

## Quantitative Findings and Visualisations

The chart below breaks down the `84` baseline findings and `2` legacy waivers closed under Vanguard `ef3c1d3` across traceability, `BMC` linkage, `TLA+`, fuzz hygiene, and test disciplines.

```mermaid
xychart-beta
    title "Baseline Findings and Waivers Closed Under Vanguard ef3c1d3"
    x-axis ["Doxygen Mismatch", "BMC Header Rows", "TLA+ Duplicate", "Fuzz Assertions", "CLI Waivers"]
    y-axis "Closed Count" 0 --> 52
    bar [33, 48, 1, 2, 2]
```

| Area | Files Touched | Closed Findings | Key Change |
| :--- | ---: | ---: | :--- |
| `SysML` and `@satisfies` alignment | 6 | 33 mismatches | Retargeted `7` leaves, updated `4` parents, aligned `SemaTemplateInternal.hpp`, `ASTDecl.hpp`, `ASTStmt.hpp` |
| `TLA+` and `BMC` proof hygiene | 13 | 1 `TLA+` + 48 `BMC` rows | Strengthened `MemoValid` in `TemplateDepth.tla`; referenced declared header symbols in `12` harnesses |
| Fuzz targets and `vanguard.toml` | 3 | 2 fuzz + 2 waivers | Added real invariants to `2` fuzzers; enabled `require_fuzz_assertions = true`; wired native `cli_ux_a11y` |
| Compiler CLI driver | 1 | Native `--help` | Added British English plain-text `printUsage()` on `stdout` (`0` ANSI, exit `0`) |
| Stage 2 plan alignment | 6 | Policy parity | Recorded `ef3c1d3` `SMT`/`BMC`/Doxygen rules and removed obsolete waiver notes |
| Vanguard submodule | 1 | `2291316` -> `ef3c1d3` | Checked out upstream commit `ef3c1d3` cleanly |

## Verification Evidence

| Check | Command | Result |
| :--- | :--- | :--- |
| `clang++` rebuild | `cmake --build build -j` | Pass (`219/219` targets, `-Werror -Wdocumentation`) |
| Format, `DAG`, `STE100`, Doxygen | `format`, `dag`, `ste100`, `doxygen . build` | Pass (`292` formatted, `35` `STE100`, `1816` declarations `100%` documented) |
| Clean Code and `MISRA C++:2023` | `python3 tools/vanguard/vanguard.py code-standards .` | Pass (`python=7`, `cpp=227`, `cpp23_exemptions=0`, `findings=0`) |
| Test matrix (`11/11`, `0` waivers) | `python3 tools/vanguard/vanguard.py test-matrix . build` | Pass (`unit=56`, `smoke=2`, `integration=1`, `system=1`, `coverage=3`, `fuzz=17`, `perf=1`, `sec=234`, `res=1`, `usability=2`, `a11y=2`, `waivers=0`) |
| Formal models and proof hygiene | `sysml-verify` (`syster`, `ABI`, orphans, hygiene, `SMT`, `TLA+`, `BMC`) | Pass (`802` reqs, `652` symbols, `0` mismatches, `9/9` `SMT`, `6/6` `TLA+`, `36/36` `BMC` + vacuity probes) |
