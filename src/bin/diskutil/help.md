# diskutil
> List, format, image, and eject disks through the shared disk API.

- List disks and detected formats:
`diskutil list`

- Probe a device:
`diskutil probe fd0`

- Format a disk. crispfs works on every drive:
`diskutil format fd0 crispfs untitled`
`diskutil format fd0 hfs MacDisk`
`diskutil format sd4 hfs+ Work`

- The system disks `sd0` to `sd3` (HD00, HD10, HD20, HD30) are protected. They cannot be formatted, renamed, or overwritten with an image.

- Rename a mounted disk. Its `/media` path changes the next time it mounts:
`diskutil rename fd0 Work`

- Mount one disk under `/media`:
`diskutil mount fd0`

- Mount a raw image as a virtual disk:
`diskutil mount-image /tmp/floppy.img`

- Write an image to a disk, or read a disk to an image:
`diskutil write-image /tmp/floppy.img fd0`
`diskutil read-image fd0 /tmp/backup.img`

- Eject a mounted volume:
`diskutil eject /media/untitled`

- Eject a floppy, even if it is blank or not mounted:
`diskutil eject fd0`

- Eject even though changes could not be written:
`diskutil eject -f fd0`

Floppy support covers 800K disks. Use `fdtest` to diagnose a drive.
