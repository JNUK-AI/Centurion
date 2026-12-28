# Engineering Report: Imported Nested Types

- **Date:** `2026-12-28`
- **Scope:** `5` non-report file(s), `+117` / `-1` lines (`Delta = +116` LOC)

## 1. Executive Summary

Centurion selected an uninstantiated nested type for an inherited using-declaration.
The VFS server therefore compared an unresolved field type with zero.
Lookup now examines the instantiated base before the global name. The reduced program and the VFS server both compiled.

## 2. Architectural and Behavioural Analysis

```mermaid
flowchart LR
    Commit["Repository Diff"]
    S0["src (1 files, +50/-0)"]
    Commit --> S0
    S1["tests (1 files, +35/-0)"]
    Commit --> S1
    S2["models (3 files, +32/-1)"]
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

Let $B$ contain the reachable base specialisations that match the qualifier.
The resolver accepts one matching base. It then looks up the imported name in that base.

$$
|B|=1 \quad\land\quad \mathrm{lookup}(B_1, n) \ne \varnothing
$$

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 117 - 1 = 116
$$

$$
\mu_L = 23.60\ \text{LOC/file}, \qquad \sigma_L = 17.23\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for imported-nested-types](figures/2026-12-28-imported-nested-types-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["src", "tests", "models"]
    y-axis "Changed Lines" 0 --> 50
    bar [50, 35, 33]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `src` | 1 | +50 | -0 | 50 |
| `tests` | 1 | +35 | -0 | 35 |
| `models` | 3 | +32 | -1 | 33 |

## 5. Verification Evidence

The reduced case uses an indirect base, an imported record and an unsigned integer alias.
It failed on the field comparison before the change. The compiled test now stores seven and verifies the adjacent field remains zero.
The live build compiled 28 sources and linked eight executables. Both UEFI boot tests and all 89 XCU utilities passed.

## 6. Risks, Limitations, and Trade-Offs

The parser stores the qualifier name without its template arguments.
The new path declines multiple matching specialisations and retains the existing fallback.
Reverting this change restores the unresolved field comparison in the VFS server.
