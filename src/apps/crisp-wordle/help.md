# crisp-wordle
> A fast 1-bit Wordle for the crisp OS: guess the 5-letter word in six tries.

- Open **Wordle** from the launcher (`Cmd-Space`) or run:
`crisp-wordle`

- Type a five-letter word and press **Enter** (or click the on-screen **ENTER** key). **Delete/Backspace** erases a letter. Wrong-length or unknown words shake the row and show a message.

- Tile and key states use distinct 1-bit patterns: solid black is a correct letter in the correct spot, 25% stipple is a letter in the word but in the wrong spot, and a dotted tile is a letter not in the word. The keyboard tracks the best result for every letter.

- Click the sparkle button at the top right (or press **Cmd-N**) for a new game. It asks before abandoning a game in progress. After a win or loss, pressing **Enter** also starts a new game. The answer is chosen randomly from the curated list; no clock or network is needed.

- Click the chart button at the top right (or press **Cmd-S**) for statistics: games played, win percentage, current/max streak, and the guess distribution.

- Results reveal instantly; tiles, keys, and buttons are repainted with fast 1-bit blits and only the changed cells/keys are redrawn.

- The current game and statistics are saved in `~/.config/crisp-wordle/` when you close the app and restored on the next launch.
