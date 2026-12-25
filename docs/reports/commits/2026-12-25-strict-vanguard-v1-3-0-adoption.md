# Strict Vanguard v1.3.0 Compliance Adoption

## Executive Summary

This engineering report records the full adoption of Vanguard `v1.3.0` (`2291316`) across Centurion (`ccc`), including every opt-in strictness rule and the CLI rename from `cc23` to `ccc`. The `tools/vanguard` submodule runs at exact tag `v1.3.0`, and every manifest, model, hook, source file, test matrix gate, and document satisfies fail-closed schema validation, multi-entry `[[dag.library_isolation]]`, C++ module cycle detection, Graphviz-backed strict Doxygen (`HAVE_DOT = YES`, `WARN_AS_ERROR = YES`, `1799/1799` public header AST coverage, `2866/2866` dashboard coverage), executed-test closure across all 768 non-TCB requirements, native `ctest`/`cpp_coverage`/`cpp_sanitisers` matrix drivers (`9/11` executed, `2` waivers), `require_all_globs` completeness (`39/39`), ASD-STE100 prose, Clean Code (`CC-009` `<= 800` lines), MISRA C++:2023, proof hygiene, and formal verification gates. Both `clang++` and `g++` builds complete with zero warnings, all 59 CTest suites pass on both toolchains, and the 166-TU three-stage self-hosting bootstrap retains its exact SHA-256 fixed point (`090d3d83f5c90a13a35ed4bce3ae66e22f67ab8dc40a7ab2b763fe80d660ca34`) prior to the CLI string rename.

## Architecture and Verification Flow

Centurion enforces an acyclic nine-module dependency graph under `namespace compiler::<mod>` and strict clean-room isolation on `stdlib/` and `runtime/` through two `[[dag.library_isolation]]` entries. Vanguard `v1.3.0` validates the TOML manifest fail-closed before every gate executes and renders `@VANGUARD_REL@` directly into the three installed Git hooks.

```mermaid
flowchart TD
    M["vanguard.toml (fail-closed config_schema.py)"] --> D["dag_check.py (cycle check + stdlib/runtime isolation)"]
    M --> H["Rendered Git hooks: pre-commit, commit-msg, pre-push"]
    M --> S["sysml-verify (12-stage fail-closed pipeline)"]
    D --> C["Clean-room stdlib/ and runtime/ (0 forbidden includes)"]
    S --> T["772 reqs, 367 files, 650 symbols, 0 orphans"]
    S --> P["Proof hygiene + 9 SMT, 6 TLA+, 36 ESBMC"]
    X["Source Tree (227 C++, 6 Python, all <= 800 lines)"] --> Q["format (287 files), strict Doxygen, ste100"]
    X --> CS["code-standards incl. CC-009 (0 findings)"]
    Q --> B["Dual Builds: clang++ and g++ (-Werror)"]
    CS --> B
    B --> CT["59 CTest Suites (both) + 2 libFuzzer + 15 ASan/UBSan"]
```

Only comment-only Doxygen edits changed C++ files during the `v1.3.0` upgrade: four nested/unbalanced `/// @cond INTERNAL` blocks were simplified, `collectFreeVarsInStmt` was enclosed inside `/// @cond INTERNAL`, `PreprocessorProbes.cpp` replaced `#if` with prose, and defaulted `operator=` declarations in `AST.hpp` and `HIR.hpp` gained `@return` tags.

## Mathematical and Formal Model

Let $K(m)$ be the set of section-key pairs in `vanguard.toml` and $K_{\text{schema}}$ be the fail-closed set defined in `vanguard/config_schema.py`. Manifest acceptance requires:

$$
K(m) \subseteq K_{\text{schema}} \;\land\; \forall k \in K(m),\;\; \operatorname{type}(m[k]) = \operatorname{schemaType}(k)
$$

For multi-entry `[[dag.library_isolation]]` across the $M = 2$ sovereign libraries (`stdlib` and `runtime`) and module graph $G = (V, E)$, Vanguard `v1.3.0` enforces both acyclicity and zero forbidden includes:

$$
\operatorname{acyclic}(G) \;\land\; \bigwedge_{j=1}^{M} \bigwedge_{\text{inc} \in I_j} \neg\bigl(\operatorname{forbPrefix}(j, \text{inc}) \lor \operatorname{forbSub}(j, \text{inc})\bigr)
$$

Clean Code bounds (`CC-001` through `CC-009`) hold across all $N = 233$ owned files ($6$ Python, $227$ C++23):

$$
L_{\text{file}}(F_i) \le 800 \text{ lines}, \quad L(f) \le 50 \text{ lines}, \quad P(f) \le 5 \text{ params}, \quad D(f) \le 4 \text{ levels}, \quad V(G_f) \le 12
$$

## Quantitative Findings and Visualisations

The chart below summarises the remaining strict Doxygen and hygiene findings resolved during the `v1.2.0` to `v1.3.0` upgrade.

```mermaid
xychart-beta
    title "Vanguard v1.3.0 Upgrade Findings Resolved"
    x-axis ["Unbal @cond", "SSA Doxy", "PP Probes", "Assign @ret", "Orphan Sym", "Final"]
    y-axis "Findings" 0 --> 45
    bar [4, 41, 6, 6, 1, 0]
```

| Remediation Item | Count | Resolution | Final |
| :--- | ---: | :--- | ---: |
| Unbalanced/nested `/// @cond INTERNAL` | 4 files | Removed duplicate inner tags in `Preprocessor.cpp`, `SemaCoreFreeVars.cpp`, `SemaCoreStmt1.cpp`, `SemaConstEvalInternal.hpp` | 0 |
| `FunctionSSABuilder` out-of-line Doxygen | 41 | Wrapped `SSAEH.cpp`, `SSAExpr.cpp`, and `SSAStmt.cpp` `detail` bodies in `/// @cond INTERNAL` | 0 |
| `PreprocessorProbes.cpp` `#if` link | 6 | Replaced `#if` with prose `preprocessor conditional` | 0 |
| Missing `@return` on `operator=` | 6 | Documented return value on `HIRExpr`, `HIRStmt`, and `ASTNode` | 0 |
| Exposed helper orphan symbol | 1 | Moved `/// @endcond` to EOF in `SemaCoreFreeVars.cpp` to cover `collectFreeVarsInStmt` | 0 |
| `AGENTS.md` procedural sentence length | 1 | Split Gate 7 Doxygen rule into short active sentences | 0 |

## Verification Evidence

The table below records each Vanguard `v1.3.0` gate and host verification executed against the repository.

| Gate | Scope | Result |
| :--- | :--- | :--- |
| Submodule pin | `tools/vanguard` exact tag | `v1.3.0` (`2291316`) |
| `config_schema` | Fail-closed `vanguard.toml` validation | Pass |
| `install-hooks` | Rendered `pre-commit`, `commit-msg`, `pre-push` (`@VANGUARD_REL@`) | Pass (3/3) |
| `format` | WebKit `.clang-format` and zero `using namespace` (291 files) | Pass |
| `dag` | Acyclic 9-module graph + `[[dag.library_isolation]]` (`stdlib`, `runtime`) | Pass |
| `doxygen` | `HAVE_DOT = YES`, `UML_LOOK = YES`, `WARN_AS_ERROR = YES`, Clang AST `ast_profiles` | Pass (`838 HTML`, `512 XML`, `1799/1799` decls) |
| `ste100` | British English, metric SI units, active prose (34 files, 5473 sentences) | Pass |
| `code-standards` | 6 Python and 227 C++23 files, `CC-009 <= 800`, 0 exemptions | Pass (0 findings) |
| `coverage` | Native `tests/host/*.cpp` `gcov` aggregate + per-file thresholds | Pass (`98.2%` line, `100.0%` func, `88.9%` branch) |
| `sanitisers` | `require_all_globs` (`39/39` files), 2 libFuzzer + 15 ASan+UBSan suites | Pass (`17` targets) |
| `test-matrix` | `cli_tool` profile, native `ctest`/`cpp_coverage`/`cpp_sanitisers`, 9 gates, 9/11 categories, 2 waivers | Pass |
| `sysml-verify` | 7 pins, 22 SysML files, 320 enums, 11 LP64 constants, 772 reqs (768 test-closure bound), 367 files / 650 symbols, proof hygiene, 9 SMT, 6 TLA+, 36 ESBMC | Pass |
| `build-cov` dashboard | Full-compiler GCC `gcov` + `generate_dashboard.py --require-doxygen-100` | Pass (`2866/2866` Doxy, `83.25%` line, `94.32%` func, `67.72%` branch, `59/59` CTest) |
| `commit-report` | Engineering report structure, diagrams, charts, and equations | Pass |
| Dual builds | `clang++ -Wdocumentation -Werror` and `g++ -Werror` | Pass (0 warnings) |
| Compiler CTest (`build/` and `build-gcc/`) | Unit (`55`), smoke, integration, system, performance, resilience | 59/59 Pass (both) |
| `selfhost.three_stage_bootstrap` | Prior verified 166/166 TU run (prior to four-string CLI rename to `ccc`) | Pass (`090d3d83...ca34`) |

Graphviz `dot` (`2.42.4`) renders all UML and include diagrams natively under `HAVE_DOT = YES`, and moving 12 detached trailing `///<` comments above multi-line `FieldDecl`s gives 100% Clang JSON AST coverage across all 1799 public header declarations. The executable, runtime object (`ccc_cxxabi.o`), documentation, conformance tooling, and tests now use `ccc`.
