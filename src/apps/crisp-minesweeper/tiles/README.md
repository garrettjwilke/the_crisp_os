# Minesweeper tile art

These are the editable source images for crisp-minesweeper. The build runs
`tools/gen_tiles.py` automatically whenever a PNG here changes and compiles
the result into `build/.../gen/crisp_minesweeper_tiles.h`.

Format for every PNG:

- Indexed palette PNG (mode `P`)
- Palette index **0 = black ink**, index **1 = white**
- Tile sprites: **16×16** (`covered.png`, `flag.png`, `unsure.png`, `mine.png`,
  `mine_hit.png`, `empty.png`, `1.png`–`8.png`, `face_*.png`, `timer.png`)

Add or rename tiles in `tools/gen_tiles.py` (`TILE_ORDER`) if you add new
sprites. Keep tile PNGs the same size. The mine counter and timer digits are
rendered with the OS font/text API, not PNG sprites.
