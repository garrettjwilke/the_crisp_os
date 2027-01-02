## Downloads

- **`the-crisp-os-{{TAG}}-scsi.zip`** *(Recommended)* — Unified SCSI bundle for BlueSCSI v2 and Snow:
  - `HD60_the_crisp_os.hda` — All-in-one 64 MB disk (68000 + 68020 OS, Apps, Ports, TCC C SDK, multi-OS bootloader, and built-in writable `/home` fallback) — **SCSI ID 6 (only file required)**
  - `HD50_the_crisp_home.hda` — Optional 16 MB persistent home disk (`/home`) — **SCSI ID 5** (keep separate to upgrade `HD60` later without touching your files)
- **`the-crisp-os-{{TAG}}-floppy.zip`** — Self-contained 800K `the_crisp_floppy.dsk` (boots straight to desktop from RAM, no hard drive needed).
- **`SHA256SUMS.txt`** — Archive checksums.

## Quick Start

- **BlueSCSI v2:** Copy `HD60_the_crisp_os.hda` (and optionally `HD50_the_crisp_home.hda`) to your SD card root and boot. Because `HD60` is on SCSI ID 6, it boots first and automatically shows the graphical boot picker if a Classic Mac OS disk (e.g. `HD20`) is also attached. Place DaynaPORT Wi-Fi on a free ID such as `NE0.hda` (SCSI ID 0).
- **Snow Emulator:** Attach `HD60_the_crisp_os.hda` to SCSI ID `6` (plus optional `HD50_the_crisp_home.hda` on ID `5`, Classic Mac OS on ID `2`, and DaynaPORT Ethernet on ID `0`), and boot.
- **Floppy (Floppy Emu / 800K / Snow):** Boot `the_crisp_floppy.dsk` directly for a RAM-disk desktop (changes aren't saved).

On first boot, pick a username in the setup window and you're in. Requires a 68k Mac with 4 MB RAM (Plus / SE / Classic / 68020 / Radius).
