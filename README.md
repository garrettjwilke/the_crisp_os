# the crisp OS

**the crisp** is a tiny, bespoke, Unix-like operating system written from scratch for 68k Macintosh hardware (Macintosh Plus / SE / Classic 68000 with 4 MB RAM, plus 68020 and Radius display support).

## Architecture Overview

- **the crisp kernel**: ~32–80 KB flat-memory 68k kernel (`m68k-elf-gcc` + hand-tuned 68k ASM), leaving ~3.8+ MB of a 4 MB Mac free.
- **the crisp filesystem**: Clean VFS with a tiny native Unix filesystem for `/` and FAT16/32 support for `/mnt`.
- **Shared System API**: `TRAP #0` for Unix syscalls (`spawn`-based multitasking, no MMU hacks) and `TRAP #1` / jump table for a resident, ASM-accelerated graphical desktop API shared by all apps.

## Quick Start

1. Verify or build the shared `m68k-elf-gcc` toolchain (defaults to `~/build/m68k-gcc-toolchain`, 100% compatible with Sega Genesis / SGDK):
   ```sh
   ./scripts/setup-toolchain.sh --check
   # or to build into ~/build/m68k-gcc-toolchain (or a custom dir):
   ./scripts/setup-toolchain.sh [PREFIX]
   ```

2. Build **the crisp kernel** and bootable disk images (`build/HD00_the_crisp_os.hda` and `build/the_crisp_os.dsk`):
   ```sh
   make
   ```

3. Boot `build/HD00_the_crisp_os.hda` in Snow using `emu/the_crisp_se.snoww` (or on real hardware via BlueSCSI v2).
