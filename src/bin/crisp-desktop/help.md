# desktop
> Graphical desktop shell with wallpaper, dock, and app launcher.

- Start the desktop from the text console:
`/bin/crisp-desktop`

- Or enable **Start desktop at boot** in Settings → User. The next boot skips the login TTY and opens the desktop. If the desktop exits, the login shell starts as a recovery console.

- After the desktop paints, auto-connect runs in the background when `auto=up`. A toast reports the SSID or Ethernet address, or a short failure. If the link is already up, auto-connect is skipped.

- Open the Status Panel by clicking the marked screen corner, or with the configured `Cmd` shortcut (default `Cmd-/`). The corner mark comes from `assets/icons/panel_nub_16.png` and `assets/icons/panel_nub_8.png`: indexed PNGs with palette 0=transparent, 1=white, 2=black. Settings → Status Panel chooses Big (16x16, default) or Small (8x8). Hovering the corner does not open the panel. The corner mark stays on top of every window, including fullscreen apps.

- Open the app launcher:
`Cmd-Space`

- Quit the focused app:
`Cmd-Q`

- Return to the TTY shell from the corner panel **TTY shell** button, to the left of **Reboot** and **Shut Down**.

- The dock sits at the bottom center and grows with the number of pinned and running apps. Hover an icon to see its name. Dock icons launch or raise apps. Terminal, Files, Editor, and Settings are pinned by default. GUI Lab stays in the launcher. Fullscreen always autohides the dock, even when Smart auto-hide and Hide dock when maximized are off. Other apps can still open and come to the front while an app stays fullscreen. When the dock is hidden, move the pointer to the bottom-center band of the screen to show it. The corner button stays usable in fullscreen.

- Click Edit on the dock label strip to change pins. Select an icon, drag it to a new slot or use Move Left / Move Right, and Remove to unpin it. Click + to add an app. Save keeps the new pins; Cancel leaves them unchanged.

- Desktop icons: Disk, Home, and Trash. Click an icon to highlight it. Double-click to open it. Click the wallpaper to clear the selection. Disk opens `/`, Home opens your home folder, and Trash opens the Trash.

- Desktop preferences live in `~/.config/desktop/`.
