# crisp-gui-lab
> Shared-API window and menu testbed: window types, chrome, in-app menus, and events.

- Open the test window:
`crisp-gui-lab`

- The main window is a launcher for every window type. It uses a **fixed** Lab menu (always visible, no hide/show arrow). `Lab > Quit` or `Cmd-Q` leaves the lab.

- Click a launcher button to open or raise that window type. Drag title bars; the dithered outline follows the pointer and the window moves on release.

- **Document** registers a collapsible File/Edit menu. The strip starts **hidden**. Click the title-bar **down arrow** to show File/Edit, then the **up arrow** to hide it again. The arrow sits on the opposite side from Close/Min/Max. `Cmd-S` (and the other File/Edit accelerators) still work while the strip is hidden.

- **File > Open Recent** opens a cascading submenu. Hover **More** for a second nested pane. `Cmd-1` and `Cmd-2` fire the recent-file commands even while the strip is hidden.

- **Settings** has no menu, so it has no menu arrow.

- Ctrl-click in the Document content area to open its context menu. **More** cascades to Inspect and Clear. Choose an item to record the command in the Document header and the launcher status line.

- Close a test window with its close box. Close the main window, choose Lab > Quit, or press `Esc` or `q`, to leave. The text console is restored.
