#!/usr/bin/env python3
"""Audit built CRX1 app binaries for launch cost (load bytes, BSS, relocs, stack).

Usage: python3 scripts/app-audit.py [--top N] [--flags] [--arch 68000]
"""
import argparse
import glob
import os
import struct
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLCHAIN = os.environ.get("CRISP_TOOLCHAIN", os.path.expanduser("~/build/m68k-gcc-toolchain"))
NM = os.path.join(TOOLCHAIN, "bin", "m68k-elf-nm")

# Thresholds for audit flags (bytes unless noted)
BSS_FLAG = 16 * 1024
IMAGE_FLAG = 64 * 1024
COLD_FLAG = 96 * 1024
RELOC_FLAG = 2000


def parse_crx1(path):
    data = open(path, "rb").read(32)
    if len(data) < 32 or data[:4] != b"CRX1":
        return None
    magic, text, dsize, bss, entry, relocs, stack, flags = struct.unpack(">4sIIIIIII", data)
    return {
        "name": os.path.basename(path),
        "text": text,
        "data": dsize,
        "bss": bss,
        "relocs": relocs,
        "stack": stack,
        "flags": flags,
        "load": text + dsize,
        "cold": text + dsize + bss + stack + relocs * 4,
        "file": os.path.getsize(path),
    }


def biggest_bss_symbols(name, arch):
    p = os.path.join(REPO, "build", "debug", "obj_" + arch, "src",
                     "bin", name, name + ".elf")
    if not os.path.isfile(p):
        p = os.path.join(REPO, "build", "debug", "obj_" + arch, "src",
                         "apps", name, name + ".elf")
    if not os.path.isfile(p) or not os.path.isfile(NM):
        return []
    try:
        out = subprocess.check_output([NM, "--size-sort", "-S", p], text=True)
    except Exception:
        return []
    rows = []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 4 and parts[2] in ("b", "B"):
            rows.append((int(parts[1], 16), parts[3]))
    rows.sort(reverse=True)
    return rows[:5]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--arch", default="68000")
    ap.add_argument("--top", type=int, default=15)
    ap.add_argument("--flags", action="store_true", help="list audit flags")
    ap.add_argument("--symbols", action="store_true", help="show biggest debug BSS symbols")
    args = ap.parse_args()

    obj = os.path.join(REPO, "build", "obj_" + args.arch)
    paths = sorted(glob.glob(os.path.join(obj, "bin", "*")) +
                   glob.glob(os.path.join(obj, "apps_bin", "*")))
    rows = []
    for p in paths:
        if not os.path.isfile(p):
            continue
        r = parse_crx1(p)
        if r:
            rows.append(r)
    if not rows:
        print("no CRX1 binaries found; run make first", file=sys.stderr)
        return 1

    rows.sort(key=lambda r: r["cold"], reverse=True)
    print(f"app audit ({args.arch}, {len(rows)} binaries)")
    print(f"{'app':18s} {'load':>7s} {'bss':>7s} {'stack':>6s} {'relocs':>6s} {'cold':>7s}")
    for r in rows[:args.top]:
        print(f"{r['name']:18s} {r['load']:7d} {r['bss']:7d} "
              f"{r['stack']:6d} {r['relocs']:6d} {r['cold']:7d}")
        if args.symbols:
            for sz, sym in biggest_bss_symbols(r["name"], args.arch):
                print(f"    {sz:7d}  {sym}")

    if args.flags:
        flags = []
        for r in rows:
            why = []
            if r["bss"] >= BSS_FLAG:
                why.append(f"bss={r['bss']}")
            if r["load"] >= IMAGE_FLAG:
                why.append(f"load={r['load']}")
            if r["cold"] >= COLD_FLAG:
                why.append(f"cold={r['cold']}")
            if r["relocs"] >= RELOC_FLAG:
                why.append(f"relocs={r['relocs']}")
            if why:
                flags.append((r["name"], why))
        print("\nflags:")
        if not flags:
            print("  none")
        for name, why in flags:
            print(f"  {name:18s} {', '.join(why)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
