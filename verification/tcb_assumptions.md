# Trusted Computing Base (TCB) Assumptions

This file records every assumption that sits outside automated `SysML` v2, `Z3`, `TLA+`, and `ESBMC` proofs. Each entry mirrors an `assume constraint` block in [models/sysml/verification/assumptions.sysml](../models/sysml/verification/assumptions.sysml).

## `CENTURION-TCB-001` — Host Bootstrap Toolchain and Runtime

- **Scope:** Host `clang++`, `g++`, `ld.lld`, host OS kernel, and host C/C++ runtime libraries used to compile and execute `cc23`.
- **Assumption:** The host toolchain compiles valid C++23 source accurately and matches pinned versions in `verification/toolchain.lock`.
- **Mitigation:** Dual-compiler CI builds (`clang++` and `g++` with `-Wall -Wextra -Wpedantic -Werror`) and SHA-256 pinning in `verification/toolchain.lock`.

## `CENTURION-TCB-002` — Target Hardware and Emulator Semantics

- **Scope:** Physical `x86_64` CPU execution semantics and QEMU emulation used during freestanding smoke tests.
- **Assumption:** Hardware and QEMU implement documented `Intel SDM` instruction, paging, interrupt, and stack semantics.
- **Mitigation:** Independent `objdump -d -M intel` byte audits and freestanding QEMU smoke tests.

## `CENTURION-TCB-003` — External Differential Oracles

- **Scope:** Host `clang++`, `g++`, and `objdump` invoked only as black-box external comparison tools.
- **Assumption:** External oracle compilers conform to `System V AMD64 ABI`, `Itanium C++ ABI`, and `ISO/IEC 14882:2024` for the tested cases.
- **Mitigation:** Zero oracle libraries link into deliverable binaries. Divergence triggers mandatory investigation against primary standards.

## `CENTURION-TCB-004` — Normative Prose-to-Model Fidelity

- **Scope:** Manual translation of English prose from `ISO/IEC 14882:2024`, `System V AMD64 ABI`, `Itanium C++ ABI`, `Intel SDM`, and `ELF64` into `SysML` v2 requirements and formal assertions.
- **Assumption:** Each `@NormativeRef` requirement accurately captures the cited standard clause.
- **Mitigation:** Clause-level unit tests (`tests/clauses/`), open-source C++23 conformance tests, and dual-oracle differential testing.
