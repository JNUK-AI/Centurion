# Engineering Report: Suppress Test Core Handlers

- **Date:** `2026-12-29`
- **Scope:** `10` non-report file(s), `+59` / `-28` lines (`Delta = +31` LOC)

## 1. Executive Summary

The host sent test failures to KDE despite a zero core limit.
Centurion now assigns a one-byte core limit to its Linux test processes. The change leaves desktop configuration alone.
The focused C++ and Python checks preserved abort signals without new core reports.

## 2. Architectural and Behavioural Analysis

```mermaid
flowchart LR
    Launcher[Gate launcher] --> Limit[One byte]
    Python[Python runner] --> Limit
    Harness[Test harness] --> Limit
    Limit --> Process[Test child]
    Process --> Status[Signal status]
```

```mermaid
sequenceDiagram
    participant Runner
    participant Child
    participant Linux
    Runner->>Child: Inherit both limits
    Child->>Linux: Abort
    Linux-->>Runner: Deliver signal status without a core helper
```

## 3. Mathematical and Scientific Formulation

Linux uses a one-byte limit to prevent recursive calls to a piped core handler.
The [Linux core handler](https://github.com/torvalds/linux/blob/master/fs/coredump.c) checks this value before it starts the helper.
Both process limits use bytes. Test execution still returns the original signal.

$$
L_{soft} = L_{hard} = 1,\\qquad N_{before} = 38 + 1 = 39
$$

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 59 - 28 = 31
$$

$$
\mu_L = 8.70\ \text{LOC/file}, \qquad \sigma_L = 6.65\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for suppress-test-core-handlers](figures/2026-12-29-suppress-test-core-handlers-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["tests", "verification", "tools", "models"]
    y-axis "Changed Lines" 0 --> 40
    bar [36, 28, 15, 8]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `tests` | 6 | +20 | -16 | 36 |
| `verification` | 1 | +28 | -0 | 28 |
| `tools` | 2 | +7 | -8 | 15 |
| `models` | 1 | +4 | -4 | 8 |

## 5. Verification Evidence

The previous helper failed the new limit check. The following commands passed after the correction.

```sh
python3 -B tests/conformance/test_conformance_runner.py build/ccc -k disable_core_dumps
ctest --test-dir build -R '^unit.stage4_exceptions$' --no-tests=error --output-on-failure
python3 -B tools/vanguard/vanguard.py escape-check .
```

The C++ test passed in 0.54 s. A Python child returned signal 6.
The host journal recorded no new core dumps during either check.

| Finding | Severity | Evidence | Obligation | First failed layer | Owner | Correction | Prevention | Next check | Record |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| F01 | Medium | Confirmed | REQ-CPP23-10-03-L04 | Test | Centurion | Set both limits | Check inherited limits and signal | Inspect the journal after verification | ESC-2026-002 |

## 6. Risks, Limitations, and Trade-Offs

The gate launcher needs Linux and util-linux prlimit. A parent that locks the hard limit at zero prevents the guard from starting.
Start the suite from a shell with a hard limit of at least one byte.
Reverting this correction can restore desktop reports. The change keeps compiler diagnostics and crash counts intact.
