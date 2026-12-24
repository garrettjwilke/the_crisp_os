# the crisp OS

**the crisp** is a tiny, bespoke, Unix-like operating system written from scratch for 68k Macintosh hardware (Macintosh Plus / SE / Classic 68000 with 4 MB RAM, plus 68020 and Radius display support).

## Directory Structure

```
the_crisp_os/
├── Makefile                    # Top-level build (auto-discovers src/apps/*)
├── README.md                   # Project overview
├── todo.md                     # Roadmap & TODO
├── scripts/                    # Host build scripts (run on macOS/Linux host)
│   ├── setup-toolchain.sh      # Shared m68k-elf-gcc builder (Genesis-compatible)
│   ├── elf2crisp.py            # Host ELF -> CRX1 relocatable binary converter
│   ├── mkcrispfs.py            # Host crispfs disk formatter
│   └── mkimage.py              # Host bootable .dsk / .hda image packager
├── docs/                       # Documentation
│   └── help/                   # help-thingy pages for shell builtins
├── emu/                        # Emulator configs (Snow workspaces)
└── src/                        # All 68k Macintosh OS & app source code
    ├── boot/                   # Mac ROM bootloader & SCSI driver
    ├── kernel/                 # the crisp kernel (~54 KB, drivers, VFS, crispfs, FAT, shell)
    ├── api/                    # Shared OS API & POSIX C library (libcrisp.a)
    │   └── include/            # Public headers (<stdio.h>, <crisp_tty.h>, ...)
    └── apps/                   # Standalone OS apps (each in its own folder!)
        └── <app>/              # main.c + help.md (auto-built to /bin/<app>)
```

## Adding a New App

1. Create a folder `src/apps/<name>/` containing:
   - `main.c` (includes standard headers from `src/api/include/`, links against `libcrisp.a`)
   - `help.md` (its **help-thingy** documentation page — required for every CLI app!)
2. Run `make`. The build automatically compiles `/bin/<name>` and installs `/etc/help/<name>.md` onto `build/HD00_the_crisp_os.hda`.

## Quick Start

```sh
./scripts/setup-toolchain.sh --check
make
```

Boot `emu/the_crisp_se.snoww` (68000), `emu/the_crisp_020.snoww`, or `emu/the_crisp_020_radius.snoww` in Snow (`HD00_the_crisp_os.hda` on SCSI ID 0, `HD20_the_crisp_home.hda` on SCSI ID 2). Type `help`, `crisp-help <cmd>`, or `crisp-hwtest`!
