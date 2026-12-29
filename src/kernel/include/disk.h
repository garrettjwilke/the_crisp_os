/*
 * the crisp kernel — system-wide disk, volume, image, and format ABI
 */
#ifndef THE_CRISP_DISK_H
#define THE_CRISP_DISK_H

#include <stdint.h>

#define DISKCTL_LIST        1
#define DISKCTL_FSTYPES     2
#define DISKCTL_PROBE       3
#define DISKCTL_FORMAT      4
#define DISKCTL_VOLLIST     5
#define DISKCTL_EJECT       6
#define DISKCTL_IMG_ATTACH  7
#define DISKCTL_IMG_DETACH  8
#define DISKCTL_IMG_WRITE   9
#define DISKCTL_IMG_READ    10
#define DISKCTL_AUTOMOUNT   11

#define DISK_NAME_MAX  12
#define DISK_LABEL_MAX 32
#define DISK_PATH_MAX  64

typedef struct {
    char     name[DISK_NAME_MAX];
    char     vendor[28];
    uint32_t sectors;
    uint8_t  removable;
    uint8_t  image;
    uint8_t  present;
    uint8_t  pad;
} disk_info_t;

typedef struct {
    char    name[DISK_NAME_MAX];
    uint8_t can_format;
    uint8_t pad[3];
} fs_type_info_t;

typedef struct {
    char    dev[DISK_NAME_MAX];
    char    path[DISK_PATH_MAX];
    char    type[DISK_NAME_MAX];
    char    label[DISK_LABEL_MAX];
    uint8_t ejectable;
    uint8_t removable;
    uint8_t pad[2];
} vol_info_t;

typedef struct {
    char dev[DISK_NAME_MAX];
    char fstype[DISK_NAME_MAX];
    char label[DISK_LABEL_MAX];
} disk_format_req_t;

typedef struct {
    char path[128];
    char name[DISK_NAME_MAX];
} disk_image_req_t;

int disk_ctl(uint32_t cmd, uint32_t a1, uint32_t a2, uint32_t a3);
int disk_automount_all(void);
int disk_automount_fixed(void);

#endif
