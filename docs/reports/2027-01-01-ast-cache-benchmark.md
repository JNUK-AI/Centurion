# Centurion verification with compiler dependency tracking

## Executive summary

Both runs passed all 14 gates. Gates 7–9 took 9.199 seconds warm, down from 59.711 seconds in the previous publication check.
The complete warm suite took 169.050 seconds longer than that earlier run.
The measurements establish a local improvement for the analysis gates. They do not establish an overall speedup over the previous pin.

## Configuration

Centurion used the working changes on `e616035` and Vanguard `8501c5468d192b678c891cf2e3359aaabddbb0b3`.
The host used the Fedora lock and VictoriOS `4493203e5aad5e8761c5ce030f1542e70174ae90`.
The current settings use four formatting workers, two proof workers and four CTest workers.
Vanguard enables its persistent Clang workers when it selects the libclang backend.
The manifest enables AST caching for code standards and Doxygen only. Both checks use the compiler dependency list.
A failed scan forces fresh analysis. Cache schema version two excludes old records.

The local command was `CENTURION_TOOLCHAIN=fedora CMAKE_BUILD_PARALLEL_LEVEL=5 bash tools/benchmark_gates.sh` with the pinned tools and VictoriOS checkout.
The first run started with empty bootstrap and AST caches. It ran the independent gates sequentially.
The second run used the populated caches and concurrent gates. Both retained existing build directories.
The script creates a fresh bootstrap cache on each invocation. For a cold AST measurement, start with an empty Vanguard AST cache too.

## Quantitative results

All durations use seconds. The previous column uses the earlier warm publication check with Vanguard `4c2464a`.
Host load and execution order varied. Each column represents a single run.

| Gates | Previous warm | Cold | Warm |
|---|---:|---:|---:|
| 1–2 Formatting and directives | 1.716 | 0.604 | 0.631 |
| 3 Dependency graph | 0.200 | 0.220 | 0.187 |
| 4–5 Host builds | 0.210 | 0.398 | 0.182 |
| 6 Standard tests | 998.796 | 1899.913 | 1068.183 |
| 7–9 Doxygen, language and code standards | 59.711 | 75.732 | 9.199 |
| 10 Coverage | 1321.351 | 2094.727 | 1479.578 |
| 11 Test matrix | 308.008 | 304.981 | 320.623 |
| 12 Formal verification | 111.831 | 69.586 | 73.898 |
| 13 Sanitisers and fuzzing | 75.405 | 68.473 | 93.725 |
| 14 Commit report | 0.140 | 0.206 | 0.215 |
| **Total elapsed** | **2877.380** | **4514.851** | **3046.430** |

The current pair saved 1468.421 seconds (32.52%). This includes bootstrap reuse and parallel scheduling.
The two bootstrap checks alone fell from 2186.82 to 603.04 seconds.
Compared with the previous warm run, gates 6 and 10 together took 227.614 seconds longer.
The warm coverage bootstrap accounted for 106.90 seconds of that increase.

## Verification evidence

Each run passed 74 standard and 74 coverage tests, including kernel, Ring 3, libc and native Centurion boots.
Both matrix runs passed all 18 checks across 11 categories without waivers. Vanguard verified 938 requirement traces.
The compiler hashes, runtime hashes, test inventories and corresponding bootstrap fixed points matched across runs.
The warm standard stages each reused 155 of 166 objects. The coverage build used the instrumented compiler on every source.
Both runs reported zero code standards findings and full documentation for 1859 declarations.

The AST cache held 165 code standards entries and one public header translation unit for Doxygen.
Both cache files retained their cold hashes after the warm run.
Separate component tests took 50.645 seconds cold and 7.180 seconds warm for code standards.
Doxygen took 19.054 seconds cold and 3.764 seconds warm.
Vanguard passed 451 tests, its 11-category matrix and formal checks with the frozen consumer fixtures.
The Centurion runner passed 14 scheduling tests.
