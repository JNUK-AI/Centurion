# Engineering Report: C++23 conformance for CC-01 through CC-08

- **Date:** `2026-12-29`
- **Scope:** `25` non-report file(s), `+581` / `-39` lines (`Delta = +542` LOC)

## 1. Executive Summary

Centurion rejected valid class members, template friends, constrained specialisations, temporary proxies and atomic operations.
The parser now preserves class scope. Semantic analysis resolves dependent aliases and overloads.
Lowering preserves the object for qualified calls and supports atomic buffers.
Both builds passed 73 tests. The external corpus gained 425 strict passes.

## 2. Architectural and Behavioural Analysis

```mermaid
flowchart LR
    Commit["Repository Diff"]
    S0["src (20 files, +352/-30)"]
    Commit --> S0
    S1["tests (3 files, +197/-0)"]
    Commit --> S1
    S2["include (1 file, +23/-0)"]
    Commit --> S2
    S3["models (1 file, +9/-9)"]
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

Let B and A denote strict passing test IDs before and after this change.
The runner compared identical inputs and kept the baseline fixed.

$$
|B \setminus A| = 0, \qquad |A \setminus B| = 5496 - 5071 = 425
$$

Centurion gained 421 passes in the ISO subset. The percentage measures test coverage of this corpus.

$$
100(3052-2631)/9286 \approx 4.53
$$


$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 581 - 39 = 542
$$

$$
\mu_L = 24.80\ \text{LOC/file}, \qquad \sigma_L = 32.17\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for cc01-08-conformance](figures/2026-12-29-cc01-08-conformance-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["src", "tests", "include", "models"]
    y-axis "Changed Lines" 0 --> 390
    bar [382, 197, 23, 18]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `src` | 20 | +352 | -30 | 382 |
| `tests` | 3 | +197 | -0 | 197 |
| `include` | 1 | +23 | -0 | 23 |
| `models` | 1 | +9 | -9 | 18 |

Each group uses the original first diagnostic. Counts measure the combined patch. Several fixes can affect one case.

| Package | Original group | Cases | New strict passes | Still failing |
|---|---|---:|---:|---:|
| CC-01 | enum lookup | 163 | 50 | 113 |
| CC-02 | distribution definitions | 176 | 126 | 50 |
| CC-03 | distribution comparison calls | 48 | 42 | 6 |
| CC-04 | iterator constraints | 771 | 0 | 771 |
| CC-05 | proxy assignment | 30 | 30 | 0 |
| CC-06 | stream initialisation | 35 | 28 | 7 |
| CC-07 | atomic builtins | 46 | 31 | 15 |
| CC-08 | allocator checks | 157 | 34 | 123 |

The groups account for 341 gains. Other groups account for 84.

## 5. Verification Evidence

Both commands returned zero on the Fedora host.

```sh
CENTURION_TOOLCHAIN=fedora bash tools/check_gates.sh
python3 -B tools/run_conformance.py --ccc build/ccc --suites all --jobs 4 --check-regressions
```

CTest took 2261.50 s for Clang and 1874.14 s for GCC with coverage.
Both runs passed all live VictoriOS tests and three-stage bootstrap.
Vanguard passed 18 matrix gates across 11 categories without waivers.
SysML verification checked 869 requirements. Doxygen covered 1858 declarations.

The runner used LLVM 20.1.0 and GCC 15.2.0 test inputs.
It recorded 5496 strict passes from 16456 evaluations and 10960 expected failures.
Centurion passed 3052 of 9286 ISO cases. The host audit remained at 2499 passes.
The standard run recorded 27 timeouts. A separate replay recorded 28 and the same passing IDs.

## 6. Risks, Limitations, and Trade-Offs

CC-01 keeps unnamed enumerators in their enclosing class. Tests cover ordinary classes and specialisations. Dependent enum initialisers and distinct enum type identity need separate coverage.

CC-02 and CC-03 instantiate nested friends for each outer specialisation and resolve their calls. Fifty distribution definition cases now fail at runtime assertions.

CC-04 stops discarding deep constraint branches. The focused ordering test passes. Of 771 external cases, 757 now reach the output iterator assertion at `test_iterators.h:69`. No external case in this group passes.

CC-05 permits overloaded assignments on temporary proxies. It associates out-of-line operators with matching primary templates that use the same parameter names.

CC-06 preserves integer overload priority and permits literal zero for pointer parameters. Tests also cover in-place member construction and base receivers.

CC-07 checks and lowers generic atomic buffer operations for widths of 1, 2, 4 and 8 bytes.

Five futures cases now compile and crash. Two involve reference promises and three involve packaged tasks.
The original compiler reproduced these crashes with scalar atomic builtins in a separate header copy.
The compiler itself recorded zero crashes. Keep these cases in the failure count.

CC-08 defers chained aliases until their owners resolve. Local definitions require a complete object type.
Revert the change as a unit if the bootstrap or live tests regress.
