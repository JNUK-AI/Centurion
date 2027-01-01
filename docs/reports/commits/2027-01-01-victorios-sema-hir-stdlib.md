# VictoriOS C++23 front-end and standard library fixes

## Executive summary

This change fixes semantic analysis, intermediate lowering, and standard library issues uncovered while compiling VictoriOS `vsh` and `vtop` with `ccc -O2`. It persists resolved member-initialiser constructors, evaluates conditional `explicit` and `noexcept` expressions on member templates, and fixes template-only constructor direct initialisation. It also adds targeted regressions and resolves all Clean Code and `MISRA` C++:2023 findings across `82` modified files. All `57` runnable unit tests, documentation warning builds, formatting, `DAG`, `ASD-STE100`, and `code-standards` gates pass.

## Behaviour

```mermaid
flowchart LR
    Parse["Parser"] --> Sema["Sema (explicit, noexcept, init)"]
    Sema --> HIR["HIR (MemberInit ctor)"]
    HIR --> SSA["SSA (-O2)"]
    SSA --> ELF["ELF64 Output"]
```

## Quantitative analysis

Across `82` modified files, the change adds `3361` lines and removes `400` lines:

$$\Delta L = L_{\text{added}} - L_{\text{deleted}} = 3361 - 400 = 2961$$

$$\text{Total churn} = L_{\text{added}} + L_{\text{deleted}} = 3361 + 400 = 3761$$

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `include/compiler` | 2 | +2 | -0 | 2 |
| `src/compiler` | 60 | +2229 | -364 | 2593 |
| `stdlib` | 19 | +737 | -36 | 773 |
| `tests` | 1 | +393 | -0 | 393 |

```mermaid
xychart-beta
    title "Total line churn by subsystem"
    x-axis ["src/compiler", "stdlib", "tests", "include/compiler"]
    y-axis "Changed lines" 0 --> 2600
    bar [2593, 773, 393, 2]
```

## Verification evidence

| Check | Result | Notes |
| :--- | :--- | :--- |
| `cmake --build /tmp/centurion-build -j 8` | `PASS` | Clean build with `-DCOMPILER_ENABLE_DOC_WARNINGS=ON` |
| `ctest -L unit` (runnable host tests) | `PASS` | `57/57` passed in `2.56` s including `unit.victorios_regressions` |
| `vanguard.py format` | `PASS` | `332` files WebKit formatted |
| `vanguard.py dag` | `PASS` | Acyclic module dependency graph and library isolation |
| `vanguard.py code-standards` | `PASS` | `python=11, cpp=227, cpp23_exemptions=0, findings=0` |
| `vanguard.py ste100` | `PASS` | `39` files, `417` sentences checked |

- Three host tests (`unit.victorios_ring3_servers`, `unit.victorios_libc_loader`, `unit.victorios_libc_link`) hardcode `/usr/bin/ld.lld`, which sits at `/usr/lib/llvm-19/bin/ld.lld` on this host.
- Object compilation of the `unit.victorios_libc_link` smoke source with `ccc -O2` succeeded with exit code `0`.
- Earlier end-to-end validation with `ccc -O2` and `stdlib/` linked `vtop.elf` and `vsh.elf` and passed `4/4` VictoriOS `QEMU` suites.

## Risks and rollback

- Re-running the three `ld.lld` host tests requires `/usr/bin/ld.lld` or a linker path option in those tests.
- All refactored helpers preserve existing semantics without adding `// clean-allow` or `MISRA` exemptions.
- Reverting this commit restores the previous `ccc` and `stdlib/` implementation cleanly.
