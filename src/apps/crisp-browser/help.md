# the crisp browser

Web browser for **the crisp OS** (68000 / 68020), built on the NugSurf HTTP/HTML/image engine and Crisp's native TRAP #1 rich-text and widget APIs.

## Usage

```
crisp-browser [url | file]
```

## Shortcuts

- **Cmd-L**: Focus address / search bar
- **Cmd-T** / **+** / **Cmd-W**: New tab / close tab
- **Ctrl-Tab**: Cycle tabs
- **Cmd-[** / **Cmd-]**: Back / forward
- **Cmd-R** / **Esc**: Reload / stop loading
- **Cmd-D** / **Cmd-B**: Bookmark page / toggle sidebar
- **Cmd-S**: Save current page offline
- **Cmd-O**: Open local HTML or image file
- **Cmd-,**: Open settings
- **Ctrl-F** / **F11**: Toggle true fullscreen. The title-bar fullscreen button next to Maximize does the same. Maximize still fills the work area and keeps the title bar.
- **Up/Down / Space / PgUp / PgDn / Home / End**: Scroll page

## Crisp Proxy, Protoweb & HTTP Proxy

- Click the **cloud server button** on the left side of the tabs bar to toggle **Crisp Proxy** (your self-hosted HTTPS + Reader-mode proxy) on or off.
- Use **Go → Crisp Proxy Home** to open `http://crisp.proxy/`, or **Go → Protoweb Gateway** to switch to Protoweb and open `http://www.inode.com/`.
- Configure **Crisp Proxy (Reader)** (host:port and optional `X-Crisp-Key`), **Protoweb**, or a **Custom HTTP Proxy** in **Settings → Proxy**.
- Proxy mode and server settings are remembered across launches.

## Notes

- Supports plain `http://`, `file://`, and offline `home://` / `about:home`.
- When Crisp Proxy is active, `https://` links are forwarded directly to your Crisp Proxy server and address-bar searches use `http://crisp.proxy/search?q=...`.
- When Protoweb is active, address-bar searches use Protoweb's restored Google and `https://` links are rewritten to `http://`.
- When Direct mode is active, `https://` URLs can optionally be routed through FrogFind in Settings.
- Inline JPEG, PNG, and GIF images are decoded and Atkinson-dithered to 1-bit monochrome.
- Config, bookmarks, saved sessions, and offline pages live under `~/.config/crisp-browser/`. Window position, size, maximize, and fullscreen are remembered when **Remember window size & position** is on.
- In fullscreen the window has no title bar or resize edges. Move the pointer to the top-center of the screen to show a compact overlay title bar.
