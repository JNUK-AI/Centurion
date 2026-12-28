# Engineering Report: Kernel Source Discovery

- **Date:** `2026-12-28`
- **Scope:** `6` non-report file(s), `+146` / `-22` lines (`Delta = +124` LOC)

## 1. Executive Summary

A fixed list omitted seven kernel units. The live test also skipped the lowercase sibling checkout.
The runner now reads the ordered VictoriOS source list and checks each file before compilation.
The live check compiled 18 units and passed both boot tests.

## 2. Architectural and Behavioural Analysis

```mermaid
flowchart LR
    Commit["Repository Diff"]
    S0["tests (1 files, +72/-0)"]
    Commit --> S0
    S1["tools (1 files, +50/-19)"]
    Commit --> S1
    S2["(root) (2 files, +22/-1)"]
    Commit --> S2
    S3["models (2 files, +2/-2)"]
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
    participant Runner
    participant Manifest as VictoriOS CMakeLists.txt
    participant Compiler as Centurion
    participant Boot as QEMU
    Runner->>Manifest: Read KERNEL_CPP_UNITS
    Runner->>Runner: Validate names and files
    Runner->>Compiler: Compile MemoryOps and ordered units
    Compiler-->>Runner: Kernel objects
    Runner->>Boot: Link and boot the kernel
    Boot-->>Runner: Single-core and four-core results
```

## 3. Mathematical and Scientific Formulation

The CMake list supplies the ordinary kernel units. The runner adds one separate memory implementation.
For VictoriOS `c73f5d2`, the earlier list covered only 11 of the 18 required units.

$$
N_{total}=1+|KERNEL\\_CPP\\_UNITS|=1+17=18,\\qquad N_{missing}=18-11=7
$$

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 146 - 22 = 124
$$

$$
\mu_L = 28.00\ \text{LOC/file}, \qquad \sigma_L = 30.42\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for kernel-source-discovery](figures/2026-12-28-kernel-source-discovery-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["tests", "tools", "(root)", "models"]
    y-axis "Changed Lines" 0 --> 80
    bar [72, 69, 23, 4]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `tests` | 1 | +72 | -0 | 72 |
| `tools` | 1 | +50 | -19 | 69 |
| `(root)` | 2 | +22 | -1 | 23 |
| `models` | 2 | +2 | -2 | 4 |

## 5. Verification Evidence

The previous runner failed the new discovery tests.
The command `python3 tests/freestanding/test_kernel_sources.py` returned zero for all four tests.
The fixtures check ordering, changes between runs, root selection and rejection before compilation.
The command `ctest --test-dir build -V -R smoke.victorios_live_kernel` exercised the lowercase sibling without an override.
Both single-core and four-core QEMU tests passed. The initial live run took 59.75 s.

CTest passed all 64 cases in 158.63 s with the bootstrap running separately.
The bootstrap compiled all 166 units in each stage. Stages two and three produced identical compiler binaries.
The Fedora profile passed `sysml-verify` with 833 requirements and zero orphan symbols.
All 15 matrix gates passed across 11 categories without waivers.
The standards audit found zero violations in eight Python files and 227 C++ files.

## 6. Risks, Limitations, and Trade-Offs

The reader accepts one literal `set(KERNEL_CPP_UNITS ...)` declaration.
A computed list requires a future reader update. The test does not execute CMake for source discovery.
The existing assembly list and memory flags remain separate. Use `--require-victorios` to reject a missing checkout.
Reverting this commit restores the outdated list.
