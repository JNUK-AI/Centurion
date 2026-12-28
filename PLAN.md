# Centurion `SysML` v2 Formal Verification Plan

This document defines the roadmap that keeps **Centurion** (`ccc`) model-driven, traceable, and formally verified.
See [ARCHITECTURE.md](ARCHITECTURE.md) for layering and [AGENTS.md](AGENTS.md) for mandatory contributor rules.

> **Current Status:** Phases 0–18 and Core C++23 Waves 1–2 are complete.
> `SysML` v2 models use `VanguardNormative`, `strict_hygiene`, and leaf-only requirement granularity (`772` requirements across `22` files).
> Deterministic three-stage self-hosting matches `SHA-256(ccc-stage2) == SHA-256(ccc-stage3)` across `37/37` TUs.
> External conformance reports `4,798 / 16,456` strict passes (`0` ICEs, `0` Layer 1 runtime crashes, `0` regressions).

---

## Verification Strategy

`SysML` v2 textual models in `models/sysml/` act as the single source of truth.
`syster` validates every `.sysml` file.
`tools/vanguard/vanguard.py` checks `verification/toolchain.lock`, ABI refinement, traceability, and three verification layers:

1. **Layer 1 — Model Proofs (`verification/tla/`, `verification/smt/`):**
   - `TLA+` (`TLC`) checks pipeline DAG acyclicity, macro-hiding termination, template depth bounds, module DAGs, and coroutine states.
   - `Z3` SMT checks LP64 layout, source clamping, diagnostic monotonicity, x86-64 encodings, ELF64 relocations, Itanium ABI, concepts, and SSA refinement.
2. **Layer 2 — Code Proofs (`verification/bmc/`):**
   - `ESBMC` verifies C++23 state transitions for memory safety, overflow freedom, and contract invariants.
   - Every harness fails under `-DCENTURION_BMC_VACUITY_PROBE` with the exact `VANGUARD_VACUITY_PROBE` identifier.
   - `tools/centurion_verify_hooks.py` checks `DataLayout::lp64` against `Lp64DataLayoutConstants`.
3. **Layer 3 — Runtime Evidence and Traceability (`tests/`, `tools/`):**
   - `CTest` runs unit, ISO clause, Clang/GCC oracle, `objdump`, and freestanding QEMU smoke tests.
   - Doxygen XML binds every documented symbol in ratcheted modules to one leaf `@satisfies <REQ-ID>`.
   - `vanguard.py sanitisers` runs `ASan`/`UBSan` host tests and bounded `libFuzzer` smoke targets.

---

## Normative Citations and Two-Way Traceability

Every `SysML` v2 requirement carries `@NormativeRef` from `VanguardNormative`:
- **C++23 language and library:** `ISO/IEC 14882:2024`.
- **Calling conventions and layout:** `System V AMD64 ABI`.
- **Object layout, mangling, and EH:** `Itanium C++ ABI`.
- **Machine encodings:** `Intel SDM`.
- **Object and relocation format:** `ELF64`.
- **Internal invariants:** `CENTURION-ARCH`.
- **Unverified boundary:** `CENTURION-TCB`.

Every requirement maps to `@VerificationTrace` in `models/sysml/verification/`.
Atomic leaves in `models/sysml/requirements/atomic_leaf_reqs.sysml` enforce one file per leaf and at most `10` symbols per leaf.

---

## Explicit Trusted Computing Base

Record every assumption outside automated proofs in [verification/tcb_assumptions.md](verification/tcb_assumptions.md) and `models/sysml/verification/assumptions.sysml`:
- `CENTURION-TCB-001`: Host bootstrap compiler, linker, and OS kernel.
- `CENTURION-TCB-002`: Target x86-64 hardware semantics and QEMU emulation.
- `CENTURION-TCB-003`: External differential oracle compilers and `objdump`.
- `CENTURION-TCB-004`: Manual translation of normative prose into formal models.

---

## Phased Summary

| Phase | Scope | Exit Gate |
| :--- | :--- | :--- |
| **Phases 0–1** | Foundation and full `SysML` v2 baseline | `syster` clean; `target` and `diag` verified. |
| **Phases 2–5** | Backend, HIR/SSA optimiser, frontend, runtime, and `stdlib/` | `49` baseline requirements verified or TCB. |
| **Phases 6–10** | Full ISO C++23 compliance modes, semantics, and hosted library | `88` requirements verified; zero planned items. |
| **Phases 11–18** | Hardening, modular HIR, `stdlib/` conformance, and self-hosting | `107` requirements verified; deterministic 3-stage bootstrap. |
| **Post-Phase 18** | Zero-ICE hardening and Core C++23 compliance Waves 1–2 | `0` ICEs; `0` Layer 1 runtime crashes; `4,798 / 16,456` strict passes. |
| **Vanguard v1.3.0** | Fail-closed manifest schema, proof hygiene, `CC-009`, `[[dag.library_isolation]]`, STE100, MISRA C++:2023, test matrix | Full Vanguard v1.3.0 gate parity. |

## `CE-01` — Preprocessing reference trace

Use the [version 1 fixture](docs/workbench/preprocessor-v1.json) at Centurion revision
`66aebea154c4097ce1beb3a036dd04bde339dc53`. This reference precedes the Vanguard export.
The model contains 772 requirement definitions. The expected neighbourhood uses these declared links.

| From | Relation | To |
| --- | --- | --- |
| [Preprocessing directives and macros](models/sysml/requirements/cpp23_lex_pp_reqs.sysml#L17) | Parent of | [`REQ-CPP23-15-01-L01`](models/sysml/requirements/atomic_leaf_reqs.sysml#L1465) |
| Leaf | Component | [Preprocessor.hpp](include/compiler/lex/Preprocessor.hpp#L32) |
| Leaf | Runtime test | [Preprocessor test](tests/unit/test_preprocessor.cpp#L16) |
| Leaf | Bounded model checking harness | [Preprocessor invariants](verification/bmc/preprocessor_bmc.cpp#L166) |
| Leaf | Temporal model | [Macro hiding set](verification/tla/MacroHidingSet.tla#L1) |

Read the [verification trace](models/sysml/verification/atomic_leaf_traceability.sysml#L3075) in both directions.
The header has seven annotations for this leaf. They identify one component edge.

The unit test names its parent. The trace supplies the specific leaf binding.
Reject an extra solver edge because the trace leaves `smtProof` empty.
Keep other leaves that share the header available for navigation.

Reproduce the reference from the repository root.

```sh
rev=66aebea154c4097ce1beb3a036dd04bde339dc53
git grep -n -A12 'requirementId = "REQ-CPP23-15-01-L01"' "$rev" -- models/sysml/verification
git grep -n 'REQ-CPP23-15-01-L01' "$rev" -- include/compiler/lex/Preprocessor.hpp
ctest --test-dir build --no-tests=error -R '^unit\.preprocessor$' --output-on-failure
```

The local unit test passed. This check did not execute either proof.
Keep declared verification status separate from run evidence.

## `CE-02` — Browser acceptance

Run `python3 -m tests.accept_explorer` from Vanguard with Firefox installed.
The test checks the `CE-01` source revision before launching a disposable browser profile.
It compares all five declared neighbours, opens both source files and follows reverse links to the parent.
The Firefox run found zero missing and zero extra bindings.
The proof declarations remained unconfirmed because this run supplied no solver observations.

## `CE-03` — Conformance totals

Use [the report reducer](tools/conformance-totals.ws) with the `CE-01` checkout.
Vanguard stores the suite counts from [the dashboard](docs/dashboard/conformance.json) in data/migration/v1.
The reference checks each suite against the archive before reading its totals.

The isolated replay matched 4798 passes and 11658 failures in 16456 evaluations.
The 47 crashes form part of the failures. The archive recorded no regressions.
Run these commands from Vanguard after building the Phase 6 batch.

```sh
node scripts/migration/check.mjs
sh scripts/migration/clean.sh
```

Pass the suites object to `node scripts/migration/run.mjs totals` on standard input.
Collection, test classification and dashboard generation remain with the original tools.

## `CE-04` — Defer the browser target

The compiler mission remains x86-64. No target extension has approval.
The proposed first subset would cover the freestanding integer scene, graph and geometry code.

Use wasm32 linear memory, 32-bit offsets, a reserved stack and no shared memory.
Use C linkage, scalar i32 arguments and results, and explicit entry points.
The browser build would require no imports. Exclude exceptions, RTTI, threads and hosted I/O.

See the `OR-04` parity test for the candidate interface.
Defer `CE-05` and `OR-06`. Retain Clang and `LLD` for the browser module.
