# the crisp browser

Web browser for **the crisp OS** (68000 / 68020), built on the NugSurf HTTP/HTML/image engine and Crisp's native TRAP #1 rich-text and widget APIs.

## Usage

```
crisp-browser [url | file]
```

## Shortcuts

- **Cmd-L**: Focus address / FrogFind search bar
- **Cmd-T** / **+** / **Cmd-W**: New tab / close tab
- **Ctrl-Tab**: Cycle tabs
- **Cmd-[** / **Cmd-]**: Back / forward
- **Cmd-R** / **Esc**: Reload / stop loading
- **Cmd-D** / **Cmd-B**: Bookmark page / toggle sidebar
- **Cmd-S**: Save current page offline
- **Cmd-O**: Open local HTML or image file
- **Cmd-,**: Open settings
- **Up/Down / Space / PgUp / PgDn / Home / End**: Scroll page

## Notes

- Supports plain `http://`, `file://`, and offline `home://` / `about:home`.
- `https://` URLs are routed through FrogFind when enabled in Settings.
- Inline JPEG, PNG, and GIF images are decoded and Atkinson-dithered to 1-bit monochrome.
- Config, bookmarks, saved sessions, and offline pages live under `~/.config/crisp-browser/`.
