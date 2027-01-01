![Centurion emblem](docs/assets/centurion-emblem.webp)

# Centurion — Sovereign C++23 x86-64 Compiler (`ccc`)

**Centurion** (`ccc`) is a work-in-progress, clean-room **C++23** (`ISO/IEC 14882:2024`) compiler for **x86-64** (`x86_64-unknown-victorios`).
It runs on `linux-amd64` hosts today.
We build it to compile [VictoriOS](https://github.com/JNUK-AI/VictoriOS) and run directly inside VictoriOS.

---

## Motivation

[VictoriOS](https://github.com/JNUK-AI/VictoriOS) needs a sovereign C++23 compiler with zero third-party compiler dependencies.
Centurion does not link or adapt code from LLVM, Clang, GCC, or EDG.
That independence lets VictoriOS build its kernel and userspace from owned source and eventually self-host natively.

Centurion is an active work in progress.
VictoriOS drives its development priorities, feature ordering, ABI decisions, and standard library coverage.
When VictoriOS needs a C++23 feature, diagnostic, or ABI fix, Centurion implements and verifies that slice next.

---

## What Centurion Provides

* **Clean-Room Vertical Stack:** Owns the preprocessor, lexer, parser, semantic analyser, HIR/SSA optimiser, x86-64 encoder, ELF64 writer, and C++23 runtime.
* **Dual Target Modes:** Supports freestanding kernel builds (`-mno-red-zone`, `-mcmodel=kernel`, `-fno-exceptions`, `-fno-rtti`) and hosted userspace binaries.
* **Core ABI Compliance:** Implements the System V AMD64 ABI, LP64 data layout, Itanium C++ ABI, and ELF64 object emission.
* **Core C++23 Language Support:** Implements classes, inheritance, virtual dispatch, RTTI, exceptions, templates, concepts, `constexpr`/`consteval`, lambdas, stackless coroutines, and modules (`BMI1`).
* **Sovereign Standard Library:** Provides `106` C++23 headers and `23` Annex D headers in [stdlib/](stdlib/), isolated from compiler internals.
* **Deterministic Self-Hosting:** Passes three-stage bootstrapping across `166/166` translation units at `-O2` with matching Stage 2 and Stage 3 SHA-256 digests.
* **Verified Baseline:** Passes `59/59` dual-toolchain CTest suites, Vanguard `v1.3.0` formal gates (`772` `SysML` v2 requirements, `9` SMT, `6` `TLA+`, `36` `ESBMC`), and `0` `code-standards` findings.
* **External Conformance Snapshot:** Scores `5,052 / 16,456` (`30.70%`) strict passes with `0` ICEs and `0` runtime crashes. See [docs/dashboard/conformance_scorecard.md](docs/dashboard/conformance_scorecard.md).

---

## What Remains To Be Done

* **Core C++23 Language Closure:** Close remaining template, coroutine, overload, exception, and explicit-specialisation gaps. Layer 1 pure-ISO pass rate is currently `52.89%`.
* **Standard Library Conformance:** Raise `libcxx-stdlib` pass rate under `ccc` above `18.38%` with `0` runtime crashes remaining.
* **Backend and Optimiser Maturity:** Add stronger SSA optimisations, faster register allocation, faster self-hosted compile times, full DWARF debug info, and native linking.
* **CLI and Driver Ergonomics:** Expand GCC and Clang flag compatibility and add standard `--help` output.
* **Full Test-Matrix Closure:** Close remaining compiler-specific gaps while `usability` and `accessibility` waivers track the native ELF CLI boundary.

---

## Building and Verification

Configure and build with CMake and Ninja:

```bash
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/clang++ -DCOMPILER_ENABLE_DOC_WARNINGS=ON
cmake --build build
```

### Local verification

Each tier builds the Clang targets incrementally and reports elapsed time in milliseconds.

| Command | Checks |
| --- | --- |
| `tools/check_gates.sh quick` | Unit tests affected by local changes |
| `tools/check_gates.sh dev` | All unit, ISO, resilience, oracle, runner and source smoke tests |
| `tools/check_gates.sh integration` | Development checks, formatting, dependency checks, coding standards and all live VictoriOS tests |

Use `dev --changed` to focus the unit tests. Both `quick` and `dev` accept `--module sema` or another compiler module.
Module selection follows transitive library dependencies. It ignores other local changes.

The change filter reads tracked edits against `HEAD` and new files that Git reports.
Ninja supplies the source, header and link dependencies.
A clean tree, unknown inputs or missing dependency data retain the whole tier.
Script tests and other test categories stay in their selected tier.
Use `dev` for changes to runtime data and the standard library.

Use `integration --header random` to add the matching external library tests.
Fetch the external suites first. The filter matches bucket substrings.
Find the results in `build/local-conformance.json`, `build/local-conformance.md` and `build/local-failures.json`.

### Mandatory merge verification

Run `tools/check_gates.sh merge` before every merge. Require all 14 gates to pass on the candidate revision.
Local checks cannot supply merge evidence. The merge command rejects test filters.
The default command and `full` run the same complete schedule.

```bash
bash tools/check_gates.sh
```

The default profile uses [Debian tool pins](verification/toolchain.lock).
On Fedora 44, select the [Fedora tool pins](verification/toolchain.fedora.lock) explicitly.
Use Clang and `LLD` 22.1.8, Python 3.14 for `Z3` and `clang-format` 21.1.8 on `PATH`.

Place Doxygen 1.9.8 on `PATH`. Version 1.16.1 reports duplicate bindings for imported functions.
The script derives `build/vanguard-fedora.toml` from the project manifest.
It selects the Fedora lock and resolves Doxygen on `PATH`.

```bash
CENTURION_TOOLCHAIN=fedora bash tools/check_gates.sh
```

The gate script runs up to four independent CTest cases concurrently.
Set `CTEST_PARALLEL_LEVEL` from 1 to 8 to change this limit.
Each live VictoriOS test and the compiler bootstrap run alone.
Each bootstrap stage compiles up to eight translation units concurrently.
The [manifest](vanguard.toml) sets separate limits for proofs, coverage, sanitisers and Doxygen.

The merge runner splits the build budget between Clang and GCC when at least two workers are available.
It also checks coding standards while Doxygen runs. The language check waits for Doxygen.
Set `CENTURION_PARALLEL_GATES=0` to run these gates in sequence.

Vanguard uses four formatting workers. The code standards and Doxygen gates cache Clang analysis results.
Clang lists active dependencies before each lookup. Vanguard checks dependency contents and the analysis settings.

A failed scan triggers fresh analysis. Set `VANGUARD_NO_CACHE=1` to bypass Vanguard caches.
The proof worker limit stays at two. Live boots and instrumented tests still run independently.

The bootstrap stores objects in `.cache/bootstrap` after the fixed point and both smoke tests pass.
Set `CENTURION_BOOTSTRAP_CACHE` to a trusted local directory or set it to an empty string to disable reuse.

The bootstrap checks compiler, runtime, flags, input names, dependency contents and object hashes on each run.
Missing or invalid evidence causes recompilation. Both stages always link and run their smoke tests.
The coverage build always runs the instrumented compiler on all translation units.

Run `bash tools/benchmark_gates.sh` for two local merge runs with an empty and then a populated bootstrap cache.
The script keeps build directories and records timings, hashes and reports under `build/gate-benchmark.*`.

Builds and tests run locally by default. With CMake 3.29 or later, set `CENTURION_WORKER_LAUNCHER` to an absolute executable path before configuration.
Use only trusted workers with the same toolchain and shared paths.

The launcher receives the original command and arguments. It must preserve the working directory, environment, output and exit status.

It can dispatch host C++ compilation and eligible test executables. Coverage, live tests and bootstrap commands stay local.
Unset the variable and configure again to remove the launcher.

The standard CTest stage records a unique JUnit report in `build/verification`.
The merge script passes its receipt directly to the test matrix.
The matrix can reuse Ring 3, libc and native Centurion smoke results from that invocation.
It checks the source, configuration, executables, test definitions, environment, toolchain, VictoriOS checkout and boot image.
A missing or stale receipt triggers fresh execution. The coverage build always runs its own tests.

Look for `[REUSE]` in the matrix log. Each entry gives the original duration.
The manifest binds the JUnit report to the matrix results.
The `[custom.ctest_reuse]` table lists eligible gates and external inputs.
Only the generated dashboard page and metrics can change between the standard tests and the matrix.

Each full run updates the tracked dashboard before it executes the test matrix.
Keep the VictoriOS checkout unchanged throughout verification.
The SysML gate always runs the formal proofs and checks test coverage of requirements.
It reuses the matrix only when Vanguard validates the gate results, run manifest and evidence hashes.
Look for `Reused provenance-verified test matrix report` in the log.
If validation fails, Vanguard runs the matrix again.

### Live kernel smoke test

The runner checks `../VictoriOS` and then `../victorios`.
Set `CCC_VICTORIOS_ROOT` to select another checkout. The `--victorios` option takes priority.
Run the following command to require a checkout and test both boot modes.

```bash
python3 tools/verify_victorios_kernel.py --require-victorios
```

The runner reads one literal `set(KERNEL_CPP_UNITS ...)` from the top-level VictoriOS `CMakeLists.txt`.
It compiles `MemoryOps.cpp` separately before the listed units.
Keep the list explicit. Duplicate names, missing files and computed entries stop verification.

### Live Ring-3 smoke test

Vanguard requires a trusted VictoriOS checkout for the `smoke_ring3_live` gate.
Set `CCC_VICTORIOS_ROOT` if the checkout is outside the sibling paths above.
If the checkout is absent or changes during the run, the gate fails.
Run the gate's CTest case after configuring and building Centurion.

```bash
ctest --test-dir build -R '^smoke\.victorios_live_ring3$' --no-tests=error --output-on-failure
```

The runner follows the boot image file mappings to the link commands and their object producers.
It keeps the configured object order and entry symbols. Centurion supplies the compiler and linker flags.
The runner checks the sibling checkout for changes, including edits to files with pending changes.

CTest runs the combined kernel and server build serially with a 900 s timeout.
It checks stack guards, single-core boot, four-core boot and the `XCU` utility suite.
The separate `smoke_freestanding` gate retains source discovery and kernel checks.
For a compile-only diagnostic, run `python3 tools/verify_victorios_ring3.py --require-victorios --mode compile`.

### Live `libc` and dynamic-loader smoke test

Vanguard requires a trusted VictoriOS checkout for the `smoke_libc_live` gate.
Set `CCC_VICTORIOS_ROOT` if the checkout is outside the sibling paths above.
Run the gate's CTest case after configuring and building Centurion.

```bash
ctest --test-dir build -R '^smoke\.victorios_live_libc$' --no-tests=error --output-on-failure
```

The runner derives all assembly, C, static C++23, and `-fPIC` C++23 units from VictoriOS CMake.
It compiles the `60` `libc`, `libm`, and dynamic-loader units at `-O2` against sovereign `stdlib/` headers.
It links `libc.a`, `libm.a`, `libc_pic.a`, `libc.so`, `ld-victorios.so`, and the smoke binaries with `ld.lld`.
It checks `STV_HIDDEN` exports, `0 B` red zone, single-core boot, four-core boot, and the `XCU` utility suite.
The separate `smoke_freestanding` gate tests source discovery without a sibling checkout.

### Live native `ccc` smoke test

Vanguard requires a trusted VictoriOS checkout for the `smoke_native_ccc_live` gate.
Set `CCC_VICTORIOS_ROOT` if the checkout is outside the sibling paths above.
Run the gate's CTest case after configuring and building Centurion.

```bash
ctest --test-dir build -R '^smoke\.victorios_live_native_ccc$' --no-tests=error --output-on-failure
```

The runner cross-compiles all `166` Centurion C++23 translation units targeting `x86_64-unknown-victorios` at `-O2`.
It links a stripped static `ccc.elf` against fresh `ccc`-built VictoriOS `libc.a` and `libm.a`.
It boots VictoriOS in QEMU, runs `/bin/ccc` natively on freestanding and hosted C++23 sources, and verifies output parity.

### External conformance

Run external C++23 conformance suites against [tests/conformance/baseline.json](tests/conformance/baseline.json):

```bash
python3 tools/fetch_conformance_suites.py --suites all
python3 tools/run_conformance.py --check-regressions
```

---

## Engineering Standards

Every artefact in this repository follows Vanguard `v1.3.0`:

| Requirement | Enforcement Gate |
| :--- | :--- |
| **`SysML` v2 and Proof Hygiene** | `syster` validation, `VanguardNormative`, leaf-only granularity, and linked `BMC` headers |
| **Clean Code and MISRA C++:2023** | `vanguard.py code-standards` (`CC-009` `<= 800` lines, Clang AST, `compiler::<mod>` namespaces) |
| **Manifest Schema and DAG Isolation** | Fail-closed `vanguard.toml` schema, acyclic module graph, and `[[dag.library_isolation]]` |
| **Doxygen and STE100** | `WARN_AS_ERROR=YES`, `HAVE_DOT=YES`, British English, metric SI units, and short sentences |
| **Testing and Sanitisers** | Dual-toolchain CTest, differential oracles, `gcov` thresholds, `ASan`/`UBSan`, and `libFuzzer` |
| **C++23 and WebKit Style** | `-std=c++23 -Wall -Wextra -Wpedantic -Werror` and `clang-format -style=file` |

---

## Project Documents

* [PLAN.md](PLAN.md) — `SysML` v2 formal verification and conformance roadmap.
* [ARCHITECTURE.md](ARCHITECTURE.md) — Sovereign architecture blueprint, DAG, and IR verifier design.
* [AGENTS.md](AGENTS.md) — Operating rules, escalation triggers, and agent roles.
* [CONTRIBUTING.md](CONTRIBUTING.md) — Commit convention, reports, and traceability trailers.
* [verification/tcb_assumptions.md](verification/tcb_assumptions.md) — Explicit Trusted Computing Base assumptions.
* [verification/toolchain.lock](verification/toolchain.lock) — SHA-256 and version pins for formal tools.
* [docs/dashboard/index.html](docs/dashboard/index.html) — Interactive documentation and coverage dashboard.

---

## Licence

This project uses the MIT Licence. See [LICENSE](LICENSE).

---

## Naming

Centurion honours `HMS` Centurion, a Royal Navy battleship (1911), and reflects disciplined command over every stage of compilation.
