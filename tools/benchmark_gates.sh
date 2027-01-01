#!/usr/bin/env bash
# Measure host scheduling and validated object reuse on the same checkout.
set -euo pipefail
cd "$(dirname "$0")/.."
prlimit --pid "$$" --core=1:1
mkdir -p build
out=$(mktemp -d "$PWD/build/gate-benchmark.XXXXXXXX")
echo "Benchmark directory: $out"
export CENTURION_BOOTSTRAP_CACHE="$out/cache"
unset CENTURION_WORKER_LAUNCHER
for mode in cold warm; do
    export CENTURION_PARALLEL_GATES=0
    if [[ $mode == warm ]]; then export CENTURION_PARALLEL_GATES=1; fi
    touch "$out/$mode.start"
    echo "Starting $mode verification"
    bash tools/check_gates.sh merge >"$out/$mode.log" 2>&1 || {
        rc=$?
        tail -30 "$out/$mode.log"
        exit "$rc"
    }
    grep -Fxq 'ALL ENGINEERING GATES PASSED.' "$out/$mode.log"
    cp build-cov/ctest-results.xml "$out/$mode-coverage.xml"
    mkdir "$out/$mode"
    cp build/verification/{test_matrix_report,run_manifest,sysml_verify_report}.json "$out/$mode/"
    find build/verification -name 'ctest-*.xml' -newer "$out/$mode.start" -exec cp {} "$out/$mode/" \;
    sha256sum build/{ccc,ccc_cxxabi.o} build-cov/{ccc,ccc_cxxabi.o} >"$out/$mode.sha256"
    grep '^\[timing\]' "$out/$mode.log"
done
cmp "$out/cold.sha256" "$out/warm.sha256"
python3 - "$out" <<'PY'
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

root = Path(sys.argv[1])
for coverage in (False, True):
    inventories = []
    for mode in ("cold", "warm"):
        if coverage:
            report = root / f"{mode}-coverage.xml"
        else:
            report, = (root / mode).glob("ctest-*.xml")
        cases = ET.parse(report).findall(".//testcase")
        bootstrap, = [c for c in cases if c.get("name") == "selfhost.three_stage_bootstrap"]
        log = bootstrap.findtext("system-out", "")
        digest = re.search(r"\[FIXED-POINT PASS\].* == ([a-f0-9]{64})", log)
        if not digest or any(c.find("failure") is not None for c in cases):
            raise SystemExit(f"Invalid test evidence in {report}")
        inventories.append((sorted((c.get("name"), c.get("status")) for c in cases), digest[1]))
        print(report.name, len(cases), "tests, bootstrap", bootstrap.get("time"), "s")
        print(*[line for line in log.splitlines() if "reused" in line], sep="\n")
    if inventories[0] != inventories[1]:
        raise SystemExit("Test inventory or fixed point changed between runs")
PY
awk '/^\[timing\] merge elapsed/ {
    if (++n == 1) cold=$4
    else printf "Cold %.3f s, warm %.3f s, reduction %.2f%%\n",cold/1000,$4/1000,100*(cold-$4)/cold
} END { if (n != 2) exit 1 }' "$out/cold.log" "$out/warm.log"
