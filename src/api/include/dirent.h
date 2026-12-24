/* the crisp OS — POSIX <dirent.h> */
#ifndef _CRISP_DIRENT_H
#define _CRISP_DIRENT_H

#include <stdint.h>

struct dirent {
    uint32_t d_ino;
    uint16_t d_mode;
    uint32_t d_size;
    char     d_name[28];
};

typedef struct {
    char          path[128];
    uint32_t      index;
    struct dirent cur;
} DIR;

DIR           *opendir(const char *name);
struct dirent *readdir(DIR *dirp);
int            closedir(DIR *dirp);

#endif
