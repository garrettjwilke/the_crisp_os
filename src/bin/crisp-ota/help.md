# crisp-ota

Over-the-network OS and app updater (**OTA Update**) for **the crisp OS**.

## Usage

Launch **OTA Update** from the Desktop Launcher (`Cmd-Space`) or All Apps, or run from a terminal:

```
crisp-ota          # CLI mode in a terminal (auto-opens GUI when launched from desktop)
crisp-ota --gui    # force GUI mode from a terminal
crisp-ota --cli    # force headless CLI mode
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

- Runs in **exclusive modal mode** on the Desktop (minimizing other windows while updating and restoring remaining windows on exit) and listens on **UDP/TCP port 4712**.
- **Smart App Safety Harness**: before overwriting any binary in `/bin` or `/apps/bin`, automatically stops running instances (`SIGTERM`/`SIGKILL`) while protecting `crisp-desktop`, `init`, `sh`, and any ancestor process of `crisp-ota`.
- **Self-Update & Live Relaunch**: when `crisp-ota` itself is updated, the host uploads it first with on-disk CRC32 read-back verification, triggers `CMD_RELAUNCH` (after checking the new `CRX1` header), reconnects to the freshly relaunched `crisp-ota`, and seamlessly completes all remaining updates.
- **Apps disk updates**: `apps` diffs and uploads changed `/apps/bin`, `/apps/bin020`, help, and TCC SDK files.
- **OS updates**: `os` and `update` install changed apps first, then changed system binaries/help pages on `/`, verify CRC32 and Mac `'LK'`/`'BD'` HFS boot headers on the new boot image before flashing `/dev/boot`, save the updated manifest only after the flash succeeds, sync all filesystems, and reboot automatically. Use `--os-only` to skip `/apps`.
- Click **Stop OTA** or press **Esc** (or **Ctrl-C** in `--cli` mode) to exit.
