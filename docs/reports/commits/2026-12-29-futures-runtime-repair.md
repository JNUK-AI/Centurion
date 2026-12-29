# Engineering Report: Futures Runtime Repair

- **Date:** `2026-12-29`
- **Scope:** `7` non-report file(s), `+291` / `-32` lines (`Delta = +259` LOC)

## 1. Executive Summary

Two promise tests wrote through an unbound reference. Three packaged task tests passed an unrelated callable to a wrapper copy constructor.
The library now stores borrowed addresses and constructs a move-only wrapper before member initialisation.
All five tests passed. The full external suite recorded zero crashes and zero regressions.

## 2. Architectural and Behavioural Analysis

The shared state publishes the address under the mutex. It records abandonment before waking waiters.
Readers check for a broken promise before they access any result.
The typed function adapter preserves the free function signature. An empty task rejects requests for a future.

```mermaid
flowchart LR
    Producer[Reference promise] --> Address[Borrowed address]
    Producer --> Broken[Abandoned state]
    Address --> Ready[Notify waiters]
    Broken --> Ready
    Ready --> Check{Abandoned?}
    Check -->|Yes| Error[Broken promise]
    Check -->|No| Value[Read result or exception]
```

```mermaid
sequenceDiagram
    participant Caller
    participant Task
    participant State
    Caller->>Task: Transfer callable
    Caller->>Task: Retrieve future
    Caller->>Task: Invoke callable
    Task->>State: Publish result
    State-->>Caller: Return result through future
```

## 3. Mathematical and Scientific Formulation

The paired replay used the same compiler and 160 evaluations. Each passing result from the original header remained a pass.
Six Centurion results and eight host audit results changed from failure to success.

$$
58 + 14 + 88 = 160, \qquad 5497 + 6 + 8 = 5511
$$

## 4. Quantitative Findings and Visualisations

![Changes by subsystem](figures/2026-12-29-futures-runtime-repair-diff-profile.svg)

| Measure | Before | After |
| --- | ---: | ---: |
| Strict passes | 5497 | 5511 |
| Expected failures | 10959 | 10945 |
| Compiler crashes | 0 | 0 |
| Runtime crashes | 5 | 0 |

## 5. Verification Evidence

The two promise cases cover destruction and lvalue assignment.
The task cases cover callable construction, move construction and future retrieval.
Centurion, Clang and GCC passed all five cases and both new regression programs with the same library.
The external run checked 16456 cases against the existing baseline. It recorded 24 timeouts and skipped 231 cases.

```sh
python3 -B tests/conformance/test_conformance_runner.py build/ccc
python3 -B tools/run_conformance.py --ccc build/ccc --suites all --jobs 4 --check-regressions \
    --out-json build/fix-futures/after.json --out-md build/fix-futures/after.md \
    --out-failures build/fix-futures/failures.json
CENTURION_TOOLCHAIN=fedora bash tools/check_gates.sh
```

The Clang suite passed all 73 tests. A host restart interrupted the first GCC coverage run during bootstrap.
Verification resumed at step 11 with fresh coverage data and a separate dashboard under the build directory.
GCC coverage passed all 73 tests in 1762.20 s, including bootstrap and the three live VictoriOS gates.
Vanguard verified 869 requirement citations. The matrix passed 18 gates across 11 categories without waivers.
Formal verification, sanitiser checks and fuzz tests passed.

## 6. Risks, Limitations, and Trade-Offs

Callers must keep referenced objects alive. The wrapper change avoids incorrect constructor selection in this path.
It does not change general compiler overload resolution. Other futures tests still fail.
Revert the library, tests and requirement updates together to restore the previous behaviour.
