# crisp-ota

Over-the-network OS and app updater daemon for **the crisp OS**.

## Usage

Run on the Macintosh:

```
crisp-ota
```

Then push updates from your host computer:

```
python3 scripts/crisp-ota.py discover
python3 scripts/crisp-ota.py app <name> [--build]
python3 scripts/crisp-ota.py os [--kernel-only] [--build]
```

## How It Works

- Listens on **UDP/TCP port 4712** for LAN discovery and framed OTA sessions.
- **App updates**: stops any running instance of `<name>` cleanly (`SIGTERM`/`SIGKILL`), streams the new binary to `<dest>.ota.tmp`, verifies CRC32, and atomically replaces it with `rename()`.
- **OS updates**: updates changed system binaries/help pages on `/`, verifies CRC32 and Mac `'LK'`/`'BD'` HFS boot headers on the new boot image before flashing `/dev/boot`, syncs all filesystems, and reboots automatically.
- Press **Ctrl-C** to exit.
