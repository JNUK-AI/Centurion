#!/usr/bin/env python3
"""Verify that module includes in include/ and src/ obey the Phase 0 UML DAG."""

from __future__ import annotations

import pathlib
import re
import sys

ALLOWED_EDGES: dict[str, set[str]] = {
    "target": set(),
    "diag": set(),
    "lex": {"diag"},
    "parse": {"lex", "diag"},
    "sema": {"parse", "target", "diag"},
    "hir": {"parse", "target", "diag"},
    "ssa": {"hir", "diag"},
    "x64": {"ssa", "target", "diag"},
    "driver": {"target", "diag", "lex", "parse", "sema", "hir", "ssa", "x64"},
}

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"compiler/([a-z0-9_]+)/[^"]+"')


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
    """Check all C++ files under include/ and src/ against ALLOWED_EDGES."""
    root = pathlib.Path(__file__).resolve().parent.parent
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
            if src_mod not in ALLOWED_EDGES:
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
                if dst_mod not in ALLOWED_EDGES[src_mod]:
                    violations.append(
                        f"{path.relative_to(root)}:{lineno}: disallowed dependency "
                        f"'{src_mod}' -> '{dst_mod}'"
                    )

    print(
        f"DAG check summary: files={files_checked}, "
        f"cross_module_edges={len(observed_edges)}, violations={len(violations)}"
    )
    for item in violations:
        print(f"  [DAG VIOLATION] {item}", file=sys.stderr)

    return 1 if violations else 0


if __name__ == "__main__":
    sys.exit(main())
