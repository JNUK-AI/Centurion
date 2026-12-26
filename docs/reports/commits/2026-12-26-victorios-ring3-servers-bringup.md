# Stage 2 Phase 005: VictoriOS Ring-3 PIE Servers Bring-Up Closure

## Executive Summary

Centurion (`ccc`) now compiles all 11 Ring-0 kernel units and all 17 Ring-3 PIE server units of `../VictoriOS` at `-O2`. The linker produces `kernel.elf` (`1157424 B`) and all 8 freestanding Ring-3 PIE executables (`init.elf` to `m5client.elf`). Every Ring-3 unit compiles within `0.384 s` and `73772 kB` peak resident memory with `0` `XMM` and `0` red-zone instructions. Together, the `ccc`-built kernel and all 8 PIE servers pass single-core UEFI, four-core `-smp 4`, and all 89 XCU utility QEMU suites. Live QEMU testing exposed an omitted scalar-array NSDMI bug in `src/compiler/hir/HIRDeclFunc.cpp`; the fix restored `vfs.elf` `ext2` root path resolution. Three-stage self-hosting achieves a byte-identical `SHA-256` fixed point (`8dcb09e8...0a72`) across all 166 compiler units. All `Z3` SMT checks (`17/17`), dual-compiler builds, and Vanguard `01fe3d6` gates pass with `0` edits to `../VictoriOS`.

## Architecture and Compilation Pipeline Flow

Phase `005` binds `REQ-CPP23-4.1-06` and leaves `L01..L02` to `CompilerDriverPipeline.cpp` and `ELF64Writer.cpp`. Tool `tools/verify_victorios_ring3.py` compiles, audits, links, stages, and boots both rings in a temporary directory.

```mermaid
flowchart LR
    Src["../VictoriOS (11 Ring-0 + 17 Ring-3 Read-Only TUs)"] --> Driver["CompilerDriverPipeline (REQ-CPP23-4.1-06-L01)"]
    Driver --> Hir["HIRDeclFunc Array NSDMI Fix"]
    Hir --> Elf["ELF64Writer PIE Objects (REQ-CPP23-4.1-06-L02)"]
    Elf --> Link["ld.lld: kernel.elf + 8 Ring-3 PIE ELFs"]
    Link --> Audit["Guard, 0-XMM & 0-Red-Zone Audits"]
    Audit --> Qemu["QEMU: UEFI, SMP-4 & 89 XCU Utilities"]
```

## Omitted Scalar-Array NSDMI Fix

QEMU `test_boot.py` isolated a failure inside `vfs.elf` during `hello_libc.c::test_ext2_storage()`. Bisecting the 8 servers confirmed that the other 7 servers passed `test_boot.py`.

`Ext2Fs` defines `constexpr Ext2Fs() noexcept = default;`, `char m_chrootDir[kMaxVfsPathLen] { '/', '\0' };`, and `size_t m_chrootLen { 1U };`. Previously, `emitOneOmittedFieldNsdmi` in `src/compiler/hir/HIRDeclFunc.cpp` ignored non-empty `InitListExpr` array fields omitted from member-initialiser lists. As a result, `m_chrootDir[0]` stayed `'\0'` while `m_chrootLen` equalled `1`, so every `/mnt` lookup returned `-ENOENT`.

New helpers `peelOmittedArrayElemType` and `emitOmittedArrayFieldNsdmi` zero-initialise partial scalar arrays and store every explicit element in order. Regression test `testPhase5OmittedArrayNsdmiInDefaultedCtor()` locks in this behaviour inside `tests/unit/test_victorios_ring3_servers.cpp`.

## Mathematical and Formal Verification Model

For every Ring-3 server translation unit $i \in \{1, \dots, 17\}$ compiled at `-O2`, wall-clock time $T_i$, peak resident memory $M_i$, and disallowed instruction counts satisfy:

$$
\max_{1 \le i \le 17} T_i = 0.384\text{ s} \le 15.0\text{ s}, \qquad \max_{1 \le i \le 17} M_i = 73\,772\text{ kB} \le 524\,288\text{ kB}
$$

$$
\sum_{i=1}^{17} \left( N_{\text{XMM}}(i) + N_{\text{red}}(i) \right) = 0, \qquad N_{\text{canary}}(\text{initServerStackGuard}) = 0
$$

For an omitted scalar array field of length $L$, element size $s_e$, and explicit initialiser count $K \le L$, the constructor stores:

$$
\forall j \in [0, L):\quad a[j] = \begin{cases} e_j & \text{if } j < K \\ 0 & \text{if } K \le j < L \end{cases}
$$

Three-stage self-hosting across all $166$ compiler translation units satisfies the fixed-point identity:

$$
\operatorname{SHA256}(\text{ccc-stage2}) = \operatorname{SHA256}(\text{ccc-stage3}) = \texttt{8dcb09e8...0a72}
$$

## Quantitative Results and Visualisations

The chart below reports measured `-O2` object link sizes (`kB`) for `kernel.elf` and all 8 freestanding Ring-3 PIE executables.

```mermaid
xychart-beta
    title "Linked VictoriOS ELF64 Binary Sizes (kB)"
    x-axis ["kernel", "init", "client", "drv", "blk", "vfs", "net", "posix", "m5"]
    y-axis "Binary Size (kB)" 0 --> 1200
    bar [1130, 29, 19, 53, 61, 517, 270, 971, 39]
```

| Ring-3 Translation Unit | `-O2` Wall Time (`s`) | Peak RSS (`kB`) | Object Size (`B`) | Status |
| :--- | ---: | ---: | ---: | :--- |
| `userspace/lib/MemoryOps.cpp` | `0.010` | `37772` | `2000` | Pass |
| `userspace/init/InitMain.cpp` | `0.071` | `37772` | `67544` | Pass |
| `tests/userland/ClientMain.cpp` | `0.071` | `37772` | `52136` | Pass |
| `userspace/drv/DriverMain.cpp` | `0.101` | `37772` | `111888` | Pass |
| `userspace/blk/BlkMain.cpp` | `0.101` | `37772` | `122248` | Pass |
| `userspace/vfs/VfsMain.cpp` | `0.384` | `73772` | `763128` | Pass |
| `userspace/net/NetMain.cpp` | `0.243` | `46468` | `424696` | Pass |
| `userspace/posix/PosixMain.cpp` | `0.273` | `50852` | `258368` | Pass |
| `userspace/posix/PosixHelpers.cpp` | `0.303` | `51896` | `318080` | Pass |
| `userspace/posix/PosixFdOps.cpp` | `0.343` | `53876` | `411848` | Pass |
| `userspace/posix/PosixFsOps.cpp` | `0.303` | `51780` | `306056` | Pass |
| `userspace/posix/PosixProcOps.cpp` | `0.323` | `52084` | `365344` | Pass |
| `userspace/posix/PosixPipePtyOps.cpp` | `0.283` | `50684` | `255216` | Pass |
| `userspace/posix/PosixNetOps.cpp` | `0.283` | `51244` | `238232` | Pass |
| `userspace/posix/PosixIpcOps.cpp` | `0.303` | `51932` | `363960` | Pass |
| `userspace/posix/PosixProcFsOps.cpp` | `0.283` | `51832` | `257000` | Pass |
| `tests/userland/M5ClientMain.cpp` | `0.101` | `46468` | `82144` | Pass |

| Linked ELF64 Executable | Size (`B`) | Guard Audit |
| :--- | ---: | :--- |
| `kernel.elf` | `1157424` | `0` `XMM`, Ring-0 verified |
| `init.elf` | `29576` | `0` canary ops in `initServerStackGuard`, active guards |
| `client.elf` | `19944` | `-fPIE` linked cleanly |
| `drv.elf` | `54648` | `-fPIE` linked cleanly |
| `blk.elf` | `62048` | `-fPIE` linked cleanly |
| `vfs.elf` | `529144` | `-fPIE` linked cleanly, `ext2` smoke pass |
| `net.elf` | `276576` | `-fPIE` linked cleanly |
| `posix.elf` | `993928` | `0` canary ops in `initServerStackGuard`, active guards |
| `m5client.elf` | `40312` | `-fPIE` linked cleanly |

## Verification Evidence

| Verification Gate | Command / Harness | Result |
| :--- | :--- | :--- |
| Combined Ring-0 & Ring-3 QEMU Gate | `python3 tools/verify_victorios_ring3.py --ccc build/ccc --require-victorios` | Pass (`11/11` Ring-0, `17/17` Ring-3, UEFI, `-smp 4`, `89/89` XCU utilities) |
| Read-Only Sibling Isolation | `git -C ../VictoriOS status --short` | Pass (`0` modified or untracked files) |
| Dual-Compiler Unit & Resilience Suites | `ctest` on `build` (`clang++`) and `build-gcc` (`g++`) | Pass (`unit.victorios_ring3_servers` `0.10 s`, `resilience.fault_injection` `0.01 s`) |
| `Z3` SMT Proof Suite | `.cache/verify-tools/z3-venv/bin/python verification/smt/mir_red_zone_proof.py` | Pass (`17/17` checks including Sections 7 and 8 mutants) |
| Three-Stage Self-Hosting Bootstrap | `ctest --test-dir build -R selfhost.three_stage_bootstrap` | Pass (`1420.65 s`, `166/166` TUs, `19630744 B`, `SHA-256` `8dcb09e8...0a72`) |
| Format, `DAG` & Code Standards | `format`, `dag`, `code-standards` | Pass (`295` files, `python=8`, `cpp=227`, `findings=0`) |
| `STE100`, Doxygen & `sysml-verify` | `ste100`, `doxygen . build`, `sysml-verify . build`, `commit-report . --staged` | Pass (verified in Phase `005` closure gate run) |
