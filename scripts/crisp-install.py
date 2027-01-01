#!/usr/bin/env python3
"""In-place persistent CRSPFS02 installer for HD10_the_crisp_apps.hda.

Non-destructively creates (if missing) and incrementally upserts binaries,
help docs, and SDK trees into an existing CRSPFS02 volume without touching
other installed apps or user files. Skips unchanged files and frees old
blocks when replacing existing files so repeated updates never leak space.
"""
import argparse
import os
import struct
import sys
import zlib

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, SCRIPT_DIR)
from mkcrispfs import BLOCK_SIZE, LABEL_OFF, LABEL_SIZE, S_IFDIR, S_IFREG, CrispFSBuilder, encode_label  # noqa: E402

S_IFLNK = 0xA000
S_IFMT = 0xF000


class CrispFSEditor:
    """In-place non-destructive CRSPFS02 editor with block reclaim on overwrite."""

    def __init__(self, path):
        self.path = path
        with open(path, 'rb') as f:
            self.img = bytearray(f.read())
        (
            magic,
            self.total_blocks,
            self.inode_count,
            self.inode_bm_blk,
            self.block_bm_blk,
            self.inode_tbl_blk,
            self.data_start_blk,
            self.free_blocks,
            self.free_inodes,
        ) = struct.unpack_from('>8sIIIIIIII', self.img, 0)
        if magic != b'CRSPFS02':
            raise RuntimeError(f'{path}: expected CRSPFS02, got {magic!r}')
        self.dirty = False

    def _get_bit(self, bm_start, idx):
        blk = bm_start + (idx // 4096)
        byte = (idx % 4096) // 8
        bit = idx % 8
        return (self.img[blk * BLOCK_SIZE + byte] >> bit) & 1

    def _set_bit(self, bm_start, idx, val):
        blk = bm_start + (idx // 4096)
        byte = (idx % 4096) // 8
        bit = idx % 8
        off = blk * BLOCK_SIZE + byte
        if val:
            self.img[off] |= (1 << bit)
        else:
            self.img[off] &= ~(1 << bit)

    def _alloc_inode(self):
        for i in range(self.inode_count):
            if not self._get_bit(self.inode_bm_blk, i):
                self._set_bit(self.inode_bm_blk, i, 1)
                self.free_inodes -= 1
                self.dirty = True
                return i + 1
        raise RuntimeError(f'{self.path}: out of inodes')

    def _alloc_block(self):
        for b in range(self.data_start_blk, self.total_blocks):
            if not self._get_bit(self.block_bm_blk, b):
                self._set_bit(self.block_bm_blk, b, 1)
                self.free_blocks -= 1
                self.img[b * BLOCK_SIZE:(b + 1) * BLOCK_SIZE] = b'\0' * BLOCK_SIZE
                self.dirty = True
                return b
        raise RuntimeError(f'{self.path}: out of data blocks')

    def _free_block(self, b):
        if b < self.data_start_blk or b >= self.total_blocks:
            return
        if self._get_bit(self.block_bm_blk, b):
            self._set_bit(self.block_bm_blk, b, 0)
            self.free_blocks += 1
            self.dirty = True

    def _inode_off(self, ino):
        idx = ino - 1
        blk = self.inode_tbl_blk + (idx // 8)
        return blk * BLOCK_SIZE + (idx % 8) * 64

    def _read_inode(self, ino):
        off = self._inode_off(ino)
        vals = struct.unpack_from('>HHIII10III', self.img, off)
        return {
            'mode': vals[0],
            'links': vals[1],
            'tindirect': vals[2],
            'size': vals[3],
            'mtime': vals[4],
            'direct': list(vals[5:15]),
            'indirect': vals[15],
            'dindirect': vals[16],
        }

    def _write_inode(self, ino, d):
        off = self._inode_off(ino)
        struct.pack_into(
            '>HHIII10III',
            self.img,
            off,
            d['mode'],
            d['links'],
            d['tindirect'],
            d['size'],
            d['mtime'],
            *d['direct'],
            d['indirect'],
            d['dindirect'],
        )
        self.dirty = True

    def _inode_get_block(self, in_d, lblk, allocate=False):
        if lblk < 10:
            if in_d['direct'][lblk] == 0:
                if not allocate:
                    return 0
                in_d['direct'][lblk] = self._alloc_block()
            return in_d['direct'][lblk]
        lblk -= 10
        if lblk < 128:
            if in_d['indirect'] == 0:
                if not allocate:
                    return 0
                in_d['indirect'] = self._alloc_block()
            off = in_d['indirect'] * BLOCK_SIZE + lblk * 4
            ptr = struct.unpack_from('>I', self.img, off)[0]
            if ptr == 0 and allocate:
                ptr = self._alloc_block()
                struct.pack_into('>I', self.img, off, ptr)
            return ptr
        lblk -= 128
        if lblk < 128 * 128:
            if in_d['dindirect'] == 0:
                if not allocate:
                    return 0
                in_d['dindirect'] = self._alloc_block()
            i1, i2 = lblk // 128, lblk % 128
            doff = in_d['dindirect'] * BLOCK_SIZE + i1 * 4
            iblk = struct.unpack_from('>I', self.img, doff)[0]
            if iblk == 0:
                if not allocate:
                    return 0
                iblk = self._alloc_block()
                struct.pack_into('>I', self.img, doff, iblk)
            off = iblk * BLOCK_SIZE + i2 * 4
            ptr = struct.unpack_from('>I', self.img, off)[0]
            if ptr == 0 and allocate:
                ptr = self._alloc_block()
                struct.pack_into('>I', self.img, off, ptr)
            return ptr
        raise RuntimeError('file too large for crisp-install.py')

    def _free_file_blocks(self, in_d):
        for i in range(10):
            if in_d['direct'][i]:
                self._free_block(in_d['direct'][i])
                in_d['direct'][i] = 0
        if in_d['indirect']:
            ib = in_d['indirect']
            for i in range(128):
                p = struct.unpack_from('>I', self.img, ib * BLOCK_SIZE + i * 4)[0]
                if p:
                    self._free_block(p)
            self._free_block(ib)
            in_d['indirect'] = 0
        if in_d['dindirect']:
            db = in_d['dindirect']
            for i in range(128):
                ib = struct.unpack_from('>I', self.img, db * BLOCK_SIZE + i * 4)[0]
                if ib:
                    for j in range(128):
                        p = struct.unpack_from('>I', self.img, ib * BLOCK_SIZE + j * 4)[0]
                        if p:
                            self._free_block(p)
                    self._free_block(ib)
            self._free_block(db)
            in_d['dindirect'] = 0
        in_d['size'] = 0

    def _read_file_bytes(self, ino):
        in_d = self._read_inode(ino)
        size = in_d['size']
        out = bytearray()
        nblks = (size + 511) // 512
        for lblk in range(nblks):
            pblk = self._inode_get_block(in_d, lblk, allocate=False)
            if pblk == 0:
                out.extend(b'\0' * 512)
            else:
                out.extend(self.img[pblk * BLOCK_SIZE:(pblk + 1) * BLOCK_SIZE])
        return bytes(out[:size])

    def _dir_lookup(self, dir_ino, name):
        in_d = self._read_inode(dir_ino)
        want = name.encode('ascii')
        nblks = (in_d['size'] + 511) // 512
        for b in range(nblks):
            pblk = self._inode_get_block(in_d, b, allocate=False)
            if pblk == 0:
                continue
            base = pblk * BLOCK_SIZE
            off = 0
            while off < BLOCK_SIZE:
                rec_len, slot_ino, ftype, nlen = struct.unpack_from('>HHBB', self.img, base + off)
                if rec_len < 8 or (rec_len & 1) or off + rec_len > BLOCK_SIZE:
                    break
                if slot_ino != 0 and nlen == len(want):
                    if self.img[base + off + 6:base + off + 6 + nlen] == want:
                        return slot_ino, ftype
                off += rec_len
        return 0, 0

    def _dir_write(self, base, off, rec_len, ino, ftype, nb):
        nlen = len(nb)
        self.img[base + off:base + off + rec_len] = b'\0' * rec_len
        struct.pack_into('>HHBB', self.img, base + off, rec_len, ino, ftype, nlen)
        if nlen:
            self.img[base + off + 6:base + off + 6 + nlen] = nb

    def _dir_add(self, dir_ino, name, child_ino, ftype):
        in_d = self._read_inode(dir_ino)
        nb = name.encode('ascii')
        need = ((6 + len(nb)) + 1) & ~1
        nblks = (in_d['size'] + 511) // 512
        for b in range(nblks):
            pblk = self._inode_get_block(in_d, b, allocate=False)
            if pblk == 0:
                continue
            base = pblk * BLOCK_SIZE
            off = 0
            while off < BLOCK_SIZE:
                rec_len, slot_ino, _, nlen = struct.unpack_from('>HHBB', self.img, base + off)
                if rec_len < 8 or (rec_len & 1) or off + rec_len > BLOCK_SIZE:
                    break
                if slot_ino == 0 and rec_len >= need:
                    leftover = rec_len - need
                    used = need if leftover >= 8 else rec_len
                    self._dir_write(base, off, used, child_ino, ftype, nb)
                    if used < rec_len:
                        self._dir_write(base, off + used, leftover, 0, 0, b'')
                    self.dirty = True
                    return
                if slot_ino != 0:
                    actual = ((6 + nlen) + 1) & ~1
                    slack = rec_len - actual
                    if slack >= need:
                        struct.pack_into('>H', self.img, base + off, actual)
                        self._dir_write(base, off + actual, slack, child_ino, ftype, nb)
                        self.dirty = True
                        return
                off += rec_len
        pblk = self._inode_get_block(in_d, nblks, allocate=True)
        in_d['size'] = (nblks + 1) * BLOCK_SIZE
        base = pblk * BLOCK_SIZE
        used = need if BLOCK_SIZE - need >= 8 else BLOCK_SIZE
        self._dir_write(base, 0, used, child_ino, ftype, nb)
        if used < BLOCK_SIZE:
            self._dir_write(base, used, BLOCK_SIZE - used, 0, 0, b'')
        self._write_inode(dir_ino, in_d)

    def _resolve_parent(self, path):
        parts = [p for p in path.split('/') if p]
        if not parts:
            return 0, None
        cur = 1
        for part in parts[:-1]:
            child, ftype = self._dir_lookup(cur, part)
            if not child:
                return 0, None
            cur = child
        return cur, parts[-1]

    def _dir_remove(self, dir_ino, name):
        in_d = self._read_inode(dir_ino)
        want = name.encode('ascii')
        nblks = (in_d['size'] + 511) // 512
        for b in range(nblks):
            pblk = self._inode_get_block(in_d, b, allocate=False)
            if pblk == 0:
                continue
            base = pblk * BLOCK_SIZE
            off = 0
            while off < BLOCK_SIZE:
                rec_len, slot_ino, ftype, nlen = struct.unpack_from('>HHBB', self.img, base + off)
                if rec_len < 8 or (rec_len & 1) or off + rec_len > BLOCK_SIZE:
                    break
                if slot_ino != 0 and nlen == len(want):
                    if self.img[base + off + 6:base + off + 6 + nlen] == want:
                        struct.pack_into('>H', self.img, base + off + 2, 0)
                        self.dirty = True
                        return slot_ino, ftype
                off += rec_len
        return 0, 0

    def _free_inode(self, ino):
        idx = ino - 1
        if idx < 0 or idx >= self.inode_count:
            return
        if self._get_bit(self.inode_bm_blk, idx):
            self._set_bit(self.inode_bm_blk, idx, 0)
            self.free_inodes += 1
            self.dirty = True

    def read_file(self, dst_path):
        parent_ino, leaf = self._resolve_parent(dst_path)
        if not parent_ino or not leaf:
            return None
        ino, ftype = self._dir_lookup(parent_ino, leaf)
        if not ino or ftype != 1:
            return None
        return self._read_file_bytes(ino)

    def unlink_file(self, dst_path):
        parent, name = self._resolve_parent(dst_path)
        if not parent or not name:
            return False
        ino, ftype = self._dir_lookup(parent, name)
        if not ino:
            return False
        in_d = self._read_inode(ino)
        if in_d['mode'] & S_IFDIR:
            raise RuntimeError(f'{self.path}: refusing to delete directory {dst_path}')
        self._dir_remove(parent, name)
        self._free_file_blocks(in_d)
        in_d['links'] = 0
        in_d['mode'] = 0
        self._write_inode(ino, in_d)
        self._free_inode(ino)
        return True

    def mkdir_p(self, path):
        cur = 1
        for part in [p for p in path.split('/') if p]:
            child, ftype = self._dir_lookup(cur, part)
            if child:
                cur = child
                continue
            ino = self._alloc_inode()
            in_d = {
                'mode': S_IFDIR | 0o755,
                'links': 2,
                'tindirect': 0,
                'size': 0,
                'mtime': 0,
                'direct': [0] * 10,
                'indirect': 0,
                'dindirect': 0,
            }
            self._write_inode(ino, in_d)
            self._dir_add(ino, '.', ino, 2)
            self._dir_add(ino, '..', cur, 2)
            self._dir_add(cur, part, ino, 2)
            cur = ino
        return cur

    def upsert_file(self, dst_path, data):
        parts = [p for p in dst_path.split('/') if p]
        parent = self.mkdir_p('/'.join(parts[:-1]))
        name = parts[-1]
        ino, _ = self._dir_lookup(parent, name)
        if ino:
            in_d = self._read_inode(ino)
            if (in_d['mode'] & S_IFMT) == S_IFREG and self._read_file_bytes(ino) == data:
                return False
            if (in_d['mode'] & S_IFMT) != S_IFREG:
                self.unlink_file(dst_path)
                ino = 0
            else:
                self._free_file_blocks(in_d)
        if not ino:
            ino = self._alloc_inode()
            in_d = {
                'mode': S_IFREG | 0o644,
                'links': 1,
                'tindirect': 0,
                'size': 0,
                'mtime': 0,
                'direct': [0] * 10,
                'indirect': 0,
                'dindirect': 0,
            }
            self._write_inode(ino, in_d)
            self._dir_add(parent, name, ino, 1)

        in_d['size'] = len(data)
        for lblk in range((len(data) + 511) // 512):
            pblk = self._inode_get_block(in_d, lblk, allocate=True)
            chunk = data[lblk * 512:(lblk + 1) * 512]
            base = pblk * BLOCK_SIZE
            self.img[base:base + len(chunk)] = chunk
            if len(chunk) < BLOCK_SIZE:
                self.img[base + len(chunk):base + BLOCK_SIZE] = b'\0' * (BLOCK_SIZE - len(chunk))
        self._write_inode(ino, in_d)
        return True

    def upsert_symlink(self, dst_path, target):
        parts = [p for p in dst_path.split('/') if p]
        parent = self.mkdir_p('/'.join(parts[:-1]))
        name = parts[-1]
        data = target.encode('ascii')
        ino, _ = self._dir_lookup(parent, name)
        if ino:
            in_d = self._read_inode(ino)
            if (in_d['mode'] & S_IFMT) == S_IFLNK and self._read_file_bytes(ino) == data:
                return False
            self.unlink_file(dst_path)
        ino = self._alloc_inode()
        in_d = {
            'mode': S_IFLNK | 0o777,
            'links': 1,
            'tindirect': 0,
            'size': 0,
            'mtime': 0,
            'direct': [0] * 10,
            'indirect': 0,
            'dindirect': 0,
        }
        self._write_inode(ino, in_d)
        self._dir_add(parent, name, ino, 3)
        in_d['size'] = len(data)
        for lblk in range((len(data) + 511) // 512):
            pblk = self._inode_get_block(in_d, lblk, allocate=True)
            chunk = data[lblk * 512:(lblk + 1) * 512]
            base = pblk * BLOCK_SIZE
            self.img[base:base + len(chunk)] = chunk
            if len(chunk) < BLOCK_SIZE:
                self.img[base + len(chunk):base + BLOCK_SIZE] = b'\0' * (BLOCK_SIZE - len(chunk))
        self._write_inode(ino, in_d)
        return True

    def set_label(self, label):
        field = encode_label(label)
        if self.img[LABEL_OFF:LABEL_OFF + LABEL_SIZE] != field:
            self.img[LABEL_OFF:LABEL_OFF + LABEL_SIZE] = field
            self.dirty = True

    def save(self):
        if not self.dirty:
            return
        struct.pack_into(
            '>8sIIIIIIII',
            self.img,
            0,
            b'CRSPFS02',
            self.total_blocks,
            self.inode_count,
            self.inode_bm_blk,
            self.block_bm_blk,
            self.inode_tbl_blk,
            self.data_start_blk,
            self.free_blocks,
            self.free_inodes,
        )
        with open(self.path, 'wb') as f:
            f.write(self.img)
        self.dirty = False


def ensure_image(path, blocks, inodes, reset=False):
    need_create = reset or not os.path.isfile(path)
    if not need_create:
        with open(path, 'rb') as f:
            if f.read(8) != b'CRSPFS02':
                need_create = True
    if need_create:
        os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
        fs = CrispFSBuilder(total_blocks=blocks, inode_count=inodes)
        fs.mkdir(1, 'bin')
        fs.mkdir(1, 'bin020')
        etc = fs.mkdir(1, 'etc')
        fs.mkdir(etc, 'help')
        raw = fs.finalize()
        with open(path, 'wb') as f:
            f.write(raw)
        print(f'crisp-install: formatted {path} ({len(raw) // 1024} KB, {blocks} blocks, CRSPFS02)')


def main():
    ap = argparse.ArgumentParser(description='Incrementally upsert files into a persistent CRSPFS02 apps image')
    ap.add_argument('--hda', required=True, help='Path to HD10_the_crisp_apps.hda')
    ap.add_argument('--blocks', type=int, default=16384, help='Total 512B blocks when creating (default 16384 = 8 MB)')
    ap.add_argument('--inodes', type=int, default=1024, help='Total inodes when creating (default 1024)')
    ap.add_argument('--reset', action='store_true', help='Format a fresh image before installing')
    ap.add_argument('--put', action='append', default=[], help='Install file as HOST_FILE:DST_PATH')
    ap.add_argument('--put-dir', action='append', default=[], help='Install directory tree as HOST_DIR:DST_DIR')
    ap.add_argument('--delete', action='append', default=[], help='Remove a file from the image if present')
    ap.add_argument('--symlink', action='append', default=[], help='Install symlink as TARGET:DST_PATH')
    ap.add_argument('--label', default=None, help='Volume name shown by Disk Utility (up to 31 characters)')
    ap.add_argument('--ota-manifest-prefix', default=None,
                    help='Record installed files in /etc/ota.manifest prefixed with this mount point (e.g. /apps)')
    a = ap.parse_args()

    ensure_image(a.hda, a.blocks, a.inodes, reset=a.reset)
    ed = CrispFSEditor(a.hda)
    if a.label is not None:
        ed.set_label(a.label)
    updated = 0
    skipped = 0
    deleted = 0

    manifest = {}
    if a.ota_manifest_prefix is not None:
        prefix = a.ota_manifest_prefix.rstrip('/')
        raw_m = ed.read_file('/etc/ota.manifest')
        if raw_m is not None:
            for line in raw_m.decode('ascii', errors='ignore').splitlines():
                parts = line.split()
                if len(parts) == 3:
                    manifest[parts[0]] = (parts[1], parts[2])

    for dst in a.delete:
        if ed.unlink_file(dst):
            deleted += 1
        if a.ota_manifest_prefix is not None:
            manifest.pop(prefix + '/' + dst.lstrip('/'), None)

    for spec in a.put:
        src, dst = spec.split(':', 1)
        if not os.path.isfile(src):
            continue
        with open(src, 'rb') as f:
            data = f.read()
        if ed.upsert_file(dst, data):
            updated += 1
        else:
            skipped += 1
        if a.ota_manifest_prefix is not None:
            manifest[prefix + '/' + dst.lstrip('/')] = (str(len(data)), f'{zlib.crc32(data) & 0xFFFFFFFF:08x}')

    for spec in a.put_dir:
        src_dir, dst_dir = spec.split(':', 1)
        if not os.path.isdir(src_dir):
            continue
        for root, dirs, files in os.walk(src_dir):
            dirs[:] = sorted(d for d in dirs if not d.startswith('.'))
            rel_root = os.path.relpath(root, src_dir)
            for fname in sorted(files):
                if fname.startswith('.'):
                    continue
                src_path = os.path.join(root, fname)
                rel = fname if rel_root == '.' else os.path.join(rel_root, fname)
                dst_path = dst_dir.rstrip('/') + '/' + rel.replace(os.sep, '/')
                with open(src_path, 'rb') as f:
                    data = f.read()
                if ed.upsert_file(dst_path, data):
                    updated += 1
                else:
                    skipped += 1
                if a.ota_manifest_prefix is not None:
                    manifest[prefix + '/' + dst_path.lstrip('/')] = (str(len(data)), f'{zlib.crc32(data) & 0xFFFFFFFF:08x}')

    for spec in a.symlink:
        target, dst = spec.split(':', 1)
        if ed.upsert_symlink(dst, target):
            updated += 1
        else:
            skipped += 1

    if a.ota_manifest_prefix is not None and manifest:
        m_text = ''.join(f'{p} {sz} {crc}\n' for p, (sz, crc) in sorted(manifest.items()))
        ed.upsert_file('/etc/ota.manifest', m_text.encode('ascii'))

    ed.save()
    extra = f', {deleted} deleted' if deleted else ''
    print(f'crisp-install: {a.hda}: {updated} updated, {skipped} unchanged{extra} ({ed.free_blocks * 512 // 1024} KB free)')


if __name__ == '__main__':
    main()
