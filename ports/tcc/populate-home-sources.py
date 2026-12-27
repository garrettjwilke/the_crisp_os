#!/usr/bin/env python3
"""
ports/tcc/populate-home-sources.py

Standalone manual utility (NOT part of the main OS Makefile build).
Sweeps ports/tcc/samples/ and src/apps/ using the host m68k-crisp-tcc
cross-compiler, generates a per-app Makefile + build.sh for every app that
compiles cleanly, and non-destructively injects the resulting tree into
/<user>/build/c-tests/ on build/HD20_the_crisp_home.hda.

Usage:
    python3 ports/tcc/populate-home-sources.py
    python3 ports/tcc/populate-home-sources.py --dry-run
    python3 ports/tcc/populate-home-sources.py --hda build/HD20_the_crisp_home.hda --user homeless
"""
import argparse
import glob
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

BLOCK_SIZE = 512
S_IFDIR = 0x4000
S_IFREG = 0x8000


class CrispFSEditor:
    """In-place non-destructive editor for an existing CRSPFS02 partition image."""

    def __init__(self, path):
        self.path = path
        with open(path, "rb") as f:
            self.img = bytearray(f.read())
        magic, tb, ic, ibm, bbm, itbl, dstart, fb, fi = struct.unpack_from(
            ">8sIIIIIIII", self.img, 0
        )
        if magic != b"CRSPFS02":
            raise RuntimeError(f"{path}: expected CRSPFS02, got {magic!r}")
        self.total_blocks = tb
        self.inode_count = ic
        self.inode_bm_blk = ibm
        self.block_bm_blk = bbm
        self.inode_tbl_blk = itbl
        self.data_start_blk = dstart

        self.used_inodes = set()
        for i in range(self.inode_count):
            if self._get_bit(self.inode_bm_blk, i):
                self.used_inodes.add(i + 1)

        self.used_blocks = set()
        for b in range(self.total_blocks):
            if self._get_bit(self.block_bm_blk, b):
                self.used_blocks.add(b)

        self.inodes = {}
        for ino in self.used_inodes:
            self.inodes[ino] = self._read_inode(ino)

    def _get_bit(self, bm_start, idx):
        blk = bm_start + (idx // 4096)
        byte = (idx % 4096) // 8
        bit = idx % 8
        return (self.img[blk * BLOCK_SIZE + byte] >> bit) & 1

    def _set_bit(self, bm_start, idx):
        blk = bm_start + (idx // 4096)
        byte = (idx % 4096) // 8
        bit = idx % 8
        self.img[blk * BLOCK_SIZE + byte] |= 1 << bit

    def _clear_bit(self, bm_start, idx):
        blk = bm_start + (idx // 4096)
        byte = (idx % 4096) // 8
        bit = idx % 8
        self.img[blk * BLOCK_SIZE + byte] &= ~(1 << bit)

    def _read_inode(self, ino):
        idx = ino - 1
        blk = self.inode_tbl_blk + (idx // 8)
        off = blk * BLOCK_SIZE + (idx % 8) * 64
        fields = struct.unpack_from(">HHIII10III", self.img, off)
        return {
            "mode": fields[0],
            "links": fields[1],
            "tindirect": fields[2],
            "size": fields[3],
            "mtime": fields[4],
            "direct": list(fields[5:15]),
            "indirect": fields[15],
            "dindirect": fields[16],
        }

    def _alloc_inode(self):
        for i in range(self.inode_count):
            if (i + 1) not in self.used_inodes:
                self.used_inodes.add(i + 1)
                self._set_bit(self.inode_bm_blk, i)
                return i + 1
        raise RuntimeError(f"out of inodes on {self.path} ({self.inode_count} max)")

    def _free_inode(self, ino):
        if ino in self.used_inodes:
            self.used_inodes.remove(ino)
            self._clear_bit(self.inode_bm_blk, ino - 1)
        self.inodes.pop(ino, None)
        idx = ino - 1
        blk = self.inode_tbl_blk + (idx // 8)
        off = blk * BLOCK_SIZE + (idx % 8) * 64
        self.img[off : off + 64] = b"\0" * 64

    def _alloc_block(self):
        for b in range(self.data_start_blk, self.total_blocks):
            if b not in self.used_blocks:
                self.used_blocks.add(b)
                self._set_bit(self.block_bm_blk, b)
                self.img[b * BLOCK_SIZE : (b + 1) * BLOCK_SIZE] = b"\0" * BLOCK_SIZE
                return b
        raise RuntimeError(f"out of data blocks on {self.path}")

    def _free_block(self, b):
        if b and b >= self.data_start_blk and b in self.used_blocks:
            self.used_blocks.remove(b)
            self._clear_bit(self.block_bm_blk, b)

    def _inode_get_block(self, ino, lblk, create=True):
        in_d = self.inodes[ino]
        if lblk < 10:
            if in_d["direct"][lblk] == 0:
                if not create:
                    return 0
                in_d["direct"][lblk] = self._alloc_block()
            return in_d["direct"][lblk]
        lblk -= 10
        if lblk < 128:
            if in_d["indirect"] == 0:
                if not create:
                    return 0
                in_d["indirect"] = self._alloc_block()
            off = in_d["indirect"] * BLOCK_SIZE + lblk * 4
            ptr = struct.unpack_from(">I", self.img, off)[0]
            if ptr == 0 and create:
                ptr = self._alloc_block()
                struct.pack_into(">I", self.img, off, ptr)
            return ptr
        lblk -= 128
        if lblk < 128 * 128:
            if in_d["dindirect"] == 0:
                if not create:
                    return 0
                in_d["dindirect"] = self._alloc_block()
            i1, i2 = divmod(lblk, 128)
            doff = in_d["dindirect"] * BLOCK_SIZE + i1 * 4
            iblk = struct.unpack_from(">I", self.img, doff)[0]
            if iblk == 0:
                if not create:
                    return 0
                iblk = self._alloc_block()
                struct.pack_into(">I", self.img, doff, iblk)
            off = iblk * BLOCK_SIZE + i2 * 4
            ptr = struct.unpack_from(">I", self.img, off)[0]
            if ptr == 0 and create:
                ptr = self._alloc_block()
                struct.pack_into(">I", self.img, off, ptr)
            return ptr
        raise RuntimeError("file too large for crispfs editor")

    def _free_inode_blocks(self, ino):
        in_d = self.inodes[ino]
        for b in in_d["direct"]:
            self._free_block(b)
        if in_d["indirect"]:
            iblk = in_d["indirect"]
            for i in range(128):
                ptr = struct.unpack_from(">I", self.img, iblk * BLOCK_SIZE + i * 4)[0]
                self._free_block(ptr)
            self._free_block(iblk)
        if in_d["dindirect"]:
            dblk = in_d["dindirect"]
            for i in range(128):
                iblk = struct.unpack_from(">I", self.img, dblk * BLOCK_SIZE + i * 4)[0]
                if iblk:
                    for j in range(128):
                        ptr = struct.unpack_from(">I", self.img, iblk * BLOCK_SIZE + j * 4)[0]
                        self._free_block(ptr)
                    self._free_block(iblk)
            self._free_block(dblk)

    def dir_list(self, dir_ino):
        in_d = self.inodes[dir_ino]
        entries = []
        nblks = (in_d["size"] + 511) // 512
        for b in range(nblks):
            pblk = self._inode_get_block(dir_ino, b, create=False)
            if not pblk:
                continue
            base = pblk * BLOCK_SIZE
            off = 0
            while off < BLOCK_SIZE:
                rec_len, cino, ftype, nlen = struct.unpack_from(">HHBB", self.img, base + off)
                if rec_len < 8 or (rec_len & 1) or off + rec_len > BLOCK_SIZE:
                    break
                if cino != 0 and nlen > 0:
                    name = self.img[base + off + 6 : base + off + 6 + nlen].decode("ascii", "replace")
                    entries.append((name, cino, ftype, base + off))
                off += rec_len
        return entries

    def lookup(self, dir_ino, name):
        for ename, cino, ftype, _ in self.dir_list(dir_ino):
            if ename == name:
                return cino, ftype
        return None, None

    def read_file(self, ino):
        in_d = self.inodes[ino]
        size = in_d["size"]
        out = bytearray()
        nblks = (size + 511) // 512
        for b in range(nblks):
            pblk = self._inode_get_block(ino, b, create=False)
            if pblk:
                out.extend(self.img[pblk * BLOCK_SIZE : (pblk + 1) * BLOCK_SIZE])
            else:
                out.extend(b"\0" * BLOCK_SIZE)
        return bytes(out[:size])

    def _dirent_need(self, name_len):
        return (6 + name_len + 1) & ~1

    def _dir_write(self, base, off, rec_len, ino, ftype, name_bytes):
        nlen = len(name_bytes)
        self.img[base + off : base + off + rec_len] = b"\0" * rec_len
        struct.pack_into(">HHBB", self.img, base + off, rec_len, ino, ftype, nlen)
        if nlen:
            self.img[base + off + 6 : base + off + 6 + nlen] = name_bytes

    def _dir_add(self, dir_ino, name, child_ino, ftype):
        in_d = self.inodes[dir_ino]
        nb = name.encode("ascii")
        need = self._dirent_need(len(nb))
        nblks = (in_d["size"] + 511) // 512
        for b in range(nblks):
            pblk = self._inode_get_block(dir_ino, b, create=True)
            base = pblk * BLOCK_SIZE
            off = 0
            while off < BLOCK_SIZE:
                rec_len = struct.unpack_from(">H", self.img, base + off)[0]
                if rec_len == 0:
                    remain = BLOCK_SIZE - off
                    if remain >= need:
                        used = need if remain - need >= 8 else remain
                        self._dir_write(base, off, used, child_ino, ftype, nb)
                        if used < remain:
                            self._dir_write(base, off + used, remain - used, 0, 0, b"")
                        return
                    break
                if rec_len < 8 or (rec_len & 1) or off + rec_len > BLOCK_SIZE:
                    break
                slot_ino = struct.unpack_from(">H", self.img, base + off + 2)[0]
                if slot_ino == 0 and rec_len >= need:
                    leftover = rec_len - need
                    used = need if leftover >= 8 else rec_len
                    self._dir_write(base, off, used, child_ino, ftype, nb)
                    if used < rec_len:
                        self._dir_write(base, off + used, leftover, 0, 0, b"")
                    return
                off += rec_len
        pblk = self._inode_get_block(dir_ino, nblks, create=True)
        in_d["size"] = (nblks + 1) * BLOCK_SIZE
        base = pblk * BLOCK_SIZE
        used = need if BLOCK_SIZE - need >= 8 else BLOCK_SIZE
        self._dir_write(base, 0, used, child_ino, ftype, nb)
        if used < BLOCK_SIZE:
            self._dir_write(base, used, BLOCK_SIZE - used, 0, 0, b"")

    def rm_tree_entry(self, parent_ino, name):
        for ename, cino, ftype, rec_off in self.dir_list(parent_ino):
            if ename == name:
                if ftype == 2:
                    for subname, _, _, _ in list(self.dir_list(cino)):
                        if subname not in (".", ".."):
                            self.rm_tree_entry(cino, subname)
                self._free_inode_blocks(cino)
                self._free_inode(cino)
                # Mark directory slot unused (ino=0, ftype=0, nlen=0, keep rec_len)
                struct.pack_into(">HBB", self.img, rec_off + 2, 0, 0, 0)
                return True
        return False

    def mkdir(self, parent_ino, name):
        existing, ftype = self.lookup(parent_ino, name)
        if existing is not None:
            if ftype == 2:
                return existing
            self.rm_tree_entry(parent_ino, name)
        ino = self._alloc_inode()
        self.inodes[ino] = {
            "mode": S_IFDIR | 0o755,
            "links": 2,
            "size": 0,
            "mtime": 0,
            "direct": [0] * 10,
            "indirect": 0,
            "dindirect": 0,
            "tindirect": 0,
        }
        self._dir_add(ino, ".", ino, 2)
        self._dir_add(ino, "..", parent_ino, 2)
        self._dir_add(parent_ino, name, ino, 2)
        return ino

    def add_file(self, parent_ino, name, data, mode=0o644):
        if isinstance(data, str):
            data = data.encode("utf-8")
        existing, _ = self.lookup(parent_ino, name)
        if existing is not None:
            self.rm_tree_entry(parent_ino, name)
        ino = self._alloc_inode()
        self.inodes[ino] = {
            "mode": S_IFREG | mode,
            "links": 1,
            "size": len(data),
            "mtime": 0,
            "direct": [0] * 10,
            "indirect": 0,
            "dindirect": 0,
            "tindirect": 0,
        }
        for lblk in range((len(data) + 511) // 512):
            pblk = self._inode_get_block(ino, lblk, create=True)
            chunk = data[lblk * 512 : (lblk + 1) * 512]
            self.img[pblk * BLOCK_SIZE : pblk * BLOCK_SIZE + len(chunk)] = chunk
        self._dir_add(parent_ino, name, ino, 1)
        return ino

    def inject_tree(self, host_dir, parent_ino):
        for entry in sorted(os.listdir(host_dir)):
            full = os.path.join(host_dir, entry)
            if os.path.isdir(full):
                sub_ino = self.mkdir(parent_ino, entry)
                self.inject_tree(full, sub_ino)
            elif os.path.isfile(full):
                with open(full, "rb") as f:
                    data = f.read()
                mode = 0o755 if entry.endswith(".sh") else 0o644
                self.add_file(parent_ino, entry, data, mode=mode)

    def save(self):
        free_blocks = self.total_blocks - len(self.used_blocks)
        free_inodes = self.inode_count - len(self.used_inodes)
        struct.pack_into(
            ">8sIIIIIIII",
            self.img,
            0,
            b"CRSPFS02",
            self.total_blocks,
            self.inode_count,
            self.inode_bm_blk,
            self.block_bm_blk,
            self.inode_tbl_blk,
            self.data_start_blk,
            free_blocks,
            free_inodes,
        )
        for ino, d in self.inodes.items():
            idx = ino - 1
            blk = self.inode_tbl_blk + (idx // 8)
            off = blk * BLOCK_SIZE + (idx % 8) * 64
            struct.pack_into(
                ">HHIII10III",
                self.img,
                off,
                d["mode"],
                d["links"],
                d.get("tindirect", 0),
                d["size"],
                d.get("mtime", 0),
                *d["direct"],
                d["indirect"],
                d.get("dindirect", 0),
            )
        with open(self.path, "wb") as f:
            f.write(self.img)
        return free_blocks, free_inodes


def parse_makefile_stacks(makefile_path):
    stacks = {}
    if not os.path.isfile(makefile_path):
        return stacks
    with open(makefile_path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            m = re.match(r"^\s*APP_STACK_([A-Za-z0-9_-]+)\s*:?=\s*(\d+)", line)
            if m:
                stacks[m.group(1)] = int(m.group(2))
    return stacks


def is_gui_app(src_files):
    for p in src_files:
        with open(p, "r", encoding="utf-8", errors="replace") as f:
            if "crisp_gui.h" in f.read():
                return True
    return False


def generate_makefile(name, c_files, h_files, cflags):
    flag_str = " ".join(cflags)
    if len(c_files) == 1:
        src = c_files[0]
        deps = " ".join([src] + h_files)
        return (
            f"# Makefile for {name} (native TinyCC on the crisp OS)\n"
            f"# Build:  make\n"
            f"# Clean:  make clean\n"
            f"\n"
            f"CC      = tcc\n"
            f"CFLAGS  = {flag_str}\n"
            f"TARGET  = {name}\n"
            f"SRCS    = {src}\n"
            f"\n"
            f".PHONY: all clean\n"
            f"\n"
            f"all: $(TARGET)\n"
            f"\n"
            f"$(TARGET): {deps}\n"
            f"\t$(CC) $(CFLAGS) $(SRCS) -o $@\n"
            f"\n"
            f"clean:\n"
            f"\t-rm $(TARGET)\n"
        )
    objs = " ".join(os.path.splitext(c)[0] + ".o" for c in c_files)
    hdrs = " ".join(h_files)
    return (
        f"# Makefile for {name} (multi-file native TinyCC on the crisp OS)\n"
        f"# Build:  make\n"
        f"# Clean:  make clean\n"
        f"\n"
        f"CC      = tcc\n"
        f"CFLAGS  = {flag_str}\n"
        f"TARGET  = {name}\n"
        f"OBJS    = {objs}\n"
        f"HDRS    = {hdrs}\n"
        f"\n"
        f".PHONY: all clean\n"
        f"\n"
        f"all: $(TARGET)\n"
        f"\n"
        f"$(TARGET): $(OBJS)\n"
        f"\t$(CC) $(CFLAGS) $(OBJS) -o $@\n"
        f"\n"
        f"%.o: %.c $(HDRS)\n"
        f"\t$(CC) $(CFLAGS) -c $< -o $@\n"
        f"\n"
        f"clean:\n"
        f"\t-rm $(OBJS) $(TARGET)\n"
    )


def generate_build_sh(name, c_files, cflags):
    flag_str = (" " + " ".join(cflags)) if cflags else ""
    if len(c_files) == 1:
        src = c_files[0]
        return (
            f"# build.sh for {name} (native TinyCC on the crisp OS)\n"
            f"# Run:  sh build.sh\n"
            f"\n"
            f"echo Building {name}...\n"
            f"tcc{flag_str} {src} -o {name}\n"
            f"echo Done: ./{name}\n"
        )
    objs = [os.path.splitext(c)[0] + ".o" for c in c_files]
    compile_lines = "\n".join(
        f"tcc{flag_str} -c {c} -o {o}" for c, o in zip(c_files, objs)
    )
    objs_str = " ".join(objs)
    return (
        f"# build.sh for {name} (multi-file native TinyCC on the crisp OS)\n"
        f"# Run:  sh build.sh\n"
        f"\n"
        f"echo Building {name}...\n"
        f"{compile_lines}\n"
        f"tcc{flag_str} {objs_str} -o {name}\n"
        f"echo Done: ./{name}\n"
    )


def test_compile_app(tcc_bin, sdk_inc, sdk_lib, app_dir, c_files, cflags):
    with tempfile.TemporaryDirectory() as td:
        out_bin = os.path.join(td, "app.crx")
        cmd = [
            tcc_bin,
            f"-I{sdk_inc}",
            f"-I{app_dir}",
            f"-L{sdk_lib}",
            f"-B{sdk_lib}",
        ] + cflags + [os.path.join(app_dir, c) for c in c_files] + ["-o", out_bin]
        p = subprocess.run(cmd, capture_output=True, text=True)
        if p.returncode != 0 or not os.path.isfile(out_bin):
            return False, (p.stderr or p.stdout).strip().splitlines()[:3]
        with open(out_bin, "rb") as f:
            hdr = f.read(4)
        if hdr != b"CRX1":
            return False, [f"invalid CRX1 magic: {hdr!r}"]
        return True, []


def collect_candidates(repo_root, stacks):
    candidates = []
    seen = set()

    # 1. Curated learning/test samples in ports/tcc/samples/
    samples_root = os.path.join(repo_root, "ports", "tcc", "samples")
    if os.path.isdir(samples_root):
        for name in sorted(os.listdir(samples_root)):
            d = os.path.join(samples_root, name)
            if not os.path.isdir(d):
                continue
            c_files = sorted(os.path.basename(p) for p in glob.glob(os.path.join(d, "*.c")))
            h_files = sorted(os.path.basename(p) for p in glob.glob(os.path.join(d, "*.h")))
            if not c_files:
                continue
            gui = is_gui_app([os.path.join(d, f) for f in c_files + h_files])
            cflags = []
            if gui:
                cflags.append("-mcrisp-gui")
            candidates.append((name, d, c_files, h_files, cflags, gui, "sample"))
            seen.add(name)

    # 2. Existing Crisp OS apps in src/apps/
    apps_root = os.path.join(repo_root, "src", "apps")
    for name in sorted(os.listdir(apps_root)):
        if name in seen:
            continue
        d = os.path.join(apps_root, name)
        if not os.path.isdir(d) or not os.path.isfile(os.path.join(d, "main.c")):
            continue
        c_files = sorted(os.path.basename(p) for p in glob.glob(os.path.join(d, "*.c")))
        h_files = sorted(os.path.basename(p) for p in glob.glob(os.path.join(d, "*.h")))
        gui = is_gui_app([os.path.join(d, f) for f in c_files + h_files])
        cflags = []
        if gui:
            cflags.append("-mcrisp-gui")
        if name in stacks:
            cflags.append(f"-mcrisp-stack={stacks[name]}")
        candidates.append((name, d, c_files, h_files, cflags, gui, "crisp-app"))
        seen.add(name)

    return candidates


def main():
    repo_root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    ap = argparse.ArgumentParser(
        description="Populate ~/build/ on HD20_the_crisp_home.hda with TCC-compilable C apps"
    )
    ap.add_argument(
        "--hda",
        default=os.path.join(repo_root, "build", "HD20_the_crisp_home.hda"),
        help="Path to HD20_the_crisp_home.hda",
    )
    ap.add_argument(
        "--tcc",
        default=os.path.join(repo_root, "build", "host", "m68k-crisp-tcc"),
        help="Path to host m68k-crisp-tcc binary",
    )
    ap.add_argument(
        "--sdk",
        default=os.path.join(repo_root, "build", "sdk_root", "usr"),
        help="Path to staged SDK directory containing include/ and lib/",
    )
    ap.add_argument(
        "--user",
        default=None,
        help="Target username under /home (default: read /.crisp_user from HDA, else 'homeless')",
    )
    ap.add_argument(
        "--dry-run",
        action="store_true",
        help="Sweep and report which apps compile without modifying the HDA image",
    )
    args = ap.parse_args()

    if not os.path.isfile(args.tcc):
        print(f"error: host compiler not found at {args.tcc} (run: make -C ports/tcc)", file=sys.stderr)
        return 1
    sdk_inc = os.path.join(args.sdk, "include")
    sdk_lib = os.path.join(args.sdk, "lib")
    if not os.path.isdir(sdk_inc) or not os.path.isdir(sdk_lib):
        print(f"error: SDK not staged at {args.sdk} (run: make build/HD10_the_crisp_apps.hda)", file=sys.stderr)
        return 1

    stacks = parse_makefile_stacks(os.path.join(repo_root, "Makefile"))
    candidates = collect_candidates(repo_root, stacks)

    passed = []
    skipped = []
    for item in candidates:
        name, app_dir, c_files, h_files, cflags, gui, kind = item
        ok, errs = test_compile_app(args.tcc, sdk_inc, sdk_lib, app_dir, c_files, cflags)
        if ok:
            passed.append(item)
        else:
            skipped.append((name, errs))

    print(f"Host TCC sweep: {len(passed)} compiled cleanly, {len(skipped)} skipped")
    for name, errs in skipped:
        reason = errs[0] if errs else "compile failed"
        print(f"  skipped {name}: {reason}")

    if args.dry_run:
        return 0

    if not os.path.isfile(args.hda):
        print(f"error: home disk image not found at {args.hda}", file=sys.stderr)
        return 1

    with tempfile.TemporaryDirectory() as stage:
        sample_names = []
        cli_names = []
        gui_names = []

        for name, app_dir, c_files, h_files, cflags, gui, kind in passed:
            dst = os.path.join(stage, name)
            os.makedirs(dst, exist_ok=True)
            for fn in c_files + h_files:
                shutil.copy2(os.path.join(app_dir, fn), os.path.join(dst, fn))
            with open(os.path.join(dst, "Makefile"), "w", encoding="utf-8") as f:
                f.write(generate_makefile(name, c_files, h_files, cflags))
            with open(os.path.join(dst, "build.sh"), "w", encoding="utf-8") as f:
                f.write(generate_build_sh(name, c_files, cflags))
            if kind == "sample":
                sample_names.append(name)
            elif gui:
                gui_names.append(name)
            else:
                cli_names.append(name)

        readme = (
            "the crisp OS — On-Device TinyCC Build Playground (~/build/c-tests/)\n"
            "===================================================================\n"
            "\n"
            "Every subdirectory here is a self-contained C project you can\n"
            "compile natively on 68k hardware using EITHER:\n"
            "\n"
            "  1) make          (uses /bin/make and the project's Makefile)\n"
            "     make clean\n"
            "\n"
            "  2) sh build.sh   (uses /bin/sh and runs tcc directly)\n"
            "\n"
            "Compare Makefile and build.sh inside any folder to see how both\n"
            "single-file and multi-file (tcc -c + link) builds work.\n"
            "\n"
            f"Learning & Test Samples ({len(sample_names)}):\n"
            f"  {', '.join(sample_names)}\n"
            "\n"
            f"Crisp OS GUI Apps ({len(gui_names)}):\n"
            f"  {', '.join(gui_names)}\n"
            "\n"
            f"Crisp OS CLI Apps ({len(cli_names)}):\n"
            f"  {', '.join(cli_names)}\n"
        )
        with open(os.path.join(stage, "README.txt"), "w", encoding="utf-8") as f:
            f.write(readme)

        build_all_lines = [
            "# build_all.sh — compile and test a quick set of starter apps",
            "for app in hello c99-test multifile-calc gui-hello wc; do",
            "    echo === Building $app ===",
            "    make -C $app",
            "done",
            "echo Done! Try running ./hello/hello or ./c99-test/c99-test",
            "",
        ]
        with open(os.path.join(stage, "build_all.sh"), "w", encoding="utf-8") as f:
            f.write("\n".join(build_all_lines))

        fs = CrispFSEditor(args.hda)
        user = args.user
        if not user:
            uino, _ = fs.lookup(1, ".crisp_user")
            if uino is not None:
                user = fs.read_file(uino).decode("ascii", "replace").strip()
            if not user:
                user = "homeless"

        user_ino = fs.mkdir(1, user)
        build_ino = fs.mkdir(user_ino, "build")
        # Clean up any legacy flat entries previously placed directly under ~/build/
        legacy_names = {item[0] for item in passed} | {"README.txt", "build_all.sh"}
        for ename, _, _, _ in list(fs.dir_list(build_ino)):
            if ename in legacy_names:
                fs.rm_tree_entry(build_ino, ename)
        # Replace only /<user>/build/c-tests cleanly without touching sibling dirs in ~/build/
        fs.rm_tree_entry(build_ino, "c-tests")
        ctests_ino = fs.mkdir(build_ino, "c-tests")
        fs.inject_tree(stage, ctests_ino)
        free_blks, free_inos = fs.save()
        print(
            f"Injected {len(passed)} apps into /{user}/build/c-tests/ on {args.hda} "
            f"(free: {free_blks * 512 // 1024} KB, {free_inos} inodes)"
        )

    return 0


if __name__ == "__main__":
    sys.exit(main())
