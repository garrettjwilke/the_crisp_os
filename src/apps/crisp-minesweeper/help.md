# the crisp minesweep
> Fullscreen classic Minesweeper for the crisp OS: reveal the board, flag mines, and clear every safe square.

- Open **the crisp minesweep** from the launcher (`Cmd-Space`) or run:
`crisp-minesweeper`

- It runs as a fullscreen exclusive game with no titlebar or menu. Press **Cmd-Q** (or the **QUIT** button / Esc) to exit.

- Click a covered square with the **left mouse button** to reveal it. The first click is always safe. Revealing an empty square opens its neighbors automatically.

- **Right-click** or **Option-click** (or Cmd-click) a covered square to cycle its mark: flag → question mark → clear. The flag counter at the top left shows remaining mines; the face button in the center starts a new game; the timer at the top right starts on your first reveal and stops when the round ends.

- Click a revealed number once every mine around it is flagged to open its remaining neighbors. A wrong flag can cost you the game.

- The top bar switches difficulty: **BEGINNER** (9×9, 10 mines), **INTERMEDIATE** (16×16, 40 mines), **EXPERT** (30×16, 99 mines). **HELP** shows the illustrated how-to-play panel, and **QUIT** exits. `Ctrl-N` starts a new game.

- Switching difficulty or starting a new game while one is in progress asks for confirmation. On exit the current difficulty and board are saved to `~/.config/crisp-minesweeper/state` and restored next launch (including the timer).
