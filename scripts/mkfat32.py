#!/usr/bin/env python3
"""Create a clean, superfloppy (unpartitioned) FAT32 disk image.

Pure Python 3 (zero external dependencies). Produces a spec-compliant FAT32
volume (>= 33 MB, default 64 MB) readable/writable by the crisp OS, macOS,
Linux, and Windows.
"""
import argparse
import os
import struct


def format_fat32(path: str, size_mb: int, label: str) -> None:
    if size_mb < 34:
        raise SystemExit("ERROR: FAT32 requires at least 34 MB (use --size-mb 64)")

    bps = 512
    spc = 1  # 512-byte clusters -> >65525 clusters even at 34 MB; 131072 at 64 MB
    if size_mb >= 64:
        spc = 1
    total_sectors = (size_mb * 1024 * 1024) // bps
    reserved = 32
    num_fats = 2

    # Compute FAT32 size in sectors:
    # data_sectors = total_sectors - reserved - 2 * fat_sz
    # clusters = data_sectors // spc
    # fat_sz = ceil((clusters + 2) * 4 / bps)
    fat_sz = 1
    for _ in range(8):
        data_sectors = total_sectors - reserved - num_fats * fat_sz
        clusters = data_sectors // spc
        new_fat_sz = ((clusters + 2) * 4 + bps - 1) // bps
        if new_fat_sz == fat_sz:
            break
        fat_sz = new_fat_sz

    data_sectors = total_sectors - reserved - num_fats * fat_sz
    clusters = data_sectors // spc
    assert clusters >= 65525, f"cluster count {clusters} too small for FAT32"

    vol_label = label.upper().encode("ascii", "replace")[:11].ljust(11, b" ")

    # Boot sector (sector 0)
    bs = bytearray(bps)
    bs[0:3] = b"\xEB\x58\x90"          # jmp short + nop
    bs[3:11] = b"CRISPOS "             # OEM name
    struct.pack_into("<HBHBHHBHHHII", bs, 11,
                     bps,              # BytsPerSec
                     spc,              # SecPerClus
                     reserved,         # RsvdSecCnt
                     num_fats,         # NumFATs
                     0,                # RootEntCnt (0 for FAT32)
                     0,                # TotSec16 (0 for FAT32)
                     0xF8,             # Media (fixed disk)
                     0,                # FATSz16 (0 for FAT32)
                     63,               # SecPerTrk
                     255,              # NumHeads
                     0,                # HiddSec
                     total_sectors)    # TotSec32
    struct.pack_into("<IHHIHH12xBBBI11s8s", bs, 36,
                     fat_sz,           # FATSz32
                     0,                # ExtFlags
                     0,                # FSVer
                     2,                # RootClus
                     1,                # FSInfo sector
                     6,                # BkBootSec
                     0x80,             # DrvNum
                     0,                # Reserved1
                     0x29,             # BootSig
                     0x43525350,       # VolID ("CRSP")
                     vol_label,        # VolLab
                     b"FAT32   ")      # FilSysType
    bs[510] = 0x55
    bs[511] = 0xAA

    # FSInfo sector (sector 1)
    fsi = bytearray(bps)
    struct.pack_into("<I", fsi, 0, 0x41615252)         # LeadSig
    struct.pack_into("<I", fsi, 484, 0x61417272)       # StrucSig
    struct.pack_into("<I", fsi, 488, clusters - 1)     # Free_Count (root uses clus 2)
    struct.pack_into("<I", fsi, 492, 3)                # Nxt_Free
    struct.pack_into("<I", fsi, 508, 0xAA550000)       # TrailSig

    # First sector of each FAT: media byte + EOC for clusters 0, 1, 2 (root)
    fat0 = bytearray(bps)
    struct.pack_into("<III", fat0, 0, 0x0FFFFFF8, 0x0FFFFFFF, 0x0FFFFFFF)

    # Root directory sector (volume label entry)
    root = bytearray(bps)
    root[0:11] = vol_label
    root[11] = 0x08  # ATTR_VOLUME_ID

    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "wb") as f:
        f.truncate(total_sectors * bps)
        # Primary boot sector + FSInfo
        f.seek(0)
        f.write(bs)
        f.write(fsi)
        # Backup boot sector + FSInfo at sector 6..7
        f.seek(6 * bps)
        f.write(bs)
        f.write(fsi)
        # FAT 1 and FAT 2
        f.seek(reserved * bps)
        f.write(fat0)
        f.seek((reserved + fat_sz) * bps)
        f.write(fat0)
        # Root directory (cluster 2)
        data_lba = reserved + num_fats * fat_sz
        f.seek(data_lba * bps)
        f.write(root)

    print(f"mkfat32: wrote {path} ({size_mb} MB, {clusters} clusters, label '{label}')")


def main() -> None:
    ap = argparse.ArgumentParser(description="Create a FAT32 disk image")
    ap.add_argument("--out", required=True)
    ap.add_argument("--size-mb", type=int, default=64)
    ap.add_argument("--label", default="CRISP HOME")
    a = ap.parse_args()
    format_fat32(a.out, a.size_mb, a.label)


if __name__ == "__main__":
    main()
