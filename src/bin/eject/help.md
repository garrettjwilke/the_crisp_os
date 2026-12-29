# eject
> Unmount a volume and eject a floppy or disk image.

- Eject by mount path:
`eject /media/untitled`

- Eject by device name. This also works for a floppy that is blank or not mounted:
`eject fd0`

- Eject even though changes could not be written to the disk:
`eject -f fd0`
