# crisp-network
> Interactive DaynaPORT and Wi-Fi setup with the shared TUI.

Settings stay in `~/.config/network/`. Saved Wi-Fi networks are listed in `networks`; the active join is also written to `wifi` so `net up --auto` still works.

- Open the network menu:
`crisp-network`

- Arrow keys move, Enter selects, `q` goes back.

When nothing is connected and a Wi-Fi radio is present, Scan is the first action. Snow Ethernet has no radio, so Scan reports that and interface settings still work.
