# Engineering Report: Victorios Libc Phase 005 Closure

- **Date:** `2026-12-28`
- **Scope:** `25` non-report file(s), `+895` / `-212` lines (`Delta = +683` LOC)

## 1. Executive Summary

This change closes Stage 3 Phase `005` (`REQ-CPP23-4.1-07`, `L01`, `L02`) for Centurion (`ccc`). It upgrades `tools/verify_victorios_libc.py` to derive all assembly, static C++23, `-fPIC` C++23, and C smoke units from VictoriOS CMake, compile at `-O2` against sovereign `stdlib/` headers, archive `libc.a`, `libm.a`, and `libc_pic.a`, link `libc.so` and `ld-victorios.so` with `ld.lld`, audit `.dynsym` exports, and boot the full stack in QEMU. Live testing exposed two compiler bugs: comma-separated local declarators lost scope inside a synthetic `CompoundStmt`, and the SSA inliner folded away `__attribute__((weak))` hooks at `-O2`. Fixing both bugs restores `28/28` Ring-3 servers, passes UEFI, `-smp 4`, dynamic loading, `dlfcn`, and `89/89` XCU utilities on both Clang and GCC builds with zero edits to `../VictoriOS`, and achieves a matching three-stage `SHA-256` fixed point across `166/166` compiler units. All `866` `SysML` v2 requirements are now traced and verified with zero planned entries.

## 2. Architectural and Behavioural Analysis

Two targeted compiler fixes eliminated the live QEMU blockers:

1. **Transparent Comma-Declarator Scopes (`include/compiler/parse/ASTStmt.hpp`, `src/compiler/parse/ParserStmt*.cpp`, `src/compiler/sema/SemaCoreStmt1.cpp`, `src/compiler/sema/SemaConstEvalStmt.cpp`, `src/compiler/sema/SemaTemplateDeductCloneStmt.cpp`, `src/compiler/hir/HIRStmt.cpp`):** `parseCommaVarDecls` now marks its synthetic `CompoundStmt` with `isTransparentScope = true`. `parseCompoundStmt` splices these declarations into the enclosing block via `appendParsedStatement` (keeping cyclomatic complexity within `CC-004`). Sema, HIR, and `ConstEval` skip scope push and pop for transparent wrappers inside `for`-init clauses.
2. **Explicit-Weak No-Inline Rule (`include/compiler/ssa/SSA.hpp`, `src/compiler/ssa/SSA.cpp`, `src/compiler/ssa/SSAOptimizerMem2RegInline.cpp`):** `SSAFunction::isExplicitWeak` propagates `__attribute__((weak))` from HIR so `isInlineableFunctionHeader` refuses to inline explicit weak hooks such as `__victorios_loader_iterate_dynamic_phdrs`, preserving `R_X86_64_PLT32` interposition.
3. **Stale Bootloader Refresh (`tools/verify_victorios_kernel.py`, `tools/verify_victorios_ring3.py`):** `inject_fresh_bootloader` rebuilds `BOOTX64.EFI` into temporary staging when a cached ESP image predates `BootInfo.hpp` or `boot/uefi/` sources.

```mermaid
flowchart LR
    Commit["Repository Diff"]
    S0["tools (3 files, +494/-157)"]
    Commit --> S0
    S1["tests (3 files, +280/-2)"]
    Commit --> S1
    S2["src (10 files, +60/-33)"]
    Commit --> S2
    S3["(root) (3 files, +42/-3)"]
    Commit --> S3
    S4["models (2 files, +9/-9)"]
    Commit --> S4
    S5["docs (2 files, +8/-8)"]
    Commit --> S5
    Gate["Verification Gates"]
    S0 --> Gate
    S1 --> Gate
    S2 --> Gate
    S3 --> Gate
    S4 --> Gate
    S5 --> Gate
```

```mermaid
sequenceDiagram
    autonumber
    participant Verifier as verify_victorios_libc.py
    participant Ccc as Centurion (ccc -O2)
    participant Lld as ld.lld and ar
    participant Qemu as QEMU (UEFI, SMP-4, XCU)
    Verifier->>Ccc: Compile 57 static and 60 PIC C++23 units
    Ccc-->>Verifier: Verified 0 B red-zone ELF64 objects (650 STV_HIDDEN)
    Verifier->>Lld: Archive libc.a, libm.a, libc_pic.a and link libc.so, ld-victorios.so
    Lld-->>Verifier: 0 HIDDEN leaks in .dynsym, 4/4 DEFAULT exports
    Verifier->>Qemu: Boot fresh kernel.elf, 8 PIE servers, and Stage 3 ramdisk
    Qemu-->>Verifier: UEFI, SMP-4, dynamic loader, dlfcn, and 89/89 XCU pass
```

## 3. Mathematical and Scientific Formulation

For every compiled VictoriOS `libc`, `libm`, and dynamic-loader translation unit $i$, wall-clock time $T_i$, peak resident memory $M_i$, and red-zone access count $R_i$ satisfy:

$$
\max_i T_i \le 0.985\ \text{s} \le 15.0\ \text{s}, \qquad \max_i M_i \le 57\,540\ \text{kB} \le 524\,288\ \text{kB}, \qquad \sum_i R_i = 0
$$

An explicit weak function definition with flag `isExplicitWeak` forbids SSA inlining so interposable symbols retain an `R_X86_64_PLT32` relocation:

$$
\text{inlineEligible}(f) \implies \neg f.\text{isExplicitWeak}
$$

Three-stage self-hosting across all $166$ compiler translation units satisfies the deterministic fixed-point identity:

$$
\operatorname{SHA256}(\text{ccc-stage2}) = \operatorname{SHA256}(\text{ccc-stage3}) = \texttt{dce8e5f1...5f888}
$$

Diff churn statistics across the $25$ non-report files are:

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 895 - 212 = 683
$$

$$
\mu_L = 44.28\ \text{LOC/file}, \qquad \sigma_L = 118.92\ \text{LOC/file}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for victorios-libc-phase-005-closure](figures/2026-12-28-victorios-libc-phase-005-closure-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["tools", "tests", "src", "(root)", "models", "docs"]
    y-axis "Changed Lines" 0 --> 660
    bar [651, 282, 93, 45, 18, 16]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `tools` | 3 | +494 | -157 | 651 |
| `tests` | 3 | +280 | -2 | 282 |
| `src` | 10 | +60 | -33 | 93 |
| `(root)` | 3 | +42 | -3 | 45 |
| `models` | 2 | +9 | -9 | 18 |
| `docs` | 2 | +8 | -8 | 16 |
| `include` | 2 | +2 | -0 | 2 |

| Stage 3 Artefact | Size (`B`) | Audit Result |
| :--- | ---: | :--- |
| `libc.a` | `7129716` | `57/57` static C++23 plus stubs |
| `libm.a` | `538824` | Clean `ar rcs` archive |
| `libc_pic.a` | `8176142` | `60/60` `-fPIC` C++23, `650` `STV_HIDDEN` |
| `libc.so` | `3493600` | `0` `HIDDEN` leaks, `4/4` `DEFAULT` exports |
| `ld-victorios.so` | `837264` | Links and loads `hello_dynamic`, `hello_shared`, `hello_dlfcn` |
| `kernel.elf` | `1298224` | `18/18` Ring-0 units, `0` `XMM` |

## 5. Verification Evidence

- Dual C++23 builds (`build` Clang with `-Wdocumentation`, `build-gcc` GCC): exit `0` (`-Wall -Wextra -Wpedantic -Werror`).
- `ctest --test-dir build -L '^(unit|smoke)$'`: `63/63` passed in `12.24 s` (`58` unit, `5` smoke, `1` performance), including `testCommaSeparatedLocalDecls`, `testSharedObjectPicLinkAndVisibility`, `testWeakHookNotInlinedAtO2`, and `smoke.victorios_libc_sources`.
- `python3 tools/verify_victorios_libc.py --ccc build/ccc --require-victorios --mode all`: exit `0`; `57/57` static (`max_wall=0.722 s`, `max_rss=55176 kB`), `60/60` `-fPIC` (`max_wall=0.985 s`, `max_rss=54916 kB`, `stv_hidden=650`), `libc.so` `.dynsym` audit clean, UEFI single-core, `-smp 4`, `hello_dynamic`, `hello_shared`, `hello_dlfcn`, and `89/89` XCU utilities passed with `../VictoriOS` unchanged.
- `ctest --test-dir build-gcc -R '^smoke\.victorios_live_libc$'`: passed in `233.49 s`.
- `ctest --test-dir build -R '^selfhost\.three_stage_bootstrap$'`: passed in `1487.30 s`; `166/166` TUs (`130.3 s` stage 2, `1346.7 s` stage 3), `19746392 B`, `SHA-256` `dce8e5f1bf9b9634b9f41b612e2bfeaba4759dbbde52f36d920db56f28f5f888`.
- `vanguard.py format`: `296` files passed. `vanguard.py dag`: passed. `vanguard.py code-standards`: `python=9, cpp=227, cpp23_exemptions=0, findings=0`. `vanguard.py doxygen`: `1839` declarations `100%` documented. `vanguard.py ste100`: `37` files, `5638` sentences passed. `vanguard.py sanitisers`: `39/39` files, `3/3` `libFuzzer` targets, and `15/15` `ASan`/`UBSan` suites passed.
- `vanguard.py sysml-verify`: `syster` (`22` files), ABI refinement (`327` enums, `11` LP64 constants), traceability (`866` requirements, `100%` cited, `0` planned), orphan audit (`367` files, `653` symbols, `0` orphans), `9/9` `Z3` SMT, `6/6` `TLA+`, and `37/37` `ESBMC` harnesses with vacuity probes passed.

## 6. Risks, Limitations, and Trade-Offs

- Live gates `smoke_ring3_live` and `smoke_libc_live` require a local VictoriOS checkout (`CCC_VICTORIOS_ROOT` or `../VictoriOS`), `ld.lld`, `lld-link`, and QEMU with `OVMF` firmware.
- `libc/arch/x86_64/*.S` stubs and C99 smoke/XCU `.c` units remain on Clang under `CENTURION-TCB-001`.
- Disabling inlining for explicit-weak functions adds one call instruction per weak hook, which matches C++ interposition semantics with negligible overhead.
- Revert the staged change set to restore the prior `planned` state and remove the `smoke_libc_live` gate.
