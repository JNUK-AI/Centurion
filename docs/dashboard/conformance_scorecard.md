# Open-Source C++23 Conformance Scorecard (Layer 1 + Layer 2)

- **Generated (UTC):** 2026-12-14 09:00:20 UTC
- **Git SHA:** `61f619b`
- **Compiler:** `/home/jon/Documents/Code/JNUKAi/standard/build/posixcc`
- **Overall Evaluated:** 1126 / 5685 (19.81%) | XFAIL: 4559 | Regressions: 0 | Crashes: 0 | Skipped: 91

## Suite Summary

| Suite | Evaluated | Passed | Pass % | XFAIL | Regressions | Crashes | Timeouts | Skipped |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `clang-cxx` | 872 | 622 | 71.33% | 250 | 0 | 0 | 0 | 22 |
| `gcc-cpp23` | 223 | 90 | 40.36% | 133 | 0 | 0 | 0 | 17 |
| `libcxx-stdlib[host-header-audit]` | 2295 | 253 | 11.02% | 2042 | 0 | 0 | 0 | 26 |
| `libcxx-stdlib[posixcc]` | 2295 | 161 | 7.02% | 2134 | 0 | 0 | 0 | 26 |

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
| `dcl.dcl` | 98 | 78 | 79.59% | 20 | 0 | 0 |
| `dcl.decl` | 70 | 50 | 71.43% | 20 | 0 | 0 |
| `drs` | 67 | 41 | 61.19% | 26 | 0 | 3 |
| `except` | 21 | 14 | 66.67% | 7 | 0 | 0 |
| `expr` | 100 | 79 | 79.00% | 21 | 0 | 0 |
| `lex` | 23 | 15 | 65.22% | 8 | 0 | 0 |
| `module` | 19 | 8 | 42.11% | 11 | 0 | 11 |
| `over` | 57 | 36 | 63.16% | 21 | 0 | 0 |
| `special` | 45 | 31 | 68.89% | 14 | 0 | 0 |
| `stmt.stmt` | 9 | 6 | 66.67% | 3 | 0 | 1 |
| `temp` | 207 | 148 | 71.50% | 59 | 0 | 0 |

## Breakdown: `gcc-cpp23`

| Bucket (Clause / Header) | Evaluated | Passed | Pass % | XFAIL | Crashes | Skipped |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `cpp23` | 223 | 90 | 40.36% | 133 | 0 | 17 |

## Breakdown: `libcxx-stdlib[host-header-audit]`

| Bucket (Clause / Header) | Evaluated | Passed | Pass % | XFAIL | Crashes | Skipped |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `algorithm` | 307 | 9 | 2.93% | 298 | 0 | 0 |
| `array` | 51 | 14 | 27.45% | 37 | 0 | 0 |
| `bit` | 17 | 1 | 5.88% | 16 | 0 | 0 |
| `cassert` | 1 | 1 | 100.00% | 0 | 0 | 0 |
| `cmath` | 12 | 2 | 16.67% | 10 | 0 | 0 |
| `compare` | 16 | 2 | 12.50% | 14 | 0 | 0 |
| `concepts` | 36 | 1 | 2.78% | 35 | 0 | 0 |
| `coroutine` | 25 | 0 | 0.00% | 25 | 0 | 0 |
| `cstddef` | 28 | 10 | 35.71% | 18 | 0 | 0 |
| `cstdint` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `cstdio` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `cstdlib` | 10 | 0 | 0.00% | 10 | 0 | 0 |
| `cstring` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `exception` | 19 | 1 | 5.26% | 18 | 0 | 0 |
| `expected` | 87 | 6 | 6.90% | 81 | 0 | 0 |
| `functional` | 162 | 27 | 16.67% | 135 | 0 | 8 |
| `iterator` | 310 | 27 | 8.71% | 283 | 0 | 0 |
| `limits` | 37 | 1 | 2.70% | 36 | 0 | 0 |
| `memory` | 207 | 38 | 18.36% | 169 | 0 | 1 |
| `new` | 58 | 17 | 29.31% | 41 | 0 | 0 |
| `numeric` | 44 | 13 | 29.55% | 31 | 0 | 11 |
| `optional` | 86 | 11 | 12.79% | 75 | 0 | 0 |
| `span` | 43 | 9 | 20.93% | 34 | 0 | 2 |
| `string` | 229 | 4 | 1.75% | 225 | 0 | 3 |
| `string_view` | 93 | 6 | 6.45% | 87 | 0 | 0 |
| `type_traits` | 157 | 20 | 12.74% | 137 | 0 | 1 |
| `typeinfo` | 5 | 0 | 0.00% | 5 | 0 | 0 |
| `utility` | 169 | 27 | 15.98% | 142 | 0 | 0 |
| `vector` | 83 | 6 | 7.23% | 77 | 0 | 0 |

## Breakdown: `libcxx-stdlib[posixcc]`

| Bucket (Clause / Header) | Evaluated | Passed | Pass % | XFAIL | Crashes | Skipped |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `algorithm` | 307 | 5 | 1.63% | 302 | 0 | 0 |
| `array` | 51 | 9 | 17.65% | 42 | 0 | 0 |
| `bit` | 17 | 1 | 5.88% | 16 | 0 | 0 |
| `cassert` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `cmath` | 12 | 1 | 8.33% | 11 | 0 | 0 |
| `compare` | 16 | 2 | 12.50% | 14 | 0 | 0 |
| `concepts` | 36 | 1 | 2.78% | 35 | 0 | 0 |
| `coroutine` | 25 | 0 | 0.00% | 25 | 0 | 0 |
| `cstddef` | 28 | 5 | 17.86% | 23 | 0 | 0 |
| `cstdint` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `cstdio` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `cstdlib` | 10 | 0 | 0.00% | 10 | 0 | 0 |
| `cstring` | 1 | 0 | 0.00% | 1 | 0 | 0 |
| `exception` | 19 | 1 | 5.26% | 18 | 0 | 0 |
| `expected` | 87 | 0 | 0.00% | 87 | 0 | 0 |
| `functional` | 162 | 21 | 12.96% | 141 | 0 | 8 |
| `iterator` | 310 | 19 | 6.13% | 291 | 0 | 0 |
| `limits` | 37 | 1 | 2.70% | 36 | 0 | 0 |
| `memory` | 207 | 24 | 11.59% | 183 | 0 | 1 |
| `new` | 58 | 7 | 12.07% | 51 | 0 | 0 |
| `numeric` | 44 | 7 | 15.91% | 37 | 0 | 11 |
| `optional` | 86 | 5 | 5.81% | 81 | 0 | 0 |
| `span` | 43 | 9 | 20.93% | 34 | 0 | 2 |
| `string` | 229 | 3 | 1.31% | 226 | 0 | 3 |
| `string_view` | 93 | 6 | 6.45% | 87 | 0 | 0 |
| `type_traits` | 157 | 10 | 6.37% | 147 | 0 | 1 |
| `typeinfo` | 5 | 0 | 0.00% | 5 | 0 | 0 |
| `utility` | 169 | 21 | 12.43% | 148 | 0 | 0 |
| `vector` | 83 | 3 | 3.61% | 80 | 0 | 0 |
