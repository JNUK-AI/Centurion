# Open-Source C++23 Conformance Scorecard (Layer 1 + Layer 2)

- **Generated (UTC):** 2026-12-14 08:39:41 UTC
- **Git SHA:** `949611d`
- **Compiler:** `/home/jon/Documents/Code/JNUKAi/standard/build/posixcc`
- **Overall Evaluated:** 1045 / 5685 (18.38%) | XFAIL: 4640 | Regressions: 0 | Crashes: 0 | Skipped: 91

## Suite Summary

| Suite | Evaluated | Passed | Pass % | XFAIL | Regressions | Crashes | Timeouts | Skipped |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `clang-cxx` | 872 | 622 | 71.33% | 250 | 0 | 0 | 1 | 22 |
| `gcc-cpp23` | 223 | 87 | 39.01% | 136 | 0 | 0 | 0 | 17 |
| `libcxx-stdlib[host-header-audit]` | 2295 | 190 | 8.28% | 2105 | 0 | 0 | 0 | 26 |
| `libcxx-stdlib[posixcc]` | 2295 | 146 | 6.36% | 2149 | 0 | 0 | 3 | 26 |

## Breakdown: `clang-cxx`

| Bucket (Clause / Header) | Evaluated | Passed | Pass % | XFAIL | Crashes | Skipped |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `basic` | 59 | 39 | 66.10% | 20 | 0 | 3 |
| `class` | 53 | 44 | 83.02% | 9 | 0 | 2 |
| `class.access` | 14 | 12 | 85.71% | 2 | 0 | 0 |
| `class.derived` | 19 | 15 | 78.95% | 4 | 0 | 0 |
| `conv` | 7 | 2 | 28.57% | 5 | 0 | 0 |
| `cpp` | 1 | 1 | 100.00% | 0 | 0 | 1 |
| `dcl` | 3 | 3 | 100.00% | 0 | 0 | 1 |
| `dcl.dcl` | 98 | 77 | 78.57% | 21 | 0 | 0 |
| `dcl.decl` | 70 | 51 | 72.86% | 19 | 0 | 0 |
| `drs` | 67 | 41 | 61.19% | 26 | 0 | 3 |
| `except` | 21 | 15 | 71.43% | 6 | 0 | 0 |
| `expr` | 100 | 80 | 80.00% | 20 | 0 | 0 |
| `lex` | 23 | 15 | 65.22% | 8 | 0 | 0 |
| `module` | 19 | 8 | 42.11% | 11 | 0 | 11 |
| `over` | 57 | 36 | 63.16% | 21 | 0 | 0 |
| `special` | 45 | 31 | 68.89% | 14 | 0 | 0 |
| `stmt.stmt` | 9 | 8 | 88.89% | 1 | 0 | 1 |
| `temp` | 207 | 144 | 69.57% | 63 | 0 | 0 |

## Breakdown: `gcc-cpp23`

| Bucket (Clause / Header) | Evaluated | Passed | Pass % | XFAIL | Crashes | Skipped |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `cpp23` | 223 | 87 | 39.01% | 136 | 0 | 17 |

## Breakdown: `libcxx-stdlib[host-header-audit]`

| Bucket (Clause / Header) | Evaluated | Passed | Pass % | XFAIL | Crashes | Skipped |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `algorithm` | 307 | 5 | 1.63% | 302 | 0 | 0 |
| `array` | 51 | 11 | 21.57% | 40 | 0 | 0 |
| `bit` | 17 | 1 | 5.88% | 16 | 0 | 0 |
| `cassert` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `cmath` | 12 | 1 | 8.33% | 11 | 0 | 0 |
| `compare` | 16 | 2 | 12.50% | 14 | 0 | 0 |
| `concepts` | 36 | 1 | 2.78% | 35 | 0 | 0 |
| `coroutine` | 25 | 0 | 0.00% | 25 | 0 | 0 |
| `cstddef` | 28 | 6 | 21.43% | 22 | 0 | 0 |
| `cstdint` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `cstdio` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `cstdlib` | 10 | 0 | 0.00% | 10 | 0 | 0 |
| `cstring` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `exception` | 19 | 1 | 5.26% | 18 | 0 | 0 |
| `expected` | 87 | 5 | 5.75% | 82 | 0 | 0 |
| `functional` | 162 | 20 | 12.35% | 142 | 0 | 8 |
| `iterator` | 310 | 25 | 8.06% | 285 | 0 | 0 |
| `limits` | 37 | 1 | 2.70% | 36 | 0 | 0 |
| `memory` | 207 | 25 | 12.08% | 182 | 0 | 1 |
| `new` | 58 | 9 | 15.52% | 49 | 0 | 0 |
| `numeric` | 44 | 13 | 29.55% | 31 | 0 | 11 |
| `optional` | 86 | 6 | 6.98% | 80 | 0 | 0 |
| `span` | 43 | 9 | 20.93% | 34 | 0 | 2 |
| `string` | 229 | 4 | 1.75% | 225 | 0 | 3 |
| `string_view` | 93 | 6 | 6.45% | 87 | 0 | 0 |
| `type_traits` | 157 | 12 | 7.64% | 145 | 0 | 1 |
| `typeinfo` | 5 | 0 | 0.00% | 5 | 0 | 0 |
| `utility` | 169 | 22 | 13.02% | 147 | 0 | 0 |
| `vector` | 83 | 5 | 6.02% | 78 | 0 | 0 |

## Breakdown: `libcxx-stdlib[posixcc]`

| Bucket (Clause / Header) | Evaluated | Passed | Pass % | XFAIL | Crashes | Skipped |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `algorithm` | 307 | 3 | 0.98% | 304 | 0 | 0 |
| `array` | 51 | 9 | 17.65% | 42 | 0 | 0 |
| `bit` | 17 | 1 | 5.88% | 16 | 0 | 0 |
| `cassert` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `cmath` | 12 | 1 | 8.33% | 11 | 0 | 0 |
| `compare` | 16 | 2 | 12.50% | 14 | 0 | 0 |
| `concepts` | 36 | 1 | 2.78% | 35 | 0 | 0 |
| `coroutine` | 25 | 0 | 0.00% | 25 | 0 | 0 |
| `cstddef` | 28 | 6 | 21.43% | 22 | 0 | 0 |
| `cstdint` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `cstdio` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `cstdlib` | 10 | 0 | 0.00% | 10 | 0 | 0 |
| `cstring` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `exception` | 19 | 1 | 5.26% | 18 | 0 | 0 |
| `expected` | 87 | 0 | 0.00% | 87 | 0 | 0 |
| `functional` | 162 | 20 | 12.35% | 142 | 0 | 8 |
| `iterator` | 310 | 9 | 2.90% | 301 | 0 | 0 |
| `limits` | 37 | 0 | 0.00% | 37 | 0 | 0 |
| `memory` | 207 | 20 | 9.66% | 187 | 0 | 1 |
| `new` | 58 | 5 | 8.62% | 53 | 0 | 0 |
| `numeric` | 44 | 13 | 29.55% | 31 | 0 | 11 |
| `optional` | 86 | 7 | 8.14% | 79 | 0 | 0 |
| `span` | 43 | 9 | 20.93% | 34 | 0 | 2 |
| `string` | 229 | 3 | 1.31% | 226 | 0 | 3 |
| `string_view` | 93 | 6 | 6.45% | 87 | 0 | 0 |
| `type_traits` | 157 | 8 | 5.10% | 149 | 0 | 1 |
| `typeinfo` | 5 | 0 | 0.00% | 5 | 0 | 0 |
| `utility` | 169 | 19 | 11.24% | 150 | 0 | 0 |
| `vector` | 83 | 3 | 3.61% | 80 | 0 | 0 |
