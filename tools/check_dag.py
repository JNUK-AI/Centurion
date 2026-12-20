#!/usr/bin/env python3
"""Verify that module includes in include/ and src/ obey the SysML v2 pipeline DAG."""

from __future__ import annotations

import pathlib
import re
import sys

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"compiler/([a-z0-9_]+)/[^"]+"')
DAG_SPEC_RE = re.compile(r"\bpart\s+def\s+ModuleDagSpec\s*\{(.*?)\n\s*\}", re.DOTALL)
DAG_ATTR_RE = re.compile(r'^\s*attribute\s+([a-z0-9_]+)Deps\s*:\s*String\s*=\s*"([^"]*)"\s*;', re.MULTILINE)


def load_allowed_edges(root: pathlib.Path) -> dict[str, set[str]]:
    """Parse allowed module dependency edges from models/sysml/architecture/pipeline.sysml."""
    pipeline_path = root / "models" / "sysml" / "architecture" / "pipeline.sysml"
    if not pipeline_path.is_file():
        raise RuntimeError(f"Missing SysML pipeline model: {pipeline_path}")
    text = pipeline_path.read_text(encoding="utf-8")
    spec_match = DAG_SPEC_RE.search(text)
    if not spec_match:
        raise RuntimeError("Missing 'part def ModuleDagSpec' in pipeline.sysml")
    edges: dict[str, set[str]] = {}
    for m in DAG_ATTR_RE.finditer(spec_match.group(1)):
        mod = m.group(1)
        deps = {d.strip() for d in m.group(2).split(",") if d.strip()}
        edges[mod] = deps
    if not edges:
        raise RuntimeError("ModuleDagSpec contains no module dependency attributes")
    return edges


def module_of(path: pathlib.Path, root: pathlib.Path) -> str | None:
    """Return the module name for a file under include/compiler/<mod> or src/<mod>."""
    rel = path.relative_to(root)
    parts = rel.parts
    if len(parts) >= 3 and parts[0] == "include" and parts[1] == "compiler":
        return parts[2]
    if len(parts) >= 2 and parts[0] == "src":
        return parts[1]
    return None


def main() -> int:
    """Check all C++ files under include/ and src/ against ModuleDagSpec."""
    root = pathlib.Path(__file__).resolve().parent.parent
    allowed_edges = load_allowed_edges(root)
    violations: list[str] = []
    observed_edges: set[tuple[str, str]] = set()
    files_checked = 0

    for base in (root / "include", root / "src"):
        if not base.exists():
            continue
        for path in sorted(base.rglob("*")):
            if path.suffix not in {".hpp", ".cpp"}:
                continue
            src_mod = module_of(path, root)
            if src_mod is None:
                continue
            files_checked += 1
            if src_mod not in allowed_edges:
                violations.append(f"Unknown module '{src_mod}' in {path.relative_to(root)}")
                continue
            for lineno, line in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1):
                match = INCLUDE_RE.match(line)
                if not match:
                    continue
                dst_mod = match.group(1)
                if dst_mod == src_mod:
                    continue
                observed_edges.add((src_mod, dst_mod))
                if dst_mod not in allowed_edges[src_mod]:
                    violations.append(
                        f"{path.relative_to(root)}:{lineno}: disallowed dependency "
                        f"'{src_mod}' -> '{dst_mod}'"
                    )

    print(
        f"DAG check summary: modules={len(allowed_edges)}, files={files_checked}, "
        f"cross_module_edges={len(observed_edges)}, violations={len(violations)}"
    )
    for item in violations:
        print(f"  [DAG VIOLATION] {item}", file=sys.stderr)

    return 1 if violations else 0


if __name__ == "__main__":
    sys.exit(main())
