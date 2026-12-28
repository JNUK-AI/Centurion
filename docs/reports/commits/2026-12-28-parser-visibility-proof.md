# Engineering Report: Parser Visibility Proof

- **Date:** `2026-12-28`
- **Scope:** `4` non-report file(s), `+41` / `-22` lines (`Delta = +19` LOC)

## 1. Executive Summary

The combined parser proof exceeded its 120 s limit after the loader update.
Constructing two complete declaration objects also timed out in isolation.
The new harness checks the visibility fields separately. Both parser proofs now pass their original time and overflow checks.

## 2. Architectural and Behavioural Analysis

```mermaid
flowchart LR
    Commit["Repository Diff"]
    S0["verification (2 files, +37/-18)"]
    Commit --> S0
    S1["models (2 files, +4/-4)"]
    Commit --> S1
    Gate["Verification Gates"]
    S0 --> Gate
    S1 --> Gate
```

```mermaid
sequenceDiagram
    autonumber
    participant Dev as Developer or Agent
    participant Git as Git Hook or CI
    participant Gate as Vanguard Verification
    Dev->>Git: Stage changes and commit message
    Git->>Gate: Classify diff and validate report
    Gate-->>Git: PASS, EXEMPT, or FAIL verdict
    Git-->>Dev: Accept or block commit
```

## 3. Mathematical and Scientific Formulation

The proof models three independent Boolean inputs. The function model uses the parser's pending attribute states.
The global model uses the attribute flags directly. Both must agree for every assignment.
$$
N = 2^3 = 8, \qquad H = A_{hidden} \lor (\neg A_{default} \land P_{hidden})
$$

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 41 - 22 = 19
$$

$$
\mu_L = 15.75\ \text{LOC/file}, \qquad \sigma_L = 13.61\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for parser-visibility-proof](figures/2026-12-28-parser-visibility-proof-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["verification", "models"]
    y-axis "Changed Lines" 0 --> 60
    bar [55, 8]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `verification` | 2 | +37 | -18 | 55 |
| `models` | 2 | +4 | -4 | 8 |

## 5. Verification Evidence

Vanguard completed the parser proof and its vacuity probe in 5.597 s.
The visibility proof and probe took 4.575 s.
An isolated mutation swapped the hidden state for the default state. ESBMC rejected that change.
The loader tests check complete function and global declarations with the real parser.

## 6. Risks, Limitations, and Trade-Offs

The proof uses the declaration field types and models the visibility decision.
It does not cover construction of unrelated fields or execute the complete parser.
The real parser tests remain necessary. Reverting the split risks a proof timeout.
