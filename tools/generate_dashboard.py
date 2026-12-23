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


def normalize_repo_path(raw_path: str, root: pathlib.Path) -> str | None:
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
    if len(parts) >= 2 and parts[0] == "src":
        return parts[1]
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


def collect_doxygen_metrics(
    xml_dir: pathlib.Path,
    diag_cpp: pathlib.Path,
    root: pathlib.Path,
) -> dict:
    """Parse Doxygen XML files and STE100 lint summary."""
    seen_entities: dict[str, dict] = {}
    kind_stats: dict[str, dict[str, int]] = {}
    file_links: dict[str, str] = {}

    def record_entity(eid: str, kind: str, name: str, rel_file: str, documented: bool) -> None:
        if eid in seen_entities:
            if documented:
                seen_entities[eid]["documented"] = True
            return
        seen_entities[eid] = {
            "id": eid,
            "kind": kind,
            "name": name,
            "file": rel_file,
            "module": module_from_rel_path(rel_file),
            "documented": documented,
        }

    for xml_path in sorted(xml_dir.glob("*.xml")):
        if xml_path.name == "index.xml":
            continue
        try:
            tree = ET.parse(xml_path)
        except ET.ParseError:
            continue
        root_el = tree.getroot()
        for cdef in root_el.findall("compounddef"):
            ckind = cdef.attrib.get("kind", "")
            cid = cdef.attrib.get("id", "")
            cname = (cdef.findtext("compoundname") or "").strip()
            loc = cdef.find("location")
            cfile = normalize_repo_path(loc.attrib.get("file", "") if loc is not None else "", root)

            if ckind == "file" and cfile is not None:
                file_links[cfile] = f"../../build/docs/doxygen/html/{cid}.html"
                doc_ok = has_doc_text(cdef.find("briefdescription")) or has_doc_text(cdef.find("detaileddescription"))
                record_entity(f"compound:{cid}", "file", cname or cfile, cfile, doc_ok)
            elif ckind in {"class", "struct"} and cfile is not None:
                doc_ok = has_doc_text(cdef.find("briefdescription")) or has_doc_text(cdef.find("detaileddescription"))
                record_entity(f"compound:{cid}", ckind, cname, cfile, doc_ok)

            for mdef in cdef.findall(".//memberdef"):
                mkind = mdef.attrib.get("kind", "")
                if mkind not in {"function", "variable", "enum", "typedef"}:
                    continue
                mid = mdef.attrib.get("id", "")
                mloc = mdef.find("location")
                mfile = normalize_repo_path(mloc.attrib.get("file", "") if mloc is not None else "", root)
                if mfile is None:
                    mfile = cfile
                if mfile is None:
                    continue
                mname = (mdef.findtext("qualifiedname") or mdef.findtext("name") or "").strip()
                mdoc = has_doc_text(mdef.find("briefdescription")) or has_doc_text(mdef.find("detaileddescription"))
                record_entity(f"member:{mid}", mkind, mname, mfile, mdoc)

                if mkind == "enum":
                    for eval_el in mdef.findall("enumvalue"):
                        ev_id = eval_el.attrib.get("id", "")
                        ev_name = (eval_el.findtext("name") or "").strip()
                        ev_doc = has_doc_text(eval_el.find("briefdescription")) or has_doc_text(
                            eval_el.find("detaileddescription")
                        )
                        record_entity(f"enumval:{ev_id}", "enumvalue", f"{mname}::{ev_name}", mfile, ev_doc)

    total = len(seen_entities)
    documented = sum(1 for item in seen_entities.values() if item["documented"])
    undocumented_items = [item for item in seen_entities.values() if not item["documented"]]

    for item in seen_entities.values():
        k = item["kind"]
        entry = kind_stats.setdefault(k, {"total": 0, "documented": 0})
        entry["total"] += 1
        if item["documented"]:
            entry["documented"] += 1

    # Run Vanguard STE100 Issue 9 linter to capture exact summary.
    vanguard_script = root / "tools" / "vanguard" / "vanguard.py"
    ste_summary = {"xml_files": 0, "descriptions": 0, "diagnostics": 0, "violations": 0}
    if vanguard_script.exists():
        ste_res = run_cmd(
            [sys.executable, str(vanguard_script), "ste100", str(root), "--doxygen-xml", str(xml_dir)],
            cwd=root,
        )
        match = re.search(
            r"xml_files=(\d+),\s*descriptions=(\d+),\s*diagnostics=(\d+),\s*violations=(\d+)",
            ste_res.stdout,
        )
        if match:
            ste_summary = {
                "xml_files": int(match.group(1)),
                "descriptions": int(match.group(2)),
                "diagnostics": int(match.group(3)),
                "violations": int(match.group(4)),
            }

    svg_dir = xml_dir.parent / "html"
    svg_count = len(list(svg_dir.glob("*.svg"))) if svg_dir.is_dir() else 0

    return {
        "total": total,
        "documented": documented,
        "pct": round((documented / total) * 100.0, 2) if total else 100.0,
        "undocumented": undocumented_items,
        "by_kind": kind_stats,
        "entities": list(seen_entities.values()),
        "file_links": file_links,
        "ste100": ste_summary,
        "uml_svg_count": svg_count,
    }


def collect_gcov_metrics(build_cov: pathlib.Path, root: pathlib.Path) -> dict:
    """Run gcov --json-format --stdout -b across compiler target objects and merge results."""
    target_dirs = [
        p
        for p in sorted((build_cov / "CMakeFiles").glob("*.dir"))
        if p.name.startswith("compiler_") or p.name == "cc23.dir"
    ]
    gcno_files: list[pathlib.Path] = []
    for tdir in target_dirs:
        gcno_files.extend(sorted(tdir.rglob("*.gcno")))

    line_counts: dict[str, dict[int, int]] = {}
    branch_counts: dict[str, dict[tuple[int, int], int]] = {}
    eh_branch_keys: set[tuple[str, int, int]] = set()
    func_counts: dict[str, dict[str, int]] = {}

    for gcno in gcno_files:
        res = run_cmd(["/usr/bin/gcov", "--json-format", "--stdout", "-b", str(gcno)], cwd=root)
        if res.returncode != 0 or not res.stdout.strip():
            continue
        payload = json.loads(res.stdout)
        for fentry in payload.get("files", []):
            rel = normalize_repo_path(fentry.get("file", ""), root)
            if rel is None:
                continue

            f_lines = line_counts.setdefault(rel, {})
            f_branches = branch_counts.setdefault(rel, {})
            f_funcs = func_counts.setdefault(rel, {})

            for fn in fentry.get("functions", []):
                fname = fn.get("demangled_name") or fn.get("name") or ""
                if not fname:
                    continue
                cnt = int(fn.get("execution_count", 0))
                if fname not in f_funcs or cnt > f_funcs[fname]:
                    f_funcs[fname] = cnt

            for ln in fentry.get("lines", []):
                lnum = int(ln.get("line_number", 0))
                cnt = int(ln.get("count", 0))
                if lnum <= 0:
                    continue
                if lnum not in f_lines or cnt > f_lines[lnum]:
                    f_lines[lnum] = cnt

                for b_idx, br in enumerate(ln.get("branches", [])):
                    if br.get("throw", False):
                        eh_branch_keys.add((rel, lnum, b_idx))
                        continue
                    bcnt = int(br.get("count", 0))
                    bkey = (lnum, b_idx)
                    if bkey not in f_branches or bcnt > f_branches[bkey]:
                        f_branches[bkey] = bcnt

    per_file: dict[str, dict] = {}
    for rel in sorted(set(line_counts) | set(func_counts)):
        fl = line_counts.get(rel, {})
        fb = branch_counts.get(rel, {})
        ff = func_counts.get(rel, {})

        l_total = len(fl)
        l_cov = sum(1 for c in fl.values() if c > 0)
        uncovered = sorted(num for num, c in fl.items() if c == 0)

        f_total = len(ff)
        f_cov = sum(1 for c in ff.values() if c > 0)

        b_total = len(fb)
        b_cov = sum(1 for c in fb.values() if c > 0)

        per_file[rel] = {
            "lines_total": l_total,
            "lines_covered": l_cov,
            "lines_pct": round((l_cov / l_total) * 100.0, 2) if l_total else 100.0,
            "functions_total": f_total,
            "functions_covered": f_cov,
            "functions_pct": round((f_cov / f_total) * 100.0, 2) if f_total else 100.0,
            "branches_total": b_total,
            "branches_covered": b_cov,
            "branches_pct": round((b_cov / b_total) * 100.0, 2) if b_total else 100.0,
            "uncovered_lines": uncovered,
            "uncovered_ranges": format_line_ranges(uncovered),
        }

    tot_l = sum(v["lines_total"] for v in per_file.values())
    cov_l = sum(v["lines_covered"] for v in per_file.values())
    tot_f = sum(v["functions_total"] for v in per_file.values())
    cov_f = sum(v["functions_covered"] for v in per_file.values())
    tot_b = sum(v["branches_total"] for v in per_file.values())
    cov_b = sum(v["branches_covered"] for v in per_file.values())

    return {
        "gcno_count": len(gcno_files),
        "lines_total": tot_l,
        "lines_covered": cov_l,
        "lines_pct": round((cov_l / tot_l) * 100.0, 2) if tot_l else 100.0,
        "functions_total": tot_f,
        "functions_covered": cov_f,
        "functions_pct": round((cov_f / tot_f) * 100.0, 2) if tot_f else 100.0,
        "branches_total": tot_b,
        "branches_covered": cov_b,
        "branches_pct": round((cov_b / tot_b) * 100.0, 2) if tot_b else 100.0,
        "branches_eh_excluded": len(eh_branch_keys),
        "per_file": per_file,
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


def build_combined_metrics(
    root: pathlib.Path,
    doxy: dict,
    gcov: dict,
    ctest: dict,
    conformance: dict | None = None,
) -> dict:
    """Merge Doxygen, gcov, and CTest metrics into module and file summaries."""
    all_files = sorted(
        {
            p.relative_to(root).as_posix()
            for base in (root / "include" / "compiler", root / "src")
            for p in base.rglob("*")
            if p.suffix in {".hpp", ".cpp"}
        }
    )

    doxy_by_file: dict[str, dict[str, int]] = {}
    for ent in doxy["entities"]:
        f = ent["file"]
        entry = doxy_by_file.setdefault(f, {"total": 0, "documented": 0})
        entry["total"] += 1
        if ent["documented"]:
            entry["documented"] += 1

    file_records: list[dict] = []
    module_acc: dict[str, dict] = {
        m: {
            "module": m,
            "files": 0,
            "doxy_total": 0,
            "doxy_documented": 0,
            "lines_total": 0,
            "lines_covered": 0,
            "functions_total": 0,
            "functions_covered": 0,
            "branches_total": 0,
            "branches_covered": 0,
        }
        for m in MODULE_ORDER
    }

    for rel in all_files:
        mod = module_from_rel_path(rel)
        d_stat = doxy_by_file.get(rel, {"total": 0, "documented": 0})
        g_stat = gcov["per_file"].get(rel)

        d_tot = d_stat["total"]
        d_doc = d_stat["documented"]
        d_pct = round((d_doc / d_tot) * 100.0, 2) if d_tot else 100.0

        rec = {
            "file": rel,
            "module": mod,
            "doxygen_link": doxy["file_links"].get(rel, ""),
            "doxy_total": d_tot,
            "doxy_documented": d_doc,
            "doxy_pct": d_pct,
            "has_gcov": g_stat is not None,
            "lines_total": g_stat["lines_total"] if g_stat else 0,
            "lines_covered": g_stat["lines_covered"] if g_stat else 0,
            "lines_pct": g_stat["lines_pct"] if g_stat else None,
            "functions_total": g_stat["functions_total"] if g_stat else 0,
            "functions_covered": g_stat["functions_covered"] if g_stat else 0,
            "functions_pct": g_stat["functions_pct"] if g_stat else None,
            "branches_total": g_stat["branches_total"] if g_stat else 0,
            "branches_covered": g_stat["branches_covered"] if g_stat else 0,
            "branches_pct": g_stat["branches_pct"] if g_stat else None,
            "uncovered_ranges": g_stat["uncovered_ranges"] if g_stat else "N/A (header without inline code)",
        }
        file_records.append(rec)

        if mod in module_acc:
            m = module_acc[mod]
            m["files"] += 1
            m["doxy_total"] += d_tot
            m["doxy_documented"] += d_doc
            m["lines_total"] += rec["lines_total"]
            m["lines_covered"] += rec["lines_covered"]
            m["functions_total"] += rec["functions_total"]
            m["functions_covered"] += rec["functions_covered"]
            m["branches_total"] += rec["branches_total"]
            m["branches_covered"] += rec["branches_covered"]

    module_records: list[dict] = []
    for mod in MODULE_ORDER:
        m = module_acc[mod]
        m["doxy_pct"] = round((m["doxy_documented"] / m["doxy_total"]) * 100.0, 2) if m["doxy_total"] else 100.0
        m["lines_pct"] = round((m["lines_covered"] / m["lines_total"]) * 100.0, 2) if m["lines_total"] else 0.0
        m["functions_pct"] = (
            round((m["functions_covered"] / m["functions_total"]) * 100.0, 2) if m["functions_total"] else 0.0
        )
        m["branches_pct"] = (
            round((m["branches_covered"] / m["branches_total"]) * 100.0, 2) if m["branches_total"] else 0.0
        )
        module_records.append(m)

    git_res = run_cmd(["git", "rev-parse", "--short", "HEAD"], cwd=root)
    git_sha = git_res.stdout.strip() if git_res.returncode == 0 else "unknown"
    generated_utc = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")

    return {
        "project": "Centurion — Sovereign C++23 x86-64 Compiler (cc23)",
        "target_triple": "x86_64-unknown-victorios",
        "git_sha": git_sha,
        "generated_utc": generated_utc,
        "summary": {
            "doxygen": {
                "total": doxy["total"],
                "documented": doxy["documented"],
                "pct": doxy["pct"],
                "uml_svg_count": doxy["uml_svg_count"],
                "by_kind": doxy["by_kind"],
                "ste100": doxy["ste100"],
            },
            "coverage": {
                "gcno_count": gcov["gcno_count"],
                "lines_total": gcov["lines_total"],
                "lines_covered": gcov["lines_covered"],
                "lines_pct": gcov["lines_pct"],
                "functions_total": gcov["functions_total"],
                "functions_covered": gcov["functions_covered"],
                "functions_pct": gcov["functions_pct"],
                "branches_total": gcov["branches_total"],
                "branches_covered": gcov["branches_covered"],
                "branches_pct": gcov["branches_pct"],
                "branches_eh_excluded": gcov["branches_eh_excluded"],
            },
            "ctest": ctest,
        },
        "modules": module_records,
        "files": file_records,
        "conformance": conformance,
    }


def render_html(metrics: dict) -> str:
    """Render a self-contained interactive HTML dashboard with inline SVG gauges."""
    data_json = json.dumps(metrics, separators=(",", ":"))
    project = html.escape(metrics["project"])
    triple = html.escape(metrics["target_triple"])
    git_sha = html.escape(metrics["git_sha"])
    gen_utc = html.escape(metrics["generated_utc"])

    return f"""<!DOCTYPE html>
<html lang="en" data-theme="dark">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width, initial-scale=1.0" />
<title>{project} — Doxygen &amp; Test Coverage Dashboard</title>
<style>
  :root {{
    --bg: #0b1120;
    --surface: #111827;
    --surface-2: #1e293b;
    --border: #283548;
    --text: #f1f5f9;
    --muted: #94a3b8;
    --blue: #3b82f6;
    --teal: #14b8a6;
    --green: #22c55e;
    --amber: #f59e0b;
    --purple: #a855f7;
    --red: #ef4444;
    --mono: ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, "Liberation Mono", monospace;
    --sans: Inter, -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
  }}
  [data-theme="light"] {{
    --bg: #f4f6fb;
    --surface: #ffffff;
    --surface-2: #f1f5f9;
    --border: #cbd5e1;
    --text: #0f172a;
    --muted: #475569;
  }}
  * {{ box-sizing: border-box; }}
  body {{
    margin: 0;
    background: var(--bg);
    color: var(--text);
    font-family: var(--sans);
    font-size: 14px;
    line-height: 1.5;
  }}
  .container {{
    max-width: 1360px;
    margin: 0 auto;
    padding: 20px 24px 48px;
  }}
  header {{
    display: flex;
    flex-wrap: wrap;
    justify-content: space-between;
    align-items: center;
    gap: 16px;
    padding: 18px 22px;
    background: linear-gradient(135deg, #0f172a 0%, #172554 100%);
    color: #f8fafc;
    border-radius: 12px;
    border: 1px solid #1e3a8a;
    margin-bottom: 20px;
  }}
  .eyebrow {{
    font-size: 11px;
    font-weight: 700;
    letter-spacing: 0.08em;
    color: #93c5fd;
    text-transform: uppercase;
  }}
  h1 {{
    margin: 4px 0;
    font-size: 22px;
    font-weight: 700;
  }}
  .meta {{
    font-size: 12px;
    color: #cbd5e1;
    font-family: var(--mono);
  }}
  .header-actions {{
    display: flex;
    gap: 10px;
    align-items: center;
  }}
  .btn {{
    padding: 8px 13px;
    border-radius: 8px;
    border: 1px solid rgba(148, 163, 184, 0.35);
    background: rgba(15, 23, 42, 0.65);
    color: #f8fafc;
    font-size: 12px;
    font-weight: 600;
    cursor: pointer;
    text-decoration: none;
  }}
  .btn:hover {{
    border-color: #60a5fa;
  }}
  .kpi-grid {{
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(195px, 1fr));
    gap: 14px;
    margin-bottom: 20px;
  }}
  .kpi-card {{
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: 10px;
    padding: 14px 16px;
    display: flex;
    align-items: center;
    gap: 14px;
  }}
  .kpi-title {{
    font-size: 11px;
    font-weight: 700;
    text-transform: uppercase;
    letter-spacing: 0.05em;
    color: var(--muted);
  }}
  .kpi-val {{
    font-size: 22px;
    font-weight: 700;
    margin: 2px 0;
  }}
  .kpi-sub {{
    font-size: 12px;
    color: var(--muted);
    font-family: var(--mono);
  }}
  .panel {{
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: 10px;
    padding: 16px 18px;
    margin-bottom: 18px;
  }}
  .panel-header {{
    display: flex;
    flex-wrap: wrap;
    justify-content: space-between;
    align-items: center;
    gap: 12px;
    margin-bottom: 14px;
  }}
  .panel-title {{
    font-size: 15px;
    font-weight: 700;
    margin: 0;
  }}
  .two-col {{
    display: grid;
    grid-template-columns: 1.15fr 1fr;
    gap: 16px;
    margin-bottom: 18px;
  }}
  @media (max-width: 960px) {{
    .two-col {{ grid-template-columns: 1fr; }}
  }}
  table {{
    width: 100%;
    border-collapse: collapse;
    font-size: 13px;
  }}
  th, td {{
    padding: 9px 10px;
    border-bottom: 1px solid var(--border);
    text-align: left;
  }}
  th {{
    font-size: 11px;
    font-weight: 700;
    text-transform: uppercase;
    letter-spacing: 0.04em;
    color: var(--muted);
    cursor: pointer;
    user-select: none;
  }}
  th:hover {{ color: var(--text); }}
  tr.clickable:hover {{ background: var(--surface-2); cursor: pointer; }}
  .mono {{ font-family: var(--mono); font-size: 12px; }}
  .pill {{
    display: inline-block;
    padding: 2px 8px;
    border-radius: 999px;
    font-size: 11px;
    font-weight: 700;
    font-family: var(--mono);
  }}
  .pill-ok {{ background: rgba(34,197,94,0.16); color: var(--green); }}
  .pill-warn {{ background: rgba(245,158,11,0.16); color: var(--amber); }}
  .pill-bad {{ background: rgba(239,68,68,0.16); color: var(--red); }}
  .pill-na {{ background: rgba(148,163,184,0.16); color: var(--muted); }}
  .bar-track {{
    width: 100%;
    height: 9px;
    background: var(--surface-2);
    border-radius: 999px;
    overflow: hidden;
  }}
  .bar-fill {{
    height: 100%;
    border-radius: 999px;
  }}
  .controls {{
    display: flex;
    flex-wrap: wrap;
    gap: 8px;
    align-items: center;
  }}
  input[type="search"] {{
    background: var(--surface-2);
    color: var(--text);
    border: 1px solid var(--border);
    border-radius: 7px;
    padding: 6px 10px;
    font-size: 12px;
    min-width: 220px;
  }}
  .filter-chip {{
    padding: 4px 10px;
    border-radius: 999px;
    border: 1px solid var(--border);
    background: var(--surface-2);
    color: var(--muted);
    font-size: 11px;
    font-weight: 600;
    cursor: pointer;
  }}
  .filter-chip.active {{
    background: var(--blue);
    color: #ffffff;
    border-color: var(--blue);
  }}
  .mod-bar-row {{
    display: grid;
    grid-template-columns: 74px 1fr 1fr 1fr;
    gap: 10px;
    align-items: center;
    margin-bottom: 10px;
  }}
  .detail-row {{
    background: var(--surface-2);
  }}
  .detail-box {{
    padding: 8px 12px;
    font-size: 12px;
    display: flex;
    flex-wrap: wrap;
    justify-content: space-between;
    gap: 12px;
  }}
  a {{ color: #60a5fa; text-decoration: none; }}
  a:hover {{ text-decoration: underline; }}
</style>
</head>
<body>
<div class="container">
  <header>
    <div>
      <div class="eyebrow">GOAL.md Governance &amp; Verification Telemetry</div>
      <h1>{project} — Doxygen &amp; Coverage Dashboard</h1>
      <div class="meta">Target: {triple} &nbsp;|&nbsp; Commit: {git_sha} &nbsp;|&nbsp; Generated: {gen_utc}</div>
    </div>
    <div class="header-actions">
      <a class="btn" href="../../build/docs/doxygen/html/index.html" target="_blank" rel="noopener">Open Doxygen HTML</a>
      <button class="btn" id="themeBtn" type="button">Toggle Light/Dark</button>
    </div>
  </header>

  <section class="kpi-grid" id="kpiGrid"></section>

  <section class="panel">
    <div class="panel-header">
      <h2 class="panel-title">Module-by-Module Doxygen &amp; GCC Coverage (Strict DAG Layers)</h2>
      <div class="meta">Doxygen 1.16.1 XML + GCC gcov JSON v2 (lines, functions, logical branches; C++ EH throw edges excluded via -fno-exceptions &amp; throw filter)</div>
    </div>
    <div id="moduleBars" style="margin-bottom:16px;"></div>
    <table>
      <thead>
        <tr>
          <th data-msort="module">Module</th>
          <th data-msort="files">Files</th>
          <th data-msort="doxy_pct">Doxygen Docs</th>
          <th data-msort="lines_pct">Line Coverage</th>
          <th data-msort="functions_pct">Function Coverage</th>
          <th data-msort="branches_pct">Branch Coverage</th>
        </tr>
      </thead>
      <tbody id="moduleTableBody"></tbody>
    </table>
  </section>

  <section class="two-col">
    <div class="panel">
      <div class="panel-header">
        <h2 class="panel-title">Doxygen Entity Coverage &amp; ASD-STE100 Audit</h2>
      </div>
      <table>
        <thead>
          <tr><th>Entity Kind</th><th>Documented</th><th>Total</th><th>Coverage</th></tr>
        </thead>
        <tbody id="doxyKindBody"></tbody>
      </table>
      <div id="steSummary" class="meta" style="margin-top:12px;"></div>
    </div>

    <div class="panel">
      <div class="panel-header">
        <h2 class="panel-title">CTest Verification Suites</h2>
      </div>
      <table>
        <thead>
          <tr><th>Suite</th><th>Status</th><th>Duration</th></tr>
        </thead>
        <tbody id="ctestBody"></tbody>
      </table>
    </div>
  </section>

  <section class="panel">
    <div class="panel-header">
      <h2 class="panel-title">Per-File Documentation &amp; Test Coverage Explorer</h2>
      <div class="controls">
        <input type="search" id="fileSearch" placeholder="Filter file path (e.g. X64Encoder)..." />
        <div id="moduleChips" class="controls"></div>
      </div>
    </div>
    <table>
      <thead>
        <tr>
          <th data-fsort="file">File</th>
          <th data-fsort="module">Module</th>
          <th data-fsort="doxy_pct">Doxygen</th>
          <th data-fsort="lines_pct">Lines</th>
          <th data-fsort="functions_pct">Functions</th>
          <th data-fsort="branches_pct">Branches</th>
        </tr>
      </thead>
      <tbody id="fileTableBody"></tbody>
    </table>
  </section>

  <section class="panel" id="conformanceSection" style="display:none;">
    <div class="panel-header">
      <h2 class="panel-title">Open-Source C++23 Conformance Scorecard (Layer 1 + Layer 2)</h2>
      <div class="meta" id="conformanceMeta"></div>
    </div>
    <div id="conformanceIsoWrap" style="display:none;margin-bottom:16px;">
      <div class="panel-header" style="margin-top:0;">
        <h3 class="panel-title" style="font-size:14px;">Pure ISO/IEC 14882:2024 (C++23) Compliance</h3>
        <div class="meta" id="conformanceIsoMeta"></div>
      </div>
      <table>
        <thead>
          <tr>
            <th>Suite</th>
            <th>Pure-ISO Eval</th>
            <th>Passed</th>
            <th>Pass %</th>
            <th>Positive Pass</th>
            <th>Negative Pass (ISO §4.1/2)</th>
            <th>ICEs</th>
            <th>Runtime Crashes</th>
            <th>Excluded Non-ISO</th>
          </tr>
        </thead>
        <tbody id="conformanceIsoBody"></tbody>
      </table>
    </div>
    <div class="panel-header" style="margin-top:0;">
      <h3 class="panel-title" style="font-size:14px;">Strict Upstream Summary</h3>
    </div>
    <table style="margin-bottom:16px;">
      <thead>
        <tr>
          <th>Suite</th>
          <th>Evaluated</th>
          <th>Passed</th>
          <th>Pass %</th>
          <th>Positive Pass</th>
          <th>Negative Pass</th>
          <th>XFAIL</th>
          <th>Regressions</th>
          <th>ICEs</th>
          <th>Runtime Crashes</th>
          <th>Skipped</th>
        </tr>
      </thead>
      <tbody id="conformanceSuiteBody"></tbody>
    </table>
    <div class="panel-header" style="margin-top:8px;">
      <h3 class="panel-title" style="font-size:14px;">Clause &amp; Header Breakdown</h3>
      <div id="conformanceSuiteChips" class="controls"></div>
    </div>
    <table>
      <thead>
        <tr>
          <th>Bucket (ISO Clause / stdlib Header)</th>
          <th>Evaluated</th>
          <th>Passed</th>
          <th>Pass %</th>
          <th>Positive Pass</th>
          <th>Negative Pass</th>
          <th>XFAIL</th>
          <th>Crashes</th>
          <th>Skipped</th>
        </tr>
      </thead>
      <tbody id="conformanceBucketBody"></tbody>
    </table>
  </section>
</div>

<script>
const METRICS = {data_json};

function pctPill(pct, label) {{
  if (pct === null || pct === undefined) {{
    return '<span class="pill pill-na">Header</span>';
  }}
  const cls = pct >= 90 ? 'pill-ok' : (pct >= 70 ? 'pill-warn' : 'pill-bad');
  return `<span class="pill ${{cls}}">${{label ?? pct.toFixed(1) + '%'}}</span>`;
}}

function donutSvg(pct, color) {{
  const r = 22;
  const c = 2 * Math.PI * r;
  const clamped = Math.max(0, Math.min(100, pct));
  const offset = c - (clamped / 100) * c;
  return `<svg width="56" height="56" viewBox="0 0 56 56">
    <circle cx="28" cy="28" r="${{r}}" fill="none" stroke="var(--surface-2)" stroke-width="6"></circle>
    <circle cx="28" cy="28" r="${{r}}" fill="none" stroke="${{color}}" stroke-width="6"
      stroke-dasharray="${{c.toFixed(2)}}" stroke-dashoffset="${{offset.toFixed(2)}}"
      stroke-linecap="round" transform="rotate(-90 28 28)"></circle>
    <text x="28" y="32" text-anchor="middle" fill="var(--text)" font-size="11" font-weight="700">${{clamped.toFixed(0)}}%</text>
  </svg>`;
}}

function renderKpis() {{
  const d = METRICS.summary.doxygen;
  const c = METRICS.summary.coverage;
  const t = METRICS.summary.ctest;
  const ste = d.ste100;
  const cards = [
    {{
      title: 'Doxygen Coverage',
      pct: d.pct,
      color: '#14b8a6',
      val: `${{d.pct.toFixed(1)}}%`,
      sub: `${{d.documented}} / ${{d.total}} entities`
    }},
    {{
      title: 'Line Coverage',
      pct: c.lines_pct,
      color: '#3b82f6',
      val: `${{c.lines_pct.toFixed(1)}}%`,
      sub: `${{c.lines_covered}} / ${{c.lines_total}} lines`
    }},
    {{
      title: 'Function Coverage',
      pct: c.functions_pct,
      color: '#a855f7',
      val: `${{c.functions_pct.toFixed(1)}}%`,
      sub: `${{c.functions_covered}} / ${{c.functions_total}} funcs`
    }},
    {{
      title: 'Branch Coverage',
      pct: c.branches_pct,
      color: '#f59e0b',
      val: `${{c.branches_pct.toFixed(1)}}%`,
      sub: `${{c.branches_covered}} / ${{c.branches_total}} branches`
    }},
    {{
      title: 'ASD-STE100 Linter',
      pct: ste.violations === 0 ? 100 : 0,
      color: ste.violations === 0 ? '#22c55e' : '#ef4444',
      val: `${{ste.violations}} violations`,
      sub: `${{ste.descriptions}} desc, ${{ste.diagnostics}} diag`
    }},
    {{
      title: 'CTest Suites',
      pct: t.total ? (t.passed / t.total) * 100 : 0,
      color: t.failed === 0 ? '#22c55e' : '#ef4444',
      val: `${{t.passed}} / ${{t.total}}`,
      sub: `${{t.duration_s}}s total runtime`
    }}
  ];
  if (METRICS.conformance && METRICS.conformance.totals) {{
    const cf = METRICS.conformance.totals;
    const cfIces = cf.compiler_crashes || 0;
    const cfRunCrashes = cf.runtime_crashes || 0;
    cards.push({{
      title: 'C++23 Conformance',
      pct: cf.pass_pct || 0,
      color: (cf.regressions === 0 && cfIces === 0) ? '#14b8a6' : '#ef4444',
      val: `${{(cf.pass_pct || 0).toFixed(1)}}%`,
      sub: `${{cf.passed}} / ${{cf.evaluated}} (reg=${{cf.regressions}}, ice=${{cfIces}}, run_crash=${{cfRunCrashes}})`
    }});
    if (METRICS.conformance.iso_compliance && METRICS.conformance.iso_compliance.cc23_totals) {{
      const ic = METRICS.conformance.iso_compliance.cc23_totals;
      cards.push({{
        title: 'Pure-ISO C++23 (cc23)',
        pct: ic.pass_pct || 0,
        color: (ic.compiler_crashes === 0) ? '#14b8a6' : '#ef4444',
        val: `${{(ic.pass_pct || 0).toFixed(1)}}%`,
        sub: `${{ic.passed}} / ${{ic.evaluated}} (ice=${{ic.compiler_crashes}}, excl=${{ic.excluded_non_iso}})`
      }});
    }}
  }}
  document.getElementById('kpiGrid').innerHTML = cards.map(k => `
    <div class="kpi-card">
      ${{donutSvg(k.pct, k.color)}}
      <div>
        <div class="kpi-title">${{k.title}}</div>
        <div class="kpi-val">${{k.val}}</div>
        <div class="kpi-sub">${{k.sub}}</div>
      </div>
    </div>
  `).join('');
}}

let modSort = {{ key: null, dir: 1 }};
function renderModules() {{
  let rows = [...METRICS.modules];
  if (modSort.key) {{
    rows.sort((a, b) => {{
      const va = a[modSort.key], vb = b[modSort.key];
      return (va < vb ? -1 : va > vb ? 1 : 0) * modSort.dir;
    }});
  }}
  document.getElementById('moduleBars').innerHTML = rows.map(m => `
    <div class="mod-bar-row">
      <div class="mono" style="font-weight:700;">${{m.module}}</div>
      <div>
        <div class="meta" style="display:flex;justify-content:space-between;"><span>Docs</span><span>${{m.doxy_pct.toFixed(0)}}%</span></div>
        <div class="bar-track"><div class="bar-fill" style="width:${{m.doxy_pct}}%;background:var(--teal);"></div></div>
      </div>
      <div>
        <div class="meta" style="display:flex;justify-content:space-between;"><span>Lines</span><span>${{m.lines_pct.toFixed(1)}}%</span></div>
        <div class="bar-track"><div class="bar-fill" style="width:${{m.lines_pct}}%;background:var(--blue);"></div></div>
      </div>
      <div>
        <div class="meta" style="display:flex;justify-content:space-between;"><span>Branches</span><span>${{m.branches_pct.toFixed(1)}}%</span></div>
        <div class="bar-track"><div class="bar-fill" style="width:${{m.branches_pct}}%;background:var(--amber);"></div></div>
      </div>
    </div>
  `).join('');

  document.getElementById('moduleTableBody').innerHTML = rows.map(m => `
    <tr>
      <td class="mono" style="font-weight:700;">${{m.module}}</td>
      <td class="mono">${{m.files}}</td>
      <td>${{pctPill(m.doxy_pct, m.doxy_pct.toFixed(1) + '%')}} <span class="mono" style="color:var(--muted);">(${{m.doxy_documented}}/${{m.doxy_total}})</span></td>
      <td>${{pctPill(m.lines_pct, m.lines_pct.toFixed(1) + '%')}} <span class="mono" style="color:var(--muted);">(${{m.lines_covered}}/${{m.lines_total}})</span></td>
      <td>${{pctPill(m.functions_pct, m.functions_pct.toFixed(1) + '%')}} <span class="mono" style="color:var(--muted);">(${{m.functions_covered}}/${{m.functions_total}})</span></td>
      <td>${{pctPill(m.branches_pct, m.branches_pct.toFixed(1) + '%')}} <span class="mono" style="color:var(--muted);">(${{m.branches_covered}}/${{m.branches_total}})</span></td>
    </tr>
  `).join('');
}}

function renderDoxyAndCtest() {{
  const kinds = Object.entries(METRICS.summary.doxygen.by_kind).sort((a, b) => b[1].total - a[1].total);
  document.getElementById('doxyKindBody').innerHTML = kinds.map(([k, v]) => {{
    const pct = v.total ? (v.documented / v.total) * 100 : 100;
    return `<tr>
      <td class="mono">${{k}}</td>
      <td class="mono">${{v.documented}}</td>
      <td class="mono">${{v.total}}</td>
      <td>${{pctPill(pct, pct.toFixed(1) + '%')}}</td>
    </tr>`;
  }}).join('');
  const ste = METRICS.summary.doxygen.ste100;
  document.getElementById('steSummary').textContent =
    `UML SVG graphs: ${{METRICS.summary.doxygen.uml_svg_count}}  |  XML files: ${{ste.xml_files}}  |  STE100 descriptions: ${{ste.descriptions}}  |  Diagnostics: ${{ste.diagnostics}}  |  Violations: ${{ste.violations}}`;

  document.getElementById('ctestBody').innerHTML = METRICS.summary.ctest.tests.map(t => `
    <tr>
      <td class="mono">${{t.name}}</td>
      <td>${{pctPill(t.status === 'PASS' ? 100 : 0, t.status)}}</td>
      <td class="mono">${{t.time_s.toFixed(3)}}s</td>
    </tr>
  `).join('');
}}

let activeModule = 'all';
let fileSort = {{ key: 'file', dir: 1 }};
const expandedFiles = new Set();

function renderChips() {{
  const mods = ['all', ...METRICS.modules.map(m => m.module)];
  document.getElementById('moduleChips').innerHTML = mods.map(m =>
    `<button type="button" class="filter-chip ${{m === activeModule ? 'active' : ''}}" data-mod="${{m}}">${{m}}</button>`
  ).join('');
  document.querySelectorAll('.filter-chip').forEach(btn => {{
    btn.addEventListener('click', () => {{
      activeModule = btn.dataset.mod;
      renderChips();
      renderFiles();
    }});
  }});
}}

function renderFiles() {{
  const q = document.getElementById('fileSearch').value.trim().toLowerCase();
  let rows = METRICS.files.filter(f => {{
    if (activeModule !== 'all' && f.module !== activeModule) return false;
    if (q && !f.file.toLowerCase().includes(q)) return false;
    return true;
  }});
  rows.sort((a, b) => {{
    let va = a[fileSort.key], vb = b[fileSort.key];
    if (va === null) va = -1;
    if (vb === null) vb = -1;
    return (va < vb ? -1 : va > vb ? 1 : 0) * fileSort.dir;
  }});

  const htmlRows = [];
  for (const f of rows) {{
    const isExp = expandedFiles.has(f.file);
    htmlRows.push(`
      <tr class="clickable" data-file="${{f.file}}">
        <td class="mono">${{isExp ? '▾' : '▸'}} ${{f.file}}</td>
        <td class="mono">${{f.module}}</td>
        <td>${{pctPill(f.doxy_pct)}} <span class="mono" style="color:var(--muted);">(${{f.doxy_documented}}/${{f.doxy_total}})</span></td>
        <td>${{f.has_gcov ? pctPill(f.lines_pct) + ` <span class="mono" style="color:var(--muted);">(${{f.lines_covered}}/${{f.lines_total}})</span>` : pctPill(null)}}</td>
        <td>${{f.has_gcov ? pctPill(f.functions_pct) + ` <span class="mono" style="color:var(--muted);">(${{f.functions_covered}}/${{f.functions_total}})</span>` : pctPill(null)}}</td>
        <td>${{f.has_gcov ? pctPill(f.branches_pct) + ` <span class="mono" style="color:var(--muted);">(${{f.branches_covered}}/${{f.branches_total}})</span>` : pctPill(null)}}</td>
      </tr>
    `);
    if (isExp) {{
      const docLink = f.doxygen_link ? `<a href="${{f.doxygen_link}}" target="_blank" rel="noopener">View Doxygen Page</a>` : 'N/A';
      htmlRows.push(`
        <tr class="detail-row">
          <td colspan="6">
            <div class="detail-box">
              <div><strong>Uncovered Lines:</strong> <span class="mono">${{f.uncovered_ranges}}</span></div>
              <div><strong>Doxygen:</strong> ${{docLink}}</div>
            </div>
          </td>
        </tr>
      `);
    }}
  }}
  document.getElementById('fileTableBody').innerHTML = htmlRows.join('');
  document.querySelectorAll('tr.clickable').forEach(tr => {{
    tr.addEventListener('click', () => {{
      const f = tr.dataset.file;
      if (expandedFiles.has(f)) expandedFiles.delete(f);
      else expandedFiles.add(f);
      renderFiles();
    }});
  }});
}}

document.querySelectorAll('th[data-msort]').forEach(th => {{
  th.addEventListener('click', () => {{
    const k = th.dataset.msort;
    modSort.dir = (modSort.key === k) ? -modSort.dir : -1;
    modSort.key = k;
    renderModules();
  }});
}});

document.querySelectorAll('th[data-fsort]').forEach(th => {{
  th.addEventListener('click', () => {{
    const k = th.dataset.fsort;
    fileSort.dir = (fileSort.key === k) ? -fileSort.dir : 1;
    fileSort.key = k;
    renderFiles();
  }});
}});

document.getElementById('fileSearch').addEventListener('input', renderFiles);

const themeBtn = document.getElementById('themeBtn');
const savedTheme = localStorage.getItem('centurion_dash_theme');
if (savedTheme) document.documentElement.setAttribute('data-theme', savedTheme);
themeBtn.addEventListener('click', () => {{
  const cur = document.documentElement.getAttribute('data-theme');
  const nxt = cur === 'dark' ? 'light' : 'dark';
  document.documentElement.setAttribute('data-theme', nxt);
  localStorage.setItem('centurion_dash_theme', nxt);
}});

let activeConfSuite = null;
function renderConformance() {{
  const conf = METRICS.conformance;
  const sec = document.getElementById('conformanceSection');
  if (!conf || !conf.suites) {{
    sec.style.display = 'none';
    return;
  }}
  sec.style.display = '';
  const t = conf.totals || {{}};
  const tIces = t.compiler_crashes ?? 0;
  const tRunCrashes = t.runtime_crashes ?? 0;
  document.getElementById('conformanceMeta').textContent =
    `Generated: ${{conf.generated_utc || ''}}  |  Overall: ${{t.passed || 0}}/${{t.evaluated || 0}} (${{(t.pass_pct || 0).toFixed(2)}}%)  |  Positive: ${{t.positive_passed || 0}}/${{t.positive_evaluated || 0}} (${{(t.positive_pass_pct || 0).toFixed(2)}}%)  |  Negative: ${{t.negative_passed || 0}}/${{t.negative_evaluated || 0}} (${{(t.negative_pass_pct || 0).toFixed(2)}}%)  |  Regressions: ${{t.regressions || 0}}  |  ICEs: ${{tIces}}  |  Runtime Crashes: ${{tRunCrashes}}`;

  const isoWrap = document.getElementById('conformanceIsoWrap');
  if (conf.iso_compliance && conf.iso_compliance.suites) {{
    isoWrap.style.display = '';
    const ic = conf.iso_compliance.cc23_totals || {{}};
    document.getElementById('conformanceIsoMeta').textContent =
      `cc23 Pure-ISO: ${{ic.passed || 0}}/${{ic.evaluated || 0}} (${{(ic.pass_pct || 0).toFixed(2)}}%)  |  ICEs: ${{ic.compiler_crashes || 0}}  |  Runtime Crashes: ${{ic.runtime_crashes || 0}}  |  Excluded Non-ISO: ${{ic.excluded_non_iso || 0}}`;
    const isoSuites = Object.keys(conf.iso_compliance.suites).sort();
    document.getElementById('conformanceIsoBody').innerHTML = isoSuites.map(name => {{
      const s = conf.iso_compliance.suites[name];
      const posPct = s.positive_pass_pct ?? 0;
      const negPct = s.negative_pass_pct ?? 0;
      const posLbl = `${{s.positive_passed ?? 0}}/${{s.positive_evaluated ?? 0}} (${{posPct.toFixed(1)}}%)`;
      const negLbl = `${{s.negative_passed ?? 0}}/${{s.negative_evaluated ?? 0}} (${{negPct.toFixed(1)}}%)`;
      return `<tr>
        <td class="mono" style="font-weight:700;">${{name}}</td>
        <td class="mono">${{s.evaluated}}</td>
        <td class="mono">${{s.passed}}</td>
        <td>${{pctPill(s.pass_pct, s.pass_pct.toFixed(1) + '%')}}</td>
        <td class="mono">${{pctPill(posPct, posLbl)}}</td>
        <td class="mono">${{pctPill(negPct, negLbl)}}</td>
        <td class="mono">${{s.compiler_crashes ?? 0}}</td>
        <td class="mono">${{s.runtime_crashes ?? 0}}</td>
        <td class="mono">${{s.excluded_non_iso ?? 0}}</td>
      </tr>`;
    }}).join('');
  }} else {{
    isoWrap.style.display = 'none';
  }}

  const suiteNames = Object.keys(conf.suites).sort();
  if (!activeConfSuite || !conf.suites[activeConfSuite]) {{
    activeConfSuite = suiteNames[0] || null;
  }}

  document.getElementById('conformanceSuiteBody').innerHTML = suiteNames.map(name => {{
    const s = conf.suites[name];
    const posPct = s.positive_pass_pct ?? 0;
    const negPct = s.negative_pass_pct ?? 0;
    const posLbl = `${{s.positive_passed ?? 0}}/${{s.positive_evaluated ?? 0}} (${{posPct.toFixed(1)}}%)`;
    const negLbl = `${{s.negative_passed ?? 0}}/${{s.negative_evaluated ?? 0}} (${{negPct.toFixed(1)}}%)`;
    return `<tr>
      <td class="mono" style="font-weight:700;">${{name}}</td>
      <td class="mono">${{s.evaluated}}</td>
      <td class="mono">${{s.passed}}</td>
      <td>${{pctPill(s.pass_pct, s.pass_pct.toFixed(1) + '%')}}</td>
      <td class="mono">${{pctPill(posPct, posLbl)}}</td>
      <td class="mono">${{pctPill(negPct, negLbl)}}</td>
      <td class="mono">${{s.xfail}}</td>
      <td class="mono">${{s.regressions}}</td>
      <td class="mono">${{s.compiler_crashes ?? 0}}</td>
      <td class="mono">${{s.runtime_crashes ?? 0}}</td>
      <td class="mono">${{s.skipped}}</td>
    </tr>`;
  }}).join('');

  document.getElementById('conformanceSuiteChips').innerHTML = suiteNames.map(name =>
    `<button type="button" class="filter-chip conf-chip ${{name === activeConfSuite ? 'active' : ''}}" data-csuite="${{name}}">${{name}}</button>`
  ).join('');
  document.querySelectorAll('.conf-chip').forEach(btn => {{
    btn.addEventListener('click', () => {{
      activeConfSuite = btn.dataset.csuite;
      renderConformance();
    }});
  }});

  const bMap = (activeConfSuite && conf.suites[activeConfSuite] && conf.suites[activeConfSuite].buckets) || {{}};
  const bRows = Object.entries(bMap).sort((a, b) => a[0].localeCompare(b[0]));
  document.getElementById('conformanceBucketBody').innerHTML = bRows.map(([bname, b]) => {{
    const bPosPct = b.positive_pass_pct ?? 0;
    const bNegPct = b.negative_pass_pct ?? 0;
    const bPosLbl = `${{b.positive_passed ?? 0}}/${{b.positive_evaluated ?? 0}} (${{bPosPct.toFixed(1)}}%)`;
    const bNegLbl = `${{b.negative_passed ?? 0}}/${{b.negative_evaluated ?? 0}} (${{bNegPct.toFixed(1)}}%)`;
    return `
    <tr>
      <td class="mono">${{bname}}</td>
      <td class="mono">${{b.evaluated}}</td>
      <td class="mono">${{b.passed}}</td>
      <td>${{pctPill(b.pass_pct, b.pass_pct.toFixed(1) + '%')}}</td>
      <td class="mono">${{pctPill(bPosPct, bPosLbl)}}</td>
      <td class="mono">${{pctPill(bNegPct, bNegLbl)}}</td>
      <td class="mono">${{b.xfail}}</td>
      <td class="mono">${{b.crashes}}</td>
      <td class="mono">${{b.skipped}}</td>
    </tr>
  `;
  }}).join('');
}}

renderKpis();
renderModules();
renderDoxyAndCtest();
renderChips();
renderFiles();
renderConformance();
</script>
</body>
</html>
"""


def main() -> int:
    """Parse CLI arguments, collect metrics, and emit dashboard artifacts."""
    parser = argparse.ArgumentParser(description="Generate Doxygen + Test Coverage Dashboard")
    parser.add_argument("--build-cov", default="build-cov", help="GCC coverage build directory")
    parser.add_argument("--doxygen-xml", default="build/docs/doxygen/xml", help="Doxygen XML directory")
    parser.add_argument("--diagnostics-cpp", default="src/diag/Diagnostics.cpp", help="Diagnostics.cpp path")
    parser.add_argument("--ctest-junit", default="build-cov/ctest-results.xml", help="CTest JUnit XML path")
    parser.add_argument("--conformance-json", default="docs/dashboard/conformance.json", help="Optional C++23 conformance JSON path")
    parser.add_argument("--out-dir", default="docs/dashboard", help="Dashboard output directory")
    parser.add_argument("--require-doxygen-100", action="store_true", help="Fail if Doxygen coverage < 100%%")
    args = parser.parse_args()

    root = pathlib.Path(__file__).resolve().parent.parent
    build_cov = (root / args.build_cov).resolve()
    xml_dir = (root / args.doxygen_xml).resolve()
    diag_cpp = (root / args.diagnostics_cpp).resolve()
    ctest_junit = (root / args.ctest_junit).resolve()
    conformance_json = (root / args.conformance_json).resolve()
    out_dir = (root / args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    doxy = collect_doxygen_metrics(xml_dir, diag_cpp, root)
    gcov = collect_gcov_metrics(build_cov, root)
    ctest = collect_ctest_metrics(ctest_junit)
    conformance = load_conformance_metrics(conformance_json)
    metrics = build_combined_metrics(root, doxy, gcov, ctest, conformance=conformance)

    metrics_path = out_dir / "metrics.json"
    html_path = out_dir / "index.html"
    metrics_path.write_text(json.dumps(metrics, indent=2) + "\n", encoding="utf-8")
    html_path.write_text(render_html(metrics), encoding="utf-8")

    s_d = metrics["summary"]["doxygen"]
    s_c = metrics["summary"]["coverage"]
    s_t = metrics["summary"]["ctest"]
    print(
        f"Dashboard summary: doxygen={s_d['documented']}/{s_d['total']} ({s_d['pct']:.2f}%), "
        f"lines={s_c['lines_covered']}/{s_c['lines_total']} ({s_c['lines_pct']:.2f}%), "
        f"funcs={s_c['functions_covered']}/{s_c['functions_total']} ({s_c['functions_pct']:.2f}%), "
        f"branches={s_c['branches_covered']}/{s_c['branches_total']} ({s_c['branches_pct']:.2f}%), "
        f"ctest={s_t['passed']}/{s_t['total']}, ste100_violations={s_d['ste100']['violations']}"
    )
    for m in metrics["modules"]:
        print(
            f"  {m['module']:8s} | docs={m['doxy_pct']:6.2f}% ({m['doxy_documented']}/{m['doxy_total']}) | "
            f"lines={m['lines_pct']:6.2f}% ({m['lines_covered']}/{m['lines_total']}) | "
            f"funcs={m['functions_pct']:6.2f}% | branches={m['branches_pct']:6.2f}%"
        )

    if args.require_doxygen_100 and s_d["documented"] < s_d["total"]:
        print("Undocumented Doxygen entities found:", file=sys.stderr)
        for item in doxy["undocumented"][:20]:
            print(f"  - {item['kind']} {item['name']} ({item['file']})", file=sys.stderr)
        return 1
    if s_t["failed"] > 0:
        print("CTest failures detected in coverage run.", file=sys.stderr)
        return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
