# Centurion C++23 random number conformance

## 1. Executive Summary

Centurion passes all 491 external random number tests. The Clang audit of the same project headers also passes all 491 tests.
The changes recover 58 compiler-specific cases, 39 shared cases and two additional host cases.
The test selection and the passing baseline remain unchanged.
The complete external run passed 6,201 of 16,456 evaluations (37.68%).
It recorded zero regressions, zero compiler crashes and zero runtime crashes.
Four evaluations outside the random number tests timed out.

## 2. Architectural and Behavioural Analysis

Template lookup now recognises local aliases in functional casts.
Substitution retains the signedness of integer arguments and the values of directly initialised local constants.
The compiler checks trailing return types with the function parameters in scope.
Overload resolution discards a candidate if return type resolution fails.
It retains braced operands when it ranks initialiser list conversions.
Array overloads of both size functions keep sized ranges valid after substitution.

The random number engines now consume seed sequences and transfer state through streams.
A Mersenne engine advances one state word per draw.
Each circular buffer writes its oldest word first.
Extraction uses a temporary engine to protect the current sequence when input ends early.
Weighted distributions preserve normalised weights and interval boundaries.

```mermaid
flowchart LR
    Input[Seed words] --> Engine[Engine state]
    Engine --> Draw[Next draw]
    Engine --> Text[Ordered stream words]
    Text --> Copy[Restored state]
    Copy --> Check[Compare future draws]
    Draw --> Check
```

## 3. Mathematical and Scientific Formulation

For a closed interval, let the unsigned difference between the endpoints be the span.
The sampler draws the minimum number of bits that can represent this span.
It rejects a draw above the span.
The two-word implementation compares the high words before the low words.

$$
s=b-a,\qquad k=\lceil\log_2(s+1)\rceil,\qquad
\Pr[X=x\mid X\leq s]=\frac{1}{s+1}.
$$

A zero span consumes no engine bits.
The congruential transition reduces wide products by successive doubling.
Each addition compares the first residue with the distance from the second residue to the modulus.

$$
(x+y)\bmod m =
\begin{cases}
x-(m-y) & x\geq m-y,\\
x+y & x<m-y.
\end{cases}
$$

The binomial sampler uses successive probability masses for small expected counts.
Geometric waiting times skip unsuccessful trials for larger counts.
The Poisson sampler uses transformed rejection for large means.

## 4. Quantitative Findings and Visualisations

| Evaluation | Previous passes | Current passes | Gain |
| --- | ---: | ---: | ---: |
| Centurion | 394 | 491 | 97 |
| Clang header audit | 450 | 491 | 41 |
| Both modes | 844 | 982 | 138 |

The previous working tree measured 6,044 passes across the same 16,456 evaluations.
This comparison combines the previous random number rerun with the earlier results for the other headers.
The current run recovered 157 passes and retained every previous pass.
The separate checked-in baseline contains 5,052 passes.
The current score exceeds that baseline by 1,149 passes.

```mermaid
pie title Recovered Centurion cases
    "Compiler-specific" : 58
    "Shared with the host audit" : 39
```

## 5. Verification Evidence

The external runner compares each result with the unchanged baseline.
The [scorecard](../../dashboard/conformance_scorecard.md) records the full suite.
The [coverage dashboard](../../dashboard/index.html) reports the instrumented tests.

The local tests cover partial engine cycles, distribution parameters, integer widths and failed substitutions.
The extended integer test checks a 99-bit subtract-with-carry draw.
Clang and GCC provided independent host oracles for the project headers.
The three compilers produced the same first four full-width uniform samples.

## 6. Risks, Limitations and Trade-offs

The full external run allows 150 seconds per process.
The negative binomial evaluation exceeded 60 seconds in an earlier run.
The before and after counts include changes in execution time.

Centurion supplies two-word library aliases for extended integer sampling.
The native compiler representation of the separate double-width integer keyword remains 64 bits.
The library aliases do not establish native calling convention support.
The device token constructor retains the existing deterministic source and reports zero entropy.
