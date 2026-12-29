/* the crisp OS — POSIX <dirent.h> */
#ifndef _CRISP_DIRENT_H
#define _CRISP_DIRENT_H

#include <stdint.h>

struct dirent {
    uint32_t d_ino;
    uint16_t d_mode;
    uint32_t d_size;
    uint32_t d_mtime;
    char     d_name[256];
};

#define DIR_BATCH_MAX 64

typedef struct {
    char          path[512];
    uint32_t      index;
    uint32_t      buf_pos;
    uint32_t      buf_len;
    struct dirent buf[DIR_BATCH_MAX];
} DIR;

DIR           *opendir(const char *name);
struct dirent *readdir(DIR *dirp);
int            closedir(DIR *dirp);

#endif
