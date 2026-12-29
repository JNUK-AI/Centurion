# Engineering Report: Copy Initialisation from Conversion Functions

- **Date:** `2026-12-29`
- **Scope:** `3` non-report file(s), `+33` / `-5` lines (`Delta = +28` LOC)

## 1. Executive Summary

Centurion passed a source object to a copy constructor that expected a different type.
This caused an invalid read during string construction.
Semantic analysis now checks the implicit conversion sequence first.
The executable test confirms one conversion and one ordinary copy.

## 2. Architectural and Behavioural Analysis

```mermaid
flowchart LR
    Commit["Repository Diff"]
    S0["tests (1 file, +24/-0)"]
    Commit --> S0
    S1["src (1 file, +8/-4)"]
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

The test maps a sensor value to a reading and then copies that reading.
The two operations produce distinct results.
$$
R(x) = 2x, \quad R(21)=42, \quad C(R(21))=43.
$$

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 33 - 5 = 28
$$

$$
\mu_L = 12.67\ \text{LOC/file}, \qquad \sigma_L = 8.99\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for sema-copy-conversion](figures/2026-12-29-sema-copy-conversion-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["tests", "src", "models"]
    y-axis "Changed Lines" 0 --> 30
    bar [24, 12, 2]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `tests` | 1 | +24 | -0 | 24 |
| `src` | 1 | +8 | -4 | 12 |
| `models` | 1 | +1 | -1 | 2 |

## 5. Verification Evidence

Run `ctest --test-dir build -R '^unit.sema_lookup_overload$'`.
The executable returned 1 before the change.
The updated test passed in 0.55 s with exit code 0.
See `REQ-CPP23-12.2-01-L01`.

## 6. Risks, Limitations, and Trade-Offs

The change reuses the existing overload ranking rules for implicit conversions.
Direct initialisation retains its separate path.
Reverting this change can restore the invalid read for different source and destination types.
