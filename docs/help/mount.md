# mount
> Mount a SCSI disk onto a directory (or list mounted drives).

- Show all currently mounted filesystems:
`mount`

- Mount SCSI ID 3 (FAT16/32 or crispfs) onto /mnt:
`mount /dev/sd3 /mnt`

- Configure automatic boot mounts in /etc/mounts:
`edit /etc/mounts`
