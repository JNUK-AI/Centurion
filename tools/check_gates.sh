#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

echo "[1/10] Checking WebKit formatting (clang-format -style=WebKit)..."
mapfile -t CPP_FILES < <(find include src tests -type f \( -name '*.hpp' -o -name '*.cpp' \) | sort)
if [ "${#CPP_FILES[@]}" -eq 0 ]; then
    echo "No C++ files found under include/, src/, or tests/."
    exit 1
fi
clang-format -style=WebKit --dry-run --Werror "${CPP_FILES[@]}"

echo "[2/10] Checking zero 'using namespace' directives..."
if grep -rnE '^\s*using\s+namespace\s+' include src tests; then
    echo "Disallowed 'using namespace' directive detected."
    exit 1
fi

echo "[3/10] Verifying strict module dependency DAG..."
python3 tools/check_dag.py

echo "[4/10] Building and warning-checking with clang++ (C++23 + -Wdocumentation)..."
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/clang++ -DCOMPILER_ENABLE_DOC_WARNINGS=ON
cmake --build build

echo "[5/10] Building and warning-checking with g++ (C++23)..."
cmake -S . -B build-gcc -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/g++ -DCOMPILER_ENABLE_DOC_WARNINGS=OFF
cmake --build build-gcc

echo "[6/10] Running CTest suite (unit, ISO clauses, differential oracle, freestanding smoke)..."
ctest --test-dir build --output-on-failure

echo "[7/10] Generating Doxygen docs and UML graphs (WARN_AS_ERROR=YES)..."
mkdir -p build/docs/doxygen
doxygen Doxyfile

echo "[8/10] Running ASD-STE100 Issue 9 linter on Doxygen XML and diagnostics..."
python3 tools/ste100_lint.py build/docs/doxygen/xml src/diag/Diagnostics.cpp

echo "[9/10] Collecting GCC test coverage and generating Doxygen/Coverage dashboard..."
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

echo "[10/10] Running SysML v2 verification, traceability audit, and formal proofs..."
python3 tools/sysml_verify.py "$ROOT_DIR" "$ROOT_DIR/build" --doxygen-xml "$ROOT_DIR/build/docs/doxygen/xml"

echo "ALL ENGINEERING GATES PASSED."
