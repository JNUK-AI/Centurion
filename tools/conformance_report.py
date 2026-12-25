#!/usr/bin/env python3
"""Report aggregation, histogram calculation, markdown rendering, and baseline persistence."""

from __future__ import annotations

import datetime
import json
import pathlib
import subprocess

from conformance_specs import TestResult


_ACC_TOTAL_KEYS = (
    "evaluated", "passed", "xfail", "regressions", "progressions",
    "crashes", "compiler_crashes", "runtime_crashes", "timeouts", "skipped",
)
_ACC_KIND_KEYS = (
    "evaluated", "passed", "xfail", "regressions", "progressions",
    "crashes", "compiler_crashes", "runtime_crashes", "timeouts",
)
_ISO_SUM_KEYS = (
    "evaluated", "passed", "positive_evaluated", "positive_passed",
    "negative_evaluated", "negative_passed", "compiler_crashes",
    "runtime_crashes", "excluded_non_iso",
)


def _empty_kind_stats() -> dict:
    return {k: 0 for k in _ACC_KIND_KEYS} | {"pass_pct": 0.0}


def _empty_acc() -> dict:
    return {
        "evaluated": 0, "passed": 0, "xfail": 0, "regressions": 0, "progressions": 0,
        "crashes": 0, "compiler_crashes": 0, "runtime_crashes": 0, "timeouts": 0, "skipped": 0,
        "pass_pct": 0.0, "positive_evaluated": 0, "positive_passed": 0, "positive_pass_pct": 0.0,
        "negative_evaluated": 0, "negative_passed": 0, "negative_pass_pct": 0.0,
        "by_kind": {k: _empty_kind_stats() for k in ("positive_compile", "positive_run", "negative")},
    }


def _empty_iso_acc() -> dict:
    return {
        "evaluated": 0, "passed": 0, "pass_pct": 0.0,
        "positive_evaluated": 0, "positive_passed": 0, "positive_pass_pct": 0.0,
        "negative_evaluated": 0, "negative_passed": 0, "negative_pass_pct": 0.0,
        "compiler_crashes": 0, "runtime_crashes": 0, "excluded_non_iso": 0, "excluded_by_reason": {},
    }


def _record_iso_result(r: TestResult, iso_obj: dict) -> None:
    if not r.iso_pure:
        iso_obj["excluded_non_iso"] += 1
        reason = r.non_iso_reason or "other"
        iso_obj["excluded_by_reason"][reason] = iso_obj["excluded_by_reason"].get(reason, 0) + 1
        return
    iso_obj["evaluated"] += 1
    eff_iso_status = r.iso_status or r.status
    prefix = "negative" if r.kind == "negative" else "positive"
    iso_obj[f"{prefix}_evaluated"] += 1
    if eff_iso_status == "PASS":
        iso_obj["passed"] += 1
        iso_obj[f"{prefix}_passed"] += 1
    if r.compiler_crash:
        iso_obj["compiler_crashes"] += 1
    if r.runtime_crash:
        iso_obj["runtime_crashes"] += 1


def _inc_all(targets: tuple[dict, ...], key: str) -> None:
    for obj in targets:
        obj[key] += 1


def _append_capped(bucket: list, item: object, limit: int = 50) -> None:
    if limit <= 0 or len(bucket) < limit:
        bucket.append(item)


def _record_pass_fail(
    r: TestResult,
    targets: tuple[dict, ...],
    base_set: set[str],
    has_baseline: bool,
    lists: dict[str, list],
) -> None:
    if r.status == "PASS":
        _inc_all(targets, "passed")
        if has_baseline and r.test_id not in base_set:
            _inc_all(targets, "progressions")
            _append_capped(lists["progressions"], r.test_id)
        return
    entry = {"test_id": r.test_id, "detail": r.detail}
    for flag, key, cap in (
        (r.crash, "crashes", 50),
        (r.compiler_crash, "compiler_crashes", 0),
        (r.runtime_crash, "runtime_crashes", 50),
    ):
        if flag:
            _inc_all(targets, key)
            _append_capped(lists[key], entry, cap)
    if r.timeout:
        _inc_all(targets, "timeouts")
    outcome_key = "regressions" if r.test_id in base_set else "xfail"
    _inc_all(targets, outcome_key)
    if outcome_key == "regressions":
        _append_capped(lists["regressions"], entry)


def _finalise_acc(acc: dict) -> None:
    ev = acc["evaluated"]
    acc["pass_pct"] = round((acc["passed"] / ev) * 100.0, 2) if ev else 0.0
    for k_obj in acc["by_kind"].values():
        kev = k_obj["evaluated"]
        k_obj["pass_pct"] = round((k_obj["passed"] / kev) * 100.0, 2) if kev else 0.0
    pos_ev = acc["by_kind"]["positive_compile"]["evaluated"] + acc["by_kind"]["positive_run"]["evaluated"]
    pos_pa = acc["by_kind"]["positive_compile"]["passed"] + acc["by_kind"]["positive_run"]["passed"]
    neg_ev = acc["by_kind"]["negative"]["evaluated"]
    neg_pa = acc["by_kind"]["negative"]["passed"]
    acc["positive_evaluated"] = pos_ev
    acc["positive_passed"] = pos_pa
    acc["positive_pass_pct"] = round((pos_pa / pos_ev) * 100.0, 2) if pos_ev else 0.0
    acc["negative_evaluated"] = neg_ev
    acc["negative_passed"] = neg_pa
    acc["negative_pass_pct"] = round((neg_pa / neg_ev) * 100.0, 2) if neg_ev else 0.0


def _finalise_iso(acc: dict) -> None:
    ev = acc["evaluated"]
    acc["pass_pct"] = round((acc["passed"] / ev) * 100.0, 2) if ev else 0.0
    pos_ev = acc["positive_evaluated"]
    neg_ev = acc["negative_evaluated"]
    acc["positive_pass_pct"] = round((acc["positive_passed"] / pos_ev) * 100.0, 2) if pos_ev else 0.0
    acc["negative_pass_pct"] = round((acc["negative_passed"] / neg_ev) * 100.0, 2) if neg_ev else 0.0
    acc["excluded_by_reason"] = dict(sorted(acc["excluded_by_reason"].items()))


def _add_iso_into(dst: dict, src: dict) -> None:
    for k in _ISO_SUM_KEYS:
        dst[k] += src[k]
    for rk, rv in src["excluded_by_reason"].items():
        dst["excluded_by_reason"][rk] = dst["excluded_by_reason"].get(rk, 0) + rv


def _merge_suite_totals(suites_acc: dict[str, dict], iso_suites_acc: dict[str, dict], suite_modes: dict[str, str]) -> tuple[dict, dict, dict]:
    totals = _empty_acc()
    iso_totals = _empty_iso_acc()
    iso_ccc_totals = _empty_iso_acc()
    for sname, s_obj in suites_acc.items():
        _finalise_acc(s_obj)
        for b_obj in s_obj["buckets"].values():
            _finalise_acc(b_obj)
        for k in _ACC_TOTAL_KEYS:
            totals[k] += s_obj[k]
        for kname in ("positive_compile", "positive_run", "negative"):
            for k in _ACC_KIND_KEYS:
                totals["by_kind"][kname][k] += s_obj["by_kind"][kname][k]
        iso_obj = iso_suites_acc[sname]
        _finalise_iso(iso_obj)
        _add_iso_into(iso_totals, iso_obj)
        if suite_modes.get(sname) != "host-header-audit":
            _add_iso_into(iso_ccc_totals, iso_obj)
    _finalise_acc(totals)
    _finalise_iso(iso_totals)
    _finalise_iso(iso_ccc_totals)
    return totals, iso_totals, iso_ccc_totals


def _load_manifest_dict(cache_dir: pathlib.Path) -> dict:
    manifest_path = cache_dir / "manifest.json"
    if not manifest_path.exists():
        return {}
    try:
        return json.loads(manifest_path.read_text(encoding="utf-8"))
    except json.JSONDecodeError:
        return {}


def build_report(
    results: list[TestResult],
    baseline_passing: dict[str, set[str]],
    ccc: pathlib.Path,
    cache_dir: pathlib.Path,
    root: pathlib.Path,
) -> dict:
    """Aggregate test outcomes against the baseline ratchet into a JSON report."""
    git_res = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=root, capture_output=True, text=True, check=False)
    git_sha = git_res.stdout.strip() if git_res.returncode == 0 else "unknown"
    generated_utc = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")
    manifest = _load_manifest_dict(cache_dir)

    suites_acc: dict[str, dict] = {}
    iso_suites_acc: dict[str, dict] = {}
    suite_modes: dict[str, str] = {}
    lists: dict[str, list] = {"regressions": [], "progressions": [], "crashes": [], "compiler_crashes": [], "runtime_crashes": []}

    for r in results:
        if r.suite not in suites_acc:
            suites_acc[r.suite] = _empty_acc() | {"buckets": {}}
            iso_suites_acc[r.suite] = _empty_iso_acc()
            suite_modes[r.suite] = r.mode
        s_obj = suites_acc[r.suite]
        b_obj = s_obj["buckets"].setdefault(r.bucket, _empty_acc())
        if r.status == "SKIP":
            _inc_all((s_obj, b_obj), "skipped")
            continue
        kind_key = r.kind if r.kind in s_obj["by_kind"] else "positive_compile"
        targets = (s_obj, b_obj, s_obj["by_kind"][kind_key], b_obj["by_kind"][kind_key])
        _inc_all(targets, "evaluated")
        _record_iso_result(r, iso_suites_acc[r.suite])
        _record_pass_fail(r, targets, baseline_passing.get(r.suite, set()), bool(baseline_passing), lists)

    totals, iso_totals, iso_ccc_totals = _merge_suite_totals(suites_acc, iso_suites_acc, suite_modes)
    return {
        "generated_utc": generated_utc, "ccc": str(ccc), "git_sha": git_sha, "manifest": manifest,
        "totals": totals, "suites": suites_acc,
        "iso_compliance": {"totals": iso_totals, "ccc_totals": iso_ccc_totals, "suites": dict(sorted(iso_suites_acc.items()))},
        **lists,
    }


def build_failure_histograms(
    results: list[TestResult],
    ccc: pathlib.Path,
    root: pathlib.Path,
) -> dict:
    """Aggregate categorised failure histograms across suites and buckets."""
    git_res = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=root, capture_output=True, text=True, check=False)
    git_sha = git_res.stdout.strip() if git_res.returncode == 0 else "unknown"
    generated_utc = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")

    totals: dict[str, int] = {}
    by_suite: dict[str, dict[str, int]] = {}
    by_bucket: dict[str, dict[str, dict[str, int]]] = {}
    samples: dict[str, list[dict[str, str]]] = {}

    for r in results:
        if r.status != "FAIL":
            continue
        cat = r.failure_category or "sema_reject"
        totals[cat] = totals.get(cat, 0) + 1

        s_hist = by_suite.setdefault(r.suite, {})
        s_hist[cat] = s_hist.get(cat, 0) + 1

        sb_hist = by_bucket.setdefault(r.suite, {}).setdefault(r.bucket, {})
        sb_hist[cat] = sb_hist.get(cat, 0) + 1

        cat_samples = samples.setdefault(cat, [])
        if len(cat_samples) < 25:
            cat_samples.append({"test_id": r.test_id, "detail": r.detail})

    return {
        "generated_utc": generated_utc,
        "ccc": str(ccc),
        "git_sha": git_sha,
        "total_failures": sum(totals.values()),
        "totals_by_category": dict(sorted(totals.items(), key=lambda kv: (-kv[1], kv[0]))),
        "by_suite": {
            suite: dict(sorted(hist.items(), key=lambda kv: (-kv[1], kv[0])))
            for suite, hist in sorted(by_suite.items())
        },
        "by_bucket": {
            suite: {
                bucket: dict(sorted(hist.items(), key=lambda kv: (-kv[1], kv[0])))
                for bucket, hist in sorted(buckets.items())
            }
            for suite, buckets in sorted(by_bucket.items())
        },
        "samples_by_category": dict(sorted(samples.items())),
    }


def _render_iso_section(iso: dict) -> list[str]:
    ic = iso["ccc_totals"]
    it = iso["totals"]
    lines = [
        "## Pure ISO/IEC 14882:2024 (C++23) Compliance Scorecard",
        "",
        f"- **Centurion (`ccc`) Pure-ISO Summary:** {ic['passed']} / {ic['evaluated']} ({ic['pass_pct']:.2f}%) | Positive Pass: {ic['positive_passed']} / {ic['positive_evaluated']} ({ic['positive_pass_pct']:.2f}%) | Negative Pass (ISO §4.1/2): {ic['negative_passed']} / {ic['negative_evaluated']} ({ic['negative_pass_pct']:.2f}%) | ICEs: {ic['compiler_crashes']} | Runtime Crashes: {ic['runtime_crashes']} | Excluded Non-ISO: {ic['excluded_non_iso']}",
        f"- **All Suites Pure-ISO Summary:** {it['passed']} / {it['evaluated']} ({it['pass_pct']:.2f}%) | Positive Pass: {it['positive_passed']} / {it['positive_evaluated']} ({it['positive_pass_pct']:.2f}%) | Negative Pass (ISO §4.1/2): {it['negative_passed']} / {it['negative_evaluated']} ({it['negative_pass_pct']:.2f}%) | ICEs: {it['compiler_crashes']} | Runtime Crashes: {it['runtime_crashes']} | Excluded Non-ISO: {it['excluded_non_iso']}",
        "",
        "| Suite | Pure-ISO Eval | Passed | Pass % | Positive Pass | Negative Pass (ISO §4.1/2) | ICEs | Runtime Crashes | Excluded Non-ISO |",
        "| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
    ]
    for suite_name, s in sorted(iso["suites"].items()):
        pos_str = f"{s['positive_passed']}/{s['positive_evaluated']} ({s['positive_pass_pct']:.2f}%)"
        neg_str = f"{s['negative_passed']}/{s['negative_evaluated']} ({s['negative_pass_pct']:.2f}%)"
        lines.append(f"| `{suite_name}` | {s['evaluated']} | {s['passed']} | {s['pass_pct']:.2f}% | {pos_str} | {neg_str} | {s['compiler_crashes']} | {s['runtime_crashes']} | {s['excluded_non_iso']} |")
    lines.append("")
    return lines


def _render_suite_summary(suites: dict) -> list[str]:
    lines = [
        "## Suite Summary",
        "",
        "| Suite | Evaluated | Passed | Pass % | Positive Pass | Negative Pass | XFAIL | Regressions | ICEs | Runtime Crashes | Timeouts | Skipped |",
        "| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
    ]
    for suite_name, s in sorted(suites.items()):
        pos_str = f"{s['positive_passed']}/{s['positive_evaluated']} ({s['positive_pass_pct']:.2f}%)"
        neg_str = f"{s['negative_passed']}/{s['negative_evaluated']} ({s['negative_pass_pct']:.2f}%)"
        lines.append(
            f"| `{suite_name}` | {s['evaluated']} | {s['passed']} | {s['pass_pct']:.2f}% | "
            f"{pos_str} | {neg_str} | {s['xfail']} | {s['regressions']} | {s.get('compiler_crashes', 0)} | {s.get('runtime_crashes', 0)} | {s['timeouts']} | {s['skipped']} |"
        )
    return lines


def _render_bucket_breakdowns(suites: dict) -> list[str]:
    lines: list[str] = []
    for suite_name, s in sorted(suites.items()):
        lines.extend([
            "",
            f"## Breakdown: `{suite_name}`",
            "",
            "| Bucket (Clause / Header) | Evaluated | Passed | Pass % | Positive Pass | Negative Pass | XFAIL | Crashes | Skipped |",
            "| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
        ])
        for bname, b in sorted(s["buckets"].items()):
            bpos = f"{b['positive_passed']}/{b['positive_evaluated']} ({b['positive_pass_pct']:.2f}%)"
            bneg = f"{b['negative_passed']}/{b['negative_evaluated']} ({b['negative_pass_pct']:.2f}%)"
            lines.append(f"| `{bname}` | {b['evaluated']} | {b['passed']} | {b['pass_pct']:.2f}% | {bpos} | {bneg} | {b['xfail']} | {b['crashes']} | {b['skipped']} |")
    return lines


def render_markdown(report: dict) -> str:
    """Format a concise Markdown conformance scorecard."""
    t = report["totals"]
    comp_ices = t.get("compiler_crashes", 0)
    run_crashes = t.get("runtime_crashes", 0)
    lines: list[str] = [
        "# Open-Source C++23 Conformance Scorecard (Layer 1 + Layer 2)",
        "",
        f"- **Generated (UTC):** {report['generated_utc']}",
        f"- **Git SHA:** `{report['git_sha']}`",
        f"- **Compiler:** `{report['ccc']}`",
        f"- **Overall Evaluated:** {t['passed']} / {t['evaluated']} ({t['pass_pct']:.2f}%) | Positive Pass: {t['positive_passed']} / {t['positive_evaluated']} ({t['positive_pass_pct']:.2f}%) | Negative Pass: {t['negative_passed']} / {t['negative_evaluated']} ({t['negative_pass_pct']:.2f}%) | XFAIL: {t['xfail']} | Regressions: {t['regressions']} | ICEs: {comp_ices} | Runtime Crashes: {run_crashes} (Total Crashes: {t['crashes']}) | Skipped: {t['skipped']}",
        "",
    ]
    if report.get("iso_compliance"):
        lines.extend(_render_iso_section(report["iso_compliance"]))
    lines.extend(_render_suite_summary(report["suites"]))
    lines.extend(_render_bucket_breakdowns(report["suites"]))
    if report.get("compiler_crashes"):
        lines.extend(["", "## Compiler ICEs", ""])
        lines.extend(f"- `{item['test_id']}` ({item['detail']})" for item in report["compiler_crashes"])
    if report["regressions"]:
        lines.extend(["", "## Regressions (Sample)", ""])
        lines.extend(f"- `{item['test_id']}` ({item['detail']})" for item in report["regressions"])
    return "\n".join(lines) + "\n"


def load_baseline(path: pathlib.Path) -> dict[str, set[str]]:
    """Load baseline passing test IDs per suite."""
    if not path.exists():
        return {}
    data = json.loads(path.read_text(encoding="utf-8"))
    raw_map = data.get("passing_tests", {})
    return {suite: set(ids) for suite, ids in raw_map.items()}


def save_baseline(path: pathlib.Path, results: list[TestResult], cache_dir: pathlib.Path) -> None:
    """Save current passing test IDs per suite to the baseline file."""
    manifest_refs: dict = {}
    manifest_path = cache_dir / "manifest.json"
    if manifest_path.exists():
        try:
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            for repo in ("llvm", "gcc"):
                if repo in manifest:
                    manifest_refs[repo] = {
                        "ref": manifest[repo].get("ref"),
                        "commit": manifest[repo].get("commit"),
                    }
        except json.JSONDecodeError as exc:
            _ = exc

    passing_map: dict[str, list[str]] = {}
    for r in results:
        if r.status == "PASS":
            passing_map.setdefault(r.suite, []).append(r.test_id)
    for suite in passing_map:
        passing_map[suite].sort()

    payload = {
        "version": 1,
        "generated_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC"),
        "manifest_refs": manifest_refs,
        "passing_tests": passing_map,
    }
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")

