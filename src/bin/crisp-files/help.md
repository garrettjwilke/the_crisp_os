# files
> Graphical file manager for home, disks, and Trash.

- Open Files from the desktop dock or:
`files`

- Open the Trash folder:
`files --trash`

- Open a folder:
`files /`
`files /home/homeless`

- Click a file or folder to select it. Double-click a folder to enter it, or a file to open it with the registered app.

- The Up arrow goes to the parent folder. The breadcrumb jumps to a parent path. A scrollbar appears when the folder overflows.

- File, Edit, and View menus hold New Window, New Folder, Open, Rename, Close, Cut, Copy, Paste, Move to Trash, Put Back, Empty Trash, icon or list view, and Show Hidden Files. Hidden dotfiles stay out of the listing until Show Hidden Files is on. Right-click or Ctrl-click opens the same Open / Rename / Trash actions. The scroll wheel scrolls the listing. Paste copies files and folders; if a name already exists, Files uses `name copy`. Click the title-bar arrow to hide or show the menu strip. Keyboard: arrows, Enter, Backspace, Cmd-N, Cmd-C/X/V, Cmd-W.

- Files can open up to four windows. File > New Window or `Cmd-N` opens another browser. Each window has its own folder, selection, and view. Copy in one window and paste in another, or drag a file onto a folder in the other window. Drop onto a folder moves the items; hold Option while dropping to copy. Closing the last window quits Files. If Files is already running, opening Home, Disk, Trash, or a folder from the desktop opens another window.

- The sidebar lists Home, Root, inserted floppies, attached disk images, extra mounted disks, and Trash. System disks such as the OS, home, apps, and wiki volumes stay hidden. Volume names come from the disk label when the filesystem provides one. Click a place to open it. Click and drag a removable volume onto Trash to eject it. An eject glyph on a removable volume unmounts it. Right-click a volume for Open, Eject, and Properties. A folder with more than 128 items shows an alert after the listing is truncated. Multi-item copy or move shows a progress dialog, and a failure shows an alert.

- Right-click a file for Open, Copy, Cut, Rename, Move to Trash, and Properties. Right-click empty folder space for New Folder, Paste, Select All, and Properties. In list view, drag a column header edge to resize it; a dithered line shows the new edge until you release the mouse. Right-click a column title to show or hide Type, Size, and Date. Name stays visible. Files remembers the enabled columns and their widths.

- Readable disks include crispfs, HFS, HFS+, FAT12, FAT16, and FAT32. Extra volumes mount under `/media`.

- Trash keeps the original path. Put Back restores the selected item. Empty Trash deletes Trash contents after a confirm dialog.

- Files remembers the last window position, size, maximize, and fullscreen state. The title-bar fullscreen button enters true fullscreen; move the pointer to the top-center of the screen to show the overlay title bar.
