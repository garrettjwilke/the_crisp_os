# epubReader
> EPUB ebook reader with a library, bookmarks, highlights, and on-device conversion.

- Open epubReader from the desktop or:
`epubReader`

- Open a book:
`epubReader ~/Documents/book.epub`

- Add a book with File > Open. The Open dialog starts in the last folder used to open a book and shows EPUB files by default. Use the type dropdown to choose All Files. The library lists only converted books that you have opened. Double-click a title to read.

- Reading keys: Left/Right or Space turn pages, Up/Down scroll a line in Scroll Mode, `t` opens the table of contents, `b` bookmarks, `h` highlights the selection, `c` copies, `f` cycles fonts, `d` toggles dark mode.

- View > Page Mode flips a screen at a time. View > Scroll Mode uses the window scrollbar so a chapter can be scrolled. Text wraps to the full content width, including after the window is resized.

- The window remembers its last position, size, maximize, and fullscreen state. The title-bar fullscreen button, View > Fullscreen, Ctrl-F, and F11 enter true fullscreen with no title bar or resize edges. Move the pointer to the top-center of the screen to show a compact overlay title bar.

- Opening a book shows a wait cursor and the current stage, such as "Checking book...", "Reading book...", or "Loading chapter...", until the first page is ready.

- Prefs, library, bookmarks, and highlights live in `~/.config/epubReader/`.

- Only converted books open in the reader. If a book still has images, fonts, CSS, or oversized chapters, File > Open asks to convert it first. Conversion is a system-critical job: other windows are blocked, a progress dialog shows the current stage, and Cancel stops the conversion. Large books can take several minutes. Host conversion remains `python3 ports/nugbook/epubtrim.py book.epub`.
