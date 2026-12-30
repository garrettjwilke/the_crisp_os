# crisp-picross puzzles

These are the editable source puzzles for crisp-picross. The build runs
`scripts/gen_picross_puzzles.py` before compiling the app and regenerates
`build/.../gen/crisp_picross_puzzles.h` whenever any PNG or world name changes.

Format:

- Each world is a subfolder containing `name.txt` and one or more puzzle PNGs.
  The first non-empty line of `name.txt` is the world's display name.
- Each puzzle is an **indexed palette PNG** (mode `P`).
- Palette index **0 = empty**, index **1 = filled**.
- Dimensions **5..25**, both multiples of **5** (5, 10, 15, 20, or 25).
  The two dimensions may differ. Tile and clue sizes scale automatically.
- The file stem is the puzzle name (up to 24 characters), e.g. `heart.png` → `heart`.

Adding, editing, or deleting a PNG under `puzzles/` is picked up automatically
on the next `make` / `make apps` / `make debug`.
