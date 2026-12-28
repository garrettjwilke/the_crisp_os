# diskutil
> List, format, image, and eject disks through the shared disk API.

- List disks and detected formats:
`diskutil list`

- Probe a device:
`diskutil probe fd0`

- Format a disk. crispfs works on every drive:
`diskutil format fd0 crispfs untitled`
`diskutil format fd0 hfs MacDisk`
`diskutil format sd1 hfs+ Work`

- Mount a raw image as a virtual disk:
`diskutil mount-image /tmp/floppy.img`

- Write an image to a disk, or read a disk to an image:
`diskutil write-image /tmp/floppy.img fd0`
`diskutil read-image fd0 /tmp/backup.img`

- Eject a mounted volume:
`diskutil eject /media/untitled`
