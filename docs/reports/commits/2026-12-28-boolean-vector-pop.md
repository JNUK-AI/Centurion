# Engineering Report: Boolean Vector Pop

- **Date:** `2026-12-28`
- **Scope:** `3` non-report file(s), `+24` / `-2` lines (`Delta = +22` LOC)

## 1. Executive Summary

The visibility stack uses the Boolean vector specialisation. The sovereign library lacked the operation that removes its final element.
The bootstrap failed on one of 166 translation units.
The new operation reduces the logical size and retains storage. The regression checks removal and reuse across a word boundary.

## 2. Architectural and Behavioural Analysis

```mermaid
flowchart LR
    Commit["Repository Diff"]
    S0["stdlib (1 files, +13/-0)"]
    Commit --> S0
    S1["tests (1 files, +10/-1)"]
    Commit --> S1
    S2["models (1 files, +1/-1)"]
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

For a non-empty vector with $n$ bits, removal changes the logical size by one.
The prefix stays intact. The next append writes its own value before the bit becomes visible.
$$
n' = n - 1, \qquad b'_i = b_i \quad (0 \le i < n')
$$

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 24 - 2 = 22
$$

$$
\mu_L = 8.67\ \text{LOC/file}, \qquad \sigma_L = 4.78\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for boolean-vector-pop](figures/2026-12-28-boolean-vector-pop-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["stdlib", "tests", "models"]
    y-axis "Changed Lines" 0 --> 20
    bar [13, 11, 2]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `stdlib` | 1 | +13 | -0 | 13 |
| `tests` | 1 | +10 | -1 | 11 |
| `models` | 1 | +1 | -1 | 2 |

## 5. Verification Evidence

The original bootstrap could not compile Parser.cpp at line 193.
The new constant expression failed to compile before the fix.
The Clang and GCC builds now pass unit.stage5_contiguous.
The case removes the last element, drops the count from 65 to 64 and appends a false bit.

## 6. Risks, Limitations, and Trade-Offs

The caller must supply a non-empty vector. The operation retains storage and does not erase unused bits.
The next push overwrites the unused bit. Reverting the change breaks the compiler bootstrap.
