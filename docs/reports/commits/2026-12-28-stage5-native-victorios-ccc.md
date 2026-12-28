# Engineering Report: Stage 5 Native VictoriOS Hosting

- **Date:** `2026-12-28`
- **Scope:** `18` non-report file(s), `+1492` / `-62` lines (`Delta = +1430` LOC)

## 1. Executive Summary

This change closes Stage 5 (`REQ-CPP23-4.1-08`, `L01`, `L02`) for Centurion (`ccc`) and incorporates all eight correctness-review fixes. It cross-compiles all `166` Centurion C++23 translation units targeting `x86_64-unknown-victorios` at `-O2` against sovereign `stdlib/` headers and fresh `ccc`-built VictoriOS `libc.a` and `libm.a`, links a stripped static `ccc.elf` (`17456880 B`), boots VictoriOS in QEMU, and executes `/bin/ccc` natively inside VictoriOS. Inside QEMU, native `/bin/ccc` compiles both a `.data`/`.bss` program and a `.bss`-only program into executables that exit with code `42` via VictoriOS syscall `4`, and compiles a hosted `<vector>` plus RTTI program whose `objdump -d` disassembly matches the Linux host identically. `ELF64Writer::computeStaticExecLayout` centralises strict W^X, file-bound, and exit-syscall math so `elf64_writer_bmc.cpp` proves the production code directly alongside a new `ELF64Writer` mutation check (`mut_elf64_wx_flags`). Both Clang and GCC toolchains pass with zero edits to `../VictoriOS`.

## 2. Architectural and Behavioural Analysis

Four targeted engineering updates enable hardened native VictoriOS compiler execution:

1. **Shared Production Layout Helper (`include/compiler/x64/ELF64Writer.hpp`, `src/compiler/x64/ELF64Internal.hpp`, `src/compiler/x64/ELF64Writer.cpp`):** `ELF64Writer::computeStaticExecLayout` computes `PF_R|PF_X` and `4096 B`-aligned `PF_R|PF_W` segments (`kExecStartOff = 0xC0`, `kExecTextOffset = 0xD0`). For `.bss`-only binaries, `rwOffset` stays `0` (`<= fileSize`) while `rwVaddr` stays page-aligned at `0x401000`, matching VictoriOS `Elf64.hpp` bounds checks. `appendExecAllocStubs` skips Linux `SYS_mmap` (`9`) and `SYS_munmap` (`11`) stubs on VictoriOS targets.
2. **Target-Aware Exit Syscall (`src/compiler/driver/CompilerDriver.cpp`, `src/compiler/driver/CompilerDriverPipeline.cpp`, `tests/unit/test_phase9_memory_model.cpp`):** `configureTargetInfo` preserves an explicit `linux` target triple in freestanding mode so `-ffreestanding --target=x86_64-unknown-linux-gnu --emit-exe` emits Linux exit syscall `60`, while VictoriOS targets emit `Exit` (`4`).
3. **Production BMC & Mutation Coverage (`verification/bmc/elf64_writer_bmc.cpp`, `vanguard.toml`):** `elf64_writer_bmc.cpp` invokes `ELF64Writer::computeStaticExecLayout` directly on symbolic sizes to prove W^X flags, file bounds, alignment, page disjointness, and syscall mapping. `resilience_source_mutation` adds `mut_elf64_wx_flags`.
4. **Hardened Stage 5 Verifier (`tools/verify_victorios_native_ccc.py`):** Stages `/bin/ccc` (`17456880 B`) in `ramdisk.tar` (`Ext2Alloc.hpp` caps files at `274 kB`) and `stdlib/` plus `libc/include/` (`245` headers) on a `16 MB` `ext2` disk at `/mnt` (`VfsTypes.hpp` caps ramdisk at `512` nodes). Audits enforce file bounds, `p_filesz <= p_memsz`, offset-to-vaddr congruence, pairwise `4096 B` page disjointness, exact `^__RC__=` regex matching, live `.bss`-only execution, unstripped `nm`/`nm -u` checks, `e2fsck -fn`, and disassembly parity.

```mermaid
flowchart LR
    Commit["Repository Diff"]
    S0["tools (1 file, +619/-0)"]
    Commit --> S0
    S1["tests (4 files, +518/-3)"]
    Commit --> S1
    S2["src (4 files, +107/-56)"]
    Commit --> S2
    S3["models (4 files, +93/-0)"]
    Commit --> S3
    S4["(root) (3 files, +67/-2)"]
    Commit --> S4
    S5["include (1 file, +65/-1)"]
    Commit --> S5
    S6["verification (1 file, +23/-0)"]
    Commit --> S6
    Gate["Verification Gates"]
    S0 --> Gate
    S1 --> Gate
    S2 --> Gate
    S3 --> Gate
    S4 --> Gate
    S5 --> Gate
    S6 --> Gate
```

```mermaid
sequenceDiagram
    autonumber
    participant Verifier as verify_victorios_native_ccc.py
    participant Ccc as Host Centurion (ccc -O2)
    participant Lld as ld.lld
    participant Qemu as VictoriOS QEMU
    Verifier->>Ccc: Build Stage 1 kernel, Stage 2 servers, Stage 3 libc
    Ccc-->>Verifier: Verified 0 B red-zone artefacts and libc.a/libm.a
    Verifier->>Ccc: Cross-compile 166 Centurion TUs for VictoriOS
    Ccc-->>Verifier: 166/166 ELF64 objects with 0 B red zone
    Verifier->>Lld: Link stripped static ccc.elf with crt0.o and libc.a
    Lld-->>Verifier: Strict W^X ET_EXEC (17456880 B)
    Verifier->>Qemu: Stage /bin/ccc in ramdisk and headers on /mnt ext2
    Qemu-->>Verifier: .data/.bss and .bss-only EXEs exit 42, hosted compile 0
    Verifier->>Verifier: e2fsck -fn, parity check, unstripped nm/nm -u
```

## 3. Mathematical and Scientific Formulation

Every cross-compiled Centurion translation unit $i \in \{1, \dots, 166\}$ satisfies zero red-zone accesses $R_i = 0$. For every `PT_LOAD` segment $(f_k, o_k, v_k, s_k, m_k)$ inside an executable of byte length $F$, `computeStaticExecLayout` and `audit_static_elf_wx` enforce:

$$
(f_k \land 2) \cdot (f_k \land 1) = 0, \qquad s_k \le m_k, \qquad o_k + s_k \le F, \qquad (o_k \bmod 4096) = (v_k \bmod 4096)
$$

Virtual `4096 B` page intervals remain pairwise disjoint across sorted `PT_LOAD` entries:

$$
v_{k+1} \ge \lceil (v_k + m_k) / 4096 \rceil \cdot 4096
$$

The `_start` stub maps the target triple $t$ to its kernel exit syscall number $s(t)$:

$$
s(t) = \begin{cases} 4 & \text{if } t = \texttt{x86\_64-unknown-victorios} \\ 60 & \text{otherwise} \end{cases}
$$

Deterministic code generation parity holds between host `ccc` and native VictoriOS `/bin/ccc` for normalised `objdump -d` disassembly streams $D$:

$$
D(\text{host\_obj}) = D(\text{native\_obj})
$$

Diff churn statistics across the $18$ non-report files are:

$$
\Delta L = L_{\text{added}} - L_{\text{deleted}} = 1492 - 62 = 1430
$$

$$
\mu_L = 86.33\ \text{LOC/file}, \qquad \mu_{\text{sub}} = 222.0\ \text{LOC/subsystem}, \qquad \sigma_{\text{sub}} = 225.0\ \text{LOC/subsystem}
$$

## 4. Quantitative Findings and Visualisations

![Subsystem diff profile for stage5-native-victorios-ccc](figures/2026-12-28-stage5-native-victorios-ccc-diff-profile.svg)

```mermaid
xychart-beta
    title "Total Line Churn by Subsystem (LOC)"
    x-axis ["tools", "tests", "src", "models", "(root)", "include", "verif"]
    y-axis "Changed Lines" 0 --> 640
    bar [619, 521, 163, 93, 69, 66, 23]
```

| Subsystem | Files | Added | Deleted | Total Churn |
| :--- | ---: | ---: | ---: | ---: |
| `tools` | 1 | +619 | -0 | 619 |
| `tests` | 4 | +518 | -3 | 521 |
| `src` | 4 | +107 | -56 | 163 |
| `models` | 4 | +93 | -0 | 93 |
| `(root)` | 3 | +67 | -2 | 69 |
| `include` | 1 | +65 | -1 | 66 |
| `verification` | 1 | +23 | -0 | 23 |

| Toolchain | Cross-Compile (`166` TUs) | Max Unit Wall (`s`) | Max RSS (`kB`) | `ccc.elf` (`B`) | Hosted In-OS Compile (`s`) |
| :--- | ---: | ---: | ---: | ---: | ---: |
| Clang (`build/ccc`) | `169.0 s` | `15.97` | `319092` | `17456880` | `42.4` |
| GCC (`build-gcc/ccc`) | `115.8 s` | `10.67` | `320336` | `17456880` | `43.3` |

## 5. Verification Evidence

- Dual C++23 builds (`build` Clang with `-Wdocumentation`, `build-gcc` GCC): exit `0` (`-Wall -Wextra -Wpedantic -Werror`).
- Host CTest suites (`build`): `65/65` unit and smoke passed, including `.bss`-only, Linux `mmap`-stub rejection, freestanding Linux triple, same-page W^X overlap rejection, and `p_offset > file_size` rejection. `build-gcc` passed `unit.phase9_memory_model`, `unit.victorios_native_ccc`, and `smoke.victorios_native_ccc_plan`.
- `python3 tools/verify_victorios_native_ccc.py --ccc build/ccc --require-victorios --mode all`: exit `0`; `166/166` TUs, `ccc.elf=17456880 B`, `/bin/ccc --help` passed, `.data`/`.bss` and `.bss`-only EXEs exited `42`, hosted `<vector>` plus RTTI compile succeeded in `42.4 s`, unstripped `nm`/`nm -u` verified `main` and `0` undefined symbols, parity matched on `test_native.o` (`2496 B`) and `test_hosted.o` (`64056 B`), `../VictoriOS` unchanged.
- `python3 tools/verify_victorios_native_ccc.py --ccc build-gcc/ccc --require-victorios --mode all`: exit `0`; `166/166` TUs, `ccc.elf=17456880 B`, hosted compile succeeded in `43.3 s`, identical parity and `../VictoriOS` unchanged.
- `vanguard.py format`: `298` files passed. `vanguard.py dag`: passed. `vanguard.py code-standards`: `python=10, cpp=227, cpp23_exemptions=0, findings=0`. `vanguard.py doxygen`: `1853` declarations `100%` documented. `vanguard.py ste100`: `38` files passed.
- `vanguard.py sysml-verify`: `syster` (`22` files), ABI refinement (`327` enums, `11` LP64 constants), traceability (`869` requirements, `100%` cited, `0` planned), orphan audit (`367` files, `655` symbols, `0` orphans), `9/9` `Z3` SMT, `6/6` `TLA+`, and `37/37` `ESBMC` harnesses with vacuity probes passed (including `elf64_writer_bmc.cpp` proving `computeStaticExecLayout` in `5.177 s`).
- `vanguard.py test-matrix`: `18/18` gates passed (`11/11` categories, `0` waivers), including `smoke_ring3_live` (`64.89 s`), `smoke_libc_live` (`91.217 s`), `smoke_native_ccc_live` (`202.07 s`), `fuzz_and_sanitisers` (`18` checks, `257.49 s`), `resilience_source_mutation` (`4/4` killed, `69.069 s`), `security_static` (`237` checks), and `accessibility_svg_figures` (`13` checks).

## 6. Risks, Limitations, and Trade-Offs

- Live gate `smoke_native_ccc_live` requires a sibling VictoriOS checkout (`CCC_VICTORIOS_ROOT` or `../VictoriOS`), `ld.lld`, `lld-link`, `e2fsck`, `debugfs`, and QEMU with `OVMF` firmware.
- `ccc.elf` (`17456880 B`) stays inside `ramdisk.tar` because VictoriOS `Ext2Alloc.hpp` currently supports direct and single-indirect blocks (`274 kB` max per file at `1024 B` blocks).
- Standalone VictoriOS `--emit-exe` binaries using `new`/`delete` now fail link cleanly rather than silently issuing Linux `SYS_mmap` (`9`) or `SYS_munmap` (`11`); hosted allocations link against `libc.a` and `cxxabi_runtime.o`.
- Under QEMU TCG emulation without KVM, hosted `<vector>` compilation takes roughly `43 s`; the shell command uses a `180 s` timeout.
