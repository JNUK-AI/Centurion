# Preprocessing reference and conformance totals

## Executive Summary

The explorer needs an independent reference for preprocessing links.
The fixture pins the model revision and five direct relationships.
The report reducer reproduces the archived conformance totals without changing the compiler.

## Architecture and Behaviour

```mermaid
flowchart LR
    Parent --> Leaf
    Leaf --> Header
    Leaf --> Test
    Leaf --> Harness
    Leaf --> Model
```

## Formal Model and Analysis

The archive counts crashes inside failures. The total excludes skipped cases.

$$
N = 4798 + 11658 = 16456
$$

## Quantitative Results

```mermaid
xychart-beta
    title "Reference counts"
    x-axis ["Passes", "Failures"]
    y-axis "Count" 0 --> 11658
    bar [4798, 11658]
```

## Verification Evidence

The preprocessing unit test passed. Firefox matched the five direct links at the pinned revision.
The isolated report counted 47 crashes and no regressions.

## Risks and Limits

The reference applies to revision `66aebea154c4097ce1beb3a036dd04bde339dc53`. Declared proof paths alone cannot establish successful execution.
