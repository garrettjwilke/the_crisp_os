#!/usr/bin/env python3
"""Compile BDF and Unifont/Unscii HEX bitmap fonts into compact big-endian .cfnt files.

Binary layout (big-endian, zero byte-swapping on 68000):
  struct cfnt_header {
      char     magic[4];      /* "CFNT" */
      uint16_t version;       /* 1 */
      uint16_t flags;         /* bit 0: mono, bit 1: serif, bit 2: bold, bit 3: italic */
      uint8_t  first_char;    /* 32 */
      uint8_t  glyph_count;   /* 95 (0x20..0x7E) */
      uint8_t  height;        /* cell height in px (<= 32) */
      uint8_t  ascent;        /* baseline from top in px */
      uint8_t  descent;       /* below baseline in px */
      uint8_t  leading;       /* extra line spacing in px */
      uint8_t  max_width;     /* max glyph width/advance in px (<= 24) */
      uint8_t  row_bytes;     /* 1 (<=8px), 2 (<=16px), 3 (<=24px) */
      char     name[16];      /* NUL-terminated display name */
  }; /* 32 bytes */
  uint8_t advance[glyph_count];
  uint8_t bitmap[glyph_count * height * row_bytes];
"""
from __future__ import annotations

import argparse
import os
import struct
import sys
from pathlib import Path

CFNT_MAGIC = b"CFNT"
CFNT_VERSION = 1
CFNT_MONO = 1 << 0
CFNT_SERIF = 1 << 1
CFNT_BOLD = 1 << 2
CFNT_ITALIC = 1 << 3

FIRST_CHAR = 32
GLYPH_COUNT = 95  # 0x20..0x7E
MAX_HEIGHT = 32
MAX_WIDTH = 24

# Metadata table: filename stem -> (display_name, flags)
FONT_META: dict[str, tuple[str, int]] = {
    "tomthumb-4x6":   ("Tom Thumb 4x6",   CFNT_MONO),
    "spleen-5x8":     ("Spleen 5x8",      CFNT_MONO),
    "spleen-6x12":    ("Spleen 6x12",     CFNT_MONO),
    "spleen-8x16":    ("Spleen 8x16",     CFNT_MONO),
    "spleen-12x24":   ("Spleen 12x24",    CFNT_MONO),
    "terminus-6x12":  ("Terminus 6x12",   CFNT_MONO),
    "cozette-6x13":   ("Cozette 6x13",    CFNT_MONO),
    "unscii-8":       ("Unscii 8x8",      CFNT_MONO),
    "unscii-16":      ("Unscii 8x16",     CFNT_MONO),
    "helvetica-10":   ("Helvetica 10",    0),
    "helvetica-12":   ("Helvetica 12",    0),
    "helvetica-14":   ("Helvetica 14",    0),
    "helvetica-18":   ("Helvetica 18",    0),
    "helvetica-24":   ("Helvetica 24",    0),
    "times-10":       ("Times 10",        CFNT_SERIF),
    "times-12":       ("Times 12",        CFNT_SERIF),
    "times-14":       ("Times 14",        CFNT_SERIF),
    "times-18":       ("Times 18",        CFNT_SERIF),
    "charter-12":     ("Charter 12",      CFNT_SERIF),
    "charter-14":     ("Charter 14",      CFNT_SERIF),
    "charter-18":     ("Charter 18",      CFNT_SERIF),
}


def parse_bdf(path: Path) -> tuple[int, int, int, dict[int, dict]]:
    """Parse a BDF file and return (ascent, descent, default_w, glyphs_by_codepoint)."""
    ascent = None
    descent = None
    fbb_w, fbb_h, fbb_x, fbb_y = 8, 12, 0, -2
    glyphs: dict[int, dict] = {}

    cur = None
    in_bitmap = False
    with path.open("r", encoding="latin-1") as f:
        for raw in f:
            line = raw.strip()
            if not line:
                continue
            if cur is None:
                if line.startswith("FONTBOUNDINGBOX "):
                    parts = line.split()
                    fbb_w, fbb_h, fbb_x, fbb_y = (int(parts[1]), int(parts[2]),
                                                  int(parts[3]), int(parts[4]))
                elif line.startswith("FONT_ASCENT "):
                    ascent = int(line.split()[1])
                elif line.startswith("FONT_DESCENT "):
                    descent = int(line.split()[1])
                elif line.startswith("STARTCHAR"):
                    cur = {"enc": -1, "dwidth": fbb_w, "bbx": (0, 0, 0, 0), "rows": []}
                    in_bitmap = False
            else:
                if in_bitmap:
                    if line == "ENDCHAR":
                        enc = cur["enc"]
                        if FIRST_CHAR <= enc < FIRST_CHAR + GLYPH_COUNT:
                            glyphs[enc] = cur
                        cur = None
                        in_bitmap = False
                    else:
                        cur["rows"].append(line)
                elif line.startswith("ENCODING "):
                    cur["enc"] = int(line.split()[1])
                elif line.startswith("DWIDTH "):
                    cur["dwidth"] = int(line.split()[1])
                elif line.startswith("BBX "):
                    parts = line.split()
                    cur["bbx"] = (int(parts[1]), int(parts[2]),
                                  int(parts[3]), int(parts[4]))
                elif line == "BITMAP":
                    in_bitmap = True
                elif line == "ENDCHAR":
                    cur = None

    if ascent is None or descent is None:
        descent = max(0, -fbb_y)
        ascent = max(1, fbb_h - descent)
    return ascent, descent, fbb_w, glyphs


def compile_bdf(path: Path, display_name: str, flags: int) -> bytes:
    ascent, descent, _fbb_w, glyphs = parse_bdf(path)
    height = ascent + descent
    if height > MAX_HEIGHT:
        # Clamp evenly if an oversized font slightly exceeds 32px
        overflow = height - MAX_HEIGHT
        ascent = max(1, ascent - (overflow + 1) // 2)
        descent = MAX_HEIGHT - ascent
        height = MAX_HEIGHT

    # Determine max pixel width needed across all ASCII glyphs
    max_w = 1
    for cp in range(FIRST_CHAR, FIRST_CHAR + GLYPH_COUNT):
        g = glyphs.get(cp)
        if not g:
            continue
        bw, _bh, bx, _by = g["bbx"]
        adv = max(1, g["dwidth"])
        right = max(adv, max(0, bx) + bw)
        if right > max_w:
            max_w = right
    max_w = min(max_w, MAX_WIDTH)
    row_bytes = (max_w + 7) // 8
    assert row_bytes in (1, 2, 3), f"{path}: unsupported row_bytes={row_bytes}"

    advances = bytearray(GLYPH_COUNT)
    bitmaps = bytearray(GLYPH_COUNT * height * row_bytes)

    for idx in range(GLYPH_COUNT):
        cp = FIRST_CHAR + idx
        g = glyphs.get(cp) or glyphs.get(ord("?"))
        if not g:
            advances[idx] = min(max_w, 4)
            continue
        bw, bh, bx, by = g["bbx"]
        adv = max(1, min(MAX_WIDTH, g["dwidth"]))
        advances[idx] = adv
        top_y = ascent - bh - by
        g_base = idx * height * row_bytes

        for r, hexrow in enumerate(g["rows"][:bh]):
            dy = top_y + r
            if dy < 0 or dy >= height:
                continue
            val = int(hexrow, 16)
            nbits = len(hexrow) * 4
            for col in range(bw):
                if (val >> (nbits - 1 - col)) & 1:
                    dx = bx + col
                    if 0 <= dx < row_bytes * 8:
                        bitmaps[g_base + dy * row_bytes + (dx >> 3)] |= (0x80 >> (dx & 7))

    name_b = display_name.encode("ascii")[:15].ljust(16, b"\0")
    hdr = struct.pack(
        ">4sHHBBBBBBBB16s",
        CFNT_MAGIC,
        CFNT_VERSION,
        flags,
        FIRST_CHAR,
        GLYPH_COUNT,
        height,
        ascent,
        descent,
        1,  # leading
        max_w,
        row_bytes,
        name_b,
    )
    assert len(hdr) == 32
    return hdr + bytes(advances) + bytes(bitmaps)


def compile_hex(path: Path, display_name: str, flags: int) -> bytes:
    """Compile GNU Unifont / Unscii .hex file (8x8 or 8x16 monospace)."""
    glyphs: dict[int, bytes] = {}
    height = 8
    with path.open("r", encoding="ascii") as f:
        for raw in f:
            line = raw.strip()
            if not line or ":" not in line:
                continue
            cp_s, hex_s = line.split(":", 1)
            cp = int(cp_s, 16)
            if FIRST_CHAR <= cp < FIRST_CHAR + GLYPH_COUNT:
                b = bytes.fromhex(hex_s)
                glyphs[cp] = b
                height = len(b)

    ascent = height - 2 if height >= 12 else height - 1
    descent = height - ascent
    max_w = 8
    row_bytes = 1
    advances = bytearray([8] * GLYPH_COUNT)
    bitmaps = bytearray(GLYPH_COUNT * height)

    for idx in range(GLYPH_COUNT):
        cp = FIRST_CHAR + idx
        b = glyphs.get(cp) or glyphs.get(ord("?")) or bytes(height)
        bitmaps[idx * height:(idx + 1) * height] = b[:height].ljust(height, b"\0")

    name_b = display_name.encode("ascii")[:15].ljust(16, b"\0")
    hdr = struct.pack(
        ">4sHHBBBBBBBB16s",
        CFNT_MAGIC,
        CFNT_VERSION,
        flags | CFNT_MONO,
        FIRST_CHAR,
        GLYPH_COUNT,
        height,
        ascent,
        descent,
        1,
        max_w,
        row_bytes,
        name_b,
    )
    assert len(hdr) == 32
    return hdr + bytes(advances) + bytes(bitmaps)


def trim_bdf_ascii(path: Path) -> None:
    """Trim a BDF file in-place to keep headers + ASCII 0x20..0x7E only."""
    out_header: list[str] = []
    kept_chars: list[list[str]] = []
    cur: list[str] | None = None
    cur_enc = -1
    seen_chars = False

    with path.open("r", encoding="latin-1") as f:
        for raw in f:
            line = raw.rstrip("\r\n")
            if cur is None:
                if line.startswith("STARTCHAR"):
                    seen_chars = True
                    cur = [line]
                    cur_enc = -1
                elif line.startswith("CHARS ") or line == "ENDFONT":
                    continue
                elif not seen_chars:
                    out_header.append(line)
            else:
                cur.append(line)
                if line.startswith("ENCODING "):
                    cur_enc = int(line.split()[1])
                elif line == "ENDCHAR":
                    if FIRST_CHAR <= cur_enc < FIRST_CHAR + GLYPH_COUNT:
                        kept_chars.append(cur)
                    cur = None

    with path.open("w", encoding="latin-1", newline="\n") as f:
        for line in out_header:
            f.write(line + "\n")
        f.write(f"CHARS {len(kept_chars)}\n")
        for ch in kept_chars:
            for line in ch:
                f.write(line + "\n")
        f.write("ENDFONT\n")


def trim_hex_ascii(path: Path) -> None:
    """Trim a .hex file in-place to ASCII 0x20..0x7E."""
    kept: list[str] = []
    with path.open("r", encoding="ascii") as f:
        for raw in f:
            line = raw.strip()
            if not line or ":" not in line:
                continue
            cp = int(line.split(":", 1)[0], 16)
            if FIRST_CHAR <= cp < FIRST_CHAR + GLYPH_COUNT:
                kept.append(line)
    with path.open("w", encoding="ascii", newline="\n") as f:
        for line in kept:
            f.write(line + "\n")


def main() -> int:
    ap = argparse.ArgumentParser(description="Compile BDF/HEX fonts into .cfnt")
    ap.add_argument("--src-dir", required=True, help="Directory with .bdf / .hex files")
    ap.add_argument("--out-dir", help="Output directory for .cfnt files")
    ap.add_argument("--trim-ascii", action="store_true",
                    help="Trim .bdf/.hex files in --src-dir to ASCII 0x20..0x7E")
    args = ap.parse_args()

    src_dir = Path(args.src_dir)
    sources = sorted(
        p for p in src_dir.iterdir()
        if p.is_file() and p.suffix.lower() in (".bdf", ".hex")
    )
    if not sources:
        print(f"mkcfnt: no .bdf or .hex files found in {src_dir}", file=sys.stderr)
        return 1

    if args.trim_ascii:
        for p in sources:
            if p.suffix.lower() == ".bdf":
                trim_bdf_ascii(p)
            else:
                trim_hex_ascii(p)
            print(f"trimmed {p.name} -> {p.stat().st_size} bytes")
        if not args.out_dir:
            return 0

    out_dir = Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    total_bytes = 0
    for p in sources:
        stem = p.stem
        name, flags = FONT_META.get(stem, (stem[:15], 0))
        if p.suffix.lower() == ".bdf":
            blob = compile_bdf(p, name, flags)
        else:
            blob = compile_hex(p, name, flags)
        out_path = out_dir / f"{stem}.cfnt"
        out_path.write_bytes(blob)
        total_bytes += len(blob)

        # Sanity-check generated header
        magic, ver, fl, fc, gc, h, asc, desc, lead, mw, rb, nm = struct.unpack_from(
            ">4sHHBBBBBBBB16s", blob, 0
        )
        assert magic == CFNT_MAGIC and ver == CFNT_VERSION
        assert 1 <= h <= MAX_HEIGHT and 1 <= mw <= MAX_WIDTH and rb in (1, 2, 3)
        assert len(blob) == 32 + gc + gc * h * rb
        print(f"  {out_path.name:20s}  {nm.rstrip(b'\\0').decode():16s}  "
              f"{mw:2d}x{h:<2d} rb={rb} {'mono' if fl & CFNT_MONO else 'prop'}  {len(blob):5d} B")

    print(f"mkcfnt: compiled {len(sources)} fonts ({total_bytes} bytes total)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
