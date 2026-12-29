#!/usr/bin/env bash
set -euo pipefail
# Linux ignores zero for piped core handlers. Use the one-byte sentinel.
# Keep the inherited limit in sanitiser processes.
prlimit --pid "$$" --core=1:1
export ASAN_OPTIONS="${ASAN_OPTIONS:+${ASAN_OPTIONS}:}disable_coredump=0"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:+${UBSAN_OPTIONS}:}disable_coredump=0"

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

# Keep the project manifest authoritative for both host profiles.
config="$ROOT_DIR/vanguard.toml"
case "${CENTURION_TOOLCHAIN:-debian}" in
    debian) ;;
    fedora)
        mkdir -p build
        config="$ROOT_DIR/build/vanguard-fedora.toml"
        sed -e 's|^lock_file = "verification/toolchain\.lock"$|lock_file = "verification/toolchain.fedora.lock"|' \
            -e 's|^doxygen_bin = "/usr/bin/doxygen"$|doxygen_bin = "doxygen"|' vanguard.toml > "$config"
        grep -Fxq 'doxygen_bin = "doxygen"' "$config"
        grep -Fxq 'lock_file = "verification/toolchain.fedora.lock"' "$config"
        ;;
    *) echo "Unknown CENTURION_TOOLCHAIN. Use debian or fedora." >&2; exit 2 ;;
esac

echo "[1-2/14] Checking WebKit formatting and zero 'using namespace' directives..."
python3 tools/vanguard/vanguard.py format "$ROOT_DIR"

echo "[3/14] Verifying strict module dependency DAG..."
python3 tools/vanguard/vanguard.py dag "$ROOT_DIR"

echo "[4/14] Building and warning-checking with clang++ (C++23 + -Wdocumentation)..."
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/clang++ -DCOMPILER_ENABLE_DOC_WARNINGS=ON
cmake --build build

echo "[5/14] Building and warning-checking with g++ (C++23)..."
cmake -S . -B build-gcc -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/g++ -DCOMPILER_ENABLE_DOC_WARNINGS=OFF
cmake --build build-gcc

echo "[6/14] Running CTest suite (unit, ISO clauses, differential oracle, freestanding smoke)..."
ctest --test-dir build --output-on-failure -E 'webkit_format_check|doxygen_coverage_check|ste100_style_check|host_coverage_check|sysml_verify|host_sanitisers_and_fuzz_check|module_dag_check|test_matrix_check|commit_report_check|code_standards_check'

echo "[7/14] Generating Doxygen docs and UML graphs (WARN_AS_ERROR=YES)..."
python3 tools/vanguard/vanguard.py doxygen "$ROOT_DIR" "$ROOT_DIR/build" --config "$config"

echo "[8/14] Running ASD-STE100 Issue 9 linter on Doxygen XML and diagnostics..."
python3 tools/vanguard/vanguard.py ste100 "$ROOT_DIR" "$ROOT_DIR/build" --doxygen-xml "$ROOT_DIR/build/docs/doxygen/xml"

echo "[9/14] Running Clean Code and MISRA C++:2023 code-standards gate..."
python3 tools/vanguard/vanguard.py code-standards "$ROOT_DIR" "$ROOT_DIR/build"

echo "[10/14] Running Vanguard 11-discipline test-matrix gate..."
python3 tools/vanguard/vanguard.py test-matrix "$ROOT_DIR" "$ROOT_DIR/build" --config "$config"

echo "[11/14] Collecting GCC test coverage and generating Doxygen/Coverage dashboard..."
cmake -S . -B build-cov -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/g++ -DCOMPILER_ENABLE_COVERAGE=ON
cmake --build build-cov
find build-cov -name '*.gcda' -delete
ctest --test-dir build-cov --output-on-failure --output-junit ctest-results.xml -E 'webkit_format_check|doxygen_coverage_check|ste100_style_check|host_coverage_check|sysml_verify|host_sanitisers_and_fuzz_check|module_dag_check|test_matrix_check|commit_report_check|code_standards_check'
python3 tools/generate_dashboard.py \
    --build-cov build-cov \
    --doxygen-xml build/docs/doxygen/xml \
    --diagnostics-cpp src/compiler/diag/Diagnostics.cpp \
    --ctest-junit build-cov/ctest-results.xml \
    --out-dir docs/dashboard \
    --require-doxygen-100

echo "[12/14] Running SysML v2 verification, traceability audit, and formal proofs..."
python3 tools/vanguard/vanguard.py sysml-verify "$ROOT_DIR" "$ROOT_DIR/build" --config "$config" --doxygen-xml "$ROOT_DIR/build/docs/doxygen/xml"

echo "[13/14] Running host ASan/UBSan test suites and bounded libFuzzer smoke targets..."
mkdir -p build/sanitisers
python3 tools/vanguard/vanguard.py sanitisers "$ROOT_DIR" "$ROOT_DIR/build/sanitisers"

echo "[14/14] Validating commit engineering report..."
python3 tools/vanguard/vanguard.py commit-report "$ROOT_DIR" --rev HEAD

echo "ALL ENGINEERING GATES PASSED."
