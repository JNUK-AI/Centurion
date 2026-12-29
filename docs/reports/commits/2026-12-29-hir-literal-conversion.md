# Engineering Report: Hir Literal Conversion

- **Date:** `2026-12-29`
- **Scope:** `5` non-report file(s), `+81` / `-8` lines (`Delta = +73` LOC)

## 1. Executive Summary

The compiler stored wide string literals as narrow bytes.
A wide comparison then read beyond the string.
The lowering step now emits aligned code units with a full terminator.
The executable test passed for three target character types.

## 2. Architectural and Behavioural Analysis

```mermaid
flowchart LR
    Commit["Repository Diff"]
    S0["src (3 files, +62/-7)"]
    Commit --> S0
    S1["tests (1 file, +18/-0)"]
    Commit --> S1
    S2["models (1 file, +1/-1)"]
    Commit --> S2
    Gate["Verification Gates"]
    S0 --> Gate
    S1 --> Gate
    S2 --> Gate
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

For a width of W bytes and N code units, storage includes a final zero unit.
A supplementary scalar uses two UTF-16 units.
$$
B=W(N+1), \qquad W \in \{1,2,4\}.
$$
The algorithm visits the input bytes once.

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 81 - 8 = 73
$$

$$
\mu_L = 17.80\ \text{LOC/file}, \qquad \sigma_L = 23.38\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for hir-literal-conversion](figures/2026-12-29-hir-literal-conversion-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["src", "tests", "models"]
    y-axis "Changed Lines" 0 --> 70
    bar [69, 18, 2]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `src` | 3 | +62 | -7 | 69 |
| `tests` | 1 | +18 | -0 | 18 |
| `models` | 1 | +1 | -1 | 2 |

## 5. Verification Evidence

Run `ctest --test-dir build -R '^unit.stage4_abi$'`.
The regression returned 1 before the change.
The updated test passed in 0.57 s with exit code 0.
The original regular expression conversion case also exited normally with both fixes.
See `REQ-ABI-ITANIUM-03-L05`.

## 6. Risks, Limitations, and Trade-Offs

The target uses little-endian storage and four-byte wide characters.
The lexer supplies decoded bytes.
This change covers literals that the compiler stores in read-only memory.
Reverting it can restore the incorrect element width.
