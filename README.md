# the crisp OS

**the crisp** is a tiny, bespoke, Unix-like operating system written from scratch for 68k Macintosh hardware (Macintosh Plus / SE / Classic 68000 with 4 MB RAM, plus 68020 and Radius display support).

## Directory Structure

```
the_crisp_os/
├── Makefile                    # Top-level build (auto-discovers src/apps/* and ports/*)
├── README.md                   # Project overview
├── todo.md                     # Roadmap & TODO
├── scripts/                    # Host build scripts (run on macOS/Linux host)
│   ├── setup-toolchain.sh      # Shared m68k-elf-gcc builder (Genesis-compatible)
│   ├── elf2crisp.py            # Host ELF -> CRX1 relocatable binary converter
│   ├── mkcrispfs.py            # Host crispfs disk formatter
│   ├── mkimage.py              # Host bootable .dsk / .hda image packager
│   └── crisp-emu.py            # Headless Snow doctor / boot / serial tests
├── docs/                       # Documentation
│   ├── help/                   # help-thingy pages for shell builtins
│   └── porting.md              # POSIX-enough porting notes
├── ports/                      # Third-party ports (submodules + patches)
│   └── <name>/                 # upstream/ + patches/ + port.mk + help.md
├── emu/                        # Emulator configs (Snow workspaces)
└── src/                        # All 68k Macintosh OS & app source code
    ├── boot/                   # Mac ROM bootloader & SCSI driver
    ├── kernel/                 # the crisp kernel (drivers, VFS, crispfs, FAT)
    ├── api/                    # Shared OS API & POSIX C library (libcrisp.a)
    │   └── include/            # Public headers (<stdio.h>, <termios.h>, ...)
    └── apps/                   # Standalone OS apps (each in its own folder!)
        └── <app>/              # main.c + help.md (auto-built to /bin/<app>)
```

## Adding a New App

1. Create a folder `src/apps/<name>/` containing:
   - `main.c` (includes standard headers from `src/api/include/`, links against `libcrisp.a`)
   - `help.md` (its **help-thingy** documentation page — required for every CLI app!)
2. Run `make` for the stripped release image, or `make debug` for the unstripped Snow debug image. The build automatically compiles `/bin/<name>` and installs `/etc/help/<name>.md` onto `build/HD00_the_crisp_os.hda` or `build/HD00_the_crisp_os_DEBUG.hda`.

Third-party programs go in `ports/<name>/` as optional git submodules. See `ports/README.md` and `docs/porting.md`. The first port is `kilo` (`https://github.com/garrettjwilke/kilo.git`). A clone without that submodule still builds the OS.

## Quick Start

```sh
./scripts/setup-toolchain.sh --check
git submodule update --init --recursive   # optional ports such as kilo
make          # release: stripped, optimized HD00_the_crisp_os.hda
make debug    # debug:   symbols, -Og, HD00_the_crisp_os_DEBUG.hda
```

Boot `emu/the_crisp_68000.snoww`, `emu/the_crisp_68020.snoww`, or `emu/the_crisp_radius.snoww` in Snow (`HD00_the_crisp_os.hda` on SCSI ID 0, `HD20_the_crisp_home.hda` on SCSI ID 2, DaynaPORT Ethernet on SCSI ID 4, NAT). For day-to-day testing, boot `emu/the_crisp_DEBUG.snoww` so Snow uses the debug disk and leaves the release `HD00` alone. On a fresh home disk, the first boot asks for a user name in a GUI setup window and then opens the desktop. Existing installs can toggle **Start desktop at boot** in Settings → User; **TTY shell** in the Status Panel returns to the shell. `Cmd-Q` quits the focused app. Type `help`, `crisp-help <cmd>`, `crisp-hwtest`, or `crisp-network`!

Headless testing (agents should start here):

```sh
python3 scripts/crisp-emu.py doctor          # find nugget_debug, ROM, disks, ports
python3 scripts/crisp-emu.py smoke           # make debug, boot, run serial checks
python3 scripts/crisp-emu.py run 'ps' 'ls /bin'
make smoke                                   # same as crisp-emu.py smoke
```

The debug kernel mirrors the console to SCC Channel A. Artifacts are written to `build/emu-run/latest/` (`serial.txt`, `screen.png`, `doctor.json`). Override paths with `CRISP_NUGGET`, `CRISP_ROM`, `CRISP_SNOW_APP`, and `CRISP_TOOLCHAIN`.

## Networking

DaynaPORT SCSI/Link is the shared path for Snow NAT and BlueSCSI v2 Wi-Fi. Settings are plain text under `~/.config/network/`.

**Snow**

1. `make`, then open one of the `emu/*.snoww` workspaces (Ethernet is attached on SCSI ID 4).
2. After login the shell runs `net up --auto` when `auto=up` in `~/.config/network/interfaces`. If **Start desktop at boot** is on, the TTY is skipped and the desktop runs auto-connect after it paints, then toasts the result.
3. Check with `net`, `ping 10.0.0.1`, `nslookup example.com`, and `nc example.com 80`. Settings → Network and `crisp-network` can scan, join, save, disconnect, and reconnect. With no saved mode, Snow Ethernet defaults to DHCP Wi-Fi. If no DaynaPORT adapter is attached, Settings → Network shows `No network SCSI detected.`
4. Snow NAT answers ICMP on the gateway `10.0.0.1`. Use that as the emulator ping target.

**BlueSCSI v2**

1. Use DaynaPORT/network firmware. Put the network SCSI ID on a free slot that does not collide with the ID 0 / ID 2 disks.
2. Join Wi-Fi in `bluescsi.ini` (`WiFiSSID` / password) or from the Mac with Settings → Network or `crisp-network` (scan, saved networks, add/delete, disconnect/reconnect). `net wifi scan` / `net wifi join` still work. Active join is saved in `~/.config/network/wifi`; the saved list is `~/.config/network/networks`. If BlueSCSI is already associated and no mode is saved, Crisp defaults to bluescsi.ini + DHCP and auto-connects. Otherwise it defaults to DHCP Wi-Fi.
3. `net up`, then `ping` the LAN gateway or an internet host. `crisp-hwtest --all` records PASS/FAIL/SKIP, including Wi-Fi association on BlueSCSI and SKIP in Snow. BlueSCSI cannot report the LAN subnet; switching Settings → Network to Manual IP fills Router/DNS from the live DHCP lease (or a short DHCP probe) and suggests host `.250` on that subnet.
