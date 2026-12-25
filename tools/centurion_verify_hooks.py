#!/usr/bin/env python3
"""Centurion-specific verification hooks invoked by Vanguard."""

from __future__ import annotations

import pathlib
import re
import sys
from typing import Any


def _parse_lp64_cpp(text: str) -> dict[str, int]:
    match = re.search(r"DataLayout\s+DataLayout::lp64\s*\([^)]*\)\s*\{(.*?)\n\}", text, re.DOTALL)
    if not match:
        raise RuntimeError("Missing DataLayout::lp64 implementation in TargetInfo.cpp")
    body = match.group(1)
    result: dict[str, int] = {}
    for m in re.finditer(r"layout\.([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(\d+)\s*;", body):
        result[m.group(1)] = int(m.group(2), 10)
    rz_match = re.search(
        r"layout\.redZoneBytes\s*=\s*(?:static_cast<uint8_t>\(\s*)?disableRedZone\s*\?\s*(\d+)\s*:\s*(\d+)\s*\)?;",
        body,
    )
    if not rz_match:
        raise RuntimeError("Missing redZoneBytes assignment in DataLayout::lp64")
    result["redZoneDisabledBytes"] = int(rz_match.group(1), 10)
    result["redZoneEnabledBytes"] = int(rz_match.group(2), 10)
    return result


def extra_abi_checks(source_root: pathlib.Path, abi_counts: dict[str, int]) -> None:
    """Verify DataLayout::lp64 constants match CenturionTargetAbi::Lp64DataLayoutConstants."""
    vanguard_root = str(source_root / "tools" / "vanguard")
    if vanguard_root not in sys.path:
        sys.path.insert(0, vanguard_root)
    from vanguard.abi import compare_maps, parse_sysml_int_part

    target_cpp = (source_root / "src" / "compiler" / "target" / "TargetInfo.cpp").read_text(encoding="utf-8")
    target_sysml = (source_root / "models" / "sysml" / "abi" / "target_abi.sysml").read_text(encoding="utf-8")
    errors: list[str] = []
    count = compare_maps(
        "Lp64DataLayoutConstants",
        parse_sysml_int_part(target_sysml, "Lp64DataLayoutConstants"),
        _parse_lp64_cpp(target_cpp),
        errors,
    )
    if errors:
        for err in errors:
            print(f"[FAIL] ABI {err}", file=sys.stderr)
        raise RuntimeError(f"LP64 DataLayout ABI refinement failed ({len(errors)} mismatches)")

    abi_counts["layout_constants"] = count
    print(f"[PASS] LP64 DataLayout ABI refinement verified ({count} constants)")
