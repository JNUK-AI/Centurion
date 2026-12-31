# Centurion live smoke evidence

## 1. Executive Summary

Centurion retains all fourteen mandatory merge gates.
The standard suite runs each live smoke test before the independent coverage suite starts.
Vanguard can now use the standard results for three matrix checks in the same invocation.
The matrix verifies both the original report and the current inputs.
It runs the driver again if it cannot establish that match.
The earlier merge run spent 770.667 s on these three matrix checks.

## 2. Architectural and Behavioural Analysis

The runner creates a session identifier and keeps the receipt in a local shell variable.
The standard CTest command fails the merge on a test failure.
An independent instrumented build supplies dashboard coverage.
The matrix records each imported duration and binds the original JUnit report to the run manifest.

```mermaid
flowchart TD
    Standard[Gate 6 standard CTest] --> Receipt[Session and input hashes]
    Standard --> Coverage[Gate 10 coverage CTest]
    Coverage --> Matrix[Gate 11 test matrix]
    Receipt --> Matrix
    Matrix --> Verify[Gate 12 verification and proofs]
    Verify --> Final[Sanitisers and commit report]
```

## 3. Quantitative Results

The preceding complete merge took 6164.364 s. Its matrix took 1074.395 s.
The following chart shows the previous matrix duration in seconds.

```mermaid
pie title Previous matrix cost in seconds
    "Ring 3" : 112.005
    "libc" : 194.623
    "Native compiler" : 464.039
    "Other work" : 303.728
```

$$
T_{duplicates}=112.005+194.623+464.039=770.667\,\mathrm{s}
$$

$$
100\times T_{duplicates}/1074.395 \approx 71.73\%
$$

Compare the gate 11 timing with the previous measurement on the same host.
Check each recorded duration separately because host load changes between runs.

## 4. Verification Evidence

The [runner tests](../../../tests/verification/test_gate_schedule.py) exercise the default, full and merge commands.
Each command rejects filters. Every injected command failure stops the run.
The [Vanguard tests](../../../tools/vanguard/tests/test_integration_gates.py) verify the report hash and fresh execution after a binary change.

## 5. Risks and Limitations

A trusted local runner supplies the receipt. The receipt cannot authenticate an external producer.
Only the dashboard page and metrics can change in the source tree between standard verification and matrix execution.
The external checkout and boot image must stay stable.
Changing the compiler, CTest definitions or toolchain invalidates the evidence.
