# settings
> Desktop control panel with a sidebar of preference pages.

- Open Settings from the desktop dock or:
`settings`

- Pages: Themes, Dock, Status Panel, Windows, User, Date & Time, Mouse, Screensaver, Sound, Network, plus **open-wombat** when an open-wombat ADB-USB adapter is connected.

- open-wombat: the page stays in the sidebar so a late-attached adapter can be found with **Refresh**. The page has two tabs: **General** chooses right-button behavior (Ctrl-click or real right button), mouse speed (1x-16x), and scroll-wheel mode (true wheel or arrow keys); **Controllers** manages game-controller keyboard-mapping profiles. Built-in profiles are **Arrows** and **WASD**, and they can be remapped and renamed like a custom profile. Pick any profile from the scrollable list; click **New** to name a custom profile (up to 8), click any control in the two-column grid to choose a keyboard key or None, then **Save**; **Use** makes it active. All controls are on one page. Profile changes are stored on the adapter in flash. **Refresh** re-probes the adapter and reloads settings and profiles without a power cycle. Status text reports not detected, firmware/OS protocol mismatch, or a transfer/checksum failure instead of a generic old-firmware warning. Protocol v3 firmware (0.7.2 or later) is required for controller profiles. Flash 0.7.3 for the keyboard/mouse activity LED fix.

- Screensaver: choose how long the machine sits idle before the screen blanks. Never leaves the desktop up. The list is Checkerboard, Flashing Bars, Bouncing Ball, and Lightspeed. Checkerboard is the default. Each saver has its own speed and size settings. **Preview** runs the selected saver until a key or click. The choice is saved with the other desktop preferences.

- Date & Time: each hour, minute, second, year, month, and day field is labeled. Click a field and type the value, or use + and −. Up and Down also change the focused field, and Tab moves to the next one. **Set Time** applies the edit. The clock starts on 12-hour time. Choose a 12-hour or 24-hour display, and pick the date format from the Date drop-down. The Status Panel clock uses those choices. Click the clock in the panel to open this page.

- Themes: pick a preset, or edit patterns and fonts. Font buttons open the font picker. Pattern rotation opens a list of 0, 90, 180, and 270 degrees. New installs start on Compact, with **Thin titlebars** on. Thin titlebars use 14px titlebars that follow the active and inactive title patterns, with regular-sized buttons, and are saved with the theme. Palette windows keep their original slim chrome. Classic keeps the taller 19px titlebars. **Save Theme...** stores the current look; Return saves the typed name.

- Dock: Smart auto-hide hides the dock until the pointer reaches the bottom-center band. Hide dock when maximized does the same while any window is maximized. Fullscreen always autohides the dock, even when those options are off.

- Status Panel: choose the screen corner where the panel card appears with the Corner radio buttons, and set the shortcut. Pin Theme, Dock auto-hide, Title buttons right, Title double-click, or Test alert beep. Open the panel from the small button above Edit on the dock, or with the shortcut. The Quick tab also has Network On/Off and Network settings. **System Settings** sits above the panel footer, which has **TTY shell**, **Reboot**, and **Shut Down**.

- User: set the login name and **Start desktop at boot**. That checkbox skips the login TTY on the next boot and starts the desktop. Use **TTY shell** in the Status Panel to return to the shell.

- Network: live adapter, link, IP, gateway, DNS, and Wi-Fi status. If no DaynaPORT adapter is present, the page shows `No network SCSI detected.` Otherwise choose DHCP Wi-Fi or bluescsi.ini. Associated BlueSCSI with no saved mode defaults to bluescsi.ini + DHCP; otherwise the default is DHCP Wi-Fi. bluescsi.ini supports DHCP or Manual IP. Manual IP fills Router and DNS from the live DHCP lease and suggests `.250` on that subnet. Scan and join Wi-Fi, manage saved networks, Connect / Disconnect / Reconnect, toggle auto-connect on boot, and edit interface settings. Config stays in `~/.config/network/`.

- Close the window with the title-bar close box, `Cmd-W`, or `Cmd-Q`.

- Each change is saved immediately under `~/.config/desktop/` (and `/home/.crisp_user` for the user name).
