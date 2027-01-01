#!/usr/bin/env bash
set -euo pipefail
# Linux ignores zero for piped core handlers. Use the one-byte sentinel.
# Keep the inherited limit in sanitiser processes.
prlimit --pid "$$" --core=1:1
export ASAN_OPTIONS="${ASAN_OPTIONS:+${ASAN_OPTIONS}:}disable_coredump=0"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:+${UBSAN_OPTIONS}:}disable_coredump=0"

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

usage() {
    echo "Usage: tools/check_gates.sh [quick|dev [--changed|--module NAME] | integration [--header BUCKET] | full | merge]" >&2
    exit 2
}

tier=${1-full}
if (( $# )); then shift; fi
focus=none
module=""
header=""
case "$tier" in
    full|merge) (( $# == 0 )) || usage ;;
    integration)
        if (( $# )); then
            [[ $# == 2 && $1 == --header && $2 =~ ^[a-zA-Z0-9_.-]+$ ]] || usage
            header=$2
        fi ;;
    quick|dev)
        if [[ $tier == quick ]]; then focus=changed; fi
        if (( $# )); then
            if [[ $# == 1 && $1 == --changed ]]; then
                focus=changed
            elif [[ $# == 2 && $1 == --module && $2 =~ ^[a-z0-9_]+$ && -d src/compiler/$2 ]]; then
                focus=module
                module=$2
            else
                usage
            fi
        fi ;;
    *) usage ;;
esac

started=${EPOCHREALTIME/./}
previous=$started
stage=""
timing() {
    local now=${EPOCHREALTIME/./}
    if [[ -n $stage ]]; then
        echo "[timing] $stage elapsed $(( (now - previous) / 1000 )) ms"
    fi
    previous=$now
    stage=$1
}
finish() {
    local status=$?
    timing ""
    echo "[timing] $tier elapsed $(( (previous - started) / 1000 )) ms (exit $status)"
}
trap finish EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

# CTest also reads this limit in Vanguard's labelled test processes.
export CTEST_PARALLEL_LEVEL="${CTEST_PARALLEL_LEVEL:-4}"
case "$CTEST_PARALLEL_LEVEL" in
    [1-8]) ;;
    *) echo "Set CTEST_PARALLEL_LEVEL to an integer from 1 to 8." >&2; exit 2 ;;
esac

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

build_clang() {
    cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/clang++ -DCOMPILER_ENABLE_DOC_WARNINGS=ON
    cmake --build build
}

run_local() {
    local labels='^(unit|integration|system|resilience|smoke)$' exclude='victorios_live_' omitted
    local filters=()
    echo "Local verification ($tier). Run tools/check_gates.sh merge before merging."
    if [[ $tier == integration ]]; then
        timing static
        python3 tools/vanguard/vanguard.py format "$ROOT_DIR"
        python3 tools/vanguard/vanguard.py dag "$ROOT_DIR"
        labels='^(unit|integration|system|resilience|smoke|smoke_ring3_live|smoke_libc_live|smoke_native_ccc_live)$'
        exclude=""
    elif [[ $tier == quick ]]; then
        labels='^unit$'
        exclude=""
    fi
    timing build
    build_clang
    if [[ $tier == integration ]]; then
        timing standards
        python3 tools/vanguard/vanguard.py code-standards "$ROOT_DIR" "$ROOT_DIR/build"
    fi
    timing selection
    if [[ $focus != none ]]; then
        omitted=$(python3 tools/select_gate_tests.py "$module")
        if [[ -n $omitted ]]; then exclude="${exclude:+$exclude|}$omitted"; fi
    fi
    if [[ -n $exclude ]]; then filters=(-E "$exclude"); fi
    timing tests
    ctest --test-dir build --no-tests=error --output-on-failure -L "$labels" "${filters[@]}"
    if [[ -n $header ]]; then
        timing conformance
        python3 tools/run_conformance.py --suites libcxx-stdlib --bucket "$header" \
            --check-regressions --jobs "$CTEST_PARALLEL_LEVEL" --timeout 150 \
            --out-json build/local-conformance.json --out-md build/local-conformance.md \
            --out-failures build/local-failures.json
    fi
    echo "Local checks passed ($tier). Merge verification remains required."
}

if [[ $tier != full && $tier != merge ]]; then
    run_local
    exit 0
fi

timing gate-1-2
echo "[1-2/14] Checking WebKit formatting and zero 'using namespace' directives..."
python3 tools/vanguard/vanguard.py format "$ROOT_DIR"

timing gate-3
echo "[3/14] Verifying strict module dependency DAG..."
python3 tools/vanguard/vanguard.py dag "$ROOT_DIR"

# Parallel branches share a worker budget. Join both before consuming outputs.
run_pair() {
    "$1" &
    local first=$!
    "$2" &
    local second=$!
    local rc=0 other=0
    wait "$first" || rc=$?
    wait "$second" || other=$?
    if (( rc != 0 )); then return "$rc"; fi
    return "$other"
}

clang_gate() {
    echo "[4/14] Building and warning-checking with clang++ (C++23 + -Wdocumentation)..."
    build_clang
}

gcc_gate() {
    echo "[5/14] Building and warning-checking with g++ (C++23)..."
    cmake -S . -B build-gcc -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/g++ -DCOMPILER_ENABLE_DOC_WARNINGS=OFF
    cmake --build build-gcc
}

parallel=${CENTURION_PARALLEL_GATES:-1}
budget=${CMAKE_BUILD_PARALLEL_LEVEL:-$CTEST_PARALLEL_LEVEL}
if [[ $parallel == 1 && $budget =~ ^[1-9][0-9]*$ ]] && (( budget >= 2 )); then
    timing gate-4-5
    CMAKE_BUILD_PARALLEL_LEVEL=$((budget / 2)) run_pair clang_gate gcc_gate
else
    timing gate-4
    clang_gate
    timing gate-5
    gcc_gate
fi

# An explicit empty value requests fresh compilation.
export CENTURION_BOOTSTRAP_CACHE="${CENTURION_BOOTSTRAP_CACHE-$ROOT_DIR/.cache/bootstrap}"
timing gate-6
echo "[6/14] Running CTest suite (unit, ISO clauses, differential oracle, freestanding smoke)..."
# Pin this invocation and keep its receipt in the invoking shell.
if [[ -z ${CCC_VICTORIOS_ROOT:-} ]]; then
    CCC_VICTORIOS_ROOT="$ROOT_DIR/../VictoriOS"
    if [[ ! -d $CCC_VICTORIOS_ROOT ]]; then CCC_VICTORIOS_ROOT="$ROOT_DIR/../victorios"; fi
fi
export CCC_VICTORIOS_ROOT
read -r VANGUARD_CTEST_SESSION < /proc/sys/kernel/random/uuid
export VANGUARD_CTEST_SESSION
receipt=$(python3 tools/vanguard/vanguard.py record-ctest "$ROOT_DIR" "$ROOT_DIR/build" --config "$config" \
    --exclude 'webkit_format_check|doxygen_coverage_check|ste100_style_check|host_coverage_check|sysml_verify|host_sanitisers_and_fuzz_check|module_dag_check|test_matrix_check|commit_report_check|code_standards_check')

documentation_gate() {
    echo "[7/14] Generating Doxygen docs and UML graphs (WARN_AS_ERROR=YES)..."
    python3 tools/vanguard/vanguard.py doxygen "$ROOT_DIR" "$ROOT_DIR/build" --config "$config"
    if [[ $parallel != 1 ]]; then timing gate-8; fi
    echo "[8/14] Running ASD-STE100 Issue 9 linter on Doxygen XML and diagnostics..."
    python3 tools/vanguard/vanguard.py ste100 "$ROOT_DIR" "$ROOT_DIR/build" --doxygen-xml "$ROOT_DIR/build/docs/doxygen/xml"
}

standards_gate() {
    echo "[9/14] Running Clean Code and MISRA C++:2023 code-standards gate..."
    python3 tools/vanguard/vanguard.py code-standards "$ROOT_DIR" "$ROOT_DIR/build"
}

if [[ $parallel == 1 ]]; then
    timing gate-7-9
    run_pair documentation_gate standards_gate
else
    timing gate-7
    documentation_gate
    timing gate-9
    standards_gate
fi

timing gate-10
echo "[10/14] Collecting GCC test coverage and generating Doxygen/Coverage dashboard..."
cmake -S . -B build-cov -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/g++ -DCOMPILER_ENABLE_COVERAGE=ON
cmake --build build-cov
find build-cov -name '*.gcda' -delete
ctest --test-dir build-cov --no-tests=error --output-on-failure --output-junit ctest-results.xml -E 'webkit_format_check|doxygen_coverage_check|ste100_style_check|host_coverage_check|sysml_verify|host_sanitisers_and_fuzz_check|module_dag_check|test_matrix_check|commit_report_check|code_standards_check'
python3 tools/generate_dashboard.py \
    --build-cov build-cov \
    --doxygen-xml build/docs/doxygen/xml \
    --diagnostics-cpp src/compiler/diag/Diagnostics.cpp \
    --ctest-junit build-cov/ctest-results.xml \
    --out-dir docs/dashboard \
    --require-doxygen-100

# Finish tracked dashboard writes before Vanguard fingerprints the source tree.
timing gate-11
echo "[11/14] Running Vanguard 11-discipline test-matrix gate..."
python3 tools/vanguard/vanguard.py test-matrix "$ROOT_DIR" "$ROOT_DIR/build" --config "$config" --ctest-receipt "$receipt"

timing gate-12
echo "[12/14] Running SysML v2 verification, traceability audit, and formal proofs..."
python3 tools/vanguard/vanguard.py sysml-verify "$ROOT_DIR" "$ROOT_DIR/build" --reuse-verified-matrix --config "$config" --doxygen-xml "$ROOT_DIR/build/docs/doxygen/xml"

timing gate-13
echo "[13/14] Running host ASan/UBSan test suites and bounded libFuzzer smoke targets..."
mkdir -p build/sanitisers
python3 tools/vanguard/vanguard.py sanitisers "$ROOT_DIR" "$ROOT_DIR/build/sanitisers"

timing gate-14
echo "[14/14] Validating commit engineering report..."
python3 tools/vanguard/vanguard.py commit-report "$ROOT_DIR" --rev HEAD

echo "ALL ENGINEERING GATES PASSED."
