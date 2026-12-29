/*
 * the crisp OS — system-wide disk, volume, image, and floppy-swap API
 */
#ifndef _CRISP_DISK_H
#define _CRISP_DISK_H

#include <stdint.h>
#include "syscall.h"

int disk_list(disk_info_t *out, int max);
int disk_list_cached(disk_info_t *out, int max);
int disk_fstypes(fs_type_info_t *out, int max);
int disk_probe(const char *dev, char *fs_out, uint32_t cap);
int disk_format(const char *dev, const char *fstype, const char *label);
/* Rename a mounted volume in place. Its mount path does not change. */
int disk_rename(const char *dev, const char *label);
/* Mount one device under /media. */
int disk_mount(const char *dev);
int vol_list(vol_info_t *out, int max);
int vol_eject(const char *mountpoint);
/* Eject by mount path or floppy name (fd0), mounted or not. Returns 0 or
 * DISK_E_BUSY, DISK_E_FLUSH, DISK_E_FAIL. */
int disk_eject(const char *target, int force);
const char *disk_eject_error(int rc);
/* GUI eject that reports errors and offers to force after a failed flush. */
int disk_eject_ui(const char *target);
/* Sense a floppy drive and mount a newly inserted disk once. */
int disk_poll(int drive, disk_poll_t *out, uint32_t flags);
int disk_fddiag(fd_diag_t *req, void *out);
int disk_automount(void);
int disk_image_attach(const char *path, const char *name);
int disk_image_detach(const char *mountpoint);
int disk_image_write(const char *image_path, const char *dev);
int disk_image_read(const char *dev, const char *image_path);
int floppy_swap_wait(const char *disk_name);
int crisp_boot_from_floppy(void);
int crisp_boot_from_ramdisk(void);

#endif
