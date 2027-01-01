# Dependency validation for cached Clang analysis

## Executive summary

Centurion pins Vanguard `8501c54` and enables caching for the code standards and Doxygen checks.
Four workers run the formatting check. The merge runner retains all fourteen engineering gates and the two-worker proof limit.

## Architecture and analysis

Clang lists active dependencies before each cache lookup. Vanguard checks their contents and the analysis settings.
A failed scan requires fresh analysis. Set `VANGUARD_NO_CACHE=1` to bypass the Vanguard caches.

```mermaid
flowchart LR
    A[Scan dependencies] --> B{Complete and matching inputs?}
    B -->|Yes| C[Reuse analysis]
    B -->|No| D[Run fresh analysis]
    C --> E[Evaluate gate]
    D --> E
```

## Quantitative results

The chart compares gates 7–9 on two warm runs. The earlier run used Vanguard `4c2464a`.

```mermaid
xychart-beta
    title "Gates 7–9"
    x-axis ["Previous", "Current"]
    y-axis "Seconds" 0 --> 60
    bar [59.711, 9.199]
```

$$
T_{saved}=59.711-9.199=50.512\,\mathrm{s}
$$

The full warm run took 169.050 seconds longer than the earlier warm run.
The [benchmark report](../2027-01-01-ast-cache-benchmark.md) records the test conditions and all gate durations.

## Verification evidence

The cold and warm runs passed all 14 gates. Both runs passed 74 standard tests and 74 coverage tests.
The compiler hashes and corresponding bootstrap fixed points matched.
Vanguard verified 938 requirement traces. The matrix passed 18 checks without waivers.
