# crisp-boot

Graphical multi-OS startup disk picker for **the crisp OS**.

## Usage

`crisp-boot [--force]`

## Behavior

- Runs automatically during SCSI startup when 2 or more bootable operating
  systems (such as **the crisp OS** on SCSI 6 and Classic Mac OS on SCSI 2)
  are attached, or when `Space` / `Option` is held during ROM startup.
- Skips immediately with zero delay when only **the crisp OS** is present
  (or when booting from a floppy disk).
- Remembers your last-booted OS in Block 31 of `/dev/boot` and auto-boots
  it after a 5-second countdown unless you move the selection or click.
- Use `crisp-boot --force` from a running session to switch operating systems.
