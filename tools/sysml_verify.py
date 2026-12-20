#!/usr/bin/env python3
"""Orchestrate SysML v2 validation, ABI refinement, traceability, and formal proofs."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import time
import xml.etree.ElementTree as ET

# Modules currently ratcheted to 100% file and symbol-level @satisfies traceability.
RATCHETED_MODULES: set[str] = {"target", "diag"}

REQ_DECL_RE = re.compile(
    r"\brequirement(?:\s+def)?\s+(?:<'([^']+)'>\s+)?([A-Za-z_][A-Za-z0-9_]*)\s*\{"
)
PART_DEF_RE = re.compile(r"\bpart\s+def\s+([A-Za-z_][A-Za-z0-9_]*)\s*\{")
NORM_REF_RE = re.compile(r"@NormativeRef\s*\{([^}]*)\}", re.DOTALL)
VERIFY_TRACE_RE = re.compile(r"@VerificationTrace\s*\{([^}]*)\}", re.DOTALL)
ATTR_ASSIGN_RE = re.compile(
    r"(?:'([A-Za-z_][A-Za-z0-9_]*)'|([A-Za-z_][A-Za-z0-9_]*))\s*=\s*\"([^\"]*)\""
)
SYSML_INT_ATTR_RE = re.compile(
    r"^\s*attribute\s+([A-Za-z_][A-Za-z0-9_]*)\s*:\s*Integer\s*=\s*(-?(?:0x[0-9A-Fa-f]+|\d+))\s*;",
    re.MULTILINE,
)
SATISFIES_ID_RE = re.compile(r"\b(?:REQ-[A-Z0-9.\-]+|STANDARD-TCB-\d{3})\b")

VALID_TRACE_STATUSES = {"verified", "audited_tcb", "planned"}
VALID_PLANNED_PHASES = {"Phase 1", "Phase 2", "Phase 3", "Phase 4", "Phase 5"}


def sha256_file(path: pathlib.Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def resolve_tool_path(source_root: pathlib.Path, raw_path: str) -> pathlib.Path:
    p = pathlib.Path(raw_path)
    return p if p.is_absolute() else source_root / p


def first_line(cmd: list[str]) -> str:
    proc = subprocess.run(cmd, capture_output=True, text=True, check=True)
    text = (proc.stdout or proc.stderr).strip()
    return text.splitlines()[0].strip() if text else ""


def extract_block(text: str, open_brace_index: int) -> str:
    depth = 0
    for idx in range(open_brace_index, len(text)):
        ch = text[idx]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return text[open_brace_index + 1 : idx]
    return ""


def has_direct_doc(body: str) -> bool:
    """Return True if body contains a top-level `doc /* ... */` block."""
    depth = 0
    idx = 0
    length = len(body)
    while idx < length:
        if body.startswith("/*", idx):
            end = body.find("*/", idx + 2)
            if end == -1:
                return False
            idx = end + 2
            continue
        if body.startswith("//", idx):
            end = body.find("\n", idx + 2)
            if end == -1:
                return False
            idx = end + 1
            continue
        ch = body[idx]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
        elif depth == 0 and body.startswith("doc", idx):
            prev_ok = idx == 0 or not (body[idx - 1].isalnum() or body[idx - 1] == "_")
            after = idx + 3
            next_ok = after < length and not (body[after].isalnum() or body[after] == "_")
            if prev_ok and next_ok and body[after:].lstrip().startswith("/*"):
                return True
        idx += 1
    return False


def strip_sysml_comments(text: str) -> str:
    """Remove block and line comments from SysML v2 source text."""
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.DOTALL)
    return re.sub(r"//[^\n]*", "", text)


def parse_attrs(block: str) -> dict[str, str]:
    attrs: dict[str, str] = {}
    for match in ATTR_ASSIGN_RE.finditer(block):
        key = match.group(1) or match.group(2)
        attrs[key] = match.group(3)
    return attrs


def parse_sysml_int_part(text: str, part_name: str) -> dict[str, int]:
    for match in PART_DEF_RE.finditer(text):
        if match.group(1) == part_name:
            body = extract_block(text, match.end() - 1)
            return {m.group(1): int(m.group(2), 0) for m in SYSML_INT_ATTR_RE.finditer(body)}
    raise RuntimeError(f"Missing SysML part def '{part_name}'")


def parse_cpp_enum_ordinals(text: str, enum_name: str) -> dict[str, int]:
    match = re.search(rf"enum\s+class\s+{enum_name}(?:\s*:\s*\w+)?\s*\{{(.*?)\}};", text, re.DOTALL)
    if not match:
        raise RuntimeError(f"Missing C++ enum class '{enum_name}'")
    result: dict[str, int] = {}
    next_val = 0
    for raw_line in match.group(1).splitlines():
        line = re.sub(r"//.*", "", raw_line).strip()
        if not line:
            continue
        em = re.match(r"([A-Za-z_][A-Za-z0-9_]*)(?:\s*=\s*(0x[0-9A-Fa-f]+|\d+))?\s*,?", line)
        if not em:
            continue
        val = int(em.group(2), 0) if em.group(2) else next_val
        result[em.group(1)] = val
        next_val = val + 1
    return result


def parse_lp64_cpp(text: str) -> dict[str, int]:
    match = re.search(r"DataLayout\s+DataLayout::lp64\s*\([^)]*\)\s*\{(.*?)\n\}", text, re.DOTALL)
    if not match:
        raise RuntimeError("Missing DataLayout::lp64 implementation in TargetInfo.cpp")
    body = match.group(1)
    result: dict[str, int] = {}
    for m in re.finditer(r"layout\.([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(\d+)\s*;", body):
        result[m.group(1)] = int(m.group(2), 10)
    rz_match = re.search(r"layout\.redZoneBytes\s*=\s*disableRedZone\s*\?\s*(\d+)\s*:\s*(\d+)\s*;", body)
    if not rz_match:
        raise RuntimeError("Missing redZoneBytes assignment in DataLayout::lp64")
    result["redZoneDisabledBytes"] = int(rz_match.group(1), 10)
    result["redZoneEnabledBytes"] = int(rz_match.group(2), 10)
    return result


def compare_maps(label: str, model: dict[str, int], code: dict[str, int], errors: list[str]) -> int:
    for key in sorted(set(model) | set(code)):
        if key not in model:
            errors.append(f"{label}: missing in SysML model: {key} = {code[key]}")
        elif key not in code:
            errors.append(f"{label}: extra in SysML model (missing in C++): {key} = {model[key]}")
        elif model[key] != code[key]:
            errors.append(f"{label}: mismatch for {key}: SysML={model[key]} vs C++={code[key]}")
    return len(code)


def verify_toolchain_lock(source_root: pathlib.Path) -> dict:
    lock_path = source_root / "verification" / "toolchain.lock"
    if not lock_path.is_file():
        raise RuntimeError(f"Missing toolchain lock file: {lock_path}")
    lock = json.loads(lock_path.read_text(encoding="utf-8"))
    tools = lock.get("tools", {})
    if not tools:
        raise RuntimeError("toolchain.lock contains no tools")

    def check_file_pin(name: str, raw_path: str, expected_sha: str) -> pathlib.Path:
        resolved = resolve_tool_path(source_root, raw_path)
        if not resolved.exists():
            raise RuntimeError(f"Toolchain pin '{name}' missing: {resolved}")
        actual_sha = sha256_file(resolved.resolve())
        if actual_sha != expected_sha:
            raise RuntimeError(
                f"Toolchain SHA-256 mismatch for '{name}': expected {expected_sha}, got {actual_sha}"
            )
        return resolved

    for tool_name in ("clang", "clangxx", "lld", "sysml_validator", "esbmc"):
        entry = tools[tool_name]
        exe = check_file_pin(tool_name, entry["executable"], entry["sha256"])
        actual_ver = first_line([str(exe), "--version"])
        if actual_ver != entry["version"]:
            raise RuntimeError(
                f"Version mismatch for '{tool_name}': expected '{entry['version']}', got '{actual_ver}'"
            )

    z3_entry = tools["z3"]
    z3_py = resolve_tool_path(source_root, z3_entry["python"])
    if not z3_py.exists():
        raise RuntimeError(f"Z3 python missing: {z3_py}")
    check_file_pin("z3", z3_entry["lib_path"], z3_entry["sha256"])
    z3_ver = first_line([str(z3_py), "-c", "import z3; print(z3.get_version_string())"])
    if z3_ver != z3_entry["version"]:
        raise RuntimeError(f"Version mismatch for 'z3': expected '{z3_entry['version']}', got '{z3_ver}'")

    tlc_entry = tools["tlc"]
    java_path = resolve_tool_path(source_root, tlc_entry["java"])
    if not java_path.exists():
        raise RuntimeError(f"Java runtime missing: {java_path}")
    jar_path = check_file_pin("tlc", tlc_entry["jar"], tlc_entry["sha256"])
    tlc_help = subprocess.run(
        [str(java_path), "-cp", str(jar_path), "tlc2.TLC", "-help"],
        capture_output=True,
        text=True,
    )
    if f"Version {tlc_entry['version']}" not in (tlc_help.stdout + tlc_help.stderr):
        raise RuntimeError(f"Version mismatch for 'tlc': expected '{tlc_entry['version']}'")

    print(f"[PASS] toolchain.lock verified ({len(tools)} tools pinned)")
    return tools


def validate_sysml_models(source_root: pathlib.Path, tools: dict) -> list[pathlib.Path]:
    models_dir = source_root / "models" / "sysml"
    sysml_files = sorted(models_dir.rglob("*.sysml"))
    if not sysml_files:
        raise RuntimeError(f"No .sysml files found under {models_dir}")

    has_syside_license = bool(os.environ.get("SYSIDE_LICENSE_KEY") or os.environ.get("SYSIDE_LICENSE_FILE"))
    syside_bin = shutil.which("syside")
    if has_syside_license and syside_bin:
        cmd = [syside_bin, "check", str(models_dir)]
        validator_name = "syside"
    else:
        syster_bin = resolve_tool_path(source_root, tools["sysml_validator"]["executable"])
        cmd = [str(syster_bin), "-v", "--no-stdlib", str(models_dir)]
        validator_name = "syster"

    proc = subprocess.run(cmd, capture_output=True, text=True)
    combined = proc.stdout + "\n" + proc.stderr
    if proc.returncode != 0 or "parse error:" in combined.lower() or "error:" in combined.lower():
        sys.stderr.write(combined)
        raise RuntimeError(f"SysML v2 validation failed ({validator_name})")

    print(f"[PASS] SysML v2 validation passed via {validator_name} ({len(sysml_files)} files)")
    return sysml_files


def verify_abi_refinement(source_root: pathlib.Path) -> dict[str, int]:
    errors: list[str] = []
    target_hpp = (source_root / "include" / "compiler" / "target" / "TargetInfo.hpp").read_text(encoding="utf-8")
    target_cpp = (source_root / "src" / "target" / "TargetInfo.cpp").read_text(encoding="utf-8")
    target_sysml = (source_root / "models" / "sysml" / "abi" / "target_abi.sysml").read_text(encoding="utf-8")

    enum_count = 0
    for sysml_part, cpp_enum in (
        ("TargetModeValues", "TargetMode"),
        ("CodeModelValues", "CodeModel"),
        ("OptLevelValues", "OptLevel"),
    ):
        enum_count += compare_maps(
            cpp_enum,
            parse_sysml_int_part(target_sysml, sysml_part),
            parse_cpp_enum_ordinals(target_hpp, cpp_enum),
            errors,
        )

    const_count = compare_maps(
        "Lp64DataLayoutConstants",
        parse_sysml_int_part(target_sysml, "Lp64DataLayoutConstants"),
        parse_lp64_cpp(target_cpp),
        errors,
    )

    if errors:
        for err in errors:
            print(f"[FAIL] ABI {err}", file=sys.stderr)
        raise RuntimeError(f"ABI model-to-code refinement failed ({len(errors)} mismatches)")

    print(
        f"[PASS] ABI model-to-code refinement verified "
        f"({enum_count} enum values, {const_count} LP64 constants)"
    )
    return {"enum_values": enum_count, "layout_constants": const_count}


def audit_requirements_and_traceability(
    source_root: pathlib.Path,
    sysml_files: list[pathlib.Path],
) -> tuple[list[dict], list[dict]]:
    requirements: list[dict] = []
    traces: dict[str, dict] = {}
    errors: list[str] = []

    for path in sysml_files:
        rel = str(path.relative_to(source_root))
        text = path.read_text(encoding="utf-8")

        for match in REQ_DECL_RE.finditer(text):
            req_id = match.group(1) or match.group(2)
            req_name = match.group(2)
            body = extract_block(text, match.end() - 1)
            norm_match = NORM_REF_RE.search(body)
            if not norm_match:
                errors.append(f"{rel}: requirement '{req_id}' ({req_name}) is missing @NormativeRef")
                continue
            attrs = parse_attrs(norm_match.group(1))
            missing = [k for k in ("standard", "volume", "clause", "normType") if not attrs.get(k)]
            if missing:
                errors.append(f"{rel}: requirement '{req_id}' @NormativeRef missing {missing}")
                continue
            requirements.append(
                {
                    "id": req_id,
                    "name": req_name,
                    "file": rel,
                    "normative_ref": attrs,
                }
            )

        for match in VERIFY_TRACE_RE.finditer(text):
            attrs = parse_attrs(match.group(1))
            req_id = attrs.get("requirementId", "")
            if not req_id:
                errors.append(f"{rel}: @VerificationTrace is missing requirementId")
                continue
            if req_id in traces:
                errors.append(f"{rel}: duplicate @VerificationTrace for requirementId '{req_id}'")
                continue

            status = attrs.get("status", "")
            if status not in VALID_TRACE_STATUSES:
                errors.append(f"{rel}: invalid status '{status}' for '{req_id}'")
                continue

            component = attrs.get("component", "")
            comp_parts = [c.strip() for c in component.split(",") if c.strip()]
            if not comp_parts:
                errors.append(f"{rel}: trace for '{req_id}' is missing component")
            else:
                for cp in comp_parts:
                    if not (source_root / cp).exists():
                        errors.append(f"{rel}: trace for '{req_id}' references missing component: '{cp}'")

            target_phase = attrs.get("targetPhase", "")
            if status == "verified":
                for key in ("smtProof", "bmcProof", "tlaModel", "runtimeTest"):
                    ref = attrs.get(key, "")
                    if ref and not (source_root / ref).exists():
                        errors.append(f"{rel}: verified trace for '{req_id}' references missing {key}: {ref}")
            elif status == "planned":
                if target_phase not in VALID_PLANNED_PHASES:
                    errors.append(f"{rel}: planned trace for '{req_id}' has invalid targetPhase '{target_phase}'")

            traces[req_id] = {"file": rel, **attrs}

    if not requirements:
        raise RuntimeError("No SysML v2 requirements found under models/sysml/")

    pkg_decl_re = re.compile(r"\bpackage\s+(?:<'[^']+'>\s+)?([A-Za-z_][A-Za-z0-9_]*)\s*\{")
    def_decl_re = re.compile(
        r"\b(part|port|enum|metadata|action|verification|requirement|constraint|connection|interface|item|attribute|state)\s+def\s+(?:<'[^']+'>\s+)?([A-Za-z_][A-Za-z0-9_]*)\s*([;{])"
    )
    usage_corpus_parts: list[str] = []
    usage_check_defs: list[tuple[str, str, str]] = []
    for path in sysml_files:
        rel = str(path.relative_to(source_root))
        text = path.read_text(encoding="utf-8")
        usage_corpus_parts.append(strip_sysml_comments(text))
        for pm in pkg_decl_re.finditer(text):
            if not has_direct_doc(extract_block(text, pm.end() - 1)):
                errors.append(f"{rel}: package '{pm.group(1)}' is missing direct doc /* ... */ block")
        for dm in def_decl_re.finditer(text):
            def_kind, def_name, delim = dm.group(1), dm.group(2), dm.group(3)
            if def_kind in ("part", "port", "action"):
                usage_check_defs.append((rel, def_kind, def_name))
            if delim == ";" or not has_direct_doc(extract_block(text, dm.end() - 1)):
                errors.append(f"{rel}: definition '{def_name}' is missing direct doc /* ... */ block")

    usage_corpus = "\n".join(usage_corpus_parts)
    for rel, def_kind, def_name in usage_check_defs:
        usage_re = re.compile(
            rf"(?::>?|\bspecializes\b)\s*(?:[A-Za-z_][A-Za-z0-9_]*::)*{re.escape(def_name)}\b"
        )
        if not usage_re.search(usage_corpus):
            errors.append(f"{rel}: {def_kind} def '{def_name}' is not referenced by any usage")

    trace_rows: list[dict] = []
    for req in requirements:
        req_id = req["id"]
        trace = traces.get(req_id)
        if not trace:
            errors.append(f"Requirement '{req_id}' has no @VerificationTrace entry")
            continue
        proofs = [p for p in (trace.get("smtProof"), trace.get("bmcProof"), trace.get("tlaModel")) if p]
        trace_rows.append(
            {
                "id": req_id,
                "name": req["name"],
                "subsystem": trace.get("subsystem", ""),
                "status": trace.get("status", ""),
                "target_phase": trace.get("targetPhase", ""),
                "standard": req["normative_ref"]["standard"],
                "volume": req["normative_ref"]["volume"],
                "clause": req["normative_ref"]["clause"],
                "component": trace.get("component", ""),
                "proofs": proofs,
                "runtime_test": trace.get("runtimeTest", ""),
            }
        )

    if errors:
        for err in errors:
            print(f"[FAIL] {err}", file=sys.stderr)
        raise RuntimeError("SysML v2 @NormativeRef or traceability audit failed")

    print(f"[PASS] @NormativeRef and traceability verified ({len(requirements)} requirements, 100% cited)")
    return requirements, trace_rows


def _module_of_file(file_path: str) -> str | None:
    norm = file_path.replace("\\", "/")
    m = re.search(r"(?:^|/)(?:include/compiler|src)/([a-z0-9_]+)/", norm)
    return m.group(1) if m else None


def _extract_satisfies_ids(elem: ET.Element) -> list[str]:
    ids: list[str] = []
    for desc in elem.iter("simplesect"):
        title = desc.find("title")
        if title is not None and title.text and "satisfies" in title.text.lower():
            text = "".join(desc.itertext())
            ids.extend(SATISFIES_ID_RE.findall(text))
    return ids


def audit_zero_orphan_code_and_symbols(
    source_root: pathlib.Path,
    trace_rows: list[dict],
    doxygen_xml_dir: pathlib.Path | None,
) -> dict:
    known_req_ids = {row["id"] for row in trace_rows}
    traced_files: set[str] = set()
    for row in trace_rows:
        for part in row.get("component", "").split(","):
            clean = part.strip()
            if clean:
                traced_files.add(clean)

    file_orphans: list[str] = []
    files_checked = 0
    for mod in sorted(RATCHETED_MODULES):
        for base in (source_root / "include" / "compiler" / mod, source_root / "src" / mod):
            if not base.exists():
                continue
            for f in sorted(base.rglob("*")):
                if not f.is_file() or f.suffix not in {".hpp", ".cpp"}:
                    continue
                files_checked += 1
                rel = str(f.relative_to(source_root))
                if rel not in traced_files:
                    file_orphans.append(rel)

    symbol_checked = 0
    symbol_orphans: list[str] = []
    dangling_ids: list[str] = []

    if doxygen_xml_dir is not None and doxygen_xml_dir.is_dir():
        for xml_file in sorted(doxygen_xml_dir.glob("*.xml")):
            if xml_file.name == "index.xml":
                continue
            tree = ET.parse(xml_file)
            root = tree.getroot()
            for comp in root.findall("compounddef"):
                kind = comp.attrib.get("kind", "")
                comp_name = (comp.findtext("compoundname") or "").strip()
                loc_el = comp.find("location")
                comp_file = loc_el.attrib.get("file", "") if loc_el is not None else ""
                comp_mod = _module_of_file(comp_file)

                if kind in {"class", "struct"}:
                    comp_desc = comp.find("detaileddescription")
                    comp_ids = _extract_satisfies_ids(comp_desc) if comp_desc is not None else []
                    for rid in comp_ids:
                        if rid not in known_req_ids:
                            dangling_ids.append(f"{comp_name} ({comp_file}): {rid}")
                    if comp_mod in RATCHETED_MODULES:
                        symbol_checked += 1
                        if not comp_ids:
                            symbol_orphans.append(f"{kind} {comp_name} ({comp_file})")

                for member in comp.findall(".//memberdef"):
                    mkind = member.attrib.get("kind", "")
                    if mkind not in {"enum", "function"}:
                        continue
                    mname = (member.findtext("name") or "").strip()
                    mloc = member.find("location")
                    mfile = mloc.attrib.get("file", "") if mloc is not None else ""
                    mmod = _module_of_file(mfile)
                    member_desc = member.find("detaileddescription")
                    mids = _extract_satisfies_ids(member_desc) if member_desc is not None else []
                    for rid in mids:
                        if rid not in known_req_ids:
                            dangling_ids.append(f"{comp_name}::{mname} ({mfile}): {rid}")
                    if mmod in RATCHETED_MODULES:
                        symbol_checked += 1
                        if not mids:
                            symbol_orphans.append(f"{mkind} {comp_name}::{mname} ({mfile})")

    if file_orphans or symbol_orphans or dangling_ids:
        for item in file_orphans:
            print(f"[FAIL] Orphan file in ratcheted module: {item}", file=sys.stderr)
        for item in symbol_orphans:
            print(f"[FAIL] Orphan symbol missing @satisfies: {item}", file=sys.stderr)
        for item in dangling_ids:
            print(f"[FAIL] Dangling @satisfies ID: {item}", file=sys.stderr)
        raise RuntimeError(
            f"Traceability audit failed (file_orphans={len(file_orphans)}, "
            f"symbol_orphans={len(symbol_orphans)}, dangling_ids={len(dangling_ids)})"
        )

    sym_msg = f", {symbol_checked} symbols traced" if doxygen_xml_dir is not None and doxygen_xml_dir.is_dir() else " (doxygen XML skipped)"
    print(
        f"[PASS] Zero orphan code verified for {sorted(RATCHETED_MODULES)} "
        f"({files_checked} files{sym_msg})"
    )
    return {
        "ratcheted_modules": sorted(RATCHETED_MODULES),
        "files_checked": files_checked,
        "symbols_checked": symbol_checked,
        "orphans": 0,
        "dangling_ids": 0,
    }


def run_smt_proofs(source_root: pathlib.Path, tools: dict) -> list[dict]:
    smt_dir = source_root / "verification" / "smt"
    scripts = sorted(smt_dir.glob("*.py"))
    if not scripts:
        raise RuntimeError(f"No SMT proofs found in {smt_dir}")
    z3_py = resolve_tool_path(source_root, tools["z3"]["python"])
    results: list[dict] = []
    for script in scripts:
        rel = str(script.relative_to(source_root))
        start = time.monotonic()
        proc = subprocess.run([str(z3_py), str(script)], capture_output=True, text=True)
        elapsed = round(time.monotonic() - start, 3)
        if proc.returncode != 0:
            sys.stderr.write(proc.stdout)
            sys.stderr.write(proc.stderr)
            raise RuntimeError(f"SMT proof failed: {rel}")
        print(f"[PASS] SMT {rel} ({elapsed}s)")
        results.append({"file": rel, "seconds": elapsed, "status": "PASS"})
    return results


def run_tla_checks(source_root: pathlib.Path, tools: dict) -> list[dict]:
    tla_dir = source_root / "verification" / "tla"
    specs = sorted(tla_dir.glob("*.tla"))
    if not specs:
        raise RuntimeError(f"No TLA+ specs found in {tla_dir}")
    java_path = resolve_tool_path(source_root, tools["tlc"]["java"])
    jar_path = resolve_tool_path(source_root, tools["tlc"]["jar"])
    results: list[dict] = []
    for spec in specs:
        cfg = spec.with_suffix(".cfg")
        if not cfg.exists():
            continue
        rel = str(spec.relative_to(source_root))
        start = time.monotonic()
        with tempfile.TemporaryDirectory(prefix="standard-tlc-") as tmpdir:
            cmd = [
                str(java_path),
                "-XX:+UseParallelGC",
                "-cp",
                str(jar_path),
                "tlc2.TLC",
                "-workers",
                "1",
                "-cleanup",
                "-metadir",
                tmpdir,
                "-config",
                str(cfg),
                str(spec),
            ]
            proc = subprocess.run(cmd, cwd=tmpdir, capture_output=True, text=True)
        elapsed = round(time.monotonic() - start, 3)
        combined = proc.stdout + "\n" + proc.stderr
        if proc.returncode != 0 or "No error has been found." not in combined:
            sys.stderr.write(combined)
            raise RuntimeError(f"TLA+ model check failed: {rel}")
        print(f"[PASS] TLA+ {rel} ({elapsed}s)")
        results.append({"file": rel, "seconds": elapsed, "status": "PASS"})
    return results


def run_bmc_proofs(source_root: pathlib.Path, tools: dict) -> list[dict]:
    bmc_dir = source_root / "verification" / "bmc"
    harnesses = sorted(bmc_dir.glob("*.cpp"))
    if not harnesses:
        raise RuntimeError(f"No BMC harnesses found in {bmc_dir}")
    esbmc_bin = resolve_tool_path(source_root, tools["esbmc"]["executable"])
    results: list[dict] = []
    for harness in harnesses:
        rel = str(harness.relative_to(source_root))
        head_lines = harness.read_text(encoding="utf-8").splitlines()[:8]
        use_irep2_adjust = not any("@esbmc-no-irep2-adjust" in line for line in head_lines)
        extra_flags: list[str] = []
        extra_sources: list[str] = []
        for line in head_lines:
            if "@esbmc-extra-flags:" in line:
                raw_flags = line.split("@esbmc-extra-flags:", 1)[1].strip()
                if raw_flags:
                    extra_flags.extend(raw_flags.split())
            if "@esbmc-sources:" in line:
                raw_sources = line.split("@esbmc-sources:", 1)[1].strip()
                if raw_sources:
                    extra_sources.extend(str(source_root / s) for s in raw_sources.split())

        base_cmd = [str(esbmc_bin), "--z3"]
        if use_irep2_adjust:
            base_cmd.append("--clang-cpp-irep2-adjust-only")
        base_cmd.extend(["--std", "c++23", f"-I{source_root / 'include'}", *extra_flags])

        start = time.monotonic()
        normal_proc = subprocess.run([*base_cmd, str(harness), *extra_sources], capture_output=True, text=True)
        normal_out = normal_proc.stdout + "\n" + normal_proc.stderr
        if normal_proc.returncode != 0 or "VERIFICATION SUCCESSFUL" not in normal_out:
            sys.stderr.write(normal_out)
            raise RuntimeError(f"BMC proof failed: {rel}")

        vac_proc = subprocess.run(
            [*base_cmd, "-DSTANDARD_BMC_VACUITY_PROBE", str(harness), *extra_sources],
            capture_output=True,
            text=True,
        )
        vac_out = vac_proc.stdout + "\n" + vac_proc.stderr
        if vac_proc.returncode == 0 or "VERIFICATION FAILED" not in vac_out:
            sys.stderr.write(vac_out)
            raise RuntimeError(f"BMC vacuity check FAILED (harness may be vacuous): {rel}")

        elapsed = round(time.monotonic() - start, 3)
        print(f"[PASS] BMC {rel} + vacuity probe ({elapsed}s)")
        results.append({"file": rel, "seconds": elapsed, "status": "PASS", "vacuity_probe": "FAILED_AS_EXPECTED"})
    return results


def verify_executed_proofs(trace_rows: list[dict], executed_files: set[str]) -> None:
    missing: list[str] = []
    for row in trace_rows:
        if row["status"] != "verified":
            continue
        for proof_file in row["proofs"]:
            if proof_file not in executed_files:
                missing.append(f"{row['id']}: verified proof did not execute: {proof_file}")
    if missing:
        for item in missing:
            print(f"[FAIL] {item}", file=sys.stderr)
        raise RuntimeError("Verified requirements reference unexecuted proof artifacts")


def write_traceability_markdown(path: pathlib.Path, trace_rows: list[dict], counts: dict[str, int]) -> None:
    lines = [
        "# SysML v2 Traceability Matrix",
        "",
        f"Total requirements: **{len(trace_rows)}** "
        f"(verified: **{counts['verified']}**, audited TCB: **{counts['audited_tcb']}**, "
        f"planned: **{counts['planned']}**).",
        "",
        "| Requirement ID | Subsystem | Standard & Clause | Component | Formal Proofs | Runtime Test | Status / Target |",
        "| :--- | :--- | :--- | :--- | :--- | :--- | :--- |",
    ]
    for row in trace_rows:
        proofs = ", ".join(f"`{p}`" for p in row["proofs"]) if row["proofs"] else "TCB audit"
        runtime = f"`{row['runtime_test']}`" if row["runtime_test"] else "audit"
        lines.append(
            f"| `{row['id']}` | {row['subsystem']} | {row['standard']} `{row['clause']}` | "
            f"`{row['component']}` | {proofs} | {runtime} | {row['status']} ({row['target_phase']}) |"
        )
    lines.append("")
    path.write_text("\n".join(lines), encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source_root", type=pathlib.Path)
    parser.add_argument("build_dir", type=pathlib.Path, nargs="?", default=None)
    parser.add_argument("--doxygen-xml", type=pathlib.Path, default=None)
    args = parser.parse_args()

    source_root = args.source_root.resolve()
    build_dir = args.build_dir.resolve() if args.build_dir else None
    doxygen_xml = args.doxygen_xml.resolve() if args.doxygen_xml else None
    if doxygen_xml is None and build_dir is not None:
        candidate = build_dir / "docs" / "doxygen" / "xml"
        if candidate.is_dir():
            doxygen_xml = candidate

    try:
        tools = verify_toolchain_lock(source_root)
        sysml_files = validate_sysml_models(source_root, tools)
        abi_counts = verify_abi_refinement(source_root)
        requirements, trace_rows = audit_requirements_and_traceability(source_root, sysml_files)
        orphan_audit = audit_zero_orphan_code_and_symbols(source_root, trace_rows, doxygen_xml)
        smt_results = run_smt_proofs(source_root, tools)
        tla_results = run_tla_checks(source_root, tools)
        bmc_results = run_bmc_proofs(source_root, tools)

        executed_files = {r["file"] for r in (*smt_results, *tla_results, *bmc_results)}
        verify_executed_proofs(trace_rows, executed_files)

        counts = {"verified": 0, "audited_tcb": 0, "planned": 0}
        for row in trace_rows:
            counts[row["status"]] = counts.get(row["status"], 0) + 1

        report = {
            "status": "PASS",
            "sysml_files": [str(p.relative_to(source_root)) for p in sysml_files],
            "requirements_count": len(requirements),
            "status_counts": counts,
            "abi_refinement": abi_counts,
            "orphan_code_audit": orphan_audit,
            "traceability": trace_rows,
            "smt": smt_results,
            "tla": tla_results,
            "bmc": bmc_results,
        }
        if build_dir is not None:
            out_dir = build_dir / "verification"
            out_dir.mkdir(parents=True, exist_ok=True)
            report_path = out_dir / "sysml_verify_report.json"
            matrix_path = out_dir / "traceability_matrix.md"
            report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
            write_traceability_markdown(matrix_path, trace_rows, counts)
            print(f"Wrote verification report to {report_path}")
            print(f"Wrote traceability matrix to {matrix_path}")

        print(
            f"\nsysml_verify passed ({len(requirements)} requirements: "
            f"{counts['verified']} verified, {counts['audited_tcb']} audited_tcb, "
            f"{counts['planned']} planned)."
        )
        return 0
    except RuntimeError as exc:
        print(f"sysml_verify FAILED: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
