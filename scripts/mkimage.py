#!/usr/bin/env python3
"""the crisp OS — bootable Mac 800K floppy (.dsk) and SCSI (.hda) image builder.

Pure Python 3 (zero external dependencies). Constructs a minimal valid HFS
volume so the Mac Plus / SE / Classic ROM mounts it cleanly and executes our
boot blocks (boot.S -> stage2.S -> the crisp kernel).
"""
import argparse
import struct
import zlib

DISK_SIZE = 819200          # 800K floppy (1600 blocks of 512 bytes)
BLOCK_SIZE = 512
STAGE2_SIZE = 0x1000        # 4 KB
PAYLOAD_BLOCK = 32          # byte offset 0x4000 (safely past HFS metadata)
PAYLOAD_OFFSET = PAYLOAD_BLOCK * BLOCK_SIZE

# Apple Partition Map layout for .hda
MAP_BLOCKS = 63
DRV_START = 64
DRV_BLOCKS = 32
HFS_START = DRV_START + DRV_BLOCKS


def make_bootblock_header():
    """Standard 138-byte (0x8A) Mac boot block header with bbVersion 0x44."""
    hdr = bytearray(0x8A)
    struct.pack_into('>HHHHH', hdr, 0,
                     0x4C4B,  # bbID = 'LK'
                     0x6000,  # bra.w
                     0x0086,  # displacement -> offset 0x8A
                     0x4417,  # bbVersion: 0x44 = execute boot code
                     0x0000)  # bbPageFlags

    def pstr(off, s, width=16):
        b = s.encode('ascii')
        hdr[off] = len(b)
        hdr[off + 1:off + 1 + len(b)] = b
        for i in range(1 + len(b), width):
            hdr[off + i] = 0x20

    pstr(0x0A, 'System')
    pstr(0x1A, 'Finder')
    pstr(0x2A, 'Macsbug')
    pstr(0x3A, 'Disassembler')
    pstr(0x4A, 'StartUpScreen')
    pstr(0x5A, 'Finder')
    pstr(0x6A, 'Clipboard File')

    struct.pack_into('>HHIII', hdr, 0x7A,
                     0x000A,      # bbCntFCBs
                     0x0014,      # bbCntEvts
                     0x00004300,  # bb128KSHeap
                     0x00008000,  # bb256KSHeap
                     0x00020000)  # bbSysHeapSize
    return bytes(hdr)


def make_btree_header_node(total_nodes, free_nodes, root_node,
                           leaf_records, first_leaf, last_leaf,
                           max_key_len, tree_depth):
    """Build a 512-byte HFS B-tree header node (node 0)."""
    node = bytearray(512)
    # Node descriptor (14 bytes): fLink, bLink, kind=1 (header), height=0, numRecs=3
    struct.pack_into('>IIBBHH', node, 0, 0, 0, 1, 0, 3, 0)
    # B-tree header record at offset 14 (106 bytes)
    struct.pack_into('>HIIIIIIHHIII', node, 14,
                     tree_depth,    # bthDepth
                     root_node,     # bthRoot
                     leaf_records,  # bthNRecs
                     first_leaf,    # bthFNode
                     last_leaf,     # bthLNode
                     512,           # bthNodeSize
                     max_key_len,   # bthKeyLen
                     total_nodes,   # bthNNodes
                     free_nodes,    # bthFree
                     0, 0, 0)
    # Map record at offset 248: mark used nodes (MSB first)
    used = total_nodes - free_nodes
    for i in range(used):
        node[248 + (i // 8)] |= (0x80 >> (i % 8))
    # Record offsets at end of node (reverse order: free, map, user, header)
    struct.pack_into('>HHHH', node, 504, 504, 248, 120, 14)
    return bytes(node)


def make_catalog_root_leaf(volname):
    """Build node 1 of Catalog B-tree containing the root folder (CNID 2)."""
    node = bytearray(512)
    name_bytes = volname.encode('ascii')[:27]
    # Node descriptor: kind=0xFF (leaf), height=1, numRecs=2 (folder + thread)
    struct.pack_into('>IIBBHH', node, 0, 0, 0, 0xFF, 1, 2, 0)

    # Record 0 (offset 14): Root directory (parent=1, name=volname)
    off0 = 14
    key0 = struct.pack('>BBI', 6 + len(name_bytes), 0, 1) + bytes([len(name_bytes)]) + name_bytes
    if len(key0) & 1:
        key0 += b'\0'
    # Directory record (70 bytes): cdrType=1, flags=0, valence=0, dirID=2
    rec0 = struct.pack('>BBHII', 1, 0, 0, 2, 0).ljust(70, b'\0')
    node[off0:off0 + len(key0) + len(rec0)] = key0 + rec0

    # Record 1: Directory thread record (parent=2, empty name)
    off1 = off0 + len(key0) + len(rec0)
    key1 = struct.pack('>BBIB', 6, 0, 2, 0)
    if len(key1) & 1:
        key1 += b'\0'
    rec1 = struct.pack('>BB8xI', 3, 0, 1) + bytes([len(name_bytes)]) + name_bytes
    rec1 = rec1.ljust(46, b'\0')
    node[off1:off1 + len(key1) + len(rec1)] = key1 + rec1

    off_free = off1 + len(key1) + len(rec1)
    struct.pack_into('>HHH', node, 506, off_free, off1, off0)
    return bytes(node)


def build_hfs_dsk(boot_code, stage2, kernel, kernel020=None, ramdisk=None, volname='the crisp'):
    """Construct a bootable 800K HFS volume image (optionally unified or with RAM disk)."""
    disk = bytearray(DISK_SIZE)

    # Pad 68000 kernel to 512-byte boundary
    k_aligned = (len(kernel) + 511) & ~511
    kernel_padded = kernel.ljust(k_aligned, b'\0')

    assert len(stage2) <= STAGE2_SIZE, f'stage2 too large: {len(stage2)}'
    stage2_buf = bytearray(stage2.ljust(STAGE2_SIZE, b'\0'))

    next_off = STAGE2_SIZE + k_aligned
    k020_padded = b''
    if kernel020:
        k020_aligned = (len(kernel020) + 511) & ~511
        k020_padded = kernel020.ljust(k020_aligned, b'\0')
        struct.pack_into('>II', stage2_buf, 28, next_off, k020_aligned)
        next_off += k020_aligned

    rd_padded = b''
    if ramdisk:
        rd_aligned = (len(ramdisk) + 511) & ~511
        rd_padded = ramdisk.ljust(rd_aligned, b'\0')
        struct.pack_into('>II', stage2_buf, 36, next_off, rd_aligned)
        next_off += rd_aligned

    payload = bytes(stage2_buf) + kernel_padded + k020_padded + rd_padded
    max_payload = DISK_SIZE - PAYLOAD_OFFSET - 1024
    assert len(payload) <= max_payload, (
        f'payload ({len(payload)} B) exceeds 800K disk capacity ({max_payload} B)')

    # Patch boot.S with PAYLOAD_OFFSET and k_aligned
    code = bytearray(boot_code)
    assert code[2:6] == b'CRSP', 'boot.bin missing CRSP slot at offset 2'
    struct.pack_into('>II', code, 2, PAYLOAD_OFFSET, k_aligned)

    bb = make_bootblock_header() + bytes(code)
    assert len(bb) <= 1024, f'boot blocks too large: {len(bb)}'
    disk[:len(bb)] = bb

    # HFS Master Directory Block (Block 2) and Alternate MDB (Block 1598)
    # Allocation blocks start at block 4; each allocation block = 512 bytes.
    al_bl_st = 4
    nm_al_blks = (DISK_SIZE // BLOCK_SIZE) - al_bl_st - 2  # leave alt MDB + last block
    xt_blocks = 4   # alloc blocks 0..3 -> disk blocks 4..7
    ct_blocks = 4   # alloc blocks 4..7 -> disk blocks 8..11

    mdb = bytearray(512)
    name_bytes = volname.encode('ascii')[:27]
    struct.pack_into('>HIIHHHHHIIHIH', mdb, 0,
                     0x4244,        # drSigWord ('BD')
                     0,             # drCrDate
                     0,             # drLsMod
                     0x0100,        # drAtrb (unmounted cleanly)
                     0,             # drNmFls
                     3,             # drVBMSt (block 3)
                     0,             # drAllocPtr
                     nm_al_blks,    # drNmAlBlks
                     512,           # drAlBlkSiz
                     512 * 4,       # drClpSiz
                     al_bl_st,      # drAlBlSt
                     16,            # drNxtCNID
                     nm_al_blks - (xt_blocks + ct_blocks),  # drFreeBks
                     )
    mdb[36] = len(name_bytes)
    mdb[37:37 + len(name_bytes)] = name_bytes
    # Extents & Catalog file sizes and first extent descriptors
    # drXTFlSize at 130, drXTExtRec at 134 (12 bytes)
    # drCTFlSize at 146, drCTExtRec at 150 (12 bytes)
    struct.pack_into('>IHH', mdb, 130, xt_blocks * 512, 0, xt_blocks)
    struct.pack_into('>IHH', mdb, 146, ct_blocks * 512, xt_blocks, ct_blocks)

    disk[2 * 512:3 * 512] = mdb
    disk[1598 * 512:1599 * 512] = mdb

    # Volume Bitmap (Block 3): mark alloc blocks 0..7 as used
    disk[3 * 512] = 0xFF

    # Extents Overflow B-tree (Blocks 4..7): empty tree with header node
    disk[4 * 512:5 * 512] = make_btree_header_node(
        total_nodes=xt_blocks, free_nodes=xt_blocks - 1,
        root_node=0, leaf_records=0, first_leaf=0, last_leaf=0,
        max_key_len=7, tree_depth=0)

    # Catalog B-tree (Blocks 8..11): header node + root leaf node
    disk[8 * 512:9 * 512] = make_btree_header_node(
        total_nodes=ct_blocks, free_nodes=ct_blocks - 2,
        root_node=1, leaf_records=2, first_leaf=1, last_leaf=1,
        max_key_len=37, tree_depth=1)
    disk[9 * 512:10 * 512] = make_catalog_root_leaf(volname)

    # Block 31 (0x3E00): default persistent bootloader config (CBCF v1, 5s timeout)
    bootcfg = bytearray(512)
    struct.pack_into('>IHHBBBBIIIHH', bootcfg, 0,
                     0x43424346,  # magic = "CBCF"
                     1,           # version = 1
                     5,           # timeout_sec = 5
                     0,           # next_action = BOOT_ACT_NONE
                     0,           # target_scsi = 0
                     0xFF,        # last_scsi = 0xFF (default to self)
                     0,           # reserved
                     0,           # last_part_lba
                     0,           # target_part
                     0,           # drv_start
                     0,           # drv_blocks
                     0)           # drv_entry
    disk[31 * 512:32 * 512] = bootcfg

    # Write stage 2 + kernel payload at PAYLOAD_OFFSET (block 32)
    disk[PAYLOAD_OFFSET:PAYLOAD_OFFSET + len(payload)] = payload
    return bytes(disk), k_aligned


def driver_checksum(data):
    s = 0
    for b in data:
        s = (s + b) & 0xFFFF
        s = ((s << 1) | (s >> 15)) & 0xFFFF
    return s or 0xFFFF


def apm_entry(count, start, size, name, kind, status, boot=b''):
    e = struct.pack('>2sHIII32s32sIII', b'PM', 0, count, start, size,
                    name.encode(), kind.encode(), 0, size, status)
    if boot:
        e += struct.pack('>IIIIIII', 0, len(boot), 0, 0, 0, 0, driver_checksum(boot))
    return e.ljust(512, b'\0')


def build_hda(vol, drv_bin, rootfs=None):
    code = bytearray(drv_bin)
    assert len(vol) % 512 == 0 and len(code) <= DRV_BLOCKS * 512
    vol_blocks = len(vol) // 512
    root_blocks = (len(rootfs) // 512) if rootfs else 0
    if rootfs:
        assert len(rootfs) % 512 == 0

    idx = code.index(b'CRSPDRV0') + 8
    code[idx:idx + 8] = struct.pack('>II', HFS_START, vol_blocks)
    code = bytes(code).ljust((len(code) + 511) & ~511, b'\0')

    root_start = HFS_START + vol_blocks
    total = root_start + root_blocks
    pcount = 4 if rootfs else 3

    ddm = struct.pack('>2sHIHHIH', b'ER', 512, total, 1, 1, 0, 1)
    ddm += struct.pack('>IHH', DRV_START, len(code) // 512, 1)
    disk = bytearray(ddm.ljust(512, b'\0'))
    disk += apm_entry(pcount, 1, MAP_BLOCKS, 'Apple', 'Apple_partition_map', 0x37)
    disk += apm_entry(pcount, DRV_START, DRV_BLOCKS, 'Macintosh', 'Apple_Driver', 0x7F, code)
    disk += apm_entry(pcount, HFS_START, vol_blocks, 'the crisp boot', 'Apple_HFS', 0x37)
    if rootfs:
        disk += apm_entry(pcount, root_start, root_blocks, 'the crisp root', 'Crisp_Root', 0x37)
    disk = disk.ljust(DRV_START * 512, b'\0')
    disk += code.ljust(DRV_BLOCKS * 512, b'\0')
    disk += vol
    if rootfs:
        disk += rootfs
    return bytes(disk)


def main():
    ap = argparse.ArgumentParser(description='Build bootable the crisp OS disk images')
    ap.add_argument('--boot', required=True)
    ap.add_argument('--scsidrvr', default=None)
    ap.add_argument('--stage2', required=True)
    ap.add_argument('--kernel', required=True)
    ap.add_argument('--kernel020', default=None, help='Optional 68020 kernel for unified disk')
    ap.add_argument('--ramdisk', default=None, help='Optional crispfs RAM disk embedded in .dsk')
    ap.add_argument('--compress-ramdisk', action='store_true', help='Deflate-compress --ramdisk with CRDZ header')
    ap.add_argument('--rootfs', default=None, help='Optional crispfs root partition image')
    ap.add_argument('--dsk', required=True)
    ap.add_argument('--hda', default=None)
    a = ap.parse_args()

    boot_code = open(a.boot, 'rb').read()
    drv_bin = open(a.scsidrvr, 'rb').read() if a.scsidrvr else None
    stage2 = open(a.stage2, 'rb').read()
    kernel = open(a.kernel, 'rb').read()
    kernel020 = open(a.kernel020, 'rb').read() if a.kernel020 else None
    ramdisk = open(a.ramdisk, 'rb').read() if a.ramdisk else None
    ramdisk_raw_len = len(ramdisk) if ramdisk else 0
    if ramdisk and a.compress_ramdisk:
        c = zlib.compressobj(level=9, wbits=-15)
        comp = c.compress(ramdisk) + c.flush()
        ramdisk = struct.pack('>4sIII', b'CRDZ', len(ramdisk), len(comp), 0) + comp
    rootfs = open(a.rootfs, 'rb').read() if a.rootfs else None

    dsk, k_aligned = build_hfs_dsk(boot_code, stage2, kernel,
                                   kernel020=kernel020, ramdisk=ramdisk)
    open(a.dsk, 'wb').write(dsk)

    if a.hda:
        assert drv_bin is not None, '--scsidrvr is required when building --hda'
        hda = build_hda(dsk, drv_bin, rootfs=rootfs)
        open(a.hda, 'wb').write(hda)

    if kernel020:
        print(f'the crisp unified image: 68000={len(kernel)}B, 68020={len(kernel020)}B')
    elif ramdisk:
        if a.compress_ramdisk:
            print(f'the crisp floppy image: kernel={len(kernel)}B, ramdisk={len(ramdisk)}B CRDZ ({ramdisk_raw_len}B raw)')
        else:
            print(f'the crisp floppy image: kernel={len(kernel)}B, ramdisk={len(ramdisk)}B')
    else:
        print(f'the crisp image builder: kernel {len(kernel)} bytes ({k_aligned} aligned)')
    print(f'  wrote {a.dsk} ({len(dsk)} bytes, 800K bootable HFS floppy)')
    if a.hda:
        print(f'  wrote {a.hda} ({len(hda)} bytes, bootable SCSI hard disk with crispfs root)')


if __name__ == '__main__':
    main()
