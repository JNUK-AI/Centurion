#!/usr/bin/env python3
"""Generate Doxygen documentation coverage and GCC gcov test coverage dashboard."""

from __future__ import annotations

import argparse
import datetime
import html
import json
import pathlib
import re
import subprocess
import sys
import xml.etree.ElementTree as ET


MODULE_ORDER = ["target", "diag", "lex", "parse", "sema", "hir", "ssa", "x64", "driver"]


def run_cmd(cmd: list[str], cwd: pathlib.Path | None = None) -> subprocess.CompletedProcess[str]:
    """Run a subprocess command and capture text output."""
    return subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, check=False)


def normalise_repo_path(raw_path: str, root: pathlib.Path) -> str | None:
    """Convert an absolute or relative path into a repo-relative path under include/compiler or src."""
    if not raw_path:
        return None
    p = pathlib.Path(raw_path)
    if not p.is_absolute():
        p = (root / p).resolve()
    else:
        p = p.resolve()
    try:
        rel = p.relative_to(root.resolve()).as_posix()
    except ValueError:
        return None
    if rel.startswith("include/compiler/") or rel.startswith("src/"):
        return rel
    return None


def module_from_rel_path(rel_path: str) -> str:
    """Extract compiler module name from a repo-relative file path."""
    parts = rel_path.split("/")
    if len(parts) >= 3 and parts[0] == "include" and parts[1] == "compiler":
        return parts[2]
    if len(parts) >= 3 and parts[0] == "src" and parts[1] == "compiler":
        return parts[2]
    return "other"


def has_doc_text(elem: ET.Element | None) -> bool:
    """Return True if a Doxygen description element contains non-whitespace text."""
    if elem is None:
        return False
    return bool("".join(elem.itertext()).strip())


def format_line_ranges(lines: list[int]) -> str:
    """Collapse sorted line numbers into compact ranges like '12-15, 22'."""
    if not lines:
        return "None"
    ranges: list[str] = []
    start = prev = lines[0]
    for num in lines[1:]:
        if num == prev + 1:
            prev = num
        else:
            ranges.append(f"{start}" if start == prev else f"{start}-{prev}")
            start = prev = num
    ranges.append(f"{start}" if start == prev else f"{start}-{prev}")
    return ", ".join(ranges)


def _has_el_doc(elem: ET.Element) -> bool:
    """Return True when an XML element carries brief or detailed documentation."""
    return has_doc_text(elem.find("briefdescription")) or has_doc_text(elem.find("detaileddescription"))


def _record_doxy_entity(seen: dict[str, dict], entry: dict) -> None:
    """Insert or update one seen Doxygen entity record."""
    eid = entry["id"]
    if eid in seen:
        seen[eid]["documented"] = seen[eid]["documented"] or entry["documented"]
        return
    seen[eid] = entry


def _ingest_doxy_member(mdef: ET.Element, cfile: str | None, root: pathlib.Path, seen: dict[str, dict]) -> None:
    """Record one Doxygen memberdef and any nested enumvalue children."""
    mkind = mdef.attrib.get("kind", "")
    if mkind not in {"function", "variable", "enum", "typedef"}:
        return
    mloc = mdef.find("location")
    mfile = normalise_repo_path(mloc.attrib.get("file", "") if mloc is not None else "", root) or cfile
    if mfile is None:
        return
    mname = (mdef.findtext("qualifiedname") or mdef.findtext("name") or "").strip()
    mod = module_from_rel_path(mfile)
    _record_doxy_entity(seen, {"id": f"member:{mdef.attrib.get('id', '')}", "kind": mkind, "name": mname, "file": mfile, "module": mod, "documented": _has_el_doc(mdef)})
    if mkind != "enum":
        return
    for eval_el in mdef.findall("enumvalue"):
        ev_name = (eval_el.findtext("name") or "").strip()
        _record_doxy_entity(seen, {"id": f"enumval:{eval_el.attrib.get('id', '')}", "kind": "enumvalue", "name": f"{mname}::{ev_name}", "file": mfile, "module": mod, "documented": _has_el_doc(eval_el)})


def _ingest_doxy_xml(xml_path: pathlib.Path, root: pathlib.Path, seen: dict[str, dict], file_links: dict[str, str]) -> None:
    """Parse one Doxygen XML file and record its compounds and members."""
    try:
        root_el = ET.parse(xml_path).getroot()
    except ET.ParseError:
        return
    for cdef in root_el.findall("compounddef"):
        ckind, cid = cdef.attrib.get("kind", ""), cdef.attrib.get("id", "")
        cname = (cdef.findtext("compoundname") or "").strip()
        loc = cdef.find("location")
        cfile = normalise_repo_path(loc.attrib.get("file", "") if loc is not None else "", root)
        if ckind == "file" and cfile is not None:
            file_links[cfile] = f"../../build/docs/doxygen/html/{cid}.html"
            _record_doxy_entity(seen, {"id": f"compound:{cid}", "kind": "file", "name": cname or cfile, "file": cfile, "module": module_from_rel_path(cfile), "documented": _has_el_doc(cdef)})
        elif ckind in {"class", "struct"} and cfile is not None:
            _record_doxy_entity(seen, {"id": f"compound:{cid}", "kind": ckind, "name": cname, "file": cfile, "module": module_from_rel_path(cfile), "documented": _has_el_doc(cdef)})
        for mdef in cdef.findall(".//memberdef"):
            _ingest_doxy_member(mdef, cfile, root, seen)


def _run_ste100_summary(root: pathlib.Path, xml_dir: pathlib.Path) -> dict[str, int]:
    """Run Vanguard STE100 and extract summary counts."""
    vanguard_script = root / "tools" / "vanguard" / "vanguard.py"
    ste_summary = {"xml_files": 0, "descriptions": 0, "diagnostics": 0, "violations": 0}
    if not vanguard_script.exists():
        return ste_summary
    ste_res = run_cmd([sys.executable, str(vanguard_script), "ste100", str(root), "--doxygen-xml", str(xml_dir)], cwd=root)
    match = re.search(r"xml_files=(\d+),\s*descriptions=(\d+),\s*diagnostics=(\d+),\s*violations=(\d+)", ste_res.stdout)
    if match:
        return {"xml_files": int(match.group(1)), "descriptions": int(match.group(2)), "diagnostics": int(match.group(3)), "violations": int(match.group(4))}
    if ste_res.returncode == 0:
        ste_summary["violations"] = 0
    return ste_summary


def collect_doxygen_metrics(xml_dir: pathlib.Path, diag_cpp: pathlib.Path, root: pathlib.Path) -> dict:
    """Parse Doxygen XML files and STE100 lint summary."""
    _ = diag_cpp
    seen_entities: dict[str, dict] = {}
    file_links: dict[str, str] = {}
    for xml_path in sorted(xml_dir.glob("*.xml")):
        if xml_path.name != "index.xml":
            _ingest_doxy_xml(xml_path, root, seen_entities, file_links)
    total = len(seen_entities)
    documented = sum(1 for item in seen_entities.values() if item["documented"])
    kind_stats: dict[str, dict[str, int]] = {}
    for item in seen_entities.values():
        entry = kind_stats.setdefault(item["kind"], {"total": 0, "documented": 0})
        entry["total"] += 1
        entry["documented"] += int(bool(item["documented"]))
    svg_dir = xml_dir.parent / "html"
    svg_count = len(list(svg_dir.glob("*.svg"))) if svg_dir.is_dir() else 0
    return {
        "total": total, "documented": documented, "pct": round((documented / total) * 100.0, 2) if total else 100.0,
        "undocumented": [i for i in seen_entities.values() if not i["documented"]], "by_kind": kind_stats,
        "entities": list(seen_entities.values()), "file_links": file_links,
        "ste100": _run_ste100_summary(root, xml_dir), "uml_svg_count": svg_count,
    }


def _merge_gcov_file(fentry: dict, rel: str, acc: dict) -> None:
    """Merge function, line, and non-EH branch hit counts for one gcov file entry."""
    f_lines = acc["lines"].setdefault(rel, {})
    f_branches = acc["branches"].setdefault(rel, {})
    f_funcs = acc["funcs"].setdefault(rel, {})
    for fn in fentry.get("functions", []):
        fname = fn.get("demangled_name") or fn.get("name") or ""
        cnt = int(fn.get("execution_count", 0))
        if fname and cnt > f_funcs.get(fname, -1):
            f_funcs[fname] = cnt
    for ln in fentry.get("lines", []):
        lnum, cnt = int(ln.get("line_number", 0)), int(ln.get("count", 0))
        if lnum <= 0:
            continue
        if cnt > f_lines.get(lnum, -1):
            f_lines[lnum] = cnt
        for b_idx, br in enumerate(ln.get("branches", [])):
            if br.get("throw", False):
                acc["eh"].add((rel, lnum, b_idx))
            elif int(br.get("count", 0)) > f_branches.get((lnum, b_idx), -1):
                f_branches[(lnum, b_idx)] = int(br.get("count", 0))


def _pct(cov: int, tot: int) -> float:
    """Compute a percentage rounded to two decimal places."""
    return round((cov / tot) * 100.0, 2) if tot else 100.0


def _summarise_gcov_files(acc: dict) -> dict[str, dict]:
    """Build per-file line, function, and branch coverage records."""
    per_file: dict[str, dict] = {}
    for rel in sorted(set(acc["lines"]) | set(acc["funcs"])):
        fl, fb, ff = acc["lines"].get(rel, {}), acc["branches"].get(rel, {}), acc["funcs"].get(rel, {})
        l_tot, l_cov = len(fl), sum(1 for c in fl.values() if c > 0)
        f_tot, f_cov = len(ff), sum(1 for c in ff.values() if c > 0)
        b_tot, b_cov = len(fb), sum(1 for c in fb.values() if c > 0)
        uncov = sorted(num for num, c in fl.items() if c == 0)
        per_file[rel] = {
            "lines_total": l_tot, "lines_covered": l_cov, "lines_pct": _pct(l_cov, l_tot),
            "functions_total": f_tot, "functions_covered": f_cov, "functions_pct": _pct(f_cov, f_tot),
            "branches_total": b_tot, "branches_covered": b_cov, "branches_pct": _pct(b_cov, b_tot),
            "uncovered_lines": uncov, "uncovered_ranges": format_line_ranges(uncov),
        }
    return per_file


def collect_gcov_metrics(build_cov: pathlib.Path, root: pathlib.Path) -> dict:
    """Run gcov --json-format --stdout -b across compiler target objects and merge results."""
    target_dirs = [p for p in sorted((build_cov / "CMakeFiles").glob("*.dir")) if p.name.startswith("compiler_") or p.name == "ccc.dir"]
    gcno_files = [g for tdir in target_dirs for g in sorted(tdir.rglob("*.gcno"))]
    acc: dict = {"lines": {}, "branches": {}, "funcs": {}, "eh": set()}
    for gcno in gcno_files:
        res = run_cmd(["/usr/bin/gcov", "--json-format", "--stdout", "-b", str(gcno)], cwd=root)
        if res.returncode != 0 or not res.stdout.strip():
            continue
        for fentry in json.loads(res.stdout).get("files", []):
            rel = normalise_repo_path(fentry.get("file", ""), root)
            if rel is not None:
                _merge_gcov_file(fentry, rel, acc)
    per_file = _summarise_gcov_files(acc)
    totals = {k: sum(v[k] for v in per_file.values()) for k in ("lines_total", "lines_covered", "functions_total", "functions_covered", "branches_total", "branches_covered")}
    return {
        "gcno_count": len(gcno_files), **totals,
        "lines_pct": _pct(totals["lines_covered"], totals["lines_total"]),
        "functions_pct": _pct(totals["functions_covered"], totals["functions_total"]),
        "branches_pct": _pct(totals["branches_covered"], totals["branches_total"]),
        "branches_eh_excluded": len(acc["eh"]), "per_file": per_file,
    }


def collect_ctest_metrics(junit_path: pathlib.Path) -> dict:
    """Parse CTest JUnit XML results."""
    if not junit_path.exists():
        return {"total": 0, "passed": 0, "failed": 0, "duration_s": 0.0, "tests": []}
    tree = ET.parse(junit_path)
    root_el = tree.getroot()
    tests: list[dict] = []
    for tc in root_el.iter("testcase"):
        name = tc.attrib.get("name", "")
        time_s = float(tc.attrib.get("time", "0") or 0.0)
        failed = tc.find("failure") is not None or tc.find("error") is not None
        tests.append({"name": name, "status": "FAIL" if failed else "PASS", "time_s": round(time_s, 4)})
    passed = sum(1 for t in tests if t["status"] == "PASS")
    failed_cnt = len(tests) - passed
    total_time = round(sum(t["time_s"] for t in tests), 3)
    return {
        "total": len(tests),
        "passed": passed,
        "failed": failed_cnt,
        "duration_s": total_time,
        "tests": tests,
    }


def load_conformance_metrics(path: pathlib.Path) -> dict | None:
    """Load Layer 1 + Layer 2 conformance scorecard JSON if present."""
    if not path.exists():
        return None
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None


def _build_file_record(rel: str, doxy: dict, doxy_by_file: dict, gcov_per_file: dict) -> dict:
    """Create one combined per-file dashboard metric record."""
    d_stat = doxy_by_file.get(rel, {"total": 0, "documented": 0})
    g_stat = gcov_per_file.get(rel)
    d_tot, d_doc = d_stat["total"], d_stat["documented"]
    return {
        "file": rel, "module": module_from_rel_path(rel), "doxygen_link": doxy["file_links"].get(rel, ""),
        "doxy_total": d_tot, "doxy_documented": d_doc, "doxy_pct": _pct(d_doc, d_tot),
        "has_gcov": g_stat is not None,
        "lines_total": g_stat["lines_total"] if g_stat else 0, "lines_covered": g_stat["lines_covered"] if g_stat else 0,
        "lines_pct": g_stat["lines_pct"] if g_stat else None,
        "functions_total": g_stat["functions_total"] if g_stat else 0, "functions_covered": g_stat["functions_covered"] if g_stat else 0,
        "functions_pct": g_stat["functions_pct"] if g_stat else None,
        "branches_total": g_stat["branches_total"] if g_stat else 0, "branches_covered": g_stat["branches_covered"] if g_stat else 0,
        "branches_pct": g_stat["branches_pct"] if g_stat else None,
        "uncovered_ranges": g_stat["uncovered_ranges"] if g_stat else "N/A (header without inline code)",
    }


def _aggregate_modules(file_records: list[dict]) -> list[dict]:
    """Aggregate per-file metric records into ordered module summaries."""
    keys = ("doxy_total", "doxy_documented", "lines_total", "lines_covered", "functions_total", "functions_covered", "branches_total", "branches_covered")
    module_acc = {m: {"module": m, "files": 0, **{k: 0 for k in keys}} for m in MODULE_ORDER}
    for rec in file_records:
        if rec["module"] in module_acc:
            entry = module_acc[rec["module"]]
            entry["files"] += 1
            for k in keys:
                entry[k] += rec[k]
    result = []
    for mod in MODULE_ORDER:
        m = module_acc[mod]
        m["doxy_pct"] = _pct(m["doxy_documented"], m["doxy_total"])
        m["lines_pct"] = round((m["lines_covered"] / m["lines_total"]) * 100.0, 2) if m["lines_total"] else 0.0
        m["functions_pct"] = round((m["functions_covered"] / m["functions_total"]) * 100.0, 2) if m["functions_total"] else 0.0
        m["branches_pct"] = round((m["branches_covered"] / m["branches_total"]) * 100.0, 2) if m["branches_total"] else 0.0
        result.append(m)
    return result


def build_combined_metrics(root: pathlib.Path, doxy: dict, gcov: dict, ctest: dict, conformance: dict | None = None) -> dict:
    """Merge Doxygen, gcov, and CTest metrics into module and file summaries."""
    all_files = sorted({p.relative_to(root).as_posix() for base in (root / "include" / "compiler", root / "src" / "compiler") for p in base.rglob("*") if p.suffix in {".hpp", ".cpp"}})
    doxy_by_file: dict[str, dict[str, int]] = {}
    for ent in doxy["entities"]:
        entry = doxy_by_file.setdefault(ent["file"], {"total": 0, "documented": 0})
        entry["total"] += 1
        entry["documented"] += int(bool(ent["documented"]))
    file_records = [_build_file_record(rel, doxy, doxy_by_file, gcov["per_file"]) for rel in all_files]
    git_res = run_cmd(["git", "rev-parse", "--short", "HEAD"], cwd=root)
    return {
        "project": "Centurion — Sovereign C++23 x86-64 Compiler (ccc)",
        "target_triple": "x86_64-unknown-victorios",
        "git_sha": git_res.stdout.strip() if git_res.returncode == 0 else "unknown",
        "generated_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC"),
        "summary": {
            "doxygen": {k: doxy[k] for k in ("total", "documented", "pct", "uml_svg_count", "by_kind", "ste100")},
            "coverage": {k: gcov[k] for k in ("gcno_count", "lines_total", "lines_covered", "lines_pct", "functions_total", "functions_covered", "functions_pct", "branches_total", "branches_covered", "branches_pct", "branches_eh_excluded")},
            "ctest": ctest,
        },
        "modules": _aggregate_modules(file_records), "files": file_records, "conformance": conformance,
    }


def render_html(metrics: dict) -> str:
    """Render a self-contained interactive HTML dashboard from the template file."""
    tmpl = (pathlib.Path(__file__).resolve().parent / "dashboard_template.html").read_text(encoding="utf-8")
    return (
        tmpl.replace("__DATA_JSON__", json.dumps(metrics, separators=(",", ":")))
        .replace("__PROJECT__", html.escape(metrics["project"]))
        .replace("__TRIPLE__", html.escape(metrics["target_triple"]))
        .replace("__GIT_SHA__", html.escape(metrics["git_sha"]))
        .replace("__GEN_UTC__", html.escape(metrics["generated_utc"]))
    )

def _build_dashboard_parser() -> argparse.ArgumentParser:
    """Create the CLI argument parser for dashboard generation."""
    parser = argparse.ArgumentParser(description="Generate Doxygen + Test Coverage Dashboard")
    parser.add_argument("--build-cov", default="build-cov", help="GCC coverage build directory")
    parser.add_argument("--doxygen-xml", default="build/docs/doxygen/xml", help="Doxygen XML directory")
    parser.add_argument("--diagnostics-cpp", default="src/compiler/diag/Diagnostics.cpp", help="Diagnostics.cpp path")
    parser.add_argument("--ctest-junit", default="build-cov/ctest-results.xml", help="CTest JUnit XML path")
    parser.add_argument("--conformance-json", default="docs/dashboard/conformance.json", help="Optional C++23 conformance JSON path")
    parser.add_argument("--out-dir", default="docs/dashboard", help="Dashboard output directory")
    parser.add_argument("--require-doxygen-100", action="store_true", help="Fail if Doxygen coverage < 100%%")
    return parser


def _print_dashboard_summary(metrics: dict) -> None:
    """Print overall and per-module dashboard metrics to stdout."""
    s_d, s_c, s_t = metrics["summary"]["doxygen"], metrics["summary"]["coverage"], metrics["summary"]["ctest"]
    print(
        f"Dashboard summary: doxygen={s_d['documented']}/{s_d['total']} ({s_d['pct']:.2f}%), "
        f"lines={s_c['lines_covered']}/{s_c['lines_total']} ({s_c['lines_pct']:.2f}%), "
        f"funcs={s_c['functions_covered']}/{s_c['functions_total']} ({s_c['functions_pct']:.2f}%), "
        f"branches={s_c['branches_covered']}/{s_c['branches_total']} ({s_c['branches_pct']:.2f}%), "
        f"ctest={s_t['passed']}/{s_t['total']}, ste100_violations={s_d['ste100']['violations']}"
    )
    for m in metrics["modules"]:
        print(
            f"  {m['module']:8s} | docs={m['doxy_pct']:6.2f}% ({m['doxy_documented']}/{m['doxy_total']}) | "  # si-compat: Python string width format
            f"lines={m['lines_pct']:6.2f}% ({m['lines_covered']}/{m['lines_total']}) | "
            f"funcs={m['functions_pct']:6.2f}% | branches={m['branches_pct']:6.2f}%"
        )


def main() -> int:
    """Parse CLI arguments, collect metrics, and emit dashboard artefacts."""
    args = _build_dashboard_parser().parse_args()
    root = pathlib.Path(__file__).resolve().parent.parent
    out_dir = (root / args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    doxy = collect_doxygen_metrics((root / args.doxygen_xml).resolve(), (root / args.diagnostics_cpp).resolve(), root)
    gcov = collect_gcov_metrics((root / args.build_cov).resolve(), root)
    ctest = collect_ctest_metrics((root / args.ctest_junit).resolve())
    conformance = load_conformance_metrics((root / args.conformance_json).resolve())
    metrics = build_combined_metrics(root, doxy, gcov, ctest, conformance=conformance)
    (out_dir / "metrics.json").write_text(json.dumps(metrics, indent=2) + "\n", encoding="utf-8")
    (out_dir / "index.html").write_text(render_html(metrics), encoding="utf-8")
    _print_dashboard_summary(metrics)
    if args.require_doxygen_100 and metrics["summary"]["doxygen"]["documented"] < metrics["summary"]["doxygen"]["total"]:
        print("Undocumented Doxygen entities found:", file=sys.stderr)
        for item in doxy["undocumented"][:20]:
            print(f"  - {item['kind']} {item['name']} ({item['file']})", file=sys.stderr)
        return 1
    if metrics["summary"]["ctest"]["failed"] > 0:
        print("CTest failures detected in coverage run.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
