# editor
> Graphical text editor using the shared text view and Open/Save dialogs.

- Open Editor from the desktop dock or:
`editor`

- Open a file:
`editor ~/Documents/notes.txt`

- File > Open and File > Save use the shared dialogs. The sidebar lists Home, Root, and inserted or attached disks so a file can be saved to a floppy without walking up to `/media`. `Cmd-S` saves. In the Save dialog, Return saves the typed name. The title shows `*` while the buffer is dirty.

- Edit Cut/Copy/Paste use the system clipboard. `/bin/edit` remains the console editor.

- Editor remembers the last window position, size, maximize, and fullscreen state. The title-bar fullscreen button enters true fullscreen; move the pointer to the top-center of the screen to show the overlay title bar.
