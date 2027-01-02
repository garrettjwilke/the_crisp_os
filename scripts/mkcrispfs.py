#!/usr/bin/env python3
"""the crisp filesystem (crispfs) — host image creator (mkcrispfs.py).

Formats a clean big-endian crispfs (CRSPFS02) partition image pre-populated
with the Unix directory hierarchy (/, /bin, /dev, /etc, /home, /mnt, /tmp)
and initial system files.
"""
import argparse
import struct
import zlib

BLOCK_SIZE = 512
S_IFDIR = 0x4000
S_IFREG = 0x8000


LABEL_OFF = 40   # crisp_sb_t.label in src/kernel/fs/crispfs.c
LABEL_SIZE = 32


def encode_label(label):
    """Return the 32-byte superblock volume name field."""
    label = label or ''
    if len(label) >= LABEL_SIZE or any(not ' ' <= c <= '~' for c in label):
        raise SystemExit(f'volume label must be at most {LABEL_SIZE - 1} printable ASCII characters: {label!r}')
    raw = label.encode('ascii')
    return raw.ljust(LABEL_SIZE, b'\0')


def label_existing(path, label):
    """Name an existing volume in place, leaving its contents alone."""
    field = encode_label(label)
    with open(path, 'r+b') as f:
        sb = f.read(LABEL_OFF + LABEL_SIZE)
        if sb[:8] != b'CRSPFS02':
            raise SystemExit(f'{path}: not a CRSPFS02 volume')
        if sb[LABEL_OFF:] != field:
            f.seek(LABEL_OFF)
            f.write(field)
            print(f'mkcrispfs: named {path} "{label}"')


class CrispFSBuilder:
    def __init__(self, total_blocks=8192, inode_count=512):
        self.total_blocks = total_blocks
        self.inode_count = inode_count

        self.inode_bm_blk = 1
        self.inode_bm_blks = (inode_count + 4095) // 4096
        self.block_bm_blk = self.inode_bm_blk + self.inode_bm_blks
        self.block_bm_blks = (total_blocks + 4095) // 4096
        self.inode_tbl_blk = self.block_bm_blk + self.block_bm_blks
        self.inode_tbl_blks = (inode_count + 7) // 8
        self.data_start_blk = self.inode_tbl_blk + self.inode_tbl_blks

        self.img = bytearray(total_blocks * BLOCK_SIZE)
        self.label = ''
        self.used_inodes = set()
        self.used_blocks = set(range(self.data_start_blk))

        # Mark metadata blocks in block bitmap
        for b in range(self.data_start_blk):
            self._set_bit(self.block_bm_blk, b)

        # Inode 1 = root directory '/'
        root_ino = self._alloc_inode()
        assert root_ino == 1
        self.inodes = {}
        self.inodes[1] = {'mode': S_IFDIR | 0o755, 'links': 2, 'size': 0, 'direct': [0] * 10, 'indirect': 0, 'dindirect': 0, 'tindirect': 0}
        self._dir_add(1, '.', 1, 2)
        self._dir_add(1, '..', 1, 2)

    def _set_bit(self, bm_start, idx):
        blk = bm_start + (idx // 4096)
        byte = (idx % 4096) // 8
        bit = idx % 8
        self.img[blk * BLOCK_SIZE + byte] |= (1 << bit)

    def _alloc_inode(self):
        for i in range(self.inode_count):
            if (i + 1) not in self.used_inodes:
                self.used_inodes.add(i + 1)
                self._set_bit(self.inode_bm_blk, i)
                return i + 1
        raise RuntimeError('out of inodes')

    def _alloc_block(self):
        for b in range(self.data_start_blk, self.total_blocks):
            if b not in self.used_blocks:
                self.used_blocks.add(b)
                self._set_bit(self.block_bm_blk, b)
                return b
        raise RuntimeError('out of data blocks')

    def _inode_get_block(self, ino, lblk):
        in_d = self.inodes[ino]
        if lblk < 10:
            if in_d['direct'][lblk] == 0:
                in_d['direct'][lblk] = self._alloc_block()
            return in_d['direct'][lblk]
        lblk -= 10
        if lblk < 128:
            if in_d['indirect'] == 0:
                in_d['indirect'] = self._alloc_block()
            iblk = in_d['indirect']
            off = iblk * BLOCK_SIZE + lblk * 4
            ptr = struct.unpack_from('>I', self.img, off)[0]
            if ptr == 0:
                ptr = self._alloc_block()
                struct.pack_into('>I', self.img, off, ptr)
            return ptr
        lblk -= 128
        if lblk < 128 * 128:
            if in_d['dindirect'] == 0:
                in_d['dindirect'] = self._alloc_block()
            i1 = lblk // 128
            i2 = lblk % 128
            dblk = in_d['dindirect']
            doff = dblk * BLOCK_SIZE + i1 * 4
            iblk = struct.unpack_from('>I', self.img, doff)[0]
            if iblk == 0:
                iblk = self._alloc_block()
                struct.pack_into('>I', self.img, doff, iblk)
            off = iblk * BLOCK_SIZE + i2 * 4
            ptr = struct.unpack_from('>I', self.img, off)[0]
            if ptr == 0:
                ptr = self._alloc_block()
                struct.pack_into('>I', self.img, off, ptr)
            return ptr
        lblk -= 128 * 128
        if lblk >= 128 * 128 * 128:
            raise RuntimeError('file too large for crispfs')
        if in_d.get('tindirect', 0) == 0:
            in_d['tindirect'] = self._alloc_block()
        i0 = lblk // (128 * 128)
        rem = lblk % (128 * 128)
        i1 = rem // 128
        i2 = rem % 128
        tblk = in_d['tindirect']
        toff = tblk * BLOCK_SIZE + i0 * 4
        dblk = struct.unpack_from('>I', self.img, toff)[0]
        if dblk == 0:
            dblk = self._alloc_block()
            struct.pack_into('>I', self.img, toff, dblk)
        doff = dblk * BLOCK_SIZE + i1 * 4
        iblk = struct.unpack_from('>I', self.img, doff)[0]
        if iblk == 0:
            iblk = self._alloc_block()
            struct.pack_into('>I', self.img, doff, iblk)
        off = iblk * BLOCK_SIZE + i2 * 4
        ptr = struct.unpack_from('>I', self.img, off)[0]
        if ptr == 0:
            ptr = self._alloc_block()
            struct.pack_into('>I', self.img, off, ptr)
        return ptr

    def _dirent_need(self, name_len):
        n = 6 + name_len
        return (n + 1) & ~1

    def _dir_write(self, base, off, rec_len, ino, ftype, name_bytes):
        nlen = len(name_bytes)
        self.img[base + off:base + off + rec_len] = b'\0' * rec_len
        struct.pack_into('>HHBB', self.img, base + off, rec_len, ino, ftype, nlen)
        if nlen:
            self.img[base + off + 6:base + off + 6 + nlen] = name_bytes

    def _dir_add(self, dir_ino, name, child_ino, ftype):
        in_d = self.inodes[dir_ino]
        nb = name.encode('ascii')
        if not nb or len(nb) > 255:
            raise RuntimeError('invalid directory name')
        need = self._dirent_need(len(nb))
        nblks = (in_d['size'] + 511) // 512
        for b in range(nblks):
            pblk = self._inode_get_block(dir_ino, b)
            base = pblk * BLOCK_SIZE
            off = 0
            while off < BLOCK_SIZE:
                rec_len = struct.unpack_from('>H', self.img, base + off)[0]
                if rec_len == 0:
                    remain = BLOCK_SIZE - off
                    if remain >= need:
                        used = need if remain - need >= 8 else remain
                        self._dir_write(base, off, used, child_ino, ftype, nb)
                        if used < remain:
                            self._dir_write(base, off + used, remain - used, 0, 0, b'')
                        return
                    break
                if rec_len < 8 or (rec_len & 1) or off + rec_len > BLOCK_SIZE:
                    break
                slot_ino = struct.unpack_from('>H', self.img, base + off + 2)[0]
                if slot_ino == 0 and rec_len >= need:
                    leftover = rec_len - need
                    used = need if leftover >= 8 else rec_len
                    self._dir_write(base, off, used, child_ino, ftype, nb)
                    if used < rec_len:
                        self._dir_write(base, off + used, leftover, 0, 0, b'')
                    return
                off += rec_len
        pblk = self._inode_get_block(dir_ino, nblks)
        in_d['size'] = (nblks + 1) * BLOCK_SIZE
        base = pblk * BLOCK_SIZE
        used = need if BLOCK_SIZE - need >= 8 else BLOCK_SIZE
        self._dir_write(base, 0, used, child_ino, ftype, nb)
        if used < BLOCK_SIZE:
            self._dir_write(base, used, BLOCK_SIZE - used, 0, 0, b'')

    def mkdir(self, parent_ino, name):
        ino = self._alloc_inode()
        self.inodes[ino] = {'mode': S_IFDIR | 0o755, 'links': 2, 'size': 0, 'direct': [0] * 10, 'indirect': 0, 'dindirect': 0, 'tindirect': 0}
        self._dir_add(ino, '.', ino, 2)
        self._dir_add(ino, '..', parent_ino, 2)
        self._dir_add(parent_ino, name, ino, 2)
        return ino

    def add_file(self, parent_ino, name, data):
        if isinstance(data, str):
            data = data.encode('ascii')
        ino = self._alloc_inode()
        self.inodes[ino] = {'mode': S_IFREG | 0o644, 'links': 1, 'size': len(data), 'direct': [0] * 10, 'indirect': 0, 'dindirect': 0, 'tindirect': 0}
        for lblk in range((len(data) + 511) // 512):
            pblk = self._inode_get_block(ino, lblk)
            chunk = data[lblk * 512:(lblk + 1) * 512]
            self.img[pblk * BLOCK_SIZE:pblk * BLOCK_SIZE + len(chunk)] = chunk
        self._dir_add(parent_ino, name, ino, 1)
        return ino

    def finalize(self):
        # Write superblock (block 0)
        free_blocks = self.total_blocks - len(self.used_blocks)
        free_inodes = self.inode_count - len(self.used_inodes)
        struct.pack_into('>8sIIIIIIII', self.img, 0,
                         b'CRSPFS02',
                         self.total_blocks,
                         self.inode_count,
                         self.inode_bm_blk,
                         self.block_bm_blk,
                         self.inode_tbl_blk,
                         self.data_start_blk,
                         free_blocks,
                         free_inodes)
        self.img[LABEL_OFF:LABEL_OFF + LABEL_SIZE] = encode_label(self.label)

        # Write all inodes into inode table
        for ino, d in self.inodes.items():
            idx = ino - 1
            blk = self.inode_tbl_blk + (idx // 8)
            off = blk * BLOCK_SIZE + (idx % 8) * 64
            struct.pack_into('>HHIII10III', self.img, off,
                             d['mode'], d['links'], d.get('tindirect', 0),
                             d['size'], 0,
                             *d['direct'], d['indirect'], d.get('dindirect', 0))
        return bytes(self.img)


def main():
    import os
    ap = argparse.ArgumentParser(description='Create a crispfs partition image')
    ap.add_argument('--out', required=True)
    ap.add_argument('--blocks', type=int, default=8192, help='Total 512B blocks (default 8192 = 4 MB)')
    ap.add_argument('--inodes', type=int, default=512, help='Total inodes (default 512)')
    ap.add_argument('--bin-dir', action='append', default=None, help='Directory of compiled 68000 CRX1 binaries to install in /bin (repeatable)')
    ap.add_argument('--bin020-dir', default=None, help='Optional directory of 68020 CRX1 binaries to install in /bin020')
    ap.add_argument('--help-dir', default=None, help='Directory of builtin help-thingy .md pages (docs/help)')
    ap.add_argument('--apps-dir', default=None, help='Directory of app folders (src/apps) containing help.md')
    ap.add_argument('--ports-dir', default=None, help='Directory of port folders (ports/) containing help.md')
    ap.add_argument('--fonts-dir', default=None, help='Directory of compiled .cfnt files to install in /etc/fonts')
    ap.add_argument('--include-bins', default=None, help='Comma-separated allowlist of /bin names to include')
    ap.add_argument('--no-ota', action='store_true', help='Omit /etc/ota.manifest to save space (e.g. floppy builds)')
    ap.add_argument('--seed-home', default=None, help='Pre-create /home/<user> with XDG layout and boot_desktop=1')
    ap.add_argument('--home-ready', action='store_true', help='Mark /home on rootfs as ready for first-boot user setup (unified image)')
    ap.add_argument('--empty', action='store_true', help='Create an empty crispfs volume (e.g. for HD20_the_crisp_home.hda)')
    ap.add_argument('--tree', default=None, help='Populate volume root recursively from a host directory (used with --empty)')
    ap.add_argument('--label', default='', help='Volume name shown by Disk Utility (up to 31 characters)')
    ap.add_argument('--relabel', action='store_true', help='Only set --label on the existing --out volume')
    a = ap.parse_args()

    if a.relabel:
        label_existing(a.out, a.label)
        return
    encode_label(a.label)
    fs = CrispFSBuilder(total_blocks=a.blocks, inode_count=a.inodes)
    fs.label = a.label
    def add_tree(parent_ino, host_dir):
        for entry in sorted(os.listdir(host_dir)):
            if entry.startswith('.'):
                continue
            full = os.path.join(host_dir, entry)
            if os.path.isdir(full):
                sub_ino = fs.mkdir(parent_ino, entry)
                add_tree(sub_ino, full)
            elif os.path.isfile(full):
                fs.add_file(parent_ino, entry, open(full, 'rb').read())

    if a.empty:
        if a.tree and os.path.isdir(a.tree):
            add_tree(1, a.tree)
        raw = fs.finalize()
        open(a.out, 'wb').write(raw)
        kind = f'from {a.tree}' if a.tree else 'empty'
        print(f'mkcrispfs: wrote {kind} {a.out} ({len(raw) // 1024} KB, {a.blocks} blocks, crispfs)')
        return

    bin_dir = fs.mkdir(1, 'bin')
    fs.mkdir(1, 'dev')
    etc = fs.mkdir(1, 'etc')
    home = fs.mkdir(1, 'home')
    fs.mkdir(1, 'apps')
    fs.mkdir(1, 'mnt')
    fs.mkdir(1, 'tmp')
    if a.tree and os.path.isdir(a.tree):
        add_tree(1, a.tree)

    ota_manifest = []
    def record_ota(rpath, data):
        b = data.encode('utf-8') if isinstance(data, str) else data
        ota_manifest.append(f'{rpath} {len(b)} {zlib.crc32(b) & 0xFFFFFFFF:08x}\n')

    include_bins = None
    if a.include_bins:
        include_bins = set(x.strip() for x in a.include_bins.split(',') if x.strip())

    gui_apps = []
    installed_bins = set()
    for bdir in a.bin_dir or []:
        if not bdir or not os.path.isdir(bdir):
            continue
        for name in sorted(os.listdir(bdir)):
            if include_bins is not None and name not in include_bins:
                continue
            if name in installed_bins:
                continue
            full = os.path.join(bdir, name)
            if os.path.isfile(full):
                raw_bin = open(full, 'rb').read()
                fs.add_file(bin_dir, name, raw_bin)
                installed_bins.add(name)
                record_ota(f'/bin/{name}', raw_bin)
                if len(raw_bin) >= 32 and raw_bin[:4] == b'CRX1':
                    flags = struct.unpack_from('>I', raw_bin, 28)[0]
                    if flags == 1 and name != 'crisp-setup':
                        gui_apps.append(f'{name} /bin/{name}\n')
    if gui_apps:
        fs.add_file(etc, 'gui_apps', ''.join(gui_apps))

    if a.bin020_dir and os.path.isdir(a.bin020_dir):
        bin020_dir = fs.mkdir(1, 'bin020')
        for name in sorted(os.listdir(a.bin020_dir)):
            full = os.path.join(a.bin020_dir, name)
            if os.path.isfile(full):
                raw_bin = open(full, 'rb').read()
                fs.add_file(bin020_dir, name, raw_bin)
                record_ota(f'/bin020/{name}', raw_bin)

    # Install help-thingy pages into /etc/help/
    help_dir = fs.mkdir(etc, 'help')
    installed_help = set()
    if a.help_dir and os.path.isdir(a.help_dir):
        for name in sorted(os.listdir(a.help_dir)):
            if name.endswith('.md'):
                full = os.path.join(a.help_dir, name)
                if os.path.isfile(full):
                    raw_h = open(full, 'rb').read()
                    fs.add_file(help_dir, name, raw_h)
                    record_ota(f'/etc/help/{name}', raw_h)
                    installed_help.add(name)
    if a.apps_dir and os.path.isdir(a.apps_dir):
        for app_name in sorted(os.listdir(a.apps_dir)):
            hpath = os.path.join(a.apps_dir, app_name, 'help.md')
            fname = f'{app_name}.md'
            if os.path.isfile(hpath) and fname not in installed_help:
                raw_h = open(hpath, 'rb').read()
                fs.add_file(help_dir, fname, raw_h)
                record_ota(f'/etc/help/{fname}', raw_h)
                installed_help.add(fname)
    if a.ports_dir and os.path.isdir(a.ports_dir):
        for app_name in sorted(os.listdir(a.ports_dir)):
            hpath = os.path.join(a.ports_dir, app_name, 'help.md')
            fname = f'{app_name}.md'
            built = (not a.bin_dir) or any(
                os.path.isfile(os.path.join(bdir, app_name))
                for bdir in a.bin_dir if bdir)
            if os.path.isfile(hpath) and fname not in installed_help and built:
                raw_h = open(hpath, 'rb').read()
                fs.add_file(help_dir, fname, raw_h)
                record_ota(f'/etc/help/{fname}', raw_h)
                installed_help.add(fname)

    # Install compiled .cfnt fonts into /etc/fonts/
    fonts_dir = fs.mkdir(etc, 'fonts')
    if a.fonts_dir and os.path.isdir(a.fonts_dir):
        for name in sorted(os.listdir(a.fonts_dir)):
            if name.endswith('.cfnt'):
                full = os.path.join(a.fonts_dir, name)
                if os.path.isfile(full):
                    fs.add_file(fonts_dir, name, open(full, 'rb').read())

    fs.add_file(etc, 'mime.conf',
                '# /etc/mime.conf - system MIME associations\n'
                'text/plain=/bin/crisp-text-edit\n'
                'text/x-shellscript=/bin/sh\n'
                'application/x-crisp-exec=/bin/sh\n'
                'application/epub+zip=/apps/bin/crisp-book\n')
    fs.add_file(etc, 'floppy_apps',
                '# Optional floppy app catalog\n'
                '# Column format: app-name|floppy-label|/path/inside/floppy\n'
                '# On a floppy volume itself, /etc/floppy_apps may list apps\n'
                '# with two fields: app-name|/path/inside/floppy\n')
    motd_path = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                             'docs', 'motd.txt')
    if os.path.isfile(motd_path):
        motd_text = open(motd_path, 'r', encoding='ascii').read()
    else:
        motd_text = 'Welcome to the crisp OS!\n'
    fs.add_file(etc, 'motd', motd_text)
    record_ota('/etc/motd', motd_text)
    if not a.no_ota:
        fs.add_file(etc, 'ota.manifest', ''.join(sorted(ota_manifest)))
    fs.add_file(etc, 'hostname', 'the-crisp\n')
    fs.add_file(etc, 'crisp.conf',
                '# the crisp OS configuration\n'
                'os=the crisp\n'
                'arch=m68k\n'
                'rootfs=crispfs\n'
                'console=fb0\n')
    fs.add_file(etc, 'mounts',
                '# the crisp OS - automatic boot mounts\n'
                '# Reverse SCSI map: HD60=OS, HD50=Apps, HD40=Home, HD30=Wiki, HD20=Mac, NE00=Net\n'
                '# Format: <device> <mountpoint> [fstype]\n'
                '/dev/sd5  /apps  crispfs\n'
                '/dev/sd4  /home  crispfs\n'
                '/dev/sd3  /wiki  fat\n'
                '# Fallback slots for headless nugget_debug (--scsi0..3 only):\n'
                '/dev/sd1  /apps  crispfs\n'
                '/dev/sd2  /home  crispfs\n')
    fs.add_file(etc, 'rc',
                '# /etc/rc - the crisp OS boot script\n'
                'echo "rc: system ready"\n')
    fs.add_file(etc, 'demo.sh',
                '# the crisp POSIX sh demo script\n'
                'echo "Running demo.sh on $OS ($SHELL)"\n'
                'echo "PATH=$PATH"\n'
                '[ -f /etc/motd ] && echo "Found /etc/motd!"\n'
                'free\n')
    fs.add_file(home, 'README',
                'the crisp OS quick start:\n'
                '  ls -l /\n'
                '  cat /etc/crisp.conf | grep root\n'
                '  echo hello > /tmp/hi.txt\n'
                '  cat /tmp/hi.txt | wc\n'
                '  ls -l /dev\n'
                '  mount /dev/sd1 /mnt\n'
                '  df\n')

    if a.home_ready:
        fs.add_file(home, '.crisp_home_ready', 'unified\n')

    if a.seed_home:
        uname = a.seed_home.strip()
        fs.add_file(home, '.crisp_user', uname + '\n')
        uhome = fs.mkdir(home, uname)
        ucfg = fs.mkdir(uhome, '.config')
        udesk = fs.mkdir(ucfg, 'desktop')
        fs.add_file(udesk, 'prefs', 'boot_desktop=1\n')
        fs.add_file(udesk, 'dock',
                    '/bin/crisp-terminal\n'
                    '/bin/crisp-files\n'
                    '/bin/crisp-text-edit\n'
                    '/bin/crisp-settings\n'
                    '/bin/crisp-disk\n'
                    '/bin/crisp-browser\n'
                    '/bin/crisp-monitor\n'
                    f'/home/{uname}/Documents\n')
        ulocal = fs.mkdir(uhome, '.local')
        fs.mkdir(ulocal, 'bin')
        ushare = fs.mkdir(ulocal, 'share')
        fs.mkdir(ushare, 'Trash')
        fs.mkdir(uhome, '.cache')
        udocs = fs.mkdir(uhome, 'Documents')
        fs.add_file(udocs, 'Welcome.txt',
                    'Welcome to the crisp OS (Single-Floppy Edition)!\n\n'
                    'Everything is running from an 800K floppy RAM disk.\n'
                    'Press Cmd-Q on the desktop to drop to /bin/sh.\n')

    raw = fs.finalize()
    open(a.out, 'wb').write(raw)
    print(f'mkcrispfs: wrote {a.out} ({len(raw) // 1024} KB, {a.blocks} blocks, crispfs)')


if __name__ == '__main__':
    main()
