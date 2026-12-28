# crisp-gui-lab
> Shared-API window and menu testbed: window types, widgets, clipboard, dialogs, cursors, and sound.

- Open the test window:
`crisp-gui-lab`

- The main window is a launcher for every window type. It uses a **fixed** Lab menu (always visible, no hide/show arrow). `Lab > Quit` or `Cmd-Q` leaves the lab.

- Click a launcher button to open or raise that window type. Drag title bars; the dithered outline follows the pointer and the window moves on release.

- **Document** registers a collapsible File/Edit menu. The strip starts **hidden**. Click the title-bar **down arrow** to show File/Edit, then the **up arrow** to hide it again. The arrow sits on the opposite side from Close/Min/Max. The Document window also has a fullscreen button next to Maximize, remembers its last frame, and in fullscreen shows a compact overlay title bar only when the pointer is at the top-center of the screen. `Cmd-S` (and the other File/Edit accelerators) still work while the strip is hidden. File > Open/Save use the shared dialogs. Edit Cut/Copy/Paste use the typed clipboard.

- **File > Open Recent** opens a cascading submenu. Hover **More** for a second nested pane. `Cmd-1` and `Cmd-2` fire the recent-file commands even while the strip is hidden.

- **Settings** is a Settings-style mock: toolbar, breadcrumbs, sidebar, closable tabs, split pane, disclosure, text view, and table. The bottom buttons still toggle title-bar button side and open a system modal.

- Right-click or Ctrl-click in the Document content area to open its context menu. **More** cascades to Inspect and Clear. Choose an item to record the command in the Document header and the launcher status line. The scroll wheel scrolls lists, tables, text views, and scrollbars.

- Close a test window with its close box. Close the main window, choose Lab > Quit, or press `Esc` or `q`, to leave. The text console is restored.

- **Desktop** opens a full-screen `UI_WIN_DESKTOP` with a dithered wallpaper and masked icons. **Panel** opens a bottom `UI_WIN_PANEL` dock strip and shrinks the work area. **BitBlt** draws the same 16×16 icon with COPY/OR/XOR.

- **Dialogs** opens Alert, Confirm, Open, Save, Progress, Prompt, and Choice. Choice opens a popup list so you can pick a value directly. Enter is the default action; Esc cancels. The Dialogs window also draws a small VT100 terminal widget sample.

- **Patterns** lets you pick the window background, box fill, and title-bar patterns from a list. Click a pattern button to open the list.

- **Clipboard** copies with `Cmd-C`, pastes with `Cmd-V`, and drags a fake file row onto the drop well. **Lab > Spawn Client** starts a second process that can paste or receive the drop.

- **Cursors** switches Arrow, I-beam, Hand, Wait, and resize shapes. Text fields use the I-beam; links use the hand; window edges and corners use the horizontal, vertical, and diagonal resize cursors.

- **Sound** plays a beep and a short PCM burst, including a write to `/dev/dsp`. Modal outside-clicks also beep.

- **Rich Text**: drag to select, arrow keys move the caret, Shift-arrows extend the selection, `/` searches for `the`, and `Cmd-C` copies the selection.

- **Lab > Spawn Client** starts a second `crisp-gui-lab` process. The client attaches to the live GUI session, opens its own window, and exits without tearing down the owner.

- `Cmd-Space` is registered as a global hotkey and reports on the launcher status line.
