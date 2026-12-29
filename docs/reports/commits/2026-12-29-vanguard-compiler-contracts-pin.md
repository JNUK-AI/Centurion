# Engineering Report: Vanguard Compiler Contracts Pin

- **Date:** `2026-12-29`
- **Scope:** `1` non-report file(s), `+1` / `-1` lines (`Delta = +0` LOC)

## 1. Executive Summary

Centurion advances Vanguard from `a53b90a` to `106aa35`. The update includes compiler task contracts, separate assurance traces and a refreshed migration fixture.
The compiler sources and the host tool locks stay unchanged. The verification run uses VictoriOS revision `4493203`.

## 2. Architectural and Behavioural Analysis

```mermaid
flowchart LR
    Pin[Vanguard revision] --> Gates[Centurion verification]
    Gates --> Build[Host builds]
    Gates --> Proofs[SysML and proofs]
    Build --> Kernel[Kernel boot]
    Build --> Ring[Ring 3]
    Build --> Lib[Hosted libc]
    Build --> Native[Native compiler]
```

```mermaid
sequenceDiagram
    participant Host as Centurion host
    participant Sources as VictoriOS checkout
    participant Guest as QEMU
    Host->>Sources: Read build inputs
    Host->>Guest: Boot each test image
    Guest-->>Host: Return serial evidence
```

## 3. Mathematical and Scientific Formulation

Let each indicator equal one when the corresponding mandatory test passes. The live gate requires all three results.
CTest checks the kernel boot separately.

$$
L = I_{\mathrm{Ring3}} I_{\mathrm{libc}} I_{\mathrm{native}} = 1
$$

## 4. Quantitative Findings and Visualisations

![Vanguard revision change](figures/2026-12-29-vanguard-compiler-contracts-pin-diff-profile.svg)

The submodule advances by three commits. The change replaces one Git reference.

## 5. Verification Evidence

Use the Fedora profile and a stable VictoriOS checkout.

```sh
CENTURION_TOOLCHAIN=fedora bash tools/check_gates.sh
python3 -B tools/run_conformance.py --ccc build/ccc --suites all --jobs 4 --check-regressions \
    --out-json build/pin-106aa35-conformance.json --out-md build/pin-106aa35-conformance.md \
    --out-failures build/pin-106aa35-failures.json
```

The Fedora run passed all 14 steps across two invocations. Clang passed 73 tests in 2277.50 s.
The first matrix stopped when KernelIpc.cpp took 19.42 s against the 15 s limit.
After a host restart, verification resumed at step 10 with the same limits.
GCC coverage passed 73 tests in 1810.73 s. Both builds passed bootstrap and the live kernel boot.
Both matrix runs after the restart passed 18 gates across 11 categories without waivers.
The formal run checked 869 cited requirements. Its source digests matched.
The sanitiser and fuzz checks passed.

| Live gate | Final matrix time (s) | Result |
| --- | ---: | --- |
| Ring 3 | 116.972 | Pass |
| libc | 197.044 | Pass |
| Native compiler | 462.195 | Pass |

The external run recorded 5497 passes and 10959 expected failures in 16456 evaluations.
It recorded no regressions or compiler crashes. The results include 24 timeouts and five known runtime crashes in futures tests.

## 6. Risks, Limitations, and Trade-Offs

The live tests require QEMU and UEFI firmware. A change to the sibling checkout invalidates the comparison.
The migration fixture describes a saved dashboard. Use the fresh conformance report to assess this compiler.
To restore the previous revision, revert this commit and run `git submodule update --init tools/vanguard`.
