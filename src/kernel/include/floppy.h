#ifndef THE_CRISP_FLOPPY_H
#define THE_CRISP_FLOPPY_H

#include <stdint.h>

void floppy_init(void);
int  floppy_present(int drive);
int  floppy_read(int drive, uint32_t lba, void *buf);
int  floppy_write(int drive, uint32_t lba, const void *buf);

#endif
