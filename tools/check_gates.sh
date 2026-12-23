#!/usr/bin/env bash
set -euo pipefail
# Disable core dumps so intentional abort/crash tests do not trigger desktop crash handlers.
ulimit -c 0
export ASAN_OPTIONS="${ASAN_OPTIONS:+${ASAN_OPTIONS}:}disable_coredump=1"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:+${UBSAN_OPTIONS}:}disable_coredump=1"

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

echo "[1-2/11] Checking WebKit formatting and zero 'using namespace' directives..."
python3 tools/vanguard/vanguard.py format "$ROOT_DIR"

echo "[3/11] Verifying strict module dependency DAG..."
python3 tools/vanguard/vanguard.py dag "$ROOT_DIR"

echo "[4/11] Building and warning-checking with clang++ (C++23 + -Wdocumentation)..."
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/clang++ -DCOMPILER_ENABLE_DOC_WARNINGS=ON
cmake --build build

echo "[5/11] Building and warning-checking with g++ (C++23)..."
cmake -S . -B build-gcc -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/g++ -DCOMPILER_ENABLE_DOC_WARNINGS=OFF
cmake --build build-gcc

echo "[6/11] Running CTest suite (unit, ISO clauses, differential oracle, freestanding smoke)..."
ctest --test-dir build --output-on-failure

echo "[7/11] Generating Doxygen docs and UML graphs (WARN_AS_ERROR=YES)..."
mkdir -p build/docs/doxygen
doxygen Doxyfile

echo "[8/11] Running ASD-STE100 Issue 9 linter on Doxygen XML and diagnostics..."
python3 tools/vanguard/vanguard.py ste100 "$ROOT_DIR" "$ROOT_DIR/build" --doxygen-xml "$ROOT_DIR/build/docs/doxygen/xml"

echo "[9/11] Collecting GCC test coverage and generating Doxygen/Coverage dashboard..."
cmake -S . -B build-cov -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/g++ -DCOMPILER_ENABLE_COVERAGE=ON
cmake --build build-cov
find build-cov -name '*.gcda' -delete
ctest --test-dir build-cov --output-on-failure --output-junit ctest-results.xml
python3 tools/generate_dashboard.py \
    --build-cov build-cov \
    --doxygen-xml build/docs/doxygen/xml \
    --diagnostics-cpp src/diag/Diagnostics.cpp \
    --ctest-junit build-cov/ctest-results.xml \
    --out-dir docs/dashboard \
    --require-doxygen-100

echo "[10/11] Running SysML v2 verification, traceability audit, and formal proofs..."
python3 tools/vanguard/vanguard.py sysml-verify "$ROOT_DIR" "$ROOT_DIR/build" --doxygen-xml "$ROOT_DIR/build/docs/doxygen/xml"

echo "[11/11] Running host ASan/UBSan test suites and bounded libFuzzer smoke targets..."
mkdir -p build/sanitizers
python3 tools/vanguard/vanguard.py sanitizers "$ROOT_DIR" "$ROOT_DIR/build/sanitizers"

echo "ALL ENGINEERING GATES PASSED."
