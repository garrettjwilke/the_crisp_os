# fdtest
> Inspect and test the floppy drives.

Put `-d 1` before a command to use the second drive.

- Show drive state, IWM mode, VIA port A, and every sense line:
`fdtest status`

- Show or clear the driver's error counters:
`fdtest stats`
`fdtest reset`

- Check for a disk 20 times, 250 ms apart:
`fdtest sense 20 250`

- Move the head to a track:
`fdtest seek 40`

- Read one track and side:
`fdtest read 0 1`

- Read the whole disk, or a range of tracks:
`fdtest scan`
`fdtest scan 0 9`

- Overwrite one track of an unmounted disk with a test pattern:
`fdtest write 79 1 --erase`

- Eject the disk, even if it is not mounted:
`fdtest eject`

- Stop the motor:
`fdtest stop`

- Turn desktop automount on or off until the next reboot:
`fdtest auto off`

- Try to mount the inserted disk now:
`fdtest mount`

- Check that two files have the same contents:
`fdtest cmp /tmp/a /media/disk/a`
