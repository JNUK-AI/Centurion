# VictoriOS Freestanding Ring-3 PIE Servers Bring-Up Requirements and Multi-Phase Plan

## Executive Summary

This engineering report records the read-only compilation probe of Centurion (`ccc`) against all `17` unmodified C++23 translation units of the `8` freestanding Ring-3 `-fPIE` servers in `../VictoriOS`, alongside the locked Vanguard multi-phase plan under `docs/plans/2026-12-26-victorios-ring3-servers-bringup/`. At baseline commit `b062f38`, `ccc` compiles `16/17` server translation units at `-O2` in `0.003 s` to `0.334 s` each and links `6/8` position-independent ELF64 executables (`init.elf`, `client.elf`, `drv.elf`, `blk.elf`, `net.elf`, and `m5client.elf`). Three remaining gaps block full closure across `vfs.elf`, `posix.elf`, and Ring-3 stack-protector handling. The locked five-phase plan captures `31` collision-free `SysML` v2 requirement deltas (`9` parents and `22` single-file atomic leaves) passing Vanguard `v1.3.0` granularity and `ASD-STE100` checks with zero errors.

## Empirical Probe Architecture and Phase Flow

An isolated `/tmp` probe invoked `build/ccc` against all `17` VictoriOS Ring-3 C++23 translation units using the flags from `VictoriOS/CMakeLists.txt` without modifying either repository. Linking invoked `ld.lld -nostdlib -pie --no-dynamic-linker -Bsymbolic` across all `8` servers to isolate every semantic, linkage, and ABI blocker before locking requirements capture.

```mermaid
flowchart LR
    P1["Baseline /tmp Probe (17 Ring-3 TUs, 8 -pie ELFs)"] --> G1["R1: Guard Modes, PIE Flags & no_stack_protector Attr"]
    P1 --> G2["R2: Constrained Class NTTP & Canonical Record Refresh"]
    P1 --> G3["R3: Weak Static Local COMDAT & HIR/SSA Propagation"]
    G1 --> G4["R4: Ring-3 Global/TLS Canaries & MovFromFsDisp"]
    G3 --> G4
    G2 --> G5["R5: Z3/ESBMC Proofs & Combined Ring-0 + Ring-3 QEMU Gate"]
    G4 --> G5
```

## Mathematical and Formal Granularity Model

Every added requirement $r \in \Delta R$ ($|\Delta R| = 31$, partitioned into $|P| = 9$ parent contracts and $|L| = 22$ single-file atomic leaves) satisfies Vanguard `v1.3.0` atomicity, disjoint allocation against baseline set $R_0$ ($|R_0| = 802$), and bounded single-file leaf fan-out:

$$
\Delta R \cap R_0 = \emptyset, \quad \forall p \in P:\; |\operatorname{children}(p)| \ge 2, \quad \forall \ell \in L:\; |\operatorname{files}(\ell)| = 1 \;\land\; |\operatorname{symbols}(\ell)| \le 10
$$

Each normative statement satisfies sentence count $S(r) = 1$, word count $W(r) \le 25$, modal count $N_{\text{shall}}(r) = 1$, and conjunction count $C(r) \le 2$. For Phase `004` Ring-3 stack-canary lowering and `MIRVerifier` checks (`REQ-SYSV-3.2.2-04`, `REQ-SDM-2.2-04`), every function $f$ obeys the `no_stack_protector` suppression invariant and `MovFromFsDisp` instruction-safety predicate:

$$
\operatorname{noStackProtector}(f) \implies \neg \operatorname{hasStackCanary}(f), \qquad \operatorname{op}(i) = \text{MovFromFsDisp} \implies \operatorname{width}(i) = 64 \;\land\; \operatorname{reloc}(i) = \text{None}
$$

## Quantitative Findings and Visualisations

The chart below shows the `31` allocated `SysML` v2 requirement deltas partitioned across the five mutually exclusive Stage 2 regions (`R1` through `R5`).

```mermaid
xychart-beta
    title "Allocated SysML v2 Requirement Deltas Across Regions R1-R5"
    x-axis ["R1 Driver/Parse", "R2 Sema NTTP", "R3 HIR/SSA", "R4 X64 Canaries", "R5 Proofs/QEMU"]
    y-axis "Requirement Deltas" 0 --> 12
    bar [11, 3, 8, 6, 3]
```

| Probe Finding / Plan Region | Baseline Observation | Planned Resolution | Allocated Deltas |
| :--- | :--- | :--- | ---: |
| `R1` Guard modes, CLI flags, `no_stack_protector` | `0` attribute flag; freestanding skipped canaries | Default freestanding global guard, `-mstack-protector-guard=tls`, GNU/`[[gnu::...]]` attr parsing | 11 (`3` parents, `8` leaves) |
| `R2` `vfs.elf` (`VfsMain.cpp`) failure | `16/17` TUs compile; `CachedBlockDevice<..., 256U>` fails | Classify evaluated NTTPs as non-dependent and refresh `canonicalType` | 3 (`1` parent, `2` leaves) |
| `R3` `posix.elf` duplicate static local symbol | `6/8` ELFs link; `_ZZ__stack_chk_failE4kMsg` collides | Add `fn->isWeak` in `isWeakStaticOwnerFn`, propagate `noStackProtector`, block mismatched inlining | 8 (`2` parents, `6` leaves) |
| `R4` Canary suppression and `%fs:0x28` TLS guard | `initServerStackGuard()` needs no canary; no `MovFromFsDisp` | Add `MovFromFsDisp = 141`, suppress `noStackProtector` canaries, verify in `MIRVerifier` | 6 (`2` parents, `4` leaves) |
| `R5` Combined Ring-0 + Ring-3 QEMU gate | `11` Ring-0 + `17` Ring-3 TUs (`<= 15 s`, `<= 512 MB` RSS) | `Z3`/`ESBMC` proofs, `unit.victorios_ring3_servers`, `tools/verify_victorios_ring3.py` | 3 (`1` parent, `2` leaves) |

## Verification Evidence

| Check | Command / Target | Result |
| :--- | :--- | :--- |
| Plan index and uppercase `.MD` phase links | `docs/plans/2026-12-26-victorios-ring3-servers-bringup/PLAN.md` + `phases/phase-001.MD..phase-005.MD` | Pass (`6` files, `100%` link resolution) |
| Verbatim requirement bijection | `PLAN.md` registry vs `phase-001.MD..phase-005.MD` tables | Pass (`31/31` exact matches) |
| `SysML` v2 ID collision check | `models/sysml/**/*.sysml` (`802` existing IDs) | Pass (`0` collisions) |
| Granularity and `ASD-STE100` prose audit | `vanguard.traceability_granularity._audit_requirement_prose` | Pass (`31/31` requirements, `0` errors) |
| Repository `ASD-STE100` check | `python3 tools/vanguard/vanguard.py ste100 .` | Pass (`35` files, `267` sentences checked) |
