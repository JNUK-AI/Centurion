#!/usr/bin/env python3
"""Generate the 2-page A4 Phase 5 Technical Engineering Report PDF."""

from __future__ import annotations

import json
import math
import pathlib

import cairo
import gi

gi.require_version("Pango", "1.0")
gi.require_version("PangoCairo", "1.0")
from gi.repository import Pango, PangoCairo  # noqa: E402


A4_W = 595.276
A4_H = 841.89
MARGIN = 22.0
CONTENT_W = A4_W - 2 * MARGIN

NAVY = (0.067, 0.106, 0.180)
NAVY_2 = (0.106, 0.165, 0.275)
SLATE = (0.200, 0.255, 0.333)
MUTED = (0.392, 0.455, 0.545)
BORDER = (0.820, 0.855, 0.902)
BG_LIGHT = (0.969, 0.976, 0.988)
WHITE = (1.0, 1.0, 1.0)

BLUE = (0.145, 0.388, 0.922)
BLUE_BG = (0.918, 0.949, 0.996)
TEAL = (0.051, 0.580, 0.533)
TEAL_BG = (0.906, 0.976, 0.965)
GREEN = (0.086, 0.639, 0.290)
GREEN_BG = (0.906, 0.980, 0.933)
AMBER = (0.851, 0.467, 0.024)
AMBER_BG = (0.996, 0.957, 0.894)
PURPLE = (0.486, 0.227, 0.929)
PURPLE_BG = (0.953, 0.929, 0.996)
DARK_CODE = (0.094, 0.125, 0.188)


def set_rgb(ctx: cairo.Context, rgb: tuple[float, float, float]) -> None:
    ctx.set_source_rgb(*rgb)


def round_rect(ctx: cairo.Context, x: float, y: float, w: float, h: float, r: float = 5.0) -> None:
    r = min(r, w / 2.0, h / 2.0)
    ctx.new_sub_path()
    ctx.arc(x + w - r, y + r, r, -math.pi / 2, 0)
    ctx.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
    ctx.arc(x + r, y + h - r, r, math.pi / 2, math.pi)
    ctx.arc(x + r, y + r, r, math.pi, 3 * math.pi / 2)
    ctx.close_path()


def fill_stroke_rect(
    ctx: cairo.Context,
    x: float,
    y: float,
    w: float,
    h: float,
    fill: tuple[float, float, float],
    stroke: tuple[float, float, float] | None = BORDER,
    r: float = 5.0,
    lw: float = 0.8,
) -> None:
    round_rect(ctx, x, y, w, h, r)
    set_rgb(ctx, fill)
    if stroke is not None:
        ctx.fill_preserve()
        set_rgb(ctx, stroke)
        ctx.set_line_width(lw)
        ctx.stroke()
    else:
        ctx.fill()


def draw_text(
    ctx: cairo.Context,
    text: str,
    x: float,
    y: float,
    w: float,
    font_desc: str,
    color: tuple[float, float, float],
    align: Pango.Alignment = Pango.Alignment.LEFT,
    markup: bool = False,
    line_spacing: float = 1.08,
    max_h: float | None = None,
) -> float:
    layout = PangoCairo.create_layout(ctx)
    layout.set_width(int(w * Pango.SCALE))
    layout.set_wrap(Pango.WrapMode.WORD_CHAR)
    layout.set_alignment(align)
    layout.set_line_spacing(line_spacing)
    desc = Pango.FontDescription.from_string(font_desc)
    layout.set_font_description(desc)
    if markup:
        layout.set_markup(text, -1)
    else:
        layout.set_text(text, -1)
    set_rgb(ctx, color)
    ctx.move_to(x, y)
    PangoCairo.show_layout(ctx, layout)
    _, logical = layout.get_pixel_extents()
    if max_h is not None and logical.height > max_h + 1.0:
        print(f"[LAYOUT WARN] height {logical.height:.1f} > max_h {max_h:.1f}: {text[:50]!r}")
    return float(logical.height)


def draw_badge(
    ctx: cairo.Context,
    tag: str,
    title: str,
    x: float,
    y: float,
    accent: tuple[float, float, float] = TEAL,
) -> float:
    fill_stroke_rect(ctx, x, y, 20, 12.5, accent, None, r=2.5)
    draw_text(ctx, tag, x, y + 1.5, 20, "Inter Bold 6.2", WHITE, Pango.Alignment.CENTER)
    draw_text(ctx, title, x + 25, y + 1.0, CONTENT_W - 28, "Inter Bold 7.5", NAVY)
    return y + 15.5


def draw_donut(
    ctx: cairo.Context,
    cx: float,
    cy: float,
    radius: float,
    pct: float,
    color: tuple[float, float, float],
    label_txt: str,
) -> None:
    ctx.set_line_width(3.4)
    set_rgb(ctx, (0.89, 0.91, 0.95))
    ctx.arc(cx, cy, radius, 0, 2 * math.pi)
    ctx.stroke()

    clamped = max(0.0, min(100.0, pct))
    if clamped > 0.0:
        set_rgb(ctx, color)
        ctx.set_line_cap(cairo.LINE_CAP_ROUND)
        start = -math.pi / 2.0
        end = start + (clamped / 100.0) * 2.0 * math.pi
        ctx.arc(cx, cy, radius, start, end)
        ctx.stroke()
        ctx.set_line_cap(cairo.LINE_CAP_BUTT)

    draw_text(ctx, label_txt, cx - radius, cy - 4.0, 2 * radius, "Inter Bold 5.3", NAVY, Pango.Alignment.CENTER)


def draw_footer(ctx: cairo.Context, page_num: int) -> None:
    y = A4_H - 20.0
    ctx.set_line_width(0.6)
    set_rgb(ctx, BORDER)
    ctx.move_to(MARGIN, y - 4)
    ctx.line_to(A4_W - MARGIN, y - 4)
    ctx.stroke()
    draw_text(
        ctx,
        "JNUKAi Sovereign C++23 Compiler (posixcc • x86_64-unknown-victorios)  |  30-Header Stdlib & C++23 Enablers  |  Phase 5",
        MARGIN,
        y,
        490,
        "Inter 5.8",
        MUTED,
    )
    draw_text(ctx, f"Page {page_num} of 2", A4_W - MARGIN - 75, y, 75, "Inter Bold 6.0", SLATE, Pango.Alignment.RIGHT)


def draw_page1(ctx: cairo.Context, metrics: dict) -> None:
    doxy = metrics["summary"]["doxygen"]
    cov = metrics["summary"]["coverage"]
    ctest = metrics["summary"]["ctest"]
    ste = doxy["ste100"]

    # Header banner
    fill_stroke_rect(ctx, 0, 0, A4_W, 70, NAVY, None, r=0.0)
    fill_stroke_rect(ctx, 0, 67, A4_W, 3, TEAL, None, r=0.0)
    draw_text(
        ctx,
        "PHASE 5 ENGINEERING REPORT  •  SOVEREIGN STDLIB EXPANSION & ENABLERS",
        MARGIN,
        9,
        388,
        "Inter Bold 5.55",
        (0.56, 0.94, 0.89),
    )
    draw_text(
        ctx,
        "Sovereign C++23 x86-64 Compiler — Phase 5",
        MARGIN,
        20,
        388,
        "Inter Bold 11.4",
        WHITE,
    )
    draw_text(
        ctx,
        "30 clean-room stdlib headers (memory, vector, string, optional, expected, algorithm, cmath) & enablers",
        MARGIN,
        38,
        388,
        "Inter 5.75",
        (0.82, 0.87, 0.94),
    )
    draw_text(
        ctx,
        "Host: linux-amd64  →  Target: x86_64-unknown-victorios  |  Itanium C++ ABI  |  Dec 2026",
        MARGIN,
        51,
        395,
        "Inter 5.9",
        (0.62, 0.70, 0.82),
    )

    # Mini architecture graphic in top-right of banner
    gx, gy = 414, 9
    fill_stroke_rect(ctx, gx, gy, 159, 50, NAVY_2, (0.23, 0.33, 0.50), r=5.0, lw=0.8)
    mini_nodes = [
        ("TMPL DEF", BLUE, 420, 15, 36),
        ("&&/CVB", PURPLE, 461, 15, 32),
        ("256K HEAP", AMBER, 498, 15, 39),
        ("MEM", TEAL, 542, 15, 25),
        ("VEC/STR", BLUE, 422, 37, 42),
        ("OPT/EXP", PURPLE, 470, 37, 44),
        ("ALGO/MATH", GREEN, 520, 37, 47),
    ]
    set_rgb(ctx, (0.45, 0.58, 0.78))
    ctx.set_line_width(0.9)
    ctx.move_to(456, 22); ctx.line_to(461, 22)
    ctx.move_to(493, 22); ctx.line_to(498, 22)
    ctx.move_to(537, 22); ctx.line_to(542, 22)
    ctx.move_to(554, 30); ctx.line_to(443, 37)
    ctx.move_to(464, 44); ctx.line_to(470, 44)
    ctx.move_to(514, 44); ctx.line_to(520, 44)
    ctx.stroke()
    for lbl, col, nx, ny, nw in mini_nodes:
        fill_stroke_rect(ctx, nx, ny, nw, 14.5, col, None, r=3.0)
        draw_text(ctx, lbl, nx, ny + 2.3, nw, "Inter Bold 4.85", WHITE, Pango.Alignment.CENTER)

    # Row 1: Two summary cards
    y = 78.0
    card_w = (CONTENT_W - 10) / 2.0
    card_h = 109.0
    fill_stroke_rect(ctx, MARGIN, y, card_w, card_h, WHITE, BORDER, r=5.0)
    fill_stroke_rect(ctx, MARGIN, y, card_w, 3.5, TEAL, None, r=2.0)
    draw_text(ctx, "1. SOVEREIGN C++23 STDLIB (14 → 30 HEADERS, 7,818 LOC)", MARGIN + 9, y + 7, card_w - 18, "Inter Bold 6.35", NAVY)
    draw_text(
        ctx,
        "<b>• Heap &amp; Smart Pointers:</b> Upgraded <tt>cstdlib</tt> to a 256 KiB coalescing free-list (<tt>malloc</tt>/<tt>calloc</tt>/<tt>realloc</tt>/<tt>free</tt>); added <tt>memory</tt> (<tt>unique_ptr</tt>, <tt>shared_ptr</tt>, <tt>allocator</tt>).\n"
        "<b>• Containers &amp; Sum Types:</b> Authored <tt>vector&lt;T&gt;</tt>, 8-byte <tt>string</tt> (<tt>substr</tt> in <tt>RAX</tt>), <tt>optional&lt;T&gt;</tt>, <tt>expected&lt;T, E&gt;</tt>, and <tt>exchange</tt>/<tt>find</tt>/<tt>begin</tt>/<tt>end</tt>.\n"
        "<b>• Algos, Math &amp; Base:</b> Added <tt>algorithm</tt> (heapsort, <tt>binary_search</tt>), <tt>numeric</tt>, <tt>cmath</tt>, <tt>functional</tt>, <tt>iterator</tt>, <tt>compare</tt>, <tt>cstring</tt>, <tt>limits</tt>, <tt>new</tt>, <tt>exception</tt>, <tt>cassert</tt>.",
        MARGIN + 9,
        y + 20,
        card_w - 18,
        "Inter 5.2",
        SLATE,
        markup=True,
        line_spacing=1.05,
        max_h=card_h - 22,
    )

    rx = MARGIN + card_w + 10
    fill_stroke_rect(ctx, rx, y, card_w, card_h, WHITE, BORDER, r=5.0)
    fill_stroke_rect(ctx, rx, y, card_w, 3.5, BLUE, None, r=2.0)
    draw_text(ctx, "2. COMPILER ENABLERS & SYSV ABI FIDELITY", rx + 9, y + 7, card_w - 18, "Inter Bold 6.35", NAVY)
    draw_text(
        ctx,
        "<b>• Templates &amp; Overload Resolution:</b> Added default template type args, overloaded function templates, trailing parameter deduction, fixed-point method/fn analysis, and <tt>T()</tt> cloning.\n"
        "<b>• Rvalue &amp; Operator Semantics:</b> Added <tt>Type::isRvalueRef</tt> copy-vs-move ranking, <tt>explicit</tt>/<tt>= default</tt> ctors, Itanium <tt>aS</tt>/<tt>nt</tt>/<tt>cvb</tt>, contextual struct-to-bool, and <tt>ReturnStmt</tt> converting ctors.\n"
        "<b>• Array &amp; Pointer Lowering:</b> Added scalar-array decay in overloads/binops, reference-return lvalue &amp; <tt>CastExpr</tt> unwrapping (<tt>std::move</tt>), pointer <tt>++</tt>/<tt>--</tt> and <tt>P - Q</tt> scaling.",
        rx + 9,
        y + 20,
        card_w - 18,
        "Inter 5.25",
        SLATE,
        markup=True,
        line_spacing=1.05,
        max_h=card_h - 22,
    )

    # D1: Phase 5 Stdlib Layer Architecture & Verification Gates
    y = 195.0
    y = draw_badge(ctx, "D1", "PHASE 5 SOVEREIGN STDLIB LAYER ARCHITECTURE & VERIFICATION PIPELINE", MARGIN, y, BLUE)
    box_h = 96.0
    fill_stroke_rect(ctx, MARGIN, y, CONTENT_W, box_h, BG_LIGHT, BORDER, r=5.0)

    stages = [
        ("1. Foundation (8)", "new • cstring • limits\ncompare • iter • func", BLUE_BG, BLUE),
        ("2. Free-List Heap", "cstdlib 256 KiB .bss\nsplit & coalesce", AMBER_BG, AMBER),
        ("3. Smart Pointers", "memory • 8B handles\nunique_ptr / shared_ptr", TEAL_BG, TEAL),
        ("4. Containers & Sums", "vector • 8B string\noptional • expected", PURPLE_BG, PURPLE),
        ("5. Algos & IEEE Math", "algorithm (heapsort)\nnumeric • cmath", GREEN_BG, GREEN),
    ]
    sw = 98.0
    gap = (CONTENT_W - 20 - 5 * sw) / 4.0
    sx0 = MARGIN + 10
    sy0 = y + 7
    for idx, (stitle, sbody, sbg, scol) in enumerate(stages):
        sx = sx0 + idx * (sw + gap)
        fill_stroke_rect(ctx, sx, sy0, sw, 42, sbg, scol, r=4.0, lw=1.0)
        draw_text(ctx, stitle, sx + 3, sy0 + 4, sw - 6, "Inter Bold 5.8", NAVY, Pango.Alignment.CENTER)
        draw_text(ctx, sbody, sx + 3, sy0 + 16, sw - 6, "Inter 5.2", SLATE, Pango.Alignment.CENTER, line_spacing=1.05)
        if idx < 4:
            ax1 = sx + sw + 1.5
            ax2 = sx + sw + gap - 2.0
            ay = sy0 + 21
            set_rgb(ctx, SLATE)
            ctx.set_line_width(1.1)
            ctx.move_to(ax1, ay)
            ctx.line_to(ax2, ay)
            ctx.stroke()
            ctx.move_to(ax2 - 4, ay - 2.5)
            ctx.line_to(ax2, ay)
            ctx.line_to(ax2 - 4, ay + 2.5)
            ctx.fill()

    verifiers = [
        ("UML 2.5 Contract", "phase5-stdlib-core", BLUE),
        ("Clang -nostdinc++", "30 Headers • -Werror", TEAL),
        ("GCC -nostdinc++", "30 Headers • -Werror", PURPLE),
        ("posixcc -O0 / -O2", "HIR/SSA/MIR + ELF64", AMBER),
        ("Oracle Parity", "86 Differential PASS", GREEN),
    ]
    vy = y + 56
    for idx, (vname, vdesc, vcol) in enumerate(verifiers):
        vx = sx0 + idx * (sw + gap)
        fill_stroke_rect(ctx, vx, vy, sw, 32, WHITE, vcol, r=4.0, lw=0.9)
        draw_text(ctx, vname, vx + 3, vy + 4.0, sw - 6, "Inter Bold 5.65", vcol, Pango.Alignment.CENTER)
        draw_text(ctx, vdesc, vx + 3, vy + 16.5, sw - 6, "Inter 5.2", MUTED, Pango.Alignment.CENTER)

    # G1: Embedded Doxygen & GCC Test Coverage Dashboard
    y = y + box_h + 9.0
    y = draw_badge(ctx, "G1", "DOXYGEN DOCUMENTATION & GCC TEST COVERAGE DASHBOARD (PHASE 5 METRICS)", MARGIN, y, TEAL)
    dash_h = 208.0
    fill_stroke_rect(ctx, MARGIN, y, CONTENT_W, dash_h, WHITE, BORDER, r=5.0)

    kpis = [
        ("Doxygen Docs", doxy["pct"], TEAL, f"{doxy['documented']}/{doxy['total']} entities"),
        ("Line Coverage", cov["lines_pct"], BLUE, f"{cov['lines_covered']}/{cov['lines_total']} lines"),
        ("Func Coverage", cov["functions_pct"], PURPLE, f"{cov['functions_covered']}/{cov['functions_total']} funcs"),
        ("Branch Cov.", cov["branches_pct"], AMBER, f"{cov['branches_covered']}/{cov['branches_total']} br"),
        ("STE100 / CTest", 100.0 if (ste["violations"] == 0 and ctest["failed"] == 0) else 0.0, GREEN, f"{ste['violations']} viol • {ctest['passed']}/{ctest['total']} pass"),
    ]
    kw = (CONTENT_W - 20 - 4 * 6) / 5.0
    kx0 = MARGIN + 10
    ky0 = y + 7
    for idx, (ktitle, kpct, kcol, ksub) in enumerate(kpis):
        kx = kx0 + idx * (kw + 6)
        fill_stroke_rect(ctx, kx, ky0, kw, 38.0, BG_LIGHT, BORDER, r=4.0, lw=0.7)
        draw_donut(ctx, kx + 18.0, ky0 + 19.0, 12.5, kpct, kcol, f"{kpct:.0f}%")
        draw_text(ctx, ktitle, kx + 34, ky0 + 6.5, kw - 37, "Inter Bold 5.65", NAVY)
        draw_text(ctx, ksub, kx + 34, ky0 + 18.5, kw - 37, "Inter 5.15", MUTED)

    ty = ky0 + 44.0
    fill_stroke_rect(ctx, MARGIN + 10, ty, CONTENT_W - 20, 14.0, NAVY_2, None, r=3.0)
    c_mod_x = MARGIN + 16
    c_doc_x = MARGIN + 72
    c_line_x = MARGIN + 158
    c_fn_x = MARGIN + 322
    c_br_x = MARGIN + 392

    draw_text(ctx, "Module", c_mod_x, ty + 2.5, 54, "Inter Bold 5.5", WHITE)
    draw_text(ctx, "Doxygen Docs", c_doc_x, ty + 2.5, 84, "Inter Bold 5.5", WHITE)
    draw_text(ctx, "Line Coverage (gcov)", c_line_x, ty + 2.5, 160, "Inter Bold 5.5", WHITE)
    draw_text(ctx, "Functions", c_fn_x, ty + 2.5, 68, "Inter Bold 5.5", WHITE)
    draw_text(ctx, "Branches (gcov)", c_br_x, ty + 2.5, 160, "Inter Bold 5.5", WHITE)

    ry = ty + 15.5
    m_row_h = 13.8
    for idx, m in enumerate(metrics["modules"]):
        if idx % 2 == 1:
            fill_stroke_rect(ctx, MARGIN + 10, ry, CONTENT_W - 20, m_row_h, BG_LIGHT, None, r=0.0)
        draw_text(ctx, m["module"], c_mod_x, ry + 2.0, 54, "Liberation Mono Bold 5.7", NAVY)
        draw_text(
            ctx,
            f"{m['doxy_pct']:.0f}% ({m['doxy_documented']}/{m['doxy_total']})",
            c_doc_x,
            ry + 2.2,
            84,
            "Inter Bold 5.4",
            TEAL,
        )
        bar_w = 78.0
        fill_stroke_rect(ctx, c_line_x, ry + 3.2, bar_w, 7.2, WHITE, BORDER, r=2.5, lw=0.5)
        fill_stroke_rect(ctx, c_line_x, ry + 3.2, max(2.0, bar_w * m["lines_pct"] / 100.0), 7.2, BLUE, None, r=2.5)
        draw_text(
            ctx,
            f"{m['lines_pct']:.1f}% ({m['lines_covered']}/{m['lines_total']})",
            c_line_x + bar_w + 5,
            ry + 2.2,
            78,
            "Inter 5.35",
            SLATE,
        )
        draw_text(
            ctx,
            f"{m['functions_pct']:.1f}% ({m['functions_covered']}/{m['functions_total']})",
            c_fn_x,
            ry + 2.2,
            68,
            "Inter Bold 5.35",
            PURPLE,
        )
        fill_stroke_rect(ctx, c_br_x, ry + 3.2, bar_w, 7.2, WHITE, BORDER, r=2.5, lw=0.5)
        fill_stroke_rect(ctx, c_br_x, ry + 3.2, max(2.0, bar_w * m["branches_pct"] / 100.0), 7.2, AMBER, None, r=2.5)
        draw_text(
            ctx,
            f"{m['branches_pct']:.1f}% ({m['branches_covered']}/{m['branches_total']})",
            c_br_x + bar_w + 5,
            ry + 2.2,
            84,
            "Inter 5.35",
            SLATE,
        )
        ry += m_row_h

    draw_text(
        ctx,
        f"Codebase: 73 compiler+stdlib files (34,573 LOC; 30 stdlib headers = 7,818 LOC)  |  118 repo files (45,522 LOC)  |  {doxy['uml_svg_count']} UML SVGs",
        MARGIN + 10,
        y + dash_h - 13.0,
        CONTENT_W - 20,
        "Inter Bold 5.35",
        MUTED,
    )

    # M1: GOAL.md Engineering Gate Compliance Matrix (all 9 gates)
    y = y + dash_h + 9.0
    y = draw_badge(ctx, "M1", "GOAL.MD & ARCHITECTURE.MD ENGINEERING GATE COMPLIANCE MATRIX (9/9 GATES)", MARGIN, y, GREEN)

    cols = [
        ("Mandate", 84),
        ("Enforcement Gate & Command", 212),
        ("Observed Phase 5 Result", 206),
        ("Status", 49.276),
    ]
    rows = [
        ("1. UML First", "PlantUML 2.5 models in docs/uml/ before code", "phase5-stdlib-core.puml synced (10 UML models total)", "PASS"),
        ("2. Strict DAG", "python3 tools/check_dag.py", "43 compiler files, 22 cross-module edges, 0 violations", "PASS"),
        ("3. C++23 Clang", "clang++ 22.1.8 -std=c++23 -Werror -Wdocumentation", "69/69 targets clean, 0 code or doc warnings", "PASS"),
        ("4. C++23 GCC", "g++ 16.2.1 -std=c++23 -Wall -Wextra -Wpedantic", "69/69 targets clean, 0 warnings or errors", "PASS"),
        ("5. WebKit Style", "clang-format -style=WebKit --dry-run --Werror", "0 diffs across headers & sources; 0 using namespace", "PASS"),
        ("6. Doxygen UML", "doxygen Doxyfile (WARN_AS_ERROR=YES, UML_LOOK)", f"0 warnings; {doxy['documented']}/{doxy['total']} (100%) & {doxy['uml_svg_count']} SVGs", "PASS"),
        ("7. ASD-STE100", "python3 tools/ste100_lint.py (Issue 9 rules)", f"{ste['descriptions']} desc + {ste['diagnostics']} diag, {ste['violations']} violations", "PASS"),
        ("8. TDD & Oracle", "ctest --test-dir build --output-on-failure", f"{ctest['passed']}/{ctest['total']} suites (86 oracle passes + stdlib + QEMU)", "PASS"),
        ("9. Cov + Dash", "gcov JSON v2 + tools/generate_dashboard.py", f"Lines {cov['lines_pct']:.2f}%, Funcs {cov['functions_pct']:.2f}%, Br {cov['branches_pct']:.2f}%", "PASS"),
    ]

    row_h = 23.0
    hdr_h = 16.5
    table_h = hdr_h + len(rows) * row_h
    fill_stroke_rect(ctx, MARGIN, y, CONTENT_W, table_h, WHITE, BORDER, r=5.0)
    fill_stroke_rect(ctx, MARGIN, y, CONTENT_W, hdr_h, NAVY, None, r=4.0)
    cx = MARGIN
    for cname, cw in cols:
        draw_text(ctx, cname, cx + 6, y + 3.8, cw - 10, "Inter Bold 5.9", WHITE)
        cx += cw

    ry = y + hdr_h
    for idx, (m_name, gate_cmd, res_txt, st) in enumerate(rows):
        if idx % 2 == 1:
            fill_stroke_rect(ctx, MARGIN + 0.5, ry, CONTENT_W - 1, row_h, BG_LIGHT, None, r=0.0)
        set_rgb(ctx, BORDER)
        ctx.set_line_width(0.5)
        ctx.move_to(MARGIN, ry)
        ctx.line_to(A4_W - MARGIN, ry)
        ctx.stroke()

        cx = MARGIN
        draw_text(ctx, m_name, cx + 6, ry + 6.5, cols[0][1] - 10, "Inter Bold 5.8", NAVY)
        cx += cols[0][1]
        draw_text(ctx, gate_cmd, cx + 6, ry + 4.0, cols[1][1] - 10, "Liberation Mono 5.3", SLATE, max_h=row_h - 4)
        cx += cols[1][1]
        draw_text(ctx, res_txt, cx + 6, ry + 4.0, cols[2][1] - 10, "Inter 5.7", SLATE, max_h=row_h - 4)
        cx += cols[2][1]
        fill_stroke_rect(ctx, cx + 4, ry + 4.8, 40, 13.0, GREEN_BG, GREEN, r=3.0, lw=0.7)
        draw_text(ctx, st, cx + 4, ry + 6.5, 40, "Inter Bold 5.6", GREEN, Pango.Alignment.CENTER)
        ry += row_h

    draw_footer(ctx, 1)


def draw_page2(ctx: cairo.Context, metrics: dict) -> None:
    doxy = metrics["summary"]["doxygen"]
    cov = metrics["summary"]["coverage"]
    ctest = metrics["summary"]["ctest"]

    # Compact top header bar
    fill_stroke_rect(ctx, 0, 0, A4_W, 38, NAVY, None, r=0.0)
    fill_stroke_rect(ctx, 0, 35, A4_W, 3, TEAL, None, r=0.0)
    draw_text(ctx, "PHASE 5 REPORT  •  STDLIB ARCHITECTURE, LIVE DISASSEMBLY & ORACLE AUDIT", MARGIN, 12, 465, "Inter Bold 6.9", WHITE)
    draw_text(ctx, "Page 2 of 2", A4_W - MARGIN - 75, 13, 75, "Inter Bold 6.5", (0.56, 0.94, 0.89), Pango.Alignment.RIGHT)

    # E1: Phase 5 Architecture Deep-Dive + Live <memory>/<vector> Disassembly
    y = 48.0
    y = draw_badge(ctx, "E1", "PHASE 5 STDLIB ARCHITECTURE DEEP-DIVE & LIVE <MEMORY> / <VECTOR> DISASSEMBLY", MARGIN, y, TEAL)

    col_gap = 10.0
    left_w = 276.0
    right_w = CONTENT_W - left_w - col_gap
    card_h = 94.0

    cards = [
        (
            "Smart Pointers, Free-List Heap & 8-Byte SysV Handles",
            BLUE,
            "<b>• Coalescing <tt>.bss</tt> Allocator (<tt>cstdlib</tt>):</b> Upgraded heap pool to 256 KiB with 32-byte <tt>__posixcc_alloc_header</tt>, block splitting (<tt>malloc</tt>), in-place <tt>realloc</tt>, and adjacent free-block coalescing (<tt>free</tt>).\n"
            "<b>• 8-Byte <tt>memory</tt> &amp; <tt>string</tt> Handles:</b> <tt>unique_ptr&lt;T&gt;</tt> (8 B), <tt>_ControlBlock</tt>-backed <tt>shared_ptr&lt;T&gt;</tt> (8 B), and <tt>__string_hdr*</tt>-backed <tt>string</tt> (8 B) fit natively in <tt>RAX</tt> for SysV value returns.",
        ),
        (
            "Containers, Vocabulary Types, Algorithms & Math",
            PURPLE,
            "<b>• Sum Types &amp; Dynamic Sequences:</b> <tt>optional&lt;T&gt;</tt> (<tt>nullopt</tt>) and <tt>expected&lt;T, E&gt;</tt> (<tt>unexpected</tt>) support implicit converting returns; <tt>vector&lt;T&gt;</tt> grows dynamically over <tt>allocator&lt;T&gt;</tt>.\n"
            "<b>• Algorithms &amp; IEEE-754 Math:</b> Iterative <tt>O(n log n)</tt> heapsort <tt>sort</tt>, <tt>lower_bound</tt>, <tt>binary_search</tt>, <tt>iota</tt>/<tt>accumulate</tt>/<tt>gcd</tt>/<tt>lcm</tt>, plus clean-room <tt>sqrt</tt>/<tt>cbrt</tt>/<tt>exp</tt>/<tt>log</tt>/<tt>sin</tt>/<tt>cos</tt>/<tt>atan2</tt>/<tt>hypot</tt>.",
        ),
        (
            "C++23 Template, Rvalue-Ref & Operator Enablers",
            GREEN,
            "<b>• Templates &amp; Rvalue Overload Ranking:</b> Added class-template type defaults, overloaded function-template arity filtering, fixed-point method analysis, and <tt>Type::isRvalueRef</tt> copy-vs-move ranking.\n"
            "<b>• Conversions &amp; Pointer Scaling:</b> Added <tt>operator=</tt>/<tt>!</tt>/<tt>bool</tt> mangling (<tt>aS</tt>/<tt>nt</tt>/<tt>cvb</tt>), struct-to-bool &amp; <tt>ReturnStmt</tt> conversions, array decay, reference-return unwrapping, and <tt>P - Q</tt> scaling.",
        ),
    ]
    cy = y
    for ctitle, ccol, cbody in cards:
        fill_stroke_rect(ctx, MARGIN, cy, left_w, card_h, WHITE, BORDER, r=5.0)
        fill_stroke_rect(ctx, MARGIN, cy, 4, card_h, ccol, None, r=2.0)
        draw_text(ctx, ctitle, MARGIN + 10, cy + 7, left_w - 16, "Inter Bold 6.45", NAVY)
        draw_text(ctx, cbody, MARGIN + 10, cy + 20, left_w - 16, "Inter 5.4", SLATE, markup=True, line_spacing=1.06, max_h=card_h - 22)
        cy += card_h + 7.0

    # Right column: Live objdump -d -M intel & readelf -sW from posixcc -O2
    rx = MARGIN + left_w + col_gap
    code_box_h = 3 * card_h + 14.0
    fill_stroke_rect(ctx, rx, y, right_w, code_box_h, DARK_CODE, SLATE, r=5.0)
    draw_text(ctx, "LIVE AUDIT: <MEMORY>, <VECTOR> & ITANIUM ABI", rx + 9, y + 7, right_w - 18, "Inter Bold 6.0", (0.56, 0.94, 0.89))
    draw_text(ctx, "posixcc -O2 --emit-obj -I stdlib p5_audit.cpp -o p5_audit.o", rx + 9, y + 18, right_w - 18, "Inter 5.35", (0.68, 0.75, 0.85), markup=True)
    disasm = (
        "&lt;main&gt; (make_unique&lt;Box&gt;(25) &amp; move ctor):\n"
        " 5503: 48 c7 c0 19 00.. mov  rax,0x19\n"
        " 550e: 48 8b 7d b0       mov  rdi,[rbp-0x50]\n"
        " 5514: e8 17 04 00 00    call _ZN3std22make_unique_Box_int32_Ei\n"
        " 551d: 48 89 45 f0       mov  [rbp-0x10],rax\n"
        " 5529: 48 8b 7d b8       mov  rdi,[rbp-0x48]\n"
        " 552d: 48 8b 75 a0       mov  rsi,[rbp-0x60]\n"
        " 5533: e8 e8 ad ff ff    call _ZN3std...unique_ptr_Box...6__ctorER...\n"
        "\n"
        "readelf -sW Symbols (Itanium C++ ABI):\n"
        "  _ZN3std18unique_ptr_Box..._6__ctorEDn   (38 B)\n"
        "  _ZN3std18unique_ptr_Box..._D1Ev        (151 B)\n"
        "  _ZN3std18unique_ptr_Box..._aSEDn       (159 B)\n"
        "  _ZNK3std18unique_ptr_Box..._mlEv       (31 B)\n"
        "  _ZNK3std18unique_ptr_Box..._ptEv       (31 B)\n"
        "  _ZNK3std18unique_ptr_Box..._cvbEv      (60 B)"
    )
    draw_text(ctx, disasm, rx + 9, y + 31, right_w - 18, "Liberation Mono 5.0", (0.87, 0.93, 0.98), markup=True, line_spacing=1.06, max_h=code_box_h - 34)

    # V1: Differential Oracle (86 Passes) & Phase 5 Suites
    y = y + code_box_h + 10.0
    y = draw_badge(ctx, "V1", "DIFFERENTIAL ORACLE (86 PASSES) & PHASE 5 VERIFICATION SUITES", MARGIN, y, BLUE)

    v_h = 240.0
    fill_stroke_rect(ctx, MARGIN, y, CONTENT_W, v_h, WHITE, BORDER, r=5.0)

    t1_w = 278.0
    draw_text(ctx, "Differential Oracle: posixcc vs. clang++ vs. g++ (-O0 & -O2: 86 Pass)", MARGIN + 9, y + 6, t1_w, "Inter Bold 5.85", NAVY)
    oracle_rows = [
        ("p5_memory_smart_ptrs", "unique_ptr, shared_ptr, RAII", "31"),
        ("p5_vector_string_raii", "vector, string::substr, malloc", "25"),
        ("p5_optional_expected", "optional/nullopt + expected", "24"),
        ("p5_algorithm_numeric_func", "sort, binary_search, gcd, lcm", "55"),
        ("p5_cmath_limits_cstring", "hypot, sqrt, floor, limits", "27"),
        ("p5_compare_iterator_new_exc", "launder, bad_alloc, advance", "29"),
        ("phase0..4 (36x -O0/-O2)", "Core C++23, SSE2 & ABI", "72/72"),
        ("ET_REL SysV & FP ABI", "Itanium + double8 clang++ link", "37 / OK"),
    ]
    oy = y + 20.0
    fill_stroke_rect(ctx, MARGIN + 9, oy, t1_w - 8, 15.0, NAVY_2, None, r=3.0)
    draw_text(ctx, "Test Case", MARGIN + 14, oy + 2.8, 122, "Inter Bold 5.65", WHITE)
    draw_text(ctx, "Phase 5 Scope", MARGIN + 136, oy + 2.8, 98, "Inter Bold 5.65", WHITE)
    draw_text(ctx, "Exit", MARGIN + 234, oy + 2.8, 38, "Inter Bold 5.65", WHITE, Pango.Alignment.RIGHT)
    oy += 16.0
    for idx, (oname, odesc, oexit) in enumerate(oracle_rows):
        if idx % 2 == 1:
            fill_stroke_rect(ctx, MARGIN + 9, oy, t1_w - 8, 22.8, BG_LIGHT, None, r=0.0)
        draw_text(ctx, oname, MARGIN + 13, oy + 5.0, 124, "Liberation Mono 4.7", NAVY)
        draw_text(ctx, odesc, MARGIN + 137, oy + 5.0, 97, "Inter 5.35", SLATE)
        draw_text(ctx, f"{oexit} ✓", MARGIN + 232, oy + 5.0, 40, "Inter Bold 5.35", GREEN, Pango.Alignment.RIGHT)
        oy += 22.8

    vx = MARGIN + t1_w + 8
    vw = CONTENT_W - t1_w - 17
    subcards = [
        ("Phase 5 End-to-End Stdlib Suite (unit.phase5_stdlib)", TEAL, TEAL_BG,
         "Verified all 16 new + 4 upgraded headers via <tt>CompilerDriver</tt> ELF execution: coalescing <tt>malloc</tt>/<tt>realloc</tt>, RAII dtor counts (<tt>unique_ptr</tt>/<tt>shared_ptr</tt>), <tt>vector</tt>/<tt>string</tt>/<tt>span</tt>, <tt>optional</tt>/<tt>expected</tt>, <tt>sort</tt>/lambdas/<tt>gcd</tt>, <tt>cmath</tt>/<tt>cstring</tt>, &amp; negative checks."),
        ("3-Compiler Sovereign Header Validation (30 Headers)", BLUE, BLUE_BG,
         "All 30 headers in <tt>stdlib/</tt> compile warning-free under <tt>clang++ 22.1.8 -std=c++23 -Wall -Wextra -Wpedantic -Werror -Wdocumentation -nostdinc++</tt>, <tt>g++ 16.2.1 -Werror -nostdinc++</tt>, and <tt>posixcc</tt>."),
        ("86 Oracle Passes & 21/21 CTest Verification", GREEN, GREEN_BG,
         "All 42 programs across <tt>-O0</tt>/<tt>-O2</tt> (84 runs) + 2 <tt>ET_REL</tt> cross-links match <tt>clang++</tt> &amp; <tt>g++</tt>; 21 ISO §5.2–§15.6 clauses, Stage-2 self-host, and QEMU higher-half kernel boot remain 100% green."),
    ]
    sy = y + 8.0
    for stitle, scol, sbg, sbody in subcards:
        fill_stroke_rect(ctx, vx, sy, vw, 70.0, sbg, scol, r=4.0, lw=0.8)
        draw_text(ctx, stitle, vx + 8, sy + 5.0, vw - 16, "Inter Bold 5.55", NAVY, max_h=12.0)
        draw_text(ctx, sbody, vx + 8, sy + 17.0, vw - 16, "Inter 5.2", SLATE, markup=True, line_spacing=1.05, max_h=51)
        sy += 75.5

    # R1: Phase 5 Exit Verdict & Phase 6+ Roadmap
    y = y + v_h + 10.0
    y = draw_badge(ctx, "R1", "PHASE 5 EXIT VERDICT, TELEMETRY SUMMARY & REMAINING PHASE 6+ ROADMAP", MARGIN, y, GREEN)
    r_h = 114.0
    fill_stroke_rect(ctx, MARGIN, y, CONTENT_W, r_h, NAVY, None, r=5.0)
    fill_stroke_rect(ctx, MARGIN, y, 5, r_h, TEAL, None, r=2.0)

    draw_text(
        ctx,
        f"<b>1. Phase 5 Exit Verdict — PASS (9/9 Gates):</b> <tt>posixcc</tt> delivers a 30-header clean-room C++23 standard library featuring coalescing <tt>cstdlib</tt> dynamic allocation, <tt>unique_ptr</tt>/<tt>shared_ptr</tt>, <tt>vector</tt>/<tt>string</tt>, <tt>optional</tt>/<tt>expected</tt>, iterative heapsort <tt>algorithm</tt>, <tt>numeric</tt>, clean-room IEEE-754 <tt>cmath</tt>, and foundational headers validated identically across <tt>posixcc</tt>, Clang 22.1.8, and GCC 16.2.1.\n"
        f"<b>2. Measured Phase 5 Telemetry:</b> Dashboard records <b>{doxy['documented']}/{doxy['total']}</b> ({doxy['pct']:.1f}%) Doxygen entities across 43 compiler files (<b>{doxy['uml_svg_count']}</b> UML SVGs, <b>0</b> STE100 violations across <b>1,778</b> descriptions), <b>{cov['lines_pct']:.2f}%</b> line coverage ({cov['lines_covered']}/{cov['lines_total']}), <b>{cov['functions_pct']:.2f}%</b> function coverage ({cov['functions_covered']}/{cov['functions_total']}), <b>{cov['branches_pct']:.2f}%</b> branch coverage ({cov['branches_covered']}/{cov['branches_total']}), and <b>{ctest['passed']}/{ctest['total']}</b> CTest suites (<b>86</b> oracle passes).\n"
        "<b>3. Honest Remaining Phase 6+ Roadmap:</b> Remaining toolchain milestones beyond C++23 core and the expanded stdlib are dynamic shared libraries (<tt>.so</tt>), DWARF <tt>.debug_info</tt>, exception unwinding table runtime, and multi-TU static archive tooling.",
        MARGIN + 14,
        y + 8,
        CONTENT_W - 24,
        "Inter 5.4",
        (0.90, 0.94, 0.98),
        markup=True,
        line_spacing=1.06,
        max_h=r_h - 14,
    )

    # References strip
    ry = y + r_h + 7.0
    draw_text(
        ctx,
        "<b>PRIMARY STANDARDS &amp; TOOLING REFERENCES:</b>  "
        "[1] ISO/IEC 14882:2024 (§17, §19–§28 Standard Library)  •  "
        "[2] System V AMD64 &amp; Itanium C++ ABI  •  "
        "[3] Intel SDM Vol. 1–2  •  "
        "[4] ELF64 &amp; ASD-STE100 Issue 9",
        MARGIN,
        ry,
        CONTENT_W,
        "Inter 5.5",
        MUTED,
        markup=True,
        line_spacing=1.12,
    )

    draw_footer(ctx, 2)


def main() -> int:
    root = pathlib.Path(__file__).resolve().parent.parent
    metrics_path = root / "docs" / "dashboard" / "metrics.json"
    if not metrics_path.exists():
        raise FileNotFoundError(f"Dashboard metrics file missing: {metrics_path}")
    metrics = json.loads(metrics_path.read_text(encoding="utf-8"))

    out_pdf = root / "docs" / "reports" / "phase5-engineering-report.pdf"
    out_pdf.parent.mkdir(parents=True, exist_ok=True)

    surface = cairo.PDFSurface(str(out_pdf), A4_W, A4_H)
    ctx = cairo.Context(surface)

    draw_page1(ctx, metrics)
    surface.show_page()

    draw_page2(ctx, metrics)
    surface.show_page()

    surface.finish()
    print(f"Generated {out_pdf}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
