# the crisp OS — Roadmap & TODO

This document tracks the planned architecture and next steps for **the crisp OS**. Everything is written with intent from the ground up: keep **the crisp kernel** tiny, keep the userland clean and POSIX-friendly, and make sure every graphical app shares a single, fast, resident API.

---

## 1. Number One Architectural Goal: the crisp Shared App & Graphics API

Before building a desktop environment or any GUI apps, we must design and build **the crisp API** — a single, resident, versioned system API in RAM (dispatched via `TRAP #1` or a shared library jump table) that **every app — including the desktop itself — calls into**.

### Core Rule
> Whenever we build an app (or the desktop) and need reusable UI, graphics, input, or system behavior that doesn't exist yet, **we add it to the crisp API first** instead of coding it inside the app. That way:
> - Updating the shared API instantly improves every app on the system.
> - App binaries stay tiny (5–20 KB) with zero duplicated toolkit code.
> - Visual polish, shortcuts, menus, and performance stay 100% consistent everywhere.

### Planned API Modules

#### A. 68k ASM Graphics Engine (`gfx_*`)
- [ ] **Display HAL abstraction**: unified surface/framebuffer struct supporting both the built-in 512×342 1-bit screen and external displays (e.g., Radius Full Page Display 640×864).
- [ ] **Hand-tuned 68k ASM 1-bit primitives**:
  - Fast `BitBlt` with arbitrary bit-shift alignment and modes (`COPY`, `OR`, `XOR`, `AND`, `BIC`).
  - Clipping rectangle stack & dirty-rectangle tracking (only redraw what changed).
  - Fast horizontal/vertical/Bresenham lines, filled/framed rectangles, rounded rectangles, 8×8 fill patterns & dithering.
- [ ] **Shared Font Engine**:
  - Read **Chicago 12** and **Geneva 9/12** proportional fonts directly from the Mac ROM (zero RAM cost!) for UI chrome, menus, and buttons.
  - Built-in **Terminus** monospace font (8×14 and optional 6×12) for terminals and code editors.
  - Unified `gfx_draw_text()` and `gfx_measure_text()` with clipping.
- [ ] **Hardware-synced Mouse Cursor**: VBL-synced cursor save/restore under mouse driver control so apps never fight over cursor drawing.

#### B. Window Manager & Event System (`ui_*`)
- [ ] **Window lifecycle**: `ui_win_create()`, `ui_win_destroy()`, `ui_win_move()`, `ui_win_resize()`, `ui_win_focus()`, `ui_win_invalidate(rect)`, z-order compositing, title bar close/minimize/shade boxes.
- [ ] **Unified Event Loop**: `ui_poll_event()` / `ui_wait_event()` delivering key down/up, mouse down/up/move/drag/double-click, menu selection, context menu, window focus/resize/close/redraw, and timer ticks.
- [ ] **Global Menu Bar & Context Menus**: declarative per-app menu bar registration (switches automatically when an app gains focus) + right-click / Ctrl-click popup context menus.

#### C. Shared Widget Toolkit (`ui_w_*`)
- [ ] Standard controls shared by every app: buttons, checkboxes, radio buttons, text fields, multiline text views, scrollbars, scrollable lists/tables, tabs, progress bars, separators.
- [ ] Standard system dialogs: Alert/Confirm box, Open File dialog, Save File dialog.
- [ ] System clipboard service (text + file list copy/cut/paste across apps).

#### D. Shared App Services (Home, XDG & MIME Types)
- [ ] **ABI Versioning**: versioned jump table / `TRAP #1` dispatch so older binaries remain compatible as new API functions are added.
- [ ] **Home Directory & XDG Path Helpers**: single-user home (`/home`, faked cleanly with no multi-user login friction) with shared API helpers so every app automatically follows XDG conventions:
  - `XDG_CONFIG_HOME` (`/home/.config`) for app & desktop configs
  - `XDG_DATA_HOME` (`/home/.local/share`) for app data, icons, and Trash
  - `XDG_CACHE_HOME` (`/home/.cache`) for temporary/regenerable cache files
  - `~/.local/bin` for user-installed binaries (included in default `$PATH`)
- [ ] **MIME Type & File Association API (`mime_*`)**:
  - Shared file-type recognition (by file extension + magic header bytes) so every app understands familiar file types (`text/plain`, `text/x-shellscript`, `application/x-crisp-exec`, images, audio, archives, etc.).
  - Shared app-association registry (system defaults in `/etc/mime.conf` + user overrides in `/home/.config/mimeapps.list`) mapping MIME types → default app + icon.
  - Shared `crisp_open_file(path)` call so the File Browser, Desktop, Launcher, and any app can open a file with its registered handler without hardcoding app paths.
- [ ] **Sound API**: simple beep + PCM buffer playback via Mac PWM sound hardware.
- [ ] **Settings/Config API**: standard key/value config reader & writer rooted under `~/.config/<app>/`.
- [ ] **Single-instance / app focus**: launching an already-running app brings its window to front unless it opts into multi-instance.

---

## 2. Shell, TTY & POSIX Polish (Immediate Next Work)

Before jumping into networking or graphics, the console, shell, and POSIX foundation need to feel rock-solid and pleasant to use every day.

### Home Directory & XDG Environment (Single-User, Familiar Layout)
- [x] **Separate home disk (`HD20_the_crisp_home.hda`) & `/etc/mounts`**: dedicated 8 MB `crispfs` home disk on SCSI ID 2 (preserved across `make clean`), auto-mounted on boot via human-readable `/etc/mounts`.
- [x] **First-boot CLI setup (`/bin/setup`)**: prompts for lowercase username (`a-z`, `0-9`, `-`, `_`, spaces auto-converted to `_`), stores username exclusively in `/home/.crisp_user`, creates `/home/<username>` + full XDG layout (`.config`, `.config/mimeapps.list`, `.local/bin`, `.local/share`, `.cache`, `.profile`, `.bashrc`, `Documents`).
- [x] **Single-user `/home` experience**: shell opens in `$HOME` (`<username>:~# `), or clearly displays `the crisp (no home):/# ` if `HD20_the_crisp_home.hda` is not attached.
- [x] **Tilde (`~`) expansion in shell**: expands `~` and `~/...` to `$HOME` everywhere (`cd ~`, `ls ~/.config`, `edit ~/.profile`).
- [x] **Default XDG env vars & `~/.profile` sourcing**: exports `USER`, `HOME`, `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `XDG_CACHE_HOME`, prepends `~/.local/bin` to `PATH`, and sources `~/.profile` on login.

### Known Bugs & Missing Shell Features
- [x] **Fix bare `KEY=VALUE` assignments in boot shell** (`PATH=/test:$PATH` now works directly!).
- [ ] **Unify into one shell**: transition to launching standalone `/bin/sh` as PID 1 on boot (instead of maintaining both `kernel/shell.c` and `user/bin/sh.c`), and move built-in coreutils (`ls`, `cat`, `cp`, `mv`, `rm`, `mkdir`, `grep`, `wc`, `head`, `tail`, `stat`, `df`, `mount`, `umount`, `hexdump`) into standalone `/bin/*` binaries.
- [x] **Quoting & escaping**: proper single quotes (`'...'` literal, no `$VAR` expansion), double quotes (`"..."` with `$VAR`/`${VAR}`/`$?` expansion), and backslash escaping (`\`).
- [ ] **Control flow & scripting**:
  - Multi-line `if ...; then ...; elif ...; else ...; fi`
  - `for var in ...; do ...; done`
  - `while ...; do ...; done`
  - Command substitution `$(...)`
  - `source` / `.` to run a script in the current shell environment
  - `alias` / `unalias`
  - Filename globbing (`*`, `?`, e.g. `ls /etc/*.conf`, `rm /tmp/*.txt`)
  - Background jobs (`cmd &`)
- [ ] **I/O Redirection & Real Pipes for `/bin/*` executables**:
  - Per-process FD table (`fds[16]`) + `SYS_DUP2` in **the crisp kernel** so spawned `/bin/*` programs inherit redirected `stdin`/`stdout`/`stderr`!
  - Input redirection (`cmd < file`) and stderr redirection (`2>`, `2>&1`).
  - Real kernel pipe wiring between spawned processes (`ls /bin | grep sh | wc`).

### Interactive TTY & Console Experience
- [x] **Command history**: Up/Down arrow keys cycle through previous 16 commands.
- [x] **In-line editing**: Left/Right arrow keys move cursor within the current command line; `Ctrl-A` (start), `Ctrl-E` (end), `Ctrl-K` (kill to end), `Ctrl-U` (clear line), `Ctrl-W` (delete previous word), `Ctrl-L` (clear screen).
- [x] **Tab completion**: press `Tab` to autocomplete command names from builtins/`$PATH` and file/directory paths.
- [x] **Key repeat**: auto-repeat when holding down a key (Backspace, Arrows, letters) on both ADB (SE/Classic) and VIA (Plus) keyboards.
- [ ] **Job control signals**: `Ctrl-C` aborts the current shell line cleanly (done); still need `SIGINT` delivery to interrupt a running userland process + `Ctrl-D` EOF.
- [x] **Expanded VT100/ANSI support**: cursor relative moves (`ESC[A/B/C/D`), clear line (`ESC[2K`), and `theme` dark/light toggle (scrollback buffer & bold/underline still TODO).

### Built-in Help / `tldr` Documentation System (CLI Standard)
- [ ] **Rule: Every CLI app requires a `tldr` page** before it is considered complete — no cryptic, undocumented commands or cramped one-line help menus.
- [ ] **Clean, easy-to-edit page format** (inspired by `tldr-pages`, see `ignore/tldr` for style reference):
  - Plain text / lightweight Markdown files stored on disk (e.g., `/usr/share/tldr/<cmd>.md` or `/etc/tldr/<cmd>.md`), editable right inside **the crisp OS** with `/bin/edit`.
  - Standard structure per command:
    - Command name & one-sentence plain-English summary
    - Concise, real-world usage examples (`- Description:` followed by indented example command with `{{placeholder}}` arguments)
- [ ] **Shared `/bin/tldr` & `help` viewer**:
  - `help` (no args): clean, categorized, easy-to-read command index (auto-generated from available pages + builtins).
  - `help <cmd>` or `tldr <cmd>`: renders that command's formatted page cleanly with reverse-video headers / highlighted examples and pagination (`Space`/`q`) if taller than the screen.
  - `tldr --list` / `help -a`: lists all documented commands; supports `<cmd> --help` delegating to the same page via a shared helper in `libcrisp.a`!

### POSIX `libcrisp.a`, Kernel & Storage Gaps
- [ ] **Filesystem & VFS completeness**:
  - Atomic `SYS_RENAME` in **the crisp filesystem** (`crispfs`) instead of copy + unlink.
  - `rmdir`, `chmod`, and symbolic links (`ln -s` / `readlink`).
  - **FAT16/32 write support** (create, write, mkdir, unlink on `/mnt` disks).
  - **IWM/SWIM 800K floppy driver** (`/dev/fd0`, `/dev/fd1`) for reading/writing Mac floppies.
  - Boot-time startup script (`/etc/rc`) executed automatically on boot.
  - Multi-disk build support (`HD00_the_crisp_os.hda`, `HD10_the_crisp_apps.hda`, etc.).
- [ ] **POSIX `libcrisp.a` additions for easy porting**:
  - `getopt()`, `qsort()`, `bsearch()`, `strtok()`, `sscanf()`, `strtoul()`, `strerror()`.
  - `<time.h>`: read real wall-clock date/time from the Mac VIA RTC chip (`time()`, `gettimeofday()`, `localtime()`, `strftime()`).
  - `<signal.h>`: `signal()` / `kill()` for `SIGINT` / `SIGTERM`.
  - `<termios.h>`: standard `tcgetattr()` / `tcsetattr()` wrapper over `ioctl()` so ported Unix editors (`kilo`, `vi`, `less`, `lua`) compile with minimal or zero patches.

---

## 3. Networking (Modular TCP/IP Stack)

Keep networking cleanly modular so **the crisp kernel** stays small and fast when networking isn't needed, while supporting real Ethernet and serial networking when enabled.

### Hardware Network Drivers
- [ ] **DaynaPORT SCSI/Link** driver (also powers **BlueSCSI v2** Wi-Fi/network mode and **Snow** NAT Ethernet).
- [ ] **Asante EN/SC** SCSI Ethernet adapter driver.
- [ ] **SLIP over SCC** (Channel B printer port) for serial networking with a host Mac/Linux box or Snow serial bridge.
- [ ] Clean network interface abstraction (`netif_t`: MAC address, link state, `tx_packet()`, `rx_poll()`).

### TCP/IP Stack & Socket ABI
- [ ] Integrate **lwIP** (lightweight MIT/BSD TCP/IP stack, ~50–70 KB) with ARP, IPv4, ICMP, UDP, TCP, DHCP, and DNS.
- [ ] Add BSD socket syscalls to `TRAP #0`: `socket`, `connect`, `bind`, `listen`, `accept`, `send`, `recv`, `sendto`, `recvfrom`, `select`/`poll`, `setsockopt`, `closesocket`.
- [ ] Add POSIX networking headers to `user/include/`: `<sys/socket.h>`, `<netinet/in.h>`, `<arpa/inet.h>`, `<netdb.h>`.

### Network Userland Tools (`/bin`)
- [ ] `ifconfig` — view/configure IP, netmask, gateway, link status.
- [ ] `dhcp` — automatic IP/DNS configuration via DHCP.
- [ ] `ping` — ICMP echo test with round-trip timing.
- [ ] `nslookup` — DNS resolver test.
- [ ] `nc` / `telnet` — raw TCP client.
- [ ] `httpget` — simple HTTP file downloader (useful for fetching packages/updates directly onto **the crisp OS**).

---

## 4. Hardware Drivers & Desktop Environment (Built on `the crisp API`)

Once **the crisp API** is in place and the shell/POSIX/network foundations are solid, build the graphical desktop and apps cleanly on top of the shared API.

### Additional Hardware HAL Drivers
- [ ] **Mouse driver**: Mac SE/Classic ADB mouse + Mac Plus VIA/SCC quadrature mouse (`/dev/mouse` + direct feed into the `ui_*` event queue).
- [ ] **Sound driver**: Mac PWM audio (`/dev/dsp` + `the crisp API` sound calls).
- [ ] **Radius Full Page Display** HAL driver (640×864 external display) + `CPU=68020` build target.

### the crisp Desktop (First Client of `the crisp API`)
- [ ] Desktop shell (`desktop` / `/bin/desktop`): menu bar with clock & network indicator, dithered/custom wallpaper, Trash, window manager chrome, auto-hiding dock, and quick app launcher (`Cmd-Space`).
- [ ] **Core Desktop Apps** (all tiny CRX1 binaries calling `the crisp API`):
  - **Terminal**: wraps `/bin/sh` with a pseudo-TTY (`/dev/ptmx`) inside a crisp window using Terminus.
  - **Files**: Finder-like file manager browsing **the crisp filesystem** (`/`), FAT volumes (`/mnt`), and floppies, with icon/list views and copy/cut/paste/rename/delete.
  - **Text Editor**: GUI editor using shared text view + Open/Save dialogs.
  - **System Monitor**: live CPU, RAM (`kalloc`), processes (`ps`), and disk usage.
  - **Settings**: tabbed control panel (Display, Mouse, Sound, Network, Date/Time, Dock/Wallpaper).
  - **Network Apps**: lightweight IRC client, wiki/book reader, file transfer, and simple web/gopher client.
