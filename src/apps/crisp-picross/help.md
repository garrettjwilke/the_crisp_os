# the crisp picross
> Fullscreen 1-bit Picross for the crisp OS, with boards up to 25x25 divided into 5x5 chunks.

- Open **the crisp picross** from the launcher (`Cmd-Space`) or run:
`crisp-picross`

- It runs as a fullscreen exclusive game. Press **Cmd-Q** to close the app; **Esc** or the **MENU** button pauses the game.

- **Left-click / Space** chisels the selected square. A correct chisel fills it. A wrong chisel becomes a permanent mistake and subtracts **1:30** from the clock. **Right-click / X** marks a square with an X (toggle). Drag with either button across the board to chisel or mark several squares.

- The clue numbers on the top and left show the lengths of consecutive filled runs in that column or row. Use the **arrow keys** to move the cursor; stepping left from the first column or up from the first row enters the clue margins. **Space/Enter** toggles a strike-through on the focused clue.

- The timer starts at **15:00** and stops while paused. Filling every solution square exactly clears the puzzle; letting the clock reach **0:00** ends the round. Filled cells, X marks, and mistakes are shown with distinct 1-bit tile patterns.

- **Puzzles** opens the bundled world/level catalog. **Random** generates a 55%-density board at the chosen size: 5x5, 10x10, 15x15, 20x20, or 25x25.

- Puzzle artwork lives in `src/apps/crisp-picross/puzzles/<world>/` as indexed PNGs (`0` = empty, `1` = filled) and is converted automatically by the build. The current puzzle and best times are saved in `~/.config/crisp-picross/`.
