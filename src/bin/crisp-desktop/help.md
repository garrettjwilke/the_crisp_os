# desktop
> Graphical desktop shell with wallpaper, dock, and app launcher.

- Start the desktop from the text console:
`/bin/crisp-desktop`

- Or enable **Start desktop at boot** in Settings → User. The next boot skips the login TTY and opens the desktop. If the desktop exits, the login shell starts as a recovery console.

- After the desktop paints, auto-connect runs in the background when `auto=up`. A toast reports the SSID or Ethernet address, or a short failure. If the link is already up, auto-connect is skipped.

- Open the Status Panel by clicking the small 8x8 button above Edit on the dock, or with the configured `Cmd` shortcut (default `Cmd-/`). The panel card still appears in the screen corner chosen in Settings → Status Panel. When the dock is hidden, reveal it from the bottom-center band or use the shortcut.

- The Status Panel Quick tab has a Network On/Off button, a Network settings button, and any pinned quick settings. Theme and Title double-click open a choice list. Click the value you want. Checkboxes still toggle in one click. Wallpaper, dock size, and mouse speed are in Settings. Apps open from the dock and launcher. The panel clock starts on 12-hour time and follows Settings → Date & Time for 12-hour or 24-hour time and the date format. Click the clock to open that page.

- Open the app launcher:
`Cmd-Space`

- Quit the focused app:
`Cmd-Q`

- **System Settings** sits above the Status Panel footer. Return to the TTY shell from **TTY shell**, to the left of **Reboot** and **Shut Down**.

- The dock sits at the bottom center and grows with the number of pinned and running apps. Hover an icon to see its name. Dock icons launch or raise apps. Terminal, Files, Editor, and Settings are pinned by default. GUI Lab stays in the launcher. The Status Panel button sits above Edit and does not take an icon slot. Fullscreen always autohides the dock, even when Smart auto-hide and Hide dock when maximized are off. Other apps can still open and come to the front while an app stays fullscreen. When the dock is hidden, move the pointer to the bottom-center band of the screen to show it, or open the Status Panel with the shortcut.

- Click Edit on the dock label strip to change pins. Select an icon, drag it to a new slot or use Move Left / Move Right, and Remove to unpin it. Click + to add an app. Save keeps the new pins; Cancel leaves them unchanged.

- Desktop icons: Home sits at the top of the desktop, Trash stays at the bottom, and each inserted floppy appears under Home with its volume name. When booted from a floppy, that disk appears as **crisp OS** and can be ejected once the desktop is up because the OS runs from a RAM disk; insert another floppy in its place. The desktop checks all floppy drives about every two seconds without starting the motor. An inserted 800K disk mounts automatically while **Reading disk...** is shown. If the disk is blank or has an unknown format, the desktop asks **Format disk?** once. **Format** opens Disk Utility with that floppy selected, **Eject** ejects it, and **Cancel** leaves it in the drive. If the disk cannot be read, the desktop reports the error and offers **Eject**. A disk you unmount yourself stays unmounted until you open its icon or insert it again. Home opens your home folder, and Trash opens the Trash. Extra hard-disk volumes stay in Files. Files dropped on the desktop are copied into `~/Desktop` and shown as icons. Drop files on Disk to copy them onto that volume, or on Trash to move them to Trash. Drag Disk onto Trash to eject it.
- Floppy apps: GUI apps found on a mounted floppy are added to All Apps. After that floppy is ejected, trying to open one of its apps shows **Insert floppy "... "** and opens it automatically once the matching volume is mounted. A floppy can describe its apps in `/etc/floppy_apps`; the boot/root disk can predeclare optional floppies with `app-name|floppy-label|/path/inside/floppy` lines.

- Right-click or Ctrl-click the wallpaper or an icon for Open. A floppy also offers Eject, even when it is not mounted. If changes cannot be written to the disk, the desktop asks before ejecting it anyway. The scroll wheel scrolls lists and other scrolling views. A Wombat USB-to-ADB adapter can keep its default right-click (Control-click) and wheel-as-arrow-keys modes, or use NeXT / RIGHT CLICK mode for a true second button.

- Desktop preferences live in `~/.config/desktop/`.
