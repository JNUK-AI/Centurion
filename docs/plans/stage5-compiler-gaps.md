# Stage 5 Compiler Gap Log

Minimal `posixcc` front-end/backend gaps found while a `stdlib/` header passes
`host-header-audit` under `clang++` but fails under `posixcc`. Per the Stage 5
operating protocol, headers are never weakened to hide these gaps; each entry is
logged here and escalated to the Orchestrator.

| Gap ID | Phase | Header | Minimal Reproducer | Host Status | posixcc Error |
| :--- | :--- | :--- | :--- | :--- | :--- |
| G5-001 | 5.0 | `stdlib/__detail/__config.hpp` | `#if defined(__has_builtin)\n#if __has_builtin(__builtin_addressof)\n#error yes\n#endif\n#endif` | `clang++ -std=c++23` evaluates the probe | `__has_builtin` is not implemented; probe is skipped and the fallback path is taken |
| G5-003 | 5.0 | `stdlib/__detail/__compressed_pair.hpp` | `struct P { constexpr P() noexcept = default; };` (nested noexcept-specifier on a defaulted member) | `clang++ -std=c++23` accepts | posixcc parser rejects a nested noexcept-specifier; implicit exception specification is used instead |
