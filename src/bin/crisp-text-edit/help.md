# editor
> Graphical text editor using the shared text view and Open/Save dialogs.

- Open Editor from the desktop dock or:
`editor`

- Open a file:
`editor ~/Documents/notes.txt`

- File > Open and File > Save use the shared dialogs. The sidebar lists Home, Root, and inserted or attached disks so a file can be saved to a floppy without walking up to `/media`. Open starts in the last folder used to open a file, and Save starts in the last folder used to save a file. The type dropdown lists Text, Markdown, and All Files. If you type `cool-file` and Text is selected, Save writes `cool-file.txt`. A matching extension is kept. A different extension shows a warning; Save Anyway appends the selected extension. The dialog can switch between icon and list view, and list columns can be resized or shown from the header. `Cmd-S` saves. In the Save dialog, Return saves the typed name. The title shows `*` while the buffer is dirty, and closing, creating a new file, or opening another file with unsaved edits prompts to Save, Don't Save, or Cancel.

- Edit Cut/Copy/Paste use the system clipboard. `/bin/edit` remains the console editor.

- Editor remembers the last window position, size, maximize, and fullscreen state. The title-bar fullscreen button enters true fullscreen; move the pointer to the top-center of the screen to show the overlay title bar.
