# Engineering Report: Inherited Lambda Lookup

- **Date:** `2026-12-28`
- **Scope:** `7` non-report file(s), `+168` / `-15` lines (`Delta = +153` LOC)

## 1. Executive Summary

The VFS server calls a protected base method inside a lambda. Centurion searched only the enclosing class.
The compiler now searches its bases and checks access through the captured object.
The regression covers two call forms and a private member. The live build passed the original failure point.

## 2. Architectural and Behavioural Analysis

```mermaid
flowchart LR
    Commit["Repository Diff"]
    S0["models (3 files, +63/-1)"]
    Commit --> S0
    S1["tests (1 files, +54/-0)"]
    Commit --> S1
    S2["src (2 files, +39/-5)"]
    Commit --> S2
    S3["verification (1 files, +12/-9)"]
    Commit --> S3
    Gate["Verification Gates"]
    S0 --> Gate
    S1 --> Gate
    S2 --> Gate
    S3 --> Gate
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

Each class enters the lookup queue once. Let $V$ denote the reachable classes and $E$ their inheritance edges.
The visited set bounds the extra storage. A match still requires overload resolution and access checks.

$$
T = O(|V|+|E|), \qquad S = O(|V|)
$$

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 168 - 15 = 153
$$

$$
\mu_L = 26.14\ \text{LOC/file}, \qquad \sigma_L = 16.35\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for inherited-lambda-lookup](figures/2026-12-28-inherited-lambda-lookup-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["models", "tests", "src", "verification"]
    y-axis "Changed Lines" 0 --> 70
    bar [64, 54, 44, 21]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `models` | 3 | +63 | -1 | 64 |
| `tests` | 1 | +54 | -0 | 54 |
| `src` | 2 | +39 | -5 | 44 |
| `verification` | 1 | +12 | -9 | 21 |

## 5. Verification Evidence

The original compiler rejected the unqualified call. The first lookup change found the method but denied protected access.
The regression executes both implicit and explicit calls, checks a count of seven and requires a private access diagnostic.
The live runner advanced past VfsCore.hpp line 81. It then exposed a separate nested type failure in Ext2Fs.hpp line 125.
See [the escape record](../../../verification/escapes/ESC-2026-001.json).

## 6. Risks, Limitations, and Trade-Offs

Only the captured receiver can use the added protected access path. The existing access checks handle other receivers.
Reverting this change blocks the VFS build and restores the original lookup diagnostic.
