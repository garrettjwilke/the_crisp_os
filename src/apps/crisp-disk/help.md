# crisp-disk
> Disk Utility: inspect, rename, format, eject, test, and image disks.

- Open Disk Utility from the launcher (`Cmd-Space`) by searching for **disk utility** or **format**. From a shell, pass a device name to select that disk:
`crisp-disk fd0`

- Select a disk in the list on the left. The right side shows its name, then its format, size, device, mount point, and access, then the action buttons. The list updates by itself when a floppy is inserted or removed. All detected floppy drives appear as `fd0`, `fd1`, and so on.

- The system disks HD00, HD10, HD20, and HD30 are protected. Disk Utility shows their information and grays out every action. Their names are set when the images are built, with `ROOT_LABEL`, `APPS_LABEL`, and `HOME_LABEL` in the `Makefile`.

- To rename a mounted disk, edit the name at the top and press Return or click **Rename**. Escape cancels the edit. The `/media` path changes the next time the disk is mounted.

- **Format...** opens a window where you enter a name and choose a file system. Click **Format** to erase the disk or **Cancel** to leave it alone. The formatted disk mounts under `/media`.

- **crispfs** works on every disk. 800K floppies can also use HFS or FAT, and larger disks can use HFS+. Only one FAT volume can be mounted at a time, so FAT is hidden while another FAT disk is mounted. Names can be up to 31 characters on crispfs, 27 on HFS and HFS+, and 11 on FAT.

- Disks mount automatically when inserted. **Eject** removes a floppy from the drive, even if it is blank, or detaches an image. If changes cannot be written to a floppy, Disk Utility asks before ejecting it anyway.

- **Write Image...** opens a file chooser and copies a disk image of the same size onto the selected disk, such as a floppy, showing a progress bar while it writes. **Test** writes a pattern to a temporary file on the disk and reads it back.

- **Mount Image...** attaches a `.dsk`, `.img`, or other raw disk image. In the Disk menu, **Save Image...** saves the selected disk to a file.
