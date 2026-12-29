#ifndef THE_CRISP_FLOPPY_H
#define THE_CRISP_FLOPPY_H

#include <stdint.h>
#include "blk.h"
#include "disk.h"

/* Result codes from the floppy driver. */
#define FD_OK        0
#define FD_EIO      (-1)
#define FD_ENOMEDIA (-2)
#define FD_EBLANK   (-3)   /* the track carries no Macintosh GCR format */
#define FD_EROFS    (-4)

void floppy_init(void);
int  floppy_drive_present(int drive);
int  floppy_index(const blk_dev_t *dev);   /* 0/1 for a floppy, else -1 */
int  floppy_present(int drive);
int  floppy_refresh(int drive);
int  floppy_poll(int drive);               /* debounced presence */
uint32_t floppy_generation(int drive);
int  floppy_write_protected(int drive);
int  floppy_busy(void);
int  floppy_read(int drive, uint32_t lba, void *buf);
int  floppy_bread(int drive, uint32_t lba, void *buf);
int  floppy_write(int drive, uint32_t lba, const void *buf);
int  floppy_sync(void);
void floppy_discard(void);
void floppy_ignore_writes(int on);
void floppy_format_mode(int drive, int on);
int  floppy_eject(int drive, int force);
void floppy_idle(void);
int  floppy_diag(fd_diag_t *req, void *out);
blk_dev_t *floppy_blk(int drive);

#endif
