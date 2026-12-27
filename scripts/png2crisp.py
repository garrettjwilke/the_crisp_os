#!/usr/bin/env python3
"""
png2crisp.py — Indexed 3-color PNG to C / m68k ASM asset compiler for the crisp OS.

Palette convention (indexed mode 'P'):
  index 0 = transparent / blank (mask=0, ink=0)
  index 1 = white               (mask=1, ink=0)
  index 2 = black               (mask=1, ink=1)

Subcommands:
  cursors  --src-dir assets/cursors  --out-dir build/gen [--format c|asm]
  patterns --src-dir assets/patterns --out-dir build/gen [--format c|asm]
  icons    --src-dir assets/icons    --out-dir build/gen [--format c|asm]
  single   <file.png> --kind cursor|icon|pattern --name <sym> [--format c|asm] --out <path>
"""
import argparse
import json
import os
import re
import sys
from PIL import Image


def die(msg: str) -> None:
    print(f"png2crisp: error: {msg}", file=sys.stderr)
    sys.exit(1)


def sanitize_ident(name: str) -> str:
    s = re.sub(r"[^A-Za-z0-9_]", "_", name)
    if not s or s[0].isdigit():
        s = "_" + s
    return s


def load_indexed_png(path: str, allowed_sizes=None) -> tuple[int, int, list[list[int]]]:
    if not os.path.isfile(path):
        die(f"file not found: {path}")
    img = Image.open(path)
    if img.mode != "P":
        die(
            f"{path}: must be indexed palette PNG (mode 'P'), got mode '{img.mode}'. "
            "Save as indexed color with palette: 0=transparent, 1=white, 2=black."
        )
    w, h = img.size
    if allowed_sizes is not None and (w, h) not in allowed_sizes:
        die(f"{path}: invalid size {w}x{h} (expected one of {sorted(allowed_sizes)})")
    pix = img.load()
    rows = []
    for y in range(h):
        row = []
        for x in range(w):
            v = pix[x, y]
            if v not in (0, 1, 2):
                die(
                    f"{path}: pixel ({x},{y}) has palette index {v}; "
                    "only 0 (transparent), 1 (white), 2 (black) are allowed."
                )
            row.append(v)
        rows.append(row)
    return w, h, rows


def pack_cursor_16(rows: list[list[int]]) -> tuple[list[int], list[int]]:
    ink = []
    mask = []
    for y in range(16):
        iv = 0
        mv = 0
        for x in range(16):
            v = rows[y][x]
            bit = 1 << (15 - x)
            if v == 2:
                iv |= bit
                mv |= bit
            elif v == 1:
                mv |= bit
        ink.append(iv)
        mask.append(mv)
    return ink, mask


def pack_icon_bytes(w: int, h: int, rows: list[list[int]]) -> tuple[int, list[int], list[int]]:
    if w % 8 != 0:
        die(f"icon width {w} must be a multiple of 8")
    stride = w // 8
    bits = []
    mask = []
    for y in range(h):
        for bx in range(stride):
            bv = 0
            mv = 0
            for bit in range(8):
                v = rows[y][bx * 8 + bit]
                shift = 7 - bit
                if v == 2:
                    bv |= 1 << shift
                    mv |= 1 << shift
                elif v == 1:
                    mv |= 1 << shift
            bits.append(bv)
            mask.append(mv)
    return stride, bits, mask


def pack_pattern_rows32(w: int, h: int, rows: list[list[int]]) -> list[int]:
    if w not in (8, 16, 32) or h not in (8, 16, 32):
        die(f"pattern size {w}x{h} unsupported; width and height must be 8, 16, or 32")
    out = []
    for y in range(h):
        val = 0
        for x in range(w):
            if rows[y][x] == 2:
                val |= 1 << (w - 1 - x)
        if w == 8:
            val = (val << 24) | (val << 16) | (val << 8) | val
        elif w == 16:
            val = (val << 16) | val
        out.append(val & 0xFFFFFFFF)
    return out


def downsample_32_to_16(path: str) -> list[list[int]]:
    img = Image.open(path)
    small = img.resize((16, 16), resample=Image.Resampling.NEAREST)
    pix = small.load()
    rows = []
    for y in range(16):
        row = []
        for x in range(16):
            v = pix[x, y]
            row.append(v if v in (0, 1, 2) else 0)
        rows.append(row)
    return rows


def fmt_hex_list(vals: list[int], width: int, per_line: int = 8) -> str:
    lines = []
    for i in range(0, len(vals), per_line):
        chunk = ", ".join(f"0x{v:0{width}X}" for v in vals[i : i + per_line])
        lines.append("    " + chunk)
    return ",\n".join(lines)


def fmt_asm_list(directive: str, vals: list[int], width: int, per_line: int = 8) -> str:
    lines = []
    for i in range(0, len(vals), per_line):
        chunk = ", ".join(f"0x{v:0{width}X}" for v in vals[i : i + per_line])
        lines.append(f"    {directive} {chunk}")
    return "\n".join(lines)


def write_if_changed(path: str, content: str) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.isfile(path):
        with open(path, "r", encoding="utf-8") as f:
            if f.read() == content:
                return
    with open(path, "w", encoding="utf-8") as f:
        f.write(content)


def cmd_cursors(args) -> None:
    manifest_path = os.path.join(args.src_dir, "manifest.json")
    with open(manifest_path, "r", encoding="utf-8") as f:
        manifest = json.load(f)

    entries = []
    for item in manifest:
        png_path = os.path.join(args.src_dir, item["file"])
        _, _, rows = load_indexed_png(png_path, allowed_sizes={(16, 16)})
        ink, mask = pack_cursor_16(rows)
        entries.append((item["name"], int(item["hotx"]), int(item["hoty"]), ink, mask))

    hdr = [
        "/* Auto-generated by scripts/png2crisp.py — DO NOT EDIT */",
        "#ifndef THE_CRISP_GEN_CURSORS_H",
        "#define THE_CRISP_GEN_CURSORS_H",
        "#include <stdint.h>",
        "",
        f"#define CRISP_PNG_CURSOR_COUNT {len(entries)}",
        "",
        "typedef struct {",
        "    uint16_t ink[16];",
        "    uint16_t mask[16];",
        "    int16_t  hotx;",
        "    int16_t  hoty;",
        "} crisp_cursor_def_t;",
        "",
        "extern const crisp_cursor_def_t g_png_cursors[CRISP_PNG_CURSOR_COUNT];",
        "",
        "#endif /* THE_CRISP_GEN_CURSORS_H */",
        "",
    ]
    write_if_changed(os.path.join(args.out_dir, "gen_cursors.h"), "\n".join(hdr))

    if args.format == "asm":
        asm = [
            "/* Auto-generated by scripts/png2crisp.py — DO NOT EDIT */",
            "    .section .rodata",
            "    .balign 4",
            "    .globl g_png_cursors",
            "g_png_cursors:",
        ]
        for name, hx, hy, ink, mask in entries:
            asm.append(f"    /* {name} (hot {hx},{hy}) */")
            asm.append(fmt_asm_list(".dc.w", ink, 4, 8))
            asm.append(fmt_asm_list(".dc.w", mask, 4, 8))
            asm.append(f"    .dc.w {hx}, {hy}")
        asm.append("")
        write_if_changed(os.path.join(args.out_dir, "gen_cursors.S"), "\n".join(asm))
    else:
        src = [
            "/* Auto-generated by scripts/png2crisp.py — DO NOT EDIT */",
            '#include "gen_cursors.h"',
            "",
            "const crisp_cursor_def_t g_png_cursors[CRISP_PNG_CURSOR_COUNT] = {",
        ]
        for name, hx, hy, ink, mask in entries:
            src.append(f"    /* {name} */")
            src.append("    {")
            src.append("        {")
            src.append(fmt_hex_list(ink, 4, 8))
            src.append("        },")
            src.append("        {")
            src.append(fmt_hex_list(mask, 4, 8))
            src.append("        },")
            src.append(f"        {hx}, {hy}")
            src.append("    },")
        src.append("};")
        src.append("")
        write_if_changed(os.path.join(args.out_dir, "gen_cursors.c"), "\n".join(src))


def cmd_patterns(args) -> None:
    manifest_path = os.path.join(args.src_dir, "manifest.json")
    with open(manifest_path, "r", encoding="utf-8") as f:
        manifest = json.load(f)

    allowed = {(w, h) for w in (8, 16, 32) for h in (8, 16, 32)}
    pats = []
    # Index 0 = WHITE, Index 1 = BLACK (built-in solid fast paths)
    pats.append(("white", 8, 8, [0x00000000] * 8))
    pats.append(("black", 8, 8, [0xFFFFFFFF] * 8))

    for item in manifest:
        png_path = os.path.join(args.src_dir, item["file"])
        w, h, rows = load_indexed_png(png_path, allowed_sizes=allowed)
        rows32 = pack_pattern_rows32(w, h, rows)
        pats.append((sanitize_ident(item["name"]), w, h, rows32))

    hdr = [
        "/* Auto-generated by scripts/png2crisp.py — DO NOT EDIT */",
        "#ifndef THE_CRISP_GEN_PATTERNS_H",
        "#define THE_CRISP_GEN_PATTERNS_H",
        '#include "crisp_api.h"',
        "",
        f"#define CRISP_PNG_PAT_COUNT {len(pats)}",
        "",
        "extern const gfx_pattern_t g_builtin_pats[CRISP_PNG_PAT_COUNT];",
        "extern const char *const g_builtin_pat_names[CRISP_PNG_PAT_COUNT];",
        "",
        "#endif /* THE_CRISP_GEN_PATTERNS_H */",
        "",
    ]
    write_if_changed(os.path.join(args.out_dir, "gen_patterns.h"), "\n".join(hdr))

    if args.format == "asm":
        asm = [
            "/* Auto-generated by scripts/png2crisp.py — DO NOT EDIT */",
            "    .section .rodata",
            "    .balign 4",
        ]
        for name, w, h, rows32 in pats:
            asm.append(f"g_pat_rows_{name}:")
            asm.append(fmt_asm_list(".dc.l", rows32, 8, 4))
        asm.append("    .balign 4")
        asm.append("    .globl g_builtin_pats")
        asm.append("g_builtin_pats:")
        for name, w, h, _ in pats:
            asm.append(f"    .dc.b {w}, {h}")
            asm.append("    .dc.w 0")
            asm.append(f"    .dc.l g_pat_rows_{name}")
        asm.append("")
        write_if_changed(os.path.join(args.out_dir, "gen_patterns.S"), "\n".join(asm))
    else:
        src = [
            "/* Auto-generated by scripts/png2crisp.py — DO NOT EDIT */",
            '#include "gen_patterns.h"',
            "",
        ]
        for name, w, h, rows32 in pats:
            src.append(f"static const uint32_t g_pat_rows_{name}[{h}] = {{")
            src.append(fmt_hex_list(rows32, 8, 4))
            src.append("};")
            src.append("")
        src.append("const gfx_pattern_t g_builtin_pats[CRISP_PNG_PAT_COUNT] = {")
        for name, w, h, _ in pats:
            src.append(f"    {{ {w}, {h}, 0, g_pat_rows_{name} }},")
        src.append("};")
        src.append("")
        src.append("const char *const g_builtin_pat_names[CRISP_PNG_PAT_COUNT] = {")
        for name, _, _, _ in pats:
            src.append(f'    "{name}",')
        src.append("};")
        src.append("")
        write_if_changed(os.path.join(args.out_dir, "gen_patterns.c"), "\n".join(src))


def cmd_icons(args) -> None:
    files = sorted(os.listdir(args.src_dir))
    names = []
    compact = []
    for f in files:
        if f.endswith("_32.png"):
            names.append(f[:-7])
    for f in files:
        if f.endswith("_16.png"):
            raw_name = f[:-7]
            p8 = os.path.join(args.src_dir, f"{raw_name}_8.png")
            p32 = os.path.join(args.src_dir, f"{raw_name}_32.png")
            if raw_name not in names and os.path.isfile(p8) and not os.path.isfile(p32):
                compact.append(raw_name)

    if not names and not compact:
        die(f"no *_32.png or *_16.png+*_8.png files found in {args.src_dir}")

    icons = []
    for raw_name in names:
        ident = sanitize_ident(raw_name)
        p32 = os.path.join(args.src_dir, f"{raw_name}_32.png")
        p16 = os.path.join(args.src_dir, f"{raw_name}_16.png")
        w32, h32, rows32 = load_indexed_png(p32, allowed_sizes={(32, 32)})
        s32, b32, m32 = pack_icon_bytes(w32, h32, rows32)
        if os.path.isfile(p16):
            w16, h16, rows16 = load_indexed_png(p16, allowed_sizes={(16, 16)})
        else:
            print(f"png2crisp: note: {raw_name}_16.png missing; auto-downsampling from 32x32", file=sys.stderr)
            w16, h16 = 16, 16
            rows16 = downsample_32_to_16(p32)
        s16, b16, m16 = pack_icon_bytes(w16, h16, rows16)
        icons.append((raw_name, ident, "16", (w16, h16, s16, b16, m16),
                      "32", (w32, h32, s32, b32, m32)))
    for raw_name in compact:
        ident = sanitize_ident(raw_name)
        p16 = os.path.join(args.src_dir, f"{raw_name}_16.png")
        p8 = os.path.join(args.src_dir, f"{raw_name}_8.png")
        w16, h16, rows16 = load_indexed_png(p16, allowed_sizes={(16, 16)})
        w8, h8, rows8 = load_indexed_png(p8, allowed_sizes={(8, 8)})
        s16, b16, m16 = pack_icon_bytes(w16, h16, rows16)
        s8, b8, m8 = pack_icon_bytes(w8, h8, rows8)
        icons.append((raw_name, ident, "8", (w8, h8, s8, b8, m8),
                      "16", (w16, h16, s16, b16, m16)))

    hdr = [
        "/* Auto-generated by scripts/png2crisp.py — DO NOT EDIT */",
        "#ifndef THE_CRISP_GEN_ICONS_H",
        "#define THE_CRISP_GEN_ICONS_H",
        '#include "crisp_api.h"',
        "",
        f"#define CRISP_ICON_COUNT {len(icons)}",
        "",
    ]
    for _, ident, small_sz, _, large_sz, _ in icons:
        hdr.append(f"extern const gfx_icon_t g_icon_{ident}_{large_sz};")
        hdr.append(f"extern const gfx_icon_t g_icon_{ident}_{small_sz};")
        hdr.append(f"extern const gfx_icon_set_t g_icon_{ident};")
    hdr.extend([
        "",
        "extern const gfx_icon_set_t *const g_all_icons[CRISP_ICON_COUNT];",
        "extern const char *const g_all_icon_names[CRISP_ICON_COUNT];",
        "",
        "#endif /* THE_CRISP_GEN_ICONS_H */",
        "",
    ])
    write_if_changed(os.path.join(args.out_dir, "gen_icons.h"), "\n".join(hdr))

    if args.format == "asm":
        asm = [
            "/* Auto-generated by scripts/png2crisp.py — DO NOT EDIT */",
            "    .section .rodata",
            "    .balign 4",
        ]
        for _, ident, small_sz, dsmall, large_sz, dlarge in icons:
            for sz, (w, h, st, bits, mask) in ((large_sz, dlarge), (small_sz, dsmall)):
                asm.append(f"g_icon_{ident}_{sz}_bits:")
                asm.append(fmt_asm_list(".dc.b", bits, 2, 16))
                asm.append(f"g_icon_{ident}_{sz}_mask:")
                asm.append(fmt_asm_list(".dc.b", mask, 2, 16))
                asm.append("    .balign 4")
                asm.append(f"    .globl g_icon_{ident}_{sz}")
                asm.append(f"g_icon_{ident}_{sz}:")
                asm.append(f"    .dc.w {w}, {h}, {st}, 0")
                asm.append(f"    .dc.l g_icon_{ident}_{sz}_bits, g_icon_{ident}_{sz}_mask")
            asm.append(f"    .globl g_icon_{ident}")
            asm.append(f"g_icon_{ident}:")
            asm.append(f"    .dc.l g_icon_{ident}_{small_sz}, g_icon_{ident}_{large_sz}")
        asm.append("")
        write_if_changed(os.path.join(args.out_dir, "gen_icons.S"), "\n".join(asm))
    else:
        src = [
            "/* Auto-generated by scripts/png2crisp.py — DO NOT EDIT */",
            '#include "gen_icons.h"',
            "",
        ]
        for _, ident, small_sz, dsmall, large_sz, dlarge in icons:
            for sz, (w, h, st, bits, mask) in ((large_sz, dlarge), (small_sz, dsmall)):
                src.append(f"static const uint8_t g_icon_{ident}_{sz}_bits[{len(bits)}] = {{")
                src.append(fmt_hex_list(bits, 2, 16))
                src.append("};")
                src.append(f"static const uint8_t g_icon_{ident}_{sz}_mask[{len(mask)}] = {{")
                src.append(fmt_hex_list(mask, 2, 16))
                src.append("};")
                src.append(
                    f"const gfx_icon_t g_icon_{ident}_{sz} = "
                    f"{{ {w}, {h}, {st}, 0, g_icon_{ident}_{sz}_bits, g_icon_{ident}_{sz}_mask }};"
                )
            src.append(
                f"const gfx_icon_set_t g_icon_{ident} = "
                f"{{ &g_icon_{ident}_{small_sz}, &g_icon_{ident}_{large_sz} }};"
            )
            src.append("")
        src.append("const gfx_icon_set_t *const g_all_icons[CRISP_ICON_COUNT] = {")
        for _, ident, _, _, _, _ in icons:
            src.append(f"    &g_icon_{ident},")
        src.append("};")
        src.append("")
        src.append("const char *const g_all_icon_names[CRISP_ICON_COUNT] = {")
        for raw_name, _, _, _, _, _ in icons:
            src.append(f'    "{raw_name}",')
        src.append("};")
        src.append("")
        write_if_changed(os.path.join(args.out_dir, "gen_icons.c"), "\n".join(src))


def cmd_single(args) -> None:
    sym = sanitize_ident(args.name)
    if args.kind == "cursor":
        _, _, rows = load_indexed_png(args.input, allowed_sizes={(16, 16)})
        ink, mask = pack_cursor_16(rows)
        if args.format == "asm":
            out = "\n".join([
                f"/* {args.input} -> cursor {sym} */",
                "    .section .rodata",
                "    .balign 4",
                f"    .globl {sym}_ink",
                f"{sym}_ink:",
                fmt_asm_list(".dc.w", ink, 4, 8),
                f"    .globl {sym}_mask",
                f"{sym}_mask:",
                fmt_asm_list(".dc.w", mask, 4, 8),
                "",
            ])
        else:
            out = "\n".join([
                f"/* {args.input} -> cursor {sym} */",
                "#include <stdint.h>",
                f"const uint16_t {sym}_ink[16] = {{",
                fmt_hex_list(ink, 4, 8),
                "};",
                f"const uint16_t {sym}_mask[16] = {{",
                fmt_hex_list(mask, 4, 8),
                "};",
                "",
            ])
    elif args.kind == "pattern":
        allowed = {(w, h) for w in (8, 16, 32) for h in (8, 16, 32)}
        w, h, rows = load_indexed_png(args.input, allowed_sizes=allowed)
        rows32 = pack_pattern_rows32(w, h, rows)
        if args.format == "asm":
            out = "\n".join([
                f"/* {args.input} -> {w}x{h} pattern {sym} */",
                "    .section .rodata",
                "    .balign 4",
                f"{sym}_rows:",
                fmt_asm_list(".dc.l", rows32, 8, 4),
                f"    .globl {sym}",
                f"{sym}:",
                f"    .dc.b {w}, {h}",
                "    .dc.w 0",
                f"    .dc.l {sym}_rows",
                "",
            ])
        else:
            out = "\n".join([
                f"/* {args.input} -> {w}x{h} pattern {sym} */",
                '#include "crisp_api.h"',
                f"static const uint32_t {sym}_rows[{h}] = {{",
                fmt_hex_list(rows32, 8, 4),
                "};",
                f"const gfx_pattern_t {sym} = {{ {w}, {h}, 0, {sym}_rows }};",
                "",
            ])
    else:  # icon
        w, h, rows = load_indexed_png(args.input)
        st, bits, mask = pack_icon_bytes(w, h, rows)
        if args.format == "asm":
            out = "\n".join([
                f"/* {args.input} -> {w}x{h} icon {sym} */",
                "    .section .rodata",
                "    .balign 4",
                f"{sym}_bits:",
                fmt_asm_list(".dc.b", bits, 2, 16),
                f"{sym}_mask:",
                fmt_asm_list(".dc.b", mask, 2, 16),
                "    .balign 4",
                f"    .globl {sym}",
                f"{sym}:",
                f"    .dc.w {w}, {h}, {st}, 0",
                f"    .dc.l {sym}_bits, {sym}_mask",
                "",
            ])
        else:
            out = "\n".join([
                f"/* {args.input} -> {w}x{h} icon {sym} */",
                '#include "crisp_api.h"',
                f"static const uint8_t {sym}_bits[{len(bits)}] = {{",
                fmt_hex_list(bits, 2, 16),
                "};",
                f"static const uint8_t {sym}_mask[{len(mask)}] = {{",
                fmt_hex_list(mask, 2, 16),
                "};",
                f"const gfx_icon_t {sym} = {{ {w}, {h}, {st}, 0, {sym}_bits, {sym}_mask }};",
                "",
            ])
    write_if_changed(args.out, out)


def main() -> None:
    p = argparse.ArgumentParser(description="Indexed 3-color PNG to C/ASM compiler for the crisp OS")
    sub = p.add_subparsers(dest="cmd", required=True)

    for name, fn in (("cursors", cmd_cursors), ("patterns", cmd_patterns), ("icons", cmd_icons)):
        sp = sub.add_parser(name)
        sp.add_argument("--src-dir", required=True)
        sp.add_argument("--out-dir", required=True)
        sp.add_argument("--format", choices=("c", "asm"), default="c")
        sp.set_defaults(func=fn)

    sp = sub.add_parser("single")
    sp.add_argument("input")
    sp.add_argument("--kind", choices=("cursor", "icon", "pattern"), required=True)
    sp.add_argument("--name", required=True)
    sp.add_argument("--format", choices=("c", "asm"), default="c")
    sp.add_argument("--out", required=True)
    sp.set_defaults(func=cmd_single)

    args = p.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
