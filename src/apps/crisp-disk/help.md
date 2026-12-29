# crisp-disk
> Format, image, eject, and test floppies, hard disks, and disk images.

- Open Disk Utility from the launcher:
`crisp-disk`

- The desktop starts the 68000 build on a Macintosh SE or Classic, and the 68020 build when that CPU is present.

- Opening Disk Utility, or refreshing the list, shows the system app-critical busy box **Loading disks...**. The list fills from the mounted volumes. Unmounted disks then fill in their format from a signature check. A blank or unreadable floppy shows as blank. Pass a device name to select that disk:
`crisp-disk fd0`

- Select a disk on the left. The right list shows formats that fit that media. **crispfs** is available on every floppy, hard disk, blank image, and attached image file. Format stays available for a present blank disk. The boot and root disks stay protected.

- 800K floppies can also be formatted as HFS or FAT12. 1.4 MB floppies are not supported. Only one FAT volume can be mounted at a time. Larger disks can also be formatted as HFS+.

- Format erases the selected disk after a confirm. Enter a volume name before formatting. Typing in the name field uses the system fast in-place redraw, so each key appears immediately. While the disk is being written, Disk Utility shows the system app-critical busy box **Formatting disk...**. Format unmounts the volume and leaves the floppy in the drive. After a successful format the volume remounts under `/media` with that name.

- **Mount Image** attaches a `.dsk`, `.img`, or other raw volume file as a virtual disk. Eject detaches it.

- **Write Image** copies a matching-size image onto the selected disk. **Read to Image** saves the selected disk to a file.

- **Read/Write Test** writes a pattern to a scratch file on the mounted volume, reads it back, and reports the result.

- Eject unmounts the selected volume. A physical floppy is then ejected from the drive, even if it was blank or not mounted. If changes cannot be written to the floppy, Disk Utility asks before ejecting it anyway.
