# Bundled Open-Source & CC0 Bitmap Fonts

All fonts in this directory are compiled at build time by `scripts/mkcfnt.py` into compact `.cfnt` files stored in `/etc/fonts/` on `rootfs.crispfs`. Sources are trimmed to printable ASCII (`0x20..0x7E`) while preserving upstream headers.

| File(s) | Font Family | Author / Upstream | License |
|---|---|---|---|
| `spleen-5x8.bdf`, `spleen-6x12.bdf`, `spleen-8x16.bdf`, `spleen-12x24.bdf` | Spleen | Frederic Cambus (`fcambus/spleen`) | BSD-2-Clause |
| `tomthumb-4x6.bdf` | Tom Thumb | Brian Swetland / Robey Pointer | CC0 1.0 / Public Domain |
| `terminus-6x12.bdf` | Terminus 6×12 | Dimitar Zhekov (`terminus-font` 4.49.1) | SIL Open Font License 1.1 |
| `cozette-6x13.bdf` | Cozette | Slavfox (`the-moonwitch/Cozette`) | MIT |
| `unscii-8.hex`, `unscii-16.hex` | Unscii | Ville-Matias Heikkilä (`viznut/unscii`) | Public Domain (`unscii-8`) / GPLv2+ (`unscii-16`) |
| `charter-12.bdf`, `charter-14.bdf`, `charter-18.bdf` | Bitstream Charter (75dpi) | Bitstream / X.Org (`bitstream-75dpi`) | MIT / X11 permissive |
| `times-10.bdf`, `times-12.bdf`, `times-14.bdf`, `times-18.bdf` | Adobe Times (75dpi) | Adobe Systems / X.Org (`adobe-75dpi`) | MIT / X11 permissive |
| `helvetica-10.bdf`, `helvetica-12.bdf`, `helvetica-14.bdf`, `helvetica-18.bdf`, `helvetica-24.bdf` | Adobe Helvetica (75dpi) | Adobe Systems / X.Org (`adobe-75dpi`) | MIT / X11 permissive |

In addition, **the crisp OS** reads **Chicago 12**, **Geneva 9**, **Geneva 12**, and **Monaco 9** directly from the host Macintosh ROM at runtime (zero disk or kernel binary overhead), and includes **Terminus 8×14** (SIL OFL 1.1) as the built-in console/fallback font.
