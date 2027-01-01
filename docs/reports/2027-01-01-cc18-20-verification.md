# CC-18 to CC-20 verification

## Executive summary

Centurion gained 142 strict passes and 103 ISO passes over CC-17. Each package retained every previous strict pass.
The suite evaluated 16,456 cases and skipped 231. The ISO subset excludes host headers and contains 9,286 cases.

| Stage | Strict passes | Gain | ISO passes | Expected failures | Timeouts | Merge time |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| CC-17 baseline | 6,221 | — | 3,518 | 10,235 | 3 | — |
| CC-18 comparisons | 6,238 | 17 | 3,532 | 10,218 | 3 | 4,354 s |
| CC-19 coroutines | 6,284 | 46 | 3,572 | 10,172 | 1 | 4,502 s |
| CC-20 allocation | 6,363 | 79 | 3,621 | 10,093 | 1 | 4,184 s |

## Scope and remaining work

- CC-18 changed comparison candidate rewriting, defaulted comparisons and null pointer diagnostics. The original queue now passes 13 of 46 cases.
  The remaining cases include 18 semantic rejections, ten syntax errors and five missing diagnostics.
- CC-19 changed frame storage, promise construction, suspension, resumption and await operator handling. The original queue now passes 43 of 162 cases.
  There are 68 semantic rejections, 22 missing diagnostics, 11 syntax errors, seven code generation or link failures and 11 assertion aborts.
  Three yield cases now reach assertions after earlier compilation failures. Investigate co-yield-06, co-yield-08 and co-yield-09 first.
- CC-20 corrected allocation replacement, array storage, alignment, global reference binding, shared ownership and locale facet lifetime.
  All 26 original cases passed in isolation and in the full suite. None crashed or aborted.

The runner reported zero crashes and zero regressions at each stage. It counts assertion aborts separately.
The remaining timeout affects `stringstream.members/gcount.pass.cpp`. See the [scorecard](../dashboard/conformance_scorecard.md) and [failure list](../dashboard/conformance_failures.json).

## Verification method

Each stage ran the complete conformance suite with six workers and a 150 s timeout. The baseline remained unchanged.
Each stage passed all 14 merge gates, including 74 standard tests and 74 coverage tests.
Both runs included the live VictoriOS kernel, Ring-3, libc and native compiler checks.
The merge times exclude the separate conformance run. The compiler and runtime object hashes matched before and after verification.
The commit report gate checked the existing HEAD.

Clang and GCC independently passed the positive comparison example, three coroutine tests and five storage tests.
Vanguard routed bounded failure classification to Qwen3.8-27B on the Mac Studio.
Independent review accepted two compile classifications and one link classification. Codex handled runtime classification after a fixture mismatch.
The linker reported duplicate allocation symbols. Codex retained responsibility for implementation, semantic review and verification.
