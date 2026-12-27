# settings
> Desktop control panel with a sidebar of preference pages.

- Open Settings from the desktop dock or:
`settings`

- Pages: Themes, Dock, Status Panel, Windows, User, Date & Time, Mouse, Sound, Display, Network. Display reports the current screen and work-area size.

- User: set the login name and **Start desktop at boot**. That checkbox skips the login TTY on the next boot and starts the desktop. `Cmd-Q` still returns to the shell.

- Network: live adapter, link, IP, gateway, DNS, and Wi-Fi status. Scan and join Wi-Fi, manage saved networks, Connect / Disconnect / Reconnect, toggle auto-connect on boot, and edit DHCP or static interface settings. Config stays in `~/.config/network/`.

- File menu: Close (`Cmd-W`). Click the title-bar arrow to hide or show the menu strip.

- Each change is saved immediately under `~/.config/desktop/` (and `/home/.crisp_user` for the user name).
