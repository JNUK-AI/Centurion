# Engineering Report: Vanguard Verification Update

- **Date:** `2026-12-29`
- **Scope:** Centurion submodule `tools/vanguard`

## 1. Executive Summary

Centurion advances Vanguard from `c5b245d` to `a53b90a`.
The two upstream commits strengthen proof linkage, runtime test checks and detector coverage.
The initial audit found citations for all 869 requirements and accepted all 37 bounded model checking harnesses.

## 2. Architectural and Behavioural Analysis

Centurion uses its own pinned verifier. Updating the sibling Vanguard repository alone does not change the verifier that Centurion executes.

```mermaid
flowchart LR
    Pin["tools/vanguard at a53b90a"] --> Audit["Traceability and proof checks"]
    Pin --> Matrix["18 verification gates"]
    Matrix --> Ring["Ring-3 servers"]
    Matrix --> Lib["C library and loader"]
    Matrix --> Host["Native compiler"]
```

```mermaid
sequenceDiagram
    participant V as Vanguard
    participant C as CTest
    participant R as Live runner
    V->>C: Select a live gate
    C->>R: Require VictoriOS and the current compiler
    R->>R: Record the checkout state
    R->>R: Build and test in temporary storage
    R->>R: Compare the checkout state
    R-->>C: Return the result
    C-->>V: Report the test count and exit status
```

## 3. Mathematical and Scientific Formulation

The citation ratio counts requirements with normative references.
The proof inventory counts distinct scripts, harnesses and temporal models.

$$
C = \frac{869}{869} = 1, \qquad N = 9 + 37 + 6 = 52
$$

## 4. Quantitative Findings and Visualisations

![Vanguard submodule diff](figures/2026-12-29-vanguard-verification-update-diff-profile.svg)

```mermaid
xychart-beta
    title "Proof inventory"
    x-axis ["SMT", "BMC", "TLA+"]
    y-axis "Files" 0 --> 40
    bar [9, 37, 6]
```

| Check | Count |
| :--- | ---: |
| Cited requirements | 869 |
| Matrix gates | 18 |
| Mandatory live gates | 3 |

## 5. Verification Evidence

The Fedora profile uses the pinned host tools and the project manifest.
Run `CENTURION_TOOLCHAIN=fedora bash tools/check_gates.sh` with a trusted VictoriOS checkout.
All 14 steps passed. A host restart required a fresh coverage run from step 11.
Both CTest runs passed all 73 tests, including the kernel boot and three mandatory live gates.
The matrix passed all 18 gates across 11 categories without waivers.
The external suite recorded 5071 passes and 11385 expected failures, with no regressions or crashes.
The assurance audit recorded seven items and no blockers.

## 6. Risks, Limitations, and Trade-Offs

Live tests require QEMU, UEFI firmware and a stable VictoriOS checkout.
A change to that checkout during a test invalidates the result.
To restore the previous verifier, revert this commit and run `git submodule update --init tools/vanguard`.
