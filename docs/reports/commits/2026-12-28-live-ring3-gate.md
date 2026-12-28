# Engineering Report: Live Ring3 Gate

- **Date:** `2026-12-28`
- **Scope:** `5` non-report file(s), `+30` / `-10` lines (`Delta = +20` LOC)

## 1. Executive Summary

The previous matrix could pass when the VFS server failed to compile.
Vanguard now runs the complete Ring-3 smoke test in a separate gate.
The four original smoke checks retain their time budget. Both compiler builds rejected a missing checkout.

## 2. Architectural and Behavioural Analysis

```mermaid
flowchart LR
    Matrix[Vanguard smoke gates] --> Source[Four freestanding checks]
    Matrix --> Live[Live Ring-3 check]
    Live --> Build[Compile and link kernel and servers]
    Build --> Guard[Audit stack guards]
    Guard --> Boot[Boot one and four cores]
    Boot --> XCU[Exercise utilities]
    XCU --> Snapshot[Check the working tree]
```

```mermaid
sequenceDiagram
    participant Vanguard
    participant CTest
    participant Runner
    Vanguard->>CTest: Select the live label
    CTest->>Runner: Use the current compiler and require VictoriOS
    alt Checkout absent or changed
        Runner-->>CTest: Fail
    else Stable checkout
        Runner-->>CTest: Return the full suite result
    end
    CTest-->>Vanguard: Report status and test count
```

## 3. Mathematical and Scientific Formulation

Let $F$ and $R$ denote the tests that match each exact label.
The gates require at least four freestanding checks and one live test.
The outer timeout allows 60 s for CTest overhead.

$$
|F| \ge 4, \quad |R| \ge 1, \quad F \cap R = \varnothing, \quad 960 - 900 = 60
$$

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 30 - 10 = 20
$$

$$
\mu_L = 8.00\ \text{LOC/file}, \qquad \sigma_L = 3.79\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for live-ring3-gate](figures/2026-12-28-live-ring3-gate-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["(root)", "models"]
    y-axis "Changed Lines" 0 --> 40
    bar [32, 8]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `(root)` | 3 | +26 | -6 | 32 |
| `models` | 2 | +4 | -4 | 8 |

## 5. Verification Evidence

Before registration, CTest found no live Ring-3 test.
After registration, the following command selected one test.

```bash
ctest --test-dir build -N -L '^smoke_ring3_live$'
```

With an absent checkout, the Clang and GCC builds both reported a missing VictoriOS tree.
The gate requires all boot modes and the utility suite.
The SysML traces link both compiler obligations under `REQ-CPP23-4.1-06` to this gate.
Vanguard passed all 16 gates without waivers. The live gate took 168.876 s.
The GCC run took 162.05 s and passed both boot modes and all 89 utilities.
The stage two and stage three compiler hashes matched.

## 6. Risks, Limitations, and Trade-Offs

The full matrix needs a trusted VictoriOS checkout, CMake, Ninja, image tools and QEMU with UEFI firmware.
Concurrent edits to VictoriOS invalidate the run.
Reverting the registration and manifest together restores the previous manual release check.
