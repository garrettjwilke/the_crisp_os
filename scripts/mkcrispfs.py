#!/usr/bin/env python3
"""the crisp filesystem (crispfs) — host image creator (mkcrispfs.py).

Formats a clean big-endian crispfs (CRSPFS01) partition image pre-populated
with the Unix directory hierarchy (/, /bin, /dev, /etc, /home, /mnt, /tmp)
and initial system files.
"""
import argparse
import struct

BLOCK_SIZE = 512
S_IFDIR = 0x4000
S_IFREG = 0x8000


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
        self.used_inodes = set()
        self.used_blocks = set(range(self.data_start_blk))

        # Mark metadata blocks in block bitmap
        for b in range(self.data_start_blk):
            self._set_bit(self.block_bm_blk, b)

        # Inode 1 = root directory '/'
        root_ino = self._alloc_inode()
        assert root_ino == 1
        self.inodes = {}
        self.inodes[1] = {'mode': S_IFDIR | 0o755, 'links': 2, 'size': 0, 'direct': [0] * 10, 'indirect': 0, 'dindirect': 0}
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
        assert lblk < 128 * 128
        if in_d['dindirect'] == 0:
            in_d['dindirect'] = self._alloc_block()
        i1 = lblk // 128
        i2 = lblk % 128
        off1 = in_d['dindirect'] * BLOCK_SIZE + i1 * 4
        child = struct.unpack_from('>I', self.img, off1)[0]
        if child == 0:
            child = self._alloc_block()
            struct.pack_into('>I', self.img, off1, child)
        off2 = child * BLOCK_SIZE + i2 * 4
        ptr = struct.unpack_from('>I', self.img, off2)[0]
        if ptr == 0:
            ptr = self._alloc_block()
            struct.pack_into('>I', self.img, off2, ptr)
        return ptr

    def _dir_add(self, dir_ino, name, child_ino, ftype):
        in_d = self.inodes[dir_ino]
        nblks = (in_d['size'] + 511) // 512
        for b in range(nblks + 1):
            pblk = self._inode_get_block(dir_ino, b)
            if b == nblks:
                in_d['size'] = (b + 1) * 512
            base = pblk * BLOCK_SIZE
            for i in range(16):
                eoff = base + i * 32
                if struct.unpack_from('>H', self.img, eoff)[0] == 0:
                    nb = name.encode('ascii')[:27]
                    struct.pack_into('>HBB28s', self.img, eoff,
                                     child_ino, ftype, len(nb), nb.ljust(28, b'\0'))
                    return
        raise RuntimeError('directory full')

    def mkdir(self, parent_ino, name):
        ino = self._alloc_inode()
        self.inodes[ino] = {'mode': S_IFDIR | 0o755, 'links': 2, 'size': 0, 'direct': [0] * 10, 'indirect': 0, 'dindirect': 0}
        self._dir_add(ino, '.', ino, 2)
        self._dir_add(ino, '..', parent_ino, 2)
        self._dir_add(parent_ino, name, ino, 2)
        return ino

    def add_file(self, parent_ino, name, data):
        if isinstance(data, str):
            data = data.encode('ascii')
        ino = self._alloc_inode()
        self.inodes[ino] = {'mode': S_IFREG | 0o644, 'links': 1, 'size': len(data), 'direct': [0] * 10, 'indirect': 0, 'dindirect': 0}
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
                         b'CRSPFS01',
                         self.total_blocks,
                         self.inode_count,
                         self.inode_bm_blk,
                         self.block_bm_blk,
                         self.inode_tbl_blk,
                         self.data_start_blk,
                         free_blocks,
                         free_inodes)

        # Write all inodes into inode table
        for ino, d in self.inodes.items():
            idx = ino - 1
            blk = self.inode_tbl_blk + (idx // 8)
            off = blk * BLOCK_SIZE + (idx % 8) * 64
            struct.pack_into('>HHHHII10III', self.img, off,
                             d['mode'], d['links'], 0, 0,
                             d['size'], 0,
                             *d['direct'], d['indirect'], d['dindirect'])
        return bytes(self.img)


def main():
    import os
    ap = argparse.ArgumentParser(description='Create a crispfs partition image')
    ap.add_argument('--out', required=True)
    ap.add_argument('--blocks', type=int, default=8192, help='Total 512B blocks (default 8192 = 4 MB)')
    ap.add_argument('--inodes', type=int, default=512, help='Total inodes (default 512)')
    ap.add_argument('--bin-dir', default=None, help='Directory of compiled 68000 CRX1 binaries to install in /bin')
    ap.add_argument('--bin020-dir', default=None, help='Optional directory of 68020 CRX1 binaries to install in /bin020')
    ap.add_argument('--help-dir', default=None, help='Directory of builtin help-thingy .md pages (docs/help)')
    ap.add_argument('--apps-dir', default=None, help='Directory of app folders (src/apps) containing help.md')
    ap.add_argument('--ports-dir', default=None, help='Directory of port folders (ports/) containing help.md')
    ap.add_argument('--fonts-dir', default=None, help='Directory of compiled .cfnt files to install in /etc/fonts')
    ap.add_argument('--empty', action='store_true', help='Create an empty crispfs volume (e.g. for HD20_the_crisp_home.hda)')
    a = ap.parse_args()

    fs = CrispFSBuilder(total_blocks=a.blocks, inode_count=a.inodes)
    if a.empty:
        raw = fs.finalize()
        open(a.out, 'wb').write(raw)
        print(f'mkcrispfs: wrote empty {a.out} ({len(raw) // 1024} KB, {a.blocks} blocks, crispfs)')
        return

    bin_dir = fs.mkdir(1, 'bin')
    fs.mkdir(1, 'dev')
    etc = fs.mkdir(1, 'etc')
    home = fs.mkdir(1, 'home')
    fs.mkdir(1, 'apps')
    fs.mkdir(1, 'mnt')
    fs.mkdir(1, 'tmp')

    gui_apps = []
    if a.bin_dir and os.path.isdir(a.bin_dir):
        for name in sorted(os.listdir(a.bin_dir)):
            full = os.path.join(a.bin_dir, name)
            if os.path.isfile(full):
                raw_bin = open(full, 'rb').read()
                fs.add_file(bin_dir, name, raw_bin)
                if len(raw_bin) >= 32 and raw_bin[:4] == b'CRX1':
                    flags = struct.unpack_from('>I', raw_bin, 28)[0]
                    if flags == 1:
                        gui_apps.append(f'{name} /bin/{name}\n')
    if gui_apps:
        fs.add_file(etc, 'gui_apps', ''.join(gui_apps))

    if a.bin020_dir and os.path.isdir(a.bin020_dir):
        bin020_dir = fs.mkdir(1, 'bin020')
        for name in sorted(os.listdir(a.bin020_dir)):
            full = os.path.join(a.bin020_dir, name)
            if os.path.isfile(full):
                fs.add_file(bin020_dir, name, open(full, 'rb').read())

    # Install help-thingy pages into /etc/help/
    help_dir = fs.mkdir(etc, 'help')
    installed_help = set()
    if a.help_dir and os.path.isdir(a.help_dir):
        for name in sorted(os.listdir(a.help_dir)):
            if name.endswith('.md'):
                full = os.path.join(a.help_dir, name)
                if os.path.isfile(full):
                    fs.add_file(help_dir, name, open(full, 'rb').read())
                    installed_help.add(name)
    if a.apps_dir and os.path.isdir(a.apps_dir):
        for app_name in sorted(os.listdir(a.apps_dir)):
            hpath = os.path.join(a.apps_dir, app_name, 'help.md')
            fname = f'{app_name}.md'
            if os.path.isfile(hpath) and fname not in installed_help:
                fs.add_file(help_dir, fname, open(hpath, 'rb').read())
                installed_help.add(fname)
    if a.ports_dir and os.path.isdir(a.ports_dir):
        for app_name in sorted(os.listdir(a.ports_dir)):
            hpath = os.path.join(a.ports_dir, app_name, 'help.md')
            fname = f'{app_name}.md'
            built = (not a.bin_dir) or os.path.isfile(os.path.join(a.bin_dir, app_name))
            if os.path.isfile(hpath) and fname not in installed_help and built:
                fs.add_file(help_dir, fname, open(hpath, 'rb').read())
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
                'text/plain=/bin/editor\n'
                'text/html=/bin/crisp-browser\n'
                'text/x-shellscript=/bin/sh\n'
                'application/x-crisp-exec=/bin/sh\n')
    fs.add_file(etc, 'motd',
                'Welcome to the crisp OS!\n'
                'A tiny, bespoke Unix-like OS for 68k Macintosh.\n')
    fs.add_file(etc, 'hostname', 'the-crisp\n')
    fs.add_file(etc, 'crisp.conf',
                '# the crisp OS configuration\n'
                'os=the crisp\n'
                'arch=m68k\n'
                'rootfs=crispfs\n'
                'console=fb0\n')
    fs.add_file(etc, 'mounts',
                '# the crisp OS - automatic boot mounts\n'
                '# Format: <device> <mountpoint> [fstype]\n'
                '#   fstype can be crispfs, fat, or auto\n'
                '# Examples:\n'
                '/dev/sd1  /apps  crispfs\n'
                '#   /dev/sd1  /apps  crispfs\n'
                '#   /dev/sd2  /home  crispfs\n'
                '#   /dev/sd3  /mnt   fat\n'
                '\n'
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

    raw = fs.finalize()
    open(a.out, 'wb').write(raw)
    print(f'mkcrispfs: wrote {a.out} ({len(raw) // 1024} KB, {a.blocks} blocks, crispfs)')


if __name__ == '__main__':
    main()
