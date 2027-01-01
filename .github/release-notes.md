## Downloads

- **`the-crisp-os-{{TAG}}-multidisk.zip`** *(Recommended)* — Separate disks so you can upgrade OS/apps without touching your files:
  - `HD00_the_crisp_os.hda` — Base OS (68000 + 68020)
  - `HD10_the_crisp_apps.hda` — Apps, ports & C SDK (`/apps`)
  - `HD20_the_crisp_home.hda` — Ready-to-go 16 MB home disk (`/home`)
  - `the_crisp_os.dsk` — 800K boot floppy for Macs without SCSI boot
- **`the-crisp-os-{{TAG}}-unified.zip`** — Single all-in-one 32 MB `HD00_the_crisp_os_unified.hda` (OS + Apps + `/home`). Just drop in one file to try it out.
- **`the-crisp-os-{{TAG}}-floppy.zip`** — Self-contained 800K `the_crisp_floppy.dsk` (boots straight to desktop from RAM, no hard drive needed).
- **`SHA256SUMS.txt`** — Archive checksums.

## Quick Start

- **BlueSCSI v2:** Copy `HD00`, `HD10`, and `HD20` (or just the unified `HD00`) to your SD card root and boot. Keep DaynaPORT Wi-Fi on a free SCSI ID (e.g. ID 4). To upgrade later, replace `HD00`/`HD10` and keep your `HD20`.
- **Snow Emulator:** Attach `HD00`/`HD10`/`HD20` to SCSI IDs `0`/`1`/`2` (or just the unified `HD00` to ID `0`), plus optional DaynaPORT Ethernet on ID `4`, and boot.
- **Floppy (Floppy Emu / 800K / Snow):** Boot `the_crisp_floppy.dsk` directly for a RAM-disk desktop (changes aren't saved), or use `the_crisp_os.dsk` to boot `HD00` on SCSI ID 0.

On first boot, pick a username in the setup window and you're in. Requires a 68k Mac with 4 MB RAM (Plus / SE / Classic / 68020 / Radius).
