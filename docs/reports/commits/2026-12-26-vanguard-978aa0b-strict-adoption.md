# Engineering Report: Vanguard 978aa0b Strict Policy Adoption

- **Date:** `2026-12-26`
- **Scope:** `15` non-report file(s), `+206` / `-38` lines (`Delta = +168` LOC)

## 1. Executive Summary

This change upgrades `tools/vanguard` from `01fe3d6` to `978aa0b` and strictly adopts its assurance, sanitiser, proof, stack-budget, mutation, and accessibility policies in Centurion. It resolves all `14` `MISRA-M23-039`, `MISRA-M23-040`, and `MISRA-M23-042` sites across `11` compiler source files with zero new suppressions, caps existing `clean-allow` annotations, adds byte-for-byte observer readback to `fuzz_stateful_differential.cpp`, and enables `-fsanitize=unsigned-integer-overflow` and `ESBMC` overflow flags. It also adds the `performance_stack_budget`, `resilience_source_mutation`, and `accessibility_svg_figures` test-matrix gates alongside an accessible diff-profile figure.

## 2. Architectural and Behavioural Analysis

```mermaid
flowchart LR
    Sub["tools/vanguard (978aa0b)"] --> Cfg["vanguard.toml"]
    Cfg --> Misra["MISRA-M23-039..042 & Waiver Caps"]
    Cfg --> Bmc["ESBMC Overflow & Unsigned Checks (36/36)"]
    Cfg --> San["ASan + UBSan + Unsigned Overflow (18 Targets)"]
    Cfg --> Gates["Stack Budget, Mutation, SVG A11y"]
    Misra --> Verify["sysml-verify (15 Gates, 11/11, 0 Waivers)"]
    Bmc --> Verify
    San --> Verify
    Gates --> Verify
```

```mermaid
sequenceDiagram
    autonumber
    participant Dev as Developer or Agent
    participant Cfg as vanguard.toml
    participant Gate as Vanguard Verification
    Dev->>Cfg: Enable strict Vanguard 978aa0b policies
    Cfg->>Gate: Enforce MISRA, overflow, stack, mutation, and SVG rules
    Gate-->>Dev: Report PASS across all 15 gates and 11 categories
```

## 3. Mathematical and Scientific Formulation

Overflow-safe ceiling division replaces `(a + b - 1) / b` to prevent wrap-around modulo $2^{64}$:

$$
\left\lceil \frac{a}{b} \right\rceil = \left\lfloor \frac{a}{b} \right\rfloor + \begin{cases} 1 & \text{if } a \bmod b \neq 0 \\ 0 & \text{otherwise} \end{cases}
$$

For each configured source mutant $m \in M$, the isolated mutation driver requires clean compilation and a non-zero test exit status:

$$
\forall m \in M, \qquad \operatorname{build}(m) = 0 \;\land\; \operatorname{check}(m) \neq 0
$$

Across the `15` non-report files (`+206` / `-38` lines), the net delta and mean churn per file are:

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 206 - 38 = 168\ \text{LOC}, \qquad \mu_L = \frac{206 + 38}{15} = 16.27\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for Vanguard 978aa0b strict adoption](figures/2026-12-26-vanguard-978aa0b-strict-adoption-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["(root)", "src", "tests", "verification", "tools"]
    y-axis "Changed Lines" 0 --> 160
    bar [150, 62, 18, 12, 2]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `(root)` | 1 | +132 | -18 | 150 |
| `src` | 11 | +47 | -15 | 62 |
| `tests` | 1 | +18 | -0 | 18 |
| `verification` | 1 | +8 | -4 | 12 |
| `tools` | 1 | +1 | -1 | 2 |

## 5. Verification Evidence

| Gate | Command / Scope | Exit | Evidence |
| :--- | :--- | ---: | :--- |
| Build | `cmake --build build -j` | `0` | `54/54` targets built cleanly |
| `format`, `dag`, `ste100` | `format`, `dag`, `ste100` | `0` | `295` files formatted, DAG clean, `36` STE100 files passed |
| `doxygen` | `python3 tools/vanguard/vanguard.py doxygen . build` | `0` | `838` HTML, `513` XML, `1823` declarations `100%` documented |
| `code-standards` | `python3 tools/vanguard/vanguard.py code-standards .` | `0` | `python=8, cpp=227, cpp23_exemptions=0, findings=0` |
| `BMC` overflow | `36` harnesses with `--overflow-check --unsigned-overflow-check` | `0` | `36/36` passed with vacuity probes |
| `accessibility_svg_figures` | `svg_accessibility` driver on `docs/reports/commits/figures` | `0` | `1` file checked, `0` violations |
| `sysml-verify` | `python3 tools/vanguard/vanguard.py sysml-verify . build` | `0` | `833` reqs, `9` `SMT`, `6` `TLA+`, `36/36` `BMC`, `15` gates (`11/11` categories, `0` waivers) |
| `fuzz_and_sanitisers` | `18` targets (`ASan` + `UBSan` + `unsigned-integer-overflow`) | `0` | `18` checks passed (`273.082 s`, `413721 kB` `RSS`) |
| `performance_stack_budget` | `cpp_stack_budget` (`10` core compiler sources, `<= 4096 B`) | `0` | `146` functions passed (`9.823 s`, `0` dynamic frames) |
| `resilience_source_mutation` | `source_mutation` (`3` isolated mutants) | `0` | `3/3` mutants killed (`19.315 s`) |
| `accessibility_svg_figures` | `svg_accessibility` (`docs/reports/commits/figures`) | `0` | `1` file checked, `0` violations (`0.001 s`) |
| `release-bundle` | `python3 tools/vanguard/vanguard.py release-bundle . build` | `0` | Wrote `build/verification/release_bundle.json` |

## 6. Risks, Limitations, and Trade-Offs

- Option `require_bmc_mutator_coverage` remains disabled because `16` mutator-declaring compiler headers implement out-of-line STL-backed compiler passes; `require_bmc_component_linkage` remains enabled across all `36/36` `BMC` harnesses.
- `stdlib_vocab_bmc.cpp` widens its 32-bit `<bit>` rotation verification to `uint64_t` masked to `0xFFFFFFFFULL` so `ESBMC` does not treat intentional bits leaving bit 31 as unsigned shift overflow.
- `max_clean_allow_per_rule` pins existing suppressions (`CC-002 = 43`, `CC-008 = 4`, `CC-004 = 2`) and enforces `0` suppressions for `MISRA-M23-039` through `MISRA-M23-042`.
- All `18` fuzz and sanitiser targets pass with `-fsanitize=unsigned-integer-overflow` and zero ignorelist entries.
