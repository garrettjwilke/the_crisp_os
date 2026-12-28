/*
 * the crisp kernel — block device & SCSI storage interface
 */
#ifndef THE_CRISP_BLK_H
#define THE_CRISP_BLK_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define BLK_SECTOR_SIZE  512U
#define BLK_MAX_DEVS     16

typedef struct blk_dev {
    char     name[12];       /* e.g. "sd0", "sd0p4", "sd1", "root" */
    uint8_t  scsi_id;        /* 0..6 */
    bool     present;
    uint32_t start_lba;      /* partition offset in 512-byte sectors */
    uint32_t num_sectors;    /* size in 512-byte sectors */
    uint8_t *ram_base;       /* non-NULL for RAM-backed block devices */
    char     vendor[28];     /* INQUIRY vendor/product */
    int      image_fd;       /* >=0 for file-backed image devices */
    uint8_t  removable;
    uint8_t  image;
} blk_dev_t;

void       scsi_init(void);
int        blk_register_ramdisk(const char *name, void *base, uint32_t num_sectors);
int        blk_register_image(const char *name, int fd, uint32_t num_sectors, int removable);
int        blk_unregister(const char *name);
int        blk_count(void);
blk_dev_t *blk_get(int index);
blk_dev_t *blk_find(const char *name);

int        blk_read(blk_dev_t *dev, uint32_t lba, uint32_t count, void *buf);
int        blk_write(blk_dev_t *dev, uint32_t lba, uint32_t count, const void *buf);

/* Generic SCSI command. `out` is true for DATA OUT. `got` may be NULL.
 * Returns SCSI status (0 = GOOD) or -1 on bus error. */
int        scsi_xfer(uint8_t id, const uint8_t *cdb, int clen,
                     void *buf, uint32_t len, int out, uint32_t *got);
int        scsi_inquiry(uint8_t id, uint8_t *inq, uint32_t len);

#endif /* THE_CRISP_BLK_H */
