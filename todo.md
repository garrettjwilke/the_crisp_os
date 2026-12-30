bugs found in current implementation or new things we need:
- [ ] remove HD00 HD10 HD20 from debug builds...this way it's easier to see real bluescsi images
- [ ] make plan for splitting floppies
- [ ] make plan for single partition hda for simplified releases
- [ ] make plan for fixing side panel to be in dock as permanent icon next to all apps icon
- [ ] need to test floppy boot...check if mounted home directory is working...check if wiki mount reads...what do other OS mounts do?
- [ ] quiet boot to hide tty messages...nice boot loading progress bar
- [ ] the file transfer http page is really ugly...need better file browser for the HTML page
- [ ] apps need a "full name" and a "binary name"...launching binary name in terminal launches app, but the full name is used in the app launcher, dock, and all apps...so "crisp-browser" is the binary name, but the full name should simply be "Browser"...this way our dock and launcher and all apps dont start with "crisp"
- [ ] the "bench" app is in the apps, but does nothing...needs to be called "crisp-bench" and a full gui
- [ ] themes are ugly...need to redesign them
- [x] some windows need the ability to not be able to be resized...
- [x] need padding for settings window
- [x] clicking inside of an inactive window should not activate any UI in that app, it should only focus the window...this prevents unwanted clicks
- [x] connecting to wifi on actual hardware requires disconnect then connect and it works
- [x] remove "reconnect" from wifi settings
- [x] on a fresh install, the cli asks for a username...but we launch GUI first now...we need a GUI username input
- [x] the corner panel thing is bad UX...it covers up apps in use...need to find a better way
- [x] all apps does not have a scrollbar, so we cannot view all apps
- [x] ota is broken
- [x] notificatins need a close button
- [x] notifications need to be smaller
- [x] browser should not open images in new windows...
- [x] fullscreen apps should be able to be window shaded...after window shading a full screen app, the title bar should be drawn with the size and position as if the window was not full screen...then unshading the window should bring it back up to fullscreen again


new stuff needed:
- [ ] format disks for amiga and ibm and fat
- [x] mouse driver...need right click and scroll wheel...wombat has both
- [ ] boot loader
- [ ] os and app upgrade process...needs a repo
- [x] file manager doesn't really do much

# the crisp OS — Roadmap & TODO

This document tracks the planned architecture and next steps for **the crisp OS**. Everything is written with intent from the ground up: keep **the crisp kernel** tiny, keep memory and CPU sharing rock-solid, keep the userland clean and POSIX-friendly, and make sure every graphical app shares a single, fast, resident API.

---

## 1. Number One Priority: Memory Management, Fair CPU Scheduling & Shared 68k ASM Core

Before running a multi-window desktop and multiple concurrent apps on a 4 MB no-MMU 68000/68020, **the crisp kernel** and **the crisp API** must coordinate memory and CPU time cleanly so no single app can hog the CPU or leak/fragment RAM.

### Memory Management (No-MMU 68k)
- [x] **Per-process memory ownership & auto-reclaim**: every `kmalloc_pid` / slab allocation is tagged with its owning PID; `kalloc_free_pid(pid)` automatically frees 100% of a process's RAM on exit or `kill`.
- [x] **Fragmentation resistance (slab pools)**: 64-byte and 128-byte fixed slab pools serve small allocations without fragmenting the main coalescing heap (movable handles still optional for future large bitmaps).
- [x] **Per-app safety guards**: trailing `0xCAFEBABE` heap guard cookies + `0xDEADBEEF` stack overflow canaries checked on free/reap.
- [x] **Shared resident code in RAM**: keep common GUI/widget/font API routines resident once in RAM via `TRAP #1`.

### Fair CPU Scheduling & Multi-App Coordination
- [x] **Preemptive 68k ASM timeslicing**: unified 60 Hz VIA VBL IRQ & `TRAP #2` exception-frame context switch (`d0-d7/a0-a6`) safe on both MC68000 (6-byte frame) and MC68020 (8-byte Format 0 frame), with `preempt_disable()`/`preempt_enable()` around SCSI I/O.
- [x] **Zero-CPU idle sleeping & background jobs (`&`) + `kill`**: sleeping processes wait at 0% CPU via `stop #0x2000`; shell supports `cmd &`, `ps` (live ticks & per-PID RAM), and `kill <pid>`.
- [x] **Priority tiers**: `PRIO_HIGH` (shell/desktop), `PRIO_NORMAL` (foreground apps), `PRIO_LOW` (background jobs).
- [x] **Fast shared IPC & synchronization**: lightweight message queues / shared-memory buffers and atomic lock primitives in 68k ASM for desktop-to-app coordination.

### Shared 68k ASM Core (`src/api/` & `src/kernel/arch/m68k/`)
- [x] Hand-tuned 68000 ASM `memcpy` / `memset` (`src/api/asm_mem.S`) and `strlen` / `strcmp` (`src/api/asm_str.S`) shared by all apps via `libcrisp.a`.
- [x] Hand-tuned 68000 ASM 1-bit graphics/blitting routines exposed through the shared API.

---

## 2. Shared App & Graphics API (`the crisp API`)

Before building a desktop environment or any GUI apps, we must design and build **the crisp API** — a single, resident, versioned system API in RAM (dispatched via `TRAP #1` or a shared library jump table) that **every app — including the desktop itself — calls into**.

### Core Rule
> Whenever we build an app (or the desktop) and need reusable UI, graphics, input, or system behavior that doesn't exist yet, **we add it to the crisp API first** instead of coding it inside the app. That way:
> - Updating the shared API instantly improves every app on the system.
> - App binaries stay tiny (5–20 KB) with zero duplicated toolkit code.
> - Visual polish, shortcuts, menus, and performance stay 100% consistent everywhere.

### Planned API Modules

#### A. 68k ASM Graphics Engine (`gfx_*`)
- [x] **Display HAL abstraction**: unified surface/framebuffer struct supporting both the built-in 512×342 1-bit screen and external displays (e.g., Radius Full Page Display 640×864).
- [x] **Hand-tuned 68k ASM 1-bit primitives**:
  - Fast `BitBlt` with arbitrary bit-shift alignment and modes (`COPY`, `OR`, `XOR`, `AND`, `BIC`), plus `gfx_draw_icon` with an optional mask.
  - Clipping rectangle stack & dirty-rectangle tracking (only redraw what changed).
  - Fast horizontal/vertical lines, filled/framed rectangles, 8×8 fill patterns & dithering.
  - Remaining polish: Bresenham diagonals and rounded rectangles.
- [x] **Shared Font Engine**:
  - Read **Chicago 12**, **Geneva 9/12**, and **Monaco 9** directly from the Mac ROM (zero kernel binary cost!), plus built-in **Terminus 8×14 / 6×12** and 21 on-demand CC0/open-source `.cfnt` fonts in `/etc/fonts/` (64 KB LRU cache).
  - Semantic UI font roles (`UI_FONT_BODY` = Geneva 9, `UI_FONT_HEADER` = Geneva 12, `UI_FONT_CHROME` = Chicago 12, `UI_FONT_MONO` = Monaco 9).
  - Unified `gfx_draw_text*()` and `gfx_measure_text*()` with clipping and styles.
- [x] **Hardware-synced Mouse Cursor**: VBL-synced cursor save/restore under mouse driver control so apps never fight over cursor drawing.

#### B. Window Manager, Window Types & Event System (`ui_*`)
- [x] **Window lifecycle**: `ui_win_create()`, `ui_win_destroy()`, `ui_win_move()`, `ui_win_resize()`, `ui_win_focus()`, `ui_win_invalidate(win, rect)`, min/max size constraints, z-order layers & compositing.
- [x] **Window chrome & title bar actions**: composable chrome flags (`UI_WF_TITLEBAR`, `UI_WF_RESIZABLE`, `UI_WF_CLOSE_BTN`, `UI_WF_MIN_BTN`, `UI_WF_MAX_BTN`, `UI_WF_SHADE_BTN`, `UI_WF_PIN_BTN`, `UI_WF_NO_ACTIVATE`, `UI_WF_MODAL`, `UI_WF_DISMISS_OUTSIDE`, `UI_WF_SHADOW`) so some windows have a full title bar with action buttons, some have only a close button, and others are borderless/compact.
- [x] **Window types (presets built on chrome/behavior flags + z-layers)**:
  - **Document / Standard (`UI_WIN_DOCUMENT`)**: full title bar, close/minimize/maximize/shade buttons, resizable with grow box (e.g., Terminal, Editor, Files).
  - **Settings / Inspector (`UI_WIN_SETTINGS`)**: title bar with close (and optional minimize), fixed-size or constrained resize, geared for sidebars/tabs/pages.
  - **Modal Dialog / Alert (`UI_WIN_MODAL`)**: blocks input to parent window/app, classic double-border or title-bar frame, no resize/minimize, `Enter`/`Esc` default/cancel handling, beep + flash on outside click.
  - **Floating Palette / Utility (`UI_WIN_PALETTE`)**: slim title bar with close-only button, floats above app windows, **non-activating** (doesn't steal keyboard focus from the active document).
  - **Popup / Popover / Dropdown (`UI_WIN_POPUP`)**: no title bar, 1px/shadowed frame, auto-dismisses on outside click or `Esc`, never appears in dock/taskbar (context menus, dropdowns, autocomplete).
  - **Tooltip (`UI_WIN_TOOLTIP`)**: lightweight borderless click-through hover label that auto-hides on mouse move or timeout.
  - **Toast / Notification (`UI_WIN_TOAST`)**: corner-anchored, non-activating, optional close-only button, auto-dismiss timer (Wi-Fi status, disk mount, alerts).
  - **Overlay / Launcher / HUD (`UI_WIN_OVERLAY`)**: borderless centered surface that grabs keyboard while open (e.g., `Cmd-Space` launcher, `Cmd-Tab` switcher, volume/status HUD).
  - **Fullscreen / Splash (`UI_WIN_FULLSCREEN`)**: borderless full-display surface for boot picker, fullscreen terminal, or games.
  - **Desktop & Panel Layers (`UI_WIN_DESKTOP`, `UI_WIN_PANEL`)**: reserved bottom (desktop wallpaper/icons) and dock layers that define the usable **work area** so maximized/new windows never overlap them.
- [x] **`crisp-gui-lab` test coverage for every window type**: add a dedicated test window (and launcher button/menu item) in `/bin/crisp-gui-lab` for each window type above (Document/Resizable, Fixed Settings, Modal Alert, Floating Palette, Popup/Popover, Tooltip, Toast, Overlay, Fullscreen) to stress-test chrome, focus, z-order, clipping, resize, and dismissal before building the desktop.
- [x] **Unified Event Loop**: `ui_poll_event()` / `ui_wait_event()` delivering key down/up, modifier state (Shift/Ctrl/Cmd/Option), mouse down/up/move/drag/double-click, mouse capture/grab, menu selection, context menu, window focus/resize/close/redraw, and timer ticks (`ui_timer_*`).
- [x] **In-App Menus & Context Menus**: declarative per-window menu registration (File, Edit, …) drawn as a collapsible strip under the title bar. The WM automatically adds a title-bar up/down arrow when a window has a collapsible menu; windows with no menu get no strip and no arrow. Keyboard accelerators work while the strip is hidden. Context menus open on right-click or Ctrl-click. Menu items may nest into cascading submenus. There is no always-on system menu bar; a dock comes later with the desktop.

#### C. Fast Text Engine, Scrolling & Rich Text Rendering (`text_*` / `rt_*`)
> Text drawing, scrolling, and resize redraws are the #1 performance bottleneck on a 7.83 MHz 68000 / 16 MHz 68020 1-bit display. Designing text and scrolling for speed from day one ensures Terminal, Editor, Help, Files, and Readers feel instant.
- [x] **68k ASM fast text blitting**:
  - Byte-aligned 8px (`fb_blit_glyph8_aligned_asm`), narrow 2-byte shifted (`fb_blit_glyph8_shifted_asm`), 16px shifted (`fb_blit_glyph16_asm`), 24px wide (`fb_blit_glyph32_asm`), and 6×12 TTY (`fb_blit_glyph6x12_asm`) ASM fast paths with early horizontal/vertical clip rejection.
  - **Opaque & inverted text drawing modes** (single-pass foreground + background writes) and algorithmic bold, italic, underline, strikethrough, and dithered dim styles.
- [x] **Hardware-speed scrolling (`gfx_scroll_rect` + `ui_win_begin_scroll`)**:
  - Shift already-rendered pixels inside a viewport using word/longword-aligned 68k ASM `fb_copy_rect_asm`, then **only redraw the newly exposed strip** (`rt_scroll`) and flush only the touched dirty rect.
  - Event coalescing: merge consecutive scroll/resize/redraw events per 60 Hz VBL frame so the 68000 never falls behind queuing stale repaints.
- [x] **Fast window resize & text reflow**:
  - **Line-wrap / offset cache** (`rt_layout()`): caches wrapped lines by width and skips work when unchanged.
  - **Dirty-rect partial redraws** (`ui_win_invalidate`) and **68k ASM incremental XOR selection** (`rt_select_update` via `fb_invert_rect_asm` + tight dirty-rect present).
  - Classic **outline/rubber-band resize** (zero reflow cost during drag).
- [x] **Rich Text Model & Renderer (`rt_*`)**:
  - [x] Flat span/run representation (zero per-span heap allocations): mixed fonts per line with baseline alignment, **bold**, *italic*, underline, strikethrough, inverted badges, dithered dim text, headings (H1–H3), word-wrapped paragraphs, bullet lists, blockquotes, horizontal rules, code blocks, clickable inline links, and 68k ASM XOR drag selection.
  - [x] Remaining: copy-to-clipboard (Phase 6 clipboard), keyboard caret navigation, incremental search highlighting, hover link highlight, and inline icons/bitmaps.

#### D. Shared Widget Toolkit, Navigation & Layout (`ui_w_*`)
- [x] **Layout & resize helpers**: lightweight rect-carving helpers (`gfx_rect_split_top/bottom/left/right`, inset/margin/gap) so resizable windows reflow toolbars, sidebars, status bars, and content panes cleanly with zero heap overhead.
- [x] **Navigation & multi-view containers**:
  - **Sidebars (`ui_sidebar`)**: collapsible/resizable left or right navigation pane with section headers, icons, and active item highlight (Settings categories, Files places/mounts, Help topics).
  - **Tabs (`ui_tabs`)**: horizontal/vertical tab strips, closable tabs, `Ctrl-Tab` cycling, and overflow handling (Terminal, Editor, Files).
  - **Pages / View Stack (`ui_pages`)**: switchable multi-page container driven by a sidebar, tab bar, or back/forward history.
  - **Split panes (`ui_split`)**: draggable horizontal/vertical dividers with minimum pane sizes.
  - **Toolbars, status bars & breadcrumbs** (`ui_toolbar`, `ui_statusbar`, `ui_breadcrumb`) + collapsible disclosure/accordion sections.
- [x] **Standard controls shared by every app**: buttons (default/cancel/toggle), checkboxes, radio buttons, text fields, multiline text views, scrollbars (with arrow hold-repeat and live thumb drag), scrollable lists/tables, progress bars, separators, dropdowns/combo boxes.
  - Core Phase 5A controls already in the tree: `ui_draw_button`, checkbox, radio, single-line text field, list, progress, dropdown, Tab focus helper, live scrollbar thumb drag.
- [x] **Standard system dialogs**: Alert/Confirm box, Open File dialog, Save File dialog, Progress dialog.
- [x] **System clipboard service**: typed clipboard (`text/plain`, `text/uri-list`) for copy/cut/paste across apps.

#### E. Shared App Services (Home, XDG & MIME Types)
- [x] **ABI Versioning**: versioned jump table / `TRAP #1` dispatch so older binaries remain compatible as new API functions are added.
- [x] **Home Directory & XDG Path Helpers**: single-user home (`/home`, faked cleanly with no multi-user login friction) with shared API helpers so every app automatically follows XDG conventions:
  - `XDG_CONFIG_HOME` (`/home/.config`) for app & desktop configs
  - `XDG_DATA_HOME` (`/home/.local/share`) for app data, icons, and Trash
  - `XDG_CACHE_HOME` (`/home/.cache`) for temporary/regenerable cache files
  - `~/.local/bin` for user-installed binaries (included in default `$PATH`)
  - Boot already exports `HOME` / `XDG_*`; remaining work is the shared path helpers.
- [x] **MIME Type & File Association API (`mime_*`)**:
  - Shared file-type recognition (by file extension + magic header bytes) so every app understands familiar file types (`text/plain`, `text/x-shellscript`, `application/x-crisp-exec`, images, audio, archives, etc.).
  - Shared app-association registry (system defaults in `/etc/mime.conf` + user overrides in `/home/.config/mimeapps.list`) mapping MIME types → default app + icon.
  - Shared `crisp_open_file(path)` call so the File Browser, Desktop, Launcher, and any app can open a file with its registered handler without hardcoding app paths.
- [x] **Sound API**: simple beep + PCM buffer playback via Mac PWM sound hardware.
- [x] **Settings/Config API**: standard key/value config reader & writer rooted under `~/.config/<app>/`.
  - `crisp_config_path/get/write/mkdirs` already exist; remaining work is per-key set and `~/.config/<app>/` helpers.
- [x] **Single-instance / app focus**: `ui_app_launch()` brings an already-running app to front; `ui_app_focus()` raises a PID's top window.

---

## 3. GUI & Desktop Implementation Order (API Roadmap & What Not to Miss)

Designing a GUI API from the ground up risks locking in early assumptions that fight you once you build the full desktop. Build in **strict dependency order** (testing every layer in `/bin/crisp-gui-lab` before moving on) and account for the subtle things mature GUI APIs (Mac Toolbox, X11/Win32, BeOS/Haiku, Plan 9) rely on from day one.

### Recommended Build Order (Bottom-Up Phases)
1. **Phase 1 — Geometry, Clipping, Blitting & Cursor Shielding (`gfx_*`)**
   - Rect math (`intersect`, `union`, `inset`, `empty`), clip rectangle stack, 68k ASM `BitBlt` + `gfx_scroll_rect`, and **cursor shielding** (hide/restore cursor only when a draw rect intersects the cursor bbox, never flickering the whole screen).
   - *Why first*: Every window, scroll, and widget depends on fast clipped blitting and flicker-free cursor handling.
2. **Phase 2 — Coordinate Spaces, Dirty Rects & Event Routing (`ui_*` core)**
   - Lock in **content-local `(0,0)` drawing coordinates** (API offsets by window content origin + scroll offset so apps don't compute raw screen coords).
   - Add **dirty-rect invalidation** (`ui_win_invalidate(win, &rect)`), **VBL event coalescing** (merge repeated mouse-move, resize, and redraw events), **mouse capture/grab**, and **timers** (`ui_timer_*`).
   - *Why second*: Retrofitting local coordinates, dirty rects, or mouse capture after writing 10 widgets means rewriting all 10 widgets.
3. **Phase 3 — Window Manager Chrome, Z-Layers & Window Types**
   - Implement z-order layers (Desktop → Normal → Palette → Modal → Popup → Panel → Overlay/Toast), **work area** (`ui_get_work_area()`, never hardcode `512×342`), window type presets + chrome flags, min/max size constraints, WM-owned hit-testing (drag title bar, resize grip, title bar buttons), and modal/popup dismissal rules.
   - **Milestone**: Add a test window for every window type in `crisp-gui-lab` and verify focus, dragging, resizing, z-order, and dismissal.
4. **Phase 4 — Fast Text Engine, Scrolling & Rich Text (`text_*` / `rt_*`)**
   - ROM fonts + Terminus 68k ASM fast paths, opaque text blitting, `gfx_scroll_rect` + strip redraw, line-wrap cache, caret/selection math, and the flat-span rich text renderer.
   - **Milestone**: Stress-test a large scrollable rich-text document + live resize in `crisp-gui-lab` on both 68000 (512×342) and 68020/Radius (640×864).
5. **Phase 5 — Layout Helpers, Focus Model & Core Widgets (`ui_w_*`)**
   - Decide & standardize the widget model (**retained-lite structs** owned by the app so unchanged widgets skip redraws and `Tab` focus traversal works cleanly).
   - Build rect-carving layout helpers (`split_top/bottom/left/right`), focus ring + `Tab`/`Shift-Tab` traversal, scrollbars, buttons/toggles, lists/tables, single/multiline text inputs, then navigation containers (**sidebars, tabs, pages, split panes, toolbars, status bars**).
   - **Milestone**: Build a multi-page Settings-style mock window in `crisp-gui-lab` with sidebar + tabs + scrollable rich text + resizable split pane. Done in the Settings launcher window.
6. **Phase 6 — Menus, Cursors, Dialogs & Cross-App Services**
   - Per-window in-app menus + keyboard accelerator dispatch, collapsible menu strip with title-bar hide/show arrow, nested cascading submenus, popup/context menus, cursor shapes (`ARROW`, `IBEAM`, `RESIZE`, `HAND`, `WAIT`), typed system clipboard, standard Alert/Open/Save dialogs, and simple drag-and-drop messages.
7. **Phase 7 — Multi-Process Desktop & Core Apps**
   - Multi-process GUI attach, per-PID event queues, and per-PID window/grab/menu cleanup are in place. Remaining desktop blockers: `/bin/desktop` itself, then Terminal → Files → Text Editor → Settings → System Monitor. TRAP-per-primitive batching can wait until the desktop can be profiled.

### What Other GUI APIs Have That's Easy to Miss Early
- [x] **Mouse capture / pointer grab**: Pressing down on a button, scrollbar thumb, split divider, or resize handle must keep routing `MOUSE_MOVE` and `MOUSE_UP` to that target even if the cursor leaves the widget or window.
- [x] **Content-local coordinates**: Apps should draw relative to `(0,0)` of their window content area (with the API handling screen offset & clipping), never raw screen coordinates.
- [x] **Dirty-rect invalidation & event coalescing**: Accumulating dirty rects per window and coalescing consecutive move/resize/scroll/redraw events per 60 Hz VBL frame is what makes a 68000 feel fast instead of laggy.
- [x] **Modal & popup grab stack**: Clicking outside a popup dismisses it cleanly; clicking outside a modal beeps and flashes its title bar; `Esc` unwinds only the topmost transient layer.
- [x] **Keyboard focus vs active window + shortcut priority**: Separate *active window* from *focused widget*, support `Tab`/`Shift-Tab` focus rings, `Enter`/`Esc` dialog defaults, and a clear shortcut order (global desktop hotkeys → menu accelerators → window → focused widget).
- [x] **Work area & display-size independence**: Always position/maximize windows against `ui_get_work_area()` (display minus dock and any panel layers) so apps work seamlessly on both 512×342 and 640×864 Radius displays.
- [x] **Cursor shapes & draw shielding**: Let widgets/WM set cursor shape on hover (`ARROW`, `IBEAM`, `RESIZE_H/V/DIAG`, `HAND`, `WAIT`), and shield the cursor only when drawing intersects it.
- [x] **Centralized UI metrics (`ui_metrics_t`)**: Expose title bar height, border width, standard padding, scrollbar width, and font line-heights from one shared struct instead of hardcoding pixel constants in every app.
- [x] **Timers (`ui_timer_create`)**: Needed for blinking carets, scroll-arrow hold-repeat, tooltip hover delays, toast auto-dismiss, and periodic app refreshes without busy-waiting.
- [x] **Per-PID GUI resource cleanup**: When any GUI app exits or is killed, the kernel/WM automatically destroys its windows, release any mouse/keyboard grabs, unregister its menus, and mark the uncovered desktop area dirty.
- [x] **Multi-process GUI session**: first `ui_init()` owns the screen; later GUI apps attach, receive per-PID events, and the owner can list every window with `ui_win_list()`. `ui_app_launch()` / `ui_app_focus()` start or raise an app.
- [x] **WM-owned chrome hit-testing**: Dragging title bars, clicking close/min/max/shade buttons, and dragging resize handles should be handled entirely inside `the crisp API` / WM so apps only receive high-level events (`CLOSE`, `RESIZE`, `MINIMIZE`).
- [x] **Typed clipboard & drag-and-drop hooks**: Tagging clipboard data with a MIME type (`text/plain`, `text/uri-list`) early makes copy/paste and drag-and-drop between Files, Editor, and Terminal trivial later.

---

## 4. Shell, TTY & POSIX Polish

Before jumping into networking or graphics, the console, shell, and POSIX foundation need to feel rock-solid and pleasant to use every day.

### Home Directory & XDG Environment (Single-User, Familiar Layout)
- [x] **Separate home disk (`HD20_the_crisp_home.hda`) & `/etc/mounts`**: dedicated 16 MB `crispfs` home disk on SCSI ID 2 (preserved across `make clean`), auto-mounted on boot via human-readable `/etc/mounts`.
- [x] **First-boot CLI setup (`/bin/setup`)**: prompts for lowercase username (`a-z`, `0-9`, `-`, `_`, spaces auto-converted to `_`), stores username exclusively in `/home/.crisp_user`, creates `/home/<username>` + full XDG layout (`.config`, `.config/mimeapps.list`, `.local/bin`, `.local/share`, `.cache`, `.profile`, `.bashrc`, `Documents`).
- [x] **Single-user `/home` experience**: shell opens in `$HOME` (`<username>:~# `), or clearly displays `the crisp (no home):/# ` if `HD20_the_crisp_home.hda` is not attached.
- [x] **Tilde (`~`) expansion in shell**: expands `~` and `~/...` to `$HOME` everywhere (`cd ~`, `ls ~/.config`, `edit ~/.profile`).
- [x] **Default XDG env vars & `~/.profile` sourcing**: exports `USER`, `HOME`, `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `XDG_CACHE_HOME`, prepends `~/.local/bin` to `PATH`, and sources `~/.profile` on login.

### Known Bugs & Missing Shell Features
- [x] **Fix bare `KEY=VALUE` assignments in boot shell** (`PATH=/test:$PATH` now works directly!).
- [x] **Unify into one shell**: transition to launching standalone `/bin/sh` as PID 1 on boot (instead of maintaining both `kernel/shell.c` and `user/bin/sh.c`), and move built-in coreutils (`ls`, `cat`, `cp`, `mv`, `rm`, `mkdir`, `grep`, `wc`, `head`, `tail`, `stat`, `df`, `mount`, `umount`, `hexdump`) into standalone `/bin/*` binaries.
- [x] **Quoting & escaping**: proper single quotes (`'...'` literal, no `$VAR` expansion), double quotes (`"..."` with `$VAR`/`${VAR}`/`$?` expansion), and backslash escaping (`\`).
- [x] **Control flow & scripting**:
  - Multi-line `if ...; then ...; elif ...; else ...; fi`
  - `for var in ...; do ...; done`
  - `while ...; do ...; done`
  - Command substitution `$(...)`
  - `source` / `.` to run a script in the current shell environment
  - `alias` / `unalias`
  - Filename globbing (`*`, `?`, e.g. `ls /etc/*.conf`, `rm /tmp/*.txt`)
  - Background jobs (`cmd &`)
- [x] **I/O Redirection & Real Pipes for `/bin/*` executables**:
  - Per-process FD table (`fds[16]`) + `SYS_DUP2` in **the crisp kernel** so spawned `/bin/*` programs inherit redirected `stdin`/`stdout`/`stderr`!
  - Input redirection (`cmd < file`) and stderr redirection (`2>`, `2>&1`).
  - Real kernel pipe wiring between spawned processes (`ls /bin | grep sh | wc`).

### Interactive TTY & Console Experience
- [x] **Command history**: Up/Down arrow keys cycle through previous 16 commands.
- [x] **In-line editing**: Left/Right arrow keys move cursor within the current command line; `Ctrl-A` (start), `Ctrl-E` (end), `Ctrl-K` (kill to end), `Ctrl-U` (clear line), `Ctrl-W` (delete previous word), `Ctrl-L` (clear screen).
- [x] **Tab completion**: press `Tab` to autocomplete command names from builtins/`$PATH` and file/directory paths.
- [x] **Key repeat**: auto-repeat when holding down a key (Backspace, Arrows, letters) on both ADB (SE/Classic) and VIA (Plus) keyboards.
- [x] **Job control signals**: `Ctrl-C` aborts the current shell line, and in cooked mode delivers `SIGINT` to the foreground process. `Ctrl-D` on an empty line is EOF and logs the login shell out.
- [x] **Expanded VT100/ANSI support**: cursor relative moves (`ESC[A/B/C/D`), clear line (`ESC[2K`), and `theme` dark/light toggle (scrollback buffer & bold/underline still TODO).
- [x] **Shared CLI TUI (`<crisp_tui.h>`)**: boxes, headers, footers, separators, tables, arrow-key menus, text/password/number input, checkboxes, and confirm dialogs in `libcrisp.a` so apps share one look.

### Built-in Help (`crisp-help`) Documentation System (CLI Standard)
- [x] **Rule: Every CLI app requires a `help.md` page** right inside `src/apps/<name>/help.md` before it is added — no cryptic, undocumented commands.
- [x] **Clean, easy-to-edit page format**: plain-text Markdown files (`docs/help/*.md` for builtins + `src/apps/*/help.md` for apps), bundled automatically into `/etc/help/` and editable right inside **the crisp OS** with `/bin/edit`.
- [x] **Standalone `/bin/crisp-help` viewer** (wired to `help` in the shell): lists all documented commands cleanly, renders examples with reverse-video headers, and paginates automatically (`Space`/`Enter`/`q`).
- [x] **Shared `--help` helper in `src/api/`**: add a helper in `libcrisp.a` so `<cmd> --help` automatically delegates to `/bin/crisp-help <cmd>`.

### POSIX `libcrisp.a`, Kernel & Storage Gaps
- [x] **Filesystem & VFS completeness**:
  - Atomic `SYS_RENAME` in **the crisp filesystem** (`crispfs`) instead of copy + unlink.
  - `rmdir`, `chmod`, and symbolic links (`ln -s` / `readlink`).
  - **FAT16/32 write support** (create, write, mkdir, unlink on `/mnt` disks).
  - **255-character names and CRSPFS02**: VFS/libc paths are 255/512, crispfs uses variable dirents plus double- and triple-indirect files, and FAT reads/writes VFAT long names.
  - **IWM/SWIM 800K floppy driver** (`/dev/fd0`, `/dev/fd1`) for reading/writing Mac floppies.
  - Boot-time startup script (`/etc/rc`) executed automatically on boot.
  - Multi-disk build support (`HD00_the_crisp_os.hda`, `HD10_the_crisp_apps.hda`, etc.).
- [x] **POSIX `libcrisp.a` additions for easy porting**:
  - `getopt()`, `qsort()`, `bsearch()`, `strtok()`, `sscanf()`, `strtoul()`, `strerror()`.
  - `<time.h>`: read real wall-clock date/time from the Mac VIA RTC chip (`time()`, `gettimeofday()`, `localtime()`, `strftime()`).
  - `<signal.h>`: `signal()` / `kill()` for `SIGINT` / `SIGTERM`.
  - `<termios.h>`: standard `tcgetattr()` / `tcsetattr()` wrapper over `ioctl()` so ported Unix editors (`kilo`, `vi`, `less`, `lua`) compile with minimal or zero patches.
  - `memchr()`, `pread()`, `fstat()`, and a size-correct `realloc()`.

---

## 5. Networking (Modular TCP/IP Stack)

Keep networking cleanly modular so **the crisp kernel** stays small and fast when networking isn't needed, while supporting real Ethernet and serial networking when enabled.

### Hardware Network Drivers
- [x] **DaynaPORT SCSI/Link** driver (also powers **BlueSCSI v2** Wi-Fi/network mode and **Snow** NAT Ethernet).
- [ ] **Asante EN/SC** SCSI Ethernet adapter driver.
- [ ] **SLIP over SCC** (Channel B printer port) for serial networking with a host Mac/Linux box or Snow serial bridge.
- [x] Clean network interface abstraction (`netif_t`: MAC address, link state, `tx_packet()`, `rx_poll()`).

### TCP/IP Stack & Socket ABI
- [x] Integrate **lwIP** (lightweight MIT/BSD TCP/IP stack, ~50–70 KB) with ARP, IPv4, ICMP, UDP, TCP, DHCP, and DNS.
- [x] Add BSD socket syscalls to `TRAP #0`: `socket`, `connect`, `bind`, `listen`, `accept`, `send`, `recv`, `sendto`, `recvfrom`, `poll`, `setsockopt`, `closesocket`. (`select` still TODO.)
- [x] Add POSIX networking headers to `src/api/include/`: `<sys/socket.h>`, `<netinet/in.h>`, `<arpa/inet.h>`, `<netdb.h>`.

### Network Userland Tools (`/bin`) & `crisp-hwtest` Integration
- [x] `net` — bring DaynaPORT up from `~/.config/network/`, DHCP, and BlueSCSI Wi-Fi scan/join.
- [x] `crisp-network` — TUI for status, Wi-Fi scan/join, saved networks, and interface settings.
- [x] `ifconfig` — view/configure IP, netmask, gateway, link status.
- [x] `dhcp` — automatic IP/DNS configuration via DHCP.
- [x] `ping` — ICMP echo test with round-trip timing.
- [x] `nslookup` — DNS resolver test.
- [x] `nc` — raw TCP client.
- [ ] `telnet` — interactive TCP client.
- [ ] `httpget` — simple HTTP file downloader (useful for fetching packages/updates directly onto **the crisp OS**).
- [x] **Add Networking tests to `crisp-hwtest`**: DaynaPORT probe, link/DHCP, ICMP ping, DNS, TCP connect, and BlueSCSI Wi-Fi info logged to `~/crisp-hwtest.log`.

---

## 6. 68020 & Radius Full Page Display Builds (Snow Emulator Targets)

We already have Snow emulator setups for 68020 and Radius (`68020.snoww`, `68020_radius.snoww` in `mac68k-linux` / workspace root) and `68020` multilibs in our shared `m68k-elf-gcc` toolchain. Mirror how those boot so we can build and test dedicated 68020 and Radius targets in Snow:

- [x] **68020 build target (`CPU=68020` / `make 68020`)**: compiles **the crisp kernel**, `libcrisp.a`, and all `src/apps/*` with `-m68020` into `build/HD00_the_crisp_os_020.hda` + Snow workspace `emu/the_crisp_020.snoww`.
- [x] **Radius Accelerator 16 support**: runtime 68020 + Radius ROM (`0xC80000`) + MC68881 FPU detection, 32 KB external SRAM cache enable & priming (`0x800000`), 68020 I-cache enable & flush on `CRX1` load, 16 MHz bus-paced SCC delays + Snow workspace `emu/the_crisp_020_radius.snoww` (640×864 Radius Full Page Display HAL still TODO).
- [x] **Unified boot disk support**: single `build/HD00_the_crisp_os.hda` (and 800K `the_crisp_os.dsk`) carries both 68000 and 68020/Radius kernels + `/bin` and `/bin020` apps, auto-selected by stage 2 at boot!

---

## 7. Hardware Drivers, Desktop Environment & Graphical Multi-OS Bootloader

Once **the crisp API** is complete and memory/CPU scheduling, shell/POSIX, and networking are solid, build the graphical desktop, apps, and graphical bootloader cleanly on top of the shared API.

### Additional Hardware HAL Drivers
- [x] **Mouse driver**: Mac SE/Classic ADB mouse + Mac Plus VIA/SCC quadrature mouse feeding the `ui_*` event queue. (`/dev/mouse` node still optional.)
- [x] **Sound driver**: Mac PWM audio (`/dev/dsp` + `the crisp API` sound calls).

### the crisp Desktop (First Client of `the crisp API`)
- [x] Desktop shell (`desktop` / `/bin/desktop`): dithered/custom wallpaper, Trash, window manager chrome, dock for pinned and running apps, optional clock/network status, and quick app launcher (`Cmd-Space`). App File/Edit menus live in each window, not in a system menu bar.
- [ ] **Core Desktop Apps** (all tiny CRX1 binaries calling `the crisp API`):
  - [x] **Terminal**: wraps `/bin/sh` with a pseudo-TTY (`/dev/ptmx`) inside a crisp window using Terminus.
  - [x] **Files**: Finder-like file manager browsing **the crisp filesystem** (`/`), FAT volumes (`/mnt`), and floppies, with icon/list views, multiple windows, New Folder, drag-and-drop, and copy/cut/paste/rename/delete. View > Show Hidden Files uses the shared `ui_show_hidden_files()` preference.
  - [x] **Disk and volume API**: shared `disk_*` / `vol_*` calls for list, probe, format, automount, eject, image attach/write/read, and floppy swap. Readable filesystems are writable and formattable. crispfs is available on every drive.
  - [x] **HFS, HFS+, and FAT12**: kernel drivers with auto-probe. 800K HFS, 1.4 MB FAT12/HFS, and larger HFS+ sit beside crispfs.
  - [x] **Disk Utility** (`crisp-disk`): format, mount image, write/read image, eject, and read/write test. Loading uses the system app-critical busy box. The disk list appears from mounted volumes; formats fill in from volume signatures. A blank floppy is treated as unreadable so the probe returns. Format works on a present blank disk.
  - [x] **Eject and desktop disk UX**: Files volume sidebar with eject glyphs, desktop Disk opens `/media/...`, drag Disk to Trash, drop files on the desktop. A blank floppy asks **Format disk?** and can open Disk Utility.
  - [x] **Open/Save dialogs**: start in the home folder, double-click to enter a directory, scrollbar navigation, `books/` visible, and a Show hidden files checkbox backed by `ui_show_hidden_files()` / `ui_set_show_hidden_files()`.
  - [x] **Text Editor**: GUI editor using shared text view + Open/Save dialogs.
  - [x] **System Monitor**: live CPU, RAM (`kalloc`), processes (`ps`), and disk usage.
  - [x] **Settings**: tabbed control panel (Display, Mouse, Sound, Network, Date/Time, Dock/Wallpaper).
  - [x] **epubReader**: EPUB reader (`/bin/epubReader`) with library, TOC, bookmarks, highlights, and on-device conversion. File > Open adds books; the library lists only converted books.
  - [ ] **Network Apps**: lightweight IRC client, wiki/book reader, file transfer, and simple web/gopher client.

### Graphical Multi-OS Bootloader (Built After Full Graphics API)
- [ ] **Hotkey-triggered graphical boot picker**: hold a boot hotkey at startup to open a clean graphical bootloader UI built on **the crisp** Graphics API.
- [ ] **Multi-OS boot support**: select and boot cleanly into **Mac OS**, **the crisp OS**, **nugget-linux**, **mac68k-linux**, or alternate kernels/volumes from the same menu.
- [ ] **Default OS & timeout**: auto-boot the user's preferred default OS after a short configurable countdown unless the hotkey is pressed.
