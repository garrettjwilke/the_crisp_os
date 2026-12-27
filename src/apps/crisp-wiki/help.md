# the crisp wiki

Offline Wikipedia reader for **the crisp OS**, built on the packed wiki corpus and Crisp's native TRAP #1 rich-text and widget APIs.

## Usage

```
crisp-wiki [title]
```

## Shortcuts

- **Cmd-L**: Search
- **Cmd-T** / **+** / **Cmd-W**: New tab / close tab
- **Cmd-[**: Back
- **Cmd-R**: Random article
- **Cmd-D** / **Cmd-B**: Bookmark the current article / toggle sidebar
- **Cmd-C**: Copy the selection
- **Cmd-,**: Open settings
- **Up/Down / Space / PgUp / PgDn**: Scroll the article

## Notes

- Attach the wiki corpus disk on SCSI ID 3. It mounts at `/wiki`.
- Prefs, bookmarks, and session files live in `~/.config/crisp-wiki/`. The window remembers its last position, size, maximize, and fullscreen state.
- The title-bar fullscreen button enters true fullscreen. Move the pointer to the top-center of the screen to show the overlay title bar.
- Type a title in Search and press Return. Return again opens the selected hit. Click an underlined link to follow it. Cmd-click or Option-click opens the link in a new tab.
- The sidebar has Contents and Bookmarks tabs.
- `crisp-wiki --selftest` searches, opens an article, follows a link, and checks bookmarks. It prints PASS or FAIL on the console.
