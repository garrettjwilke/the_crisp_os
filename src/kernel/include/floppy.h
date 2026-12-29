#ifndef THE_CRISP_FLOPPY_H
#define THE_CRISP_FLOPPY_H

#include <stdint.h>
#include "blk.h"

void floppy_init(void);
int  floppy_drive_present(int drive);
int  floppy_present(int drive);
int  floppy_refresh(int drive);
int  floppy_read(int drive, uint32_t lba, void *buf);
int  floppy_write(int drive, uint32_t lba, const void *buf);
int  floppy_sync(void);
int  floppy_eject(int drive);
blk_dev_t *floppy_blk(int drive);

#endif
