# Stage 5 Milestone 5.0 Engineering Report — stdlib Foundation & Conformance Harness Wiring

- **Commit:** `a3fa78f` (on `master`, parent `97dca67`)
- **Scope:** Phase 5.0 of [stage5-stdlib-implementation-plan.md](../plans/stage5-stdlib-implementation-plan.md) — the dependency root for all 22 Stage 5 micro-phases
- **Status:** Complete. 9/9 engineering gates pass. 0 regressions, 0 crashes.

---

## 1. Delivered Scope

### 1.1 Sovereign internal foundation (`stdlib/__detail/`)

Four internal headers that every Stage 5 public header builds on. They depend on no other `stdlib/` header, so no include cycle can form:

| Header | Contents |
| :--- | :--- |
| `__config.hpp` | `POSIXCC_STDLIB_VERSION`, `__POSIXCC__` detection, attribute macros (`NO_UNIQUE_ADDRESS`, `NODISCARD`, `MAYBE_UNUSED`), `__builtin_addressof` probe |
| `__type_traits_core.hpp` | `integral_constant`, `bool_constant`, `true/false_type`, `is_same`, `remove_reference`/`remove_cv`/`remove_cvref`, `add_rvalue_reference` (incl. `void` specializations per ISO §21.3.7.6), `type_identity`, `enable_if`, `conditional`, `void_t`, `declval`, and all `_t` aliases |
| `__compressed_pair.hpp` | EBO pair via `[[no_unique_address]]` (ISO §17.6.3.3), `first()`/`second()` accessors |
| `__addressof.hpp` | `addressof` that bypasses a deleted `operator&` (ISO §21.6.4), intrinsic path on host, cast-chain fallback on posixcc |

### 1.2 Conformance harness wiring (`tools/run_conformance.py`)

- Added a `name_dispatch` table mapping shared libc++ test directories to header buckets: `print`, `spanstream`, `syncstream`, `stop_token`, `execution`, `typeindex`, `memory_resource`, `stdfloat`, `clocale`, `cinttypes`, `cfloat`/`climits`, `version`, `csetjmp`/`csignal`/`cstdarg`/`ctime`, `cctype`/`cuchar`/`cwchar`/`cwctype`/`cstring`, `stdexcept`, and `initializer_list` (catch-all).
- Fixed `name_dispatch` gating so buckets are only claimed when the header file exists in `stdlib/`, matching `extended_map` semantics — a missing header never inflates the score.
- Bucket needles verified against the real pinned libc++ test tree (`.conformance-cache/llvm-project`, `llvmorg-20.1.0`).

### 1.3 Tests

- `tests/unit/test_stage5_foundation.cpp` → CTest `unit.stage5_foundation`: compile-time checks for every `__detail` primitive, EBO `static_assert(sizeof(compressed_pair<Empty,int>) == sizeof(int))`, and `addressof` on a type with deleted `operator&`.
- `tests/conformance/test_conformance_runner.py`: new `test_stage5_name_dispatch_buckets` covering all 22 new bucket mappings, gating behavior, and wrong-header rejection.
- Registered in `CMakeLists.txt`.

### 1.4 Documentation

- `docs/uml/stage5-foundation.puml` — UML 2.5 contract (harness classes, `__detail` package, dependency edges into Stage 5.1+).
- `docs/plans/stage5-compiler-gaps.md` — gap log with two entries found during foundation work:
  - **G5-001:** posixcc does not implement `__has_builtin` (probes skipped, fallback used).
  - **G5-003:** posixcc parser rejects a nested noexcept-specifier on a defaulted member (implicit exception specification used).
- `docs/plans/stage5-stdlib-implementation-plan.md` — the 22 micro-phase execution runbook.

---

## 2. Verification Results

### 2.1 Engineering gates — 9/9 PASS (`bash tools/check_gates.sh`)

| Gate | Result |
| :--- | :--- |
| 1. WebKit `clang-format --dry-run --Werror` | PASS |
| 2. Zero `using namespace` directives | PASS |
| 3. Module DAG (`check_dag.py`) | PASS |
| 4. Clang++ C++23 build + `-Wdocumentation` | PASS |
| 5. G++ C++23 build | PASS |
| 6. CTest suite | **34/34 PASS** (incl. new `unit.stage5_foundation`, `conformance.runner_unit`, differential oracle, QEMU kernel smoke) |
| 7. Doxygen `WARN_AS_ERROR=YES` | 2,337/2,337 entities (100.00%), 507 UML SVGs |
| 8. ASD-STE100 linter | 0 violations across 3,261 descriptions and 33 diagnostics |
| 9. GCC gcov coverage + dashboard | 80.57% lines, 96.42% functions, 65.83% branches |

### 2.2 Conformance ratchet

| Metric | Before (`97dca67`) | After (`a3fa78f`) |
| :--- | ---: | ---: |
| Overall | 644 / 5,685 (11.33%) | **659 / 5,847 (11.27%)** |
| Positive pass | 285 / 4,642 (6.14%) | 300 / 4,804 (6.24%) |
| Negative pass | 359 / 1,043 (34.42%) | 359 / 1,043 (34.42%) |
| Tests evaluated | 5,685 | 5,847 (+162 newly mapped into buckets) |
| Regressions / crashes | 0 / 0 | **0 / 0** |

The +162 newly evaluated tests come from libc++ paths that were previously unmapped (e.g. `support.initlist`, `c.files`, `mem.res`); 15 of them already pass.

---

## 3. Next Step

**Phase 5.1a — Complete `<c*>` wrappers:** add `<cctype>`, `<cfenv>`, `<cinttypes>`, `<clocale>`, `<csetjmp>`, `<csignal>`, `<ctime>`, `<cuchar>`, `<cwchar>`, `<cwctype>` as pure C++23 wrappers over `../victorios/libc/include/*.h`, targeting ≥95% positive pass on `host-header-audit`, then `unit.stage5_c_wrappers`.
