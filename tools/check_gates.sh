#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

echo "[1/8] Checking WebKit formatting (clang-format -style=WebKit)..."
mapfile -t CPP_FILES < <(find include src tests -type f \( -name '*.hpp' -o -name '*.cpp' \) | sort)
if [ "${#CPP_FILES[@]}" -eq 0 ]; then
    echo "No C++ files found under include/, src/, or tests/."
    exit 1
fi
clang-format -style=WebKit --dry-run --Werror "${CPP_FILES[@]}"

echo "[2/8] Checking zero 'using namespace' directives..."
if grep -rnE '^\s*using\s+namespace\s+' include src tests; then
    echo "Disallowed 'using namespace' directive detected."
    exit 1
fi

echo "[3/8] Verifying strict module dependency DAG..."
python3 tools/check_dag.py

echo "[4/8] Building and warning-checking with clang++ (C++23 + -Wdocumentation)..."
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/clang++ -DCOMPILER_ENABLE_DOC_WARNINGS=ON
cmake --build build

echo "[5/8] Building and warning-checking with g++ (C++23)..."
cmake -S . -B build-gcc -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/g++ -DCOMPILER_ENABLE_DOC_WARNINGS=OFF
cmake --build build-gcc

echo "[6/8] Running CTest suite (unit, ISO clauses, differential oracle, freestanding smoke)..."
ctest --test-dir build --output-on-failure

echo "[7/8] Generating Doxygen docs and UML graphs (WARN_AS_ERROR=YES)..."
mkdir -p build/docs/doxygen
doxygen Doxyfile

echo "[8/8] Running ASD-STE100 Issue 9 linter on Doxygen XML and diagnostics..."
python3 tools/ste100_lint.py build/docs/doxygen/xml src/diag/Diagnostics.cpp

echo "ALL PHASE 0 ENGINEERING GATES PASSED."
