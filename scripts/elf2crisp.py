#!/usr/bin/env python3
"""the crisp OS — ELF (linked with -q at base 0) to CRX1 relocatable binary converter."""
import argparse
import struct

SHT_PROGBITS = 1
SHT_RELA     = 4
SHT_NOBITS   = 8
SHF_ALLOC    = 0x2
R_68K_32     = 1


def convert(elf_path, out_path, stack_size=8192, flags=0):
    data = open(elf_path, 'rb').read()
    assert data[:4] == b'\x7fELF' and data[4] == 1 and data[5] == 2, 'expected 32-bit big-endian ELF'

    e_entry, e_phoff, e_shoff = struct.unpack_from('>III', data, 24)
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from('>HHH', data, 46)

    sections = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sh = struct.unpack_from('>IIIIIIIIII', data, off)
        sections.append({
            'idx': i, 'name_off': sh[0], 'type': sh[1], 'flags': sh[2],
            'addr': sh[3], 'offset': sh[4], 'size': sh[5],
            'link': sh[6], 'info': sh[7], 'align': sh[8], 'entsize': sh[9]
        })

    # Compute loadable image extent (.text + .rodata + .data) and .bss
    load_end = 0
    bss_end = 0
    for s in sections:
        if not (s['flags'] & SHF_ALLOC) or s['size'] == 0:
            continue
        end = s['addr'] + s['size']
        if s['type'] == SHT_NOBITS:
            if end > bss_end:
                bss_end = end
        else:
            if end > load_end:
                load_end = end

    load_end = (load_end + 3) & ~3
    if bss_end < load_end:
        bss_end = load_end
    bss_size = ((bss_end - load_end) + 3) & ~3

    image = bytearray(load_end)
    for s in sections:
        if (s['flags'] & SHF_ALLOC) and s['type'] != SHT_NOBITS and s['size'] > 0:
            image[s['addr']:s['addr'] + s['size']] = data[s['offset']:s['offset'] + s['size']]

    # Gather R_68K_32 relocations for ALLOC sections
    relocs = []
    for s in sections:
        if s['type'] != SHT_RELA or s['entsize'] == 0:
            continue
        target_idx = s['info']
        if target_idx >= len(sections):
            continue
        ts = sections[target_idx]
        if not (ts['flags'] & SHF_ALLOC) or ts['type'] == SHT_NOBITS:
            continue
        nents = s['size'] // s['entsize']
        for i in range(nents):
            roff, rinfo, raddend = struct.unpack_from('>IIi', data, s['offset'] + i * s['entsize'])
            rtype = rinfo & 0xFF
            if rtype == R_68K_32:
                assert roff + 4 <= load_end, f'reloc out of bounds: 0x{roff:x}'
                relocs.append(roff)

    relocs = sorted(set(relocs))

    # Write 32-byte CRX1 header + image + relocation table
    hdr = struct.pack('>4sIIIIIII',
                      b'CRX1',
                      load_end,      # text_size (text+rodata+data combined)
                      0,             # data_size (included in load_end)
                      bss_size,
                      e_entry,
                      len(relocs),
                      stack_size,
                      flags)
    rel_bytes = b''.join(struct.pack('>I', r) for r in relocs)
    out = hdr + bytes(image) + rel_bytes
    open(out_path, 'wb').write(out)
    print(f'elf2crisp: {out_path}: {len(out)} bytes (code+data={load_end}, bss={bss_size}, relocs={len(relocs)})')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('elf')
    ap.add_argument('out')
    ap.add_argument('--stack', type=int, default=16384)
    ap.add_argument('--flags', type=int, default=0)
    a = ap.parse_args()
    convert(a.elf, a.out, stack_size=a.stack, flags=a.flags)


if __name__ == '__main__':
    main()
