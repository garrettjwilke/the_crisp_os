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

`app <name>` automatically targets `/apps/bin` for apps built on the apps disk
and `/bin` for base OS tools. Use `--dest` to override.

## How It Works

- Listens on **UDP/TCP port 4712** for LAN discovery and framed OTA sessions.
- **App updates**: stops any running instance of `<name>` cleanly (`SIGTERM`/`SIGKILL`), streams the new binary to `<dest>.ota.tmp`, verifies CRC32, writes it to disk, reads it back to verify size/CRC before atomically replacing the live file with `rename()`. The host also re-reads the installed path's CRC after every upload.
- **Verification**: normal `apps`/`os`/`update` runs verify every target file's live size and CRC32 on the Mac instead of blindly trusting `/etc/ota.manifest`, so corrupted or stale files are repaired automatically. Pass `--fast` to trust a matching manifest instead.
- **Apps disk updates**: `apps` diffs and uploads changed `/apps/bin`, `/apps/bin020`, help, and TCC SDK files.
- **OS updates**: `os` and `update` install changed apps first, then changed system binaries/help pages on `/`, verify CRC32 and Mac `'LK'`/`'BD'` HFS boot headers on the new boot image before flashing `/dev/boot`, save the updated manifest only after the flash succeeds, sync all filesystems, and reboot automatically. Use `--os-only` to skip `/apps`.
- Press **Ctrl-C** to exit.
