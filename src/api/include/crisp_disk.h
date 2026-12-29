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
int vol_list(vol_info_t *out, int max);
int vol_eject(const char *mountpoint);
int disk_automount(void);
int disk_image_attach(const char *path, const char *name);
int disk_image_detach(const char *mountpoint);
int disk_image_write(const char *image_path, const char *dev);
int disk_image_read(const char *dev, const char *image_path);
int floppy_swap_wait(const char *disk_name);

#endif
