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
python3 scripts/crisp-ota.py apps [--build]
python3 scripts/crisp-ota.py os [--kernel-only] [--os-only] [--build]
python3 scripts/crisp-ota.py update [--build]
```

## How It Works

- Listens on **UDP/TCP port 4712** for LAN discovery and framed OTA sessions.
- **App updates**: stops any running instance of `<name>` cleanly (`SIGTERM`/`SIGKILL`), streams the new binary to `<dest>.ota.tmp`, verifies CRC32, and atomically replaces it with `rename()`.
- **Apps disk updates**: `apps` diffs and uploads changed `/apps/bin`, `/apps/bin020`, help, and TCC SDK files.
- **OS updates**: `os` and `update` install changed apps first, then changed system binaries/help pages on `/`, verify CRC32 and Mac `'LK'`/`'BD'` HFS boot headers on the new boot image before flashing `/dev/boot`, sync all filesystems, and reboot automatically. Use `--os-only` to skip `/apps`.
- Press **Ctrl-C** to exit.
