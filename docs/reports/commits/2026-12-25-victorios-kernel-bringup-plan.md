# VictoriOS Freestanding Kernel Bring-Up Requirements and Multi-Phase Plan

## Executive Summary

This engineering report records the empirical read-only compilation audit of Centurion (`ccc`) against all 11 freestanding C++23 microkernel translation units and 43 headers of `../VictoriOS`, alongside the locked Vanguard multi-phase requirements plan under `docs/plans/2026-12-25-victorios-kernel-bringup/`. Today `ccc` compiles `MemoryOps.cpp` cleanly at `-O2` in `7 ms` (`1.68 kB`, `0` `XMM` instructions) and links it with `ld.lld`, while all 11 kernel translation units preprocess, lex, and parse with zero syntax errors. Two automated pipeline probes isolated every remaining blocker to eight concrete items across `target`, `driver`, `parse`, `sema`, `hir`, and `x64`. The resulting five-phase plan captures 30 collision-free `SysML` v2 requirement deltas (`9` parents and `21` single-file atomic leaves) verified against Vanguard `v1.3.0` granularity and `ASD-STE100` rules with zero errors.

## Empirical Probe Architecture and Phase Flow

Two isolated `/tmp` diagnostic passes ran `build/ccc` against `../VictoriOS/kernel/*.cpp` without modifying either repository. Pass 1 tested all 28 CLI flags from `VictoriOS/CMakeLists.txt` and compiled every unit unmodified, attributing all 140 initial semantic errors (`14` per failing unit) to Pass-1 struct-field concept evaluation and `constraintSatisfactionCache_` false-poisoning. Pass 2 bypassed those four class-template concept heads inside a disposable `/tmp` copy to expose every downstream semantic, HIR, and ABI requirement before locking Stage 4 capture.

```mermaid
flowchart LR
    P1["Pass 1 Read-Only Probe (11 Kernel TUs, 28 CLI Flags)"] --> G1["R1: TargetInfo, 6 CLI Flags & ../VictoriOS Discovery"]
    P1 --> G2["R2: Pass-1 Concept Cache, Default NTTPs, Array Bounds & Arrow Constness"]
    G2 --> P2["Pass 2 Deep Pipeline Probe (/tmp Isolation)"]
    P2 --> G3["R3: Guardless -fno-threadsafe-statics & __atomic_*_fetch"]
    G3 --> G4["R4: Global __stack_chk_guard Canaries & Strict No-SSE"]
    G4 --> G5["R5: Z3/ESBMC Proofs & Read-Only UEFI + SMP-4 QEMU Gate"]
```

## Mathematical and Formal Granularity Model

Every added requirement $r \in \Delta R$ ($|\Delta R| = 30$, partitioned into $|P| = 9$ parent contracts and $|L| = 21$ atomic leaves) satisfies Vanguard `v1.3.0` linguistic atomicity, disjoint ID allocation against baseline set $R_0$ ($|R_0| = 768$), and bounded single-file leaf fan-out:

$$
\Delta R \cap R_0 = \emptyset, \quad \forall p \in P:\; |\operatorname{children}(p)| \ge 2, \quad \forall \ell \in L:\; |\operatorname{files}(\ell)| = 1 \;\land\; |\operatorname{symbols}(\ell)| \le 10
$$

Each normative statement satisfies sentence count $S(r) = 1$, word count $W(r) \le 25$, modal count $N_{\text{shall}}(r) = 1$, and conjunction count $C(r) \le 2$. For Phase `004` Ring-0 stack-canary frames (`REQ-SYSV-3.2.2-03`), placing the `8 B` canary at offset $o_c = -8$ below `%rbp` with `Alloca` slot offsets $o_k$ of size $s_k > 0$ and frame size $F$ preserves upward-overflow interception, `16 B` call alignment, and `0 B` red-zone usage:

$$
\forall k:\; -F \le o_k \;\land\; o_k + s_k \le o_c = -8 < 0, \qquad F \equiv 0 \pmod{16}
$$

## Quantitative Findings and Visualisations

The chart below summarises the diagnostic counts uncovered across the 11 VictoriOS kernel units during Pass 1 and Pass 2 probing, alongside the resulting requirement deltas allocated per region (`R1` through `R5`).

```mermaid
xychart-beta
    title "Allocated SysML v2 Requirement Deltas Across Regions R1-R5"
    x-axis ["R1 Driver/Target", "R2 Parse/Sema", "R3 HIR/Atomics", "R4 X64 Ring-0", "R5 Proofs/QEMU"]
    y-axis "Requirement Deltas" 0 --> 10
    bar [7, 8, 6, 6, 3]
```

| Probe Finding / Plan Region | Observed Count | Planned Resolution | Allocated Deltas |
| :--- | ---: | :--- | ---: |
| `R1` CLI flags and `../VictoriOS` case mismatch | 6 rejected flags, 1 path bug | `TargetInfo`, `CompileOptions`, `-MD` depfiles, sibling root lookup | 7 (`2` parents, `5` leaves) |
| `R2` Pass-1 concepts, NTTPs, `{}` arrays, `->` constness | 140 Pass-1 + 10 Pass-2 diags | Deferred field constraints, `<>` defaults, enclosing NTTPs, direct-brace bounds | 8 (`2` parents, `6` leaves) |
| `R3` `-fno-threadsafe-statics`, `-fno-builtin`, `__atomic_*_fetch` | 1 builtin diag + static guard ABI | Byte-flag guardless local statics and post-op atomic fetch builtins | 6 (`2` parents, `4` leaves) |
| `R4` Global stack protector and `-mno-sse2` GP-only codegen | 8 variadic `XMM` saves + canaries | `[rbp - 8]` `__stack_chk_guard` checks and `MIRVerifier` `XMM` rejection | 6 (`2` parents, `4` leaves) |
| `R5` End-to-end `kernel.elf` proofs and QEMU SMP verification | 11 kernel TUs (`<= 15 s`, `<= 512 MB`) | `Z3`/`ESBMC` proofs and `tools/verify_victorios_kernel.py` | 3 (`1` parent, `2` leaves) |

## Verification Evidence

| Check | Command / Target | Result |
| :--- | :--- | :--- |
| Plan index and uppercase `.MD` phase links | `docs/plans/2026-12-25-victorios-kernel-bringup/PLAN.md` + `phases/phase-001.MD..phase-005.MD` | Pass (`6` files, `100%` link resolution) |
| Verbatim requirement bijection | `PLAN.md` registry vs `phase-001.MD..phase-005.MD` tables | Pass (`30/30` exact matches) |
| `SysML` v2 ID collision check | `models/sysml/**/*.sysml` (`768` existing IDs) | Pass (`0` collisions) |
| Granularity and `ASD-STE100` prose audit | `vanguard.traceability_granularity._audit_requirement_prose` | Pass (`30/30` requirements, `0` errors) |
| Pre-commit Vanguard gates | `format`, `ste100`, `code-standards`, `dag`, `commit-report` | Pass (`0` findings) |
