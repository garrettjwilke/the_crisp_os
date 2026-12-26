/* the crisp OS — POSIX <sys/stat.h> */
#ifndef _CRISP_SYS_STAT_H
#define _CRISP_SYS_STAT_H

#include <stdint.h>

#define S_IFMT   0xF000U
#define S_IFREG  0x8000U
#define S_IFDIR  0x4000U
#define S_IFCHR  0x2000U
#define S_IFBLK  0x6000U
#define S_IFLNK  0xA000U

#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISCHR(m) (((m) & S_IFMT) == S_IFCHR)
#define S_ISBLK(m) (((m) & S_IFMT) == S_IFBLK)
#define S_ISLNK(m) (((m) & S_IFMT) == S_IFLNK)

struct stat {
    uint32_t st_ino;
    uint16_t st_mode;
    uint16_t st_nlink;
    uint32_t st_size;
    uint32_t st_mtime;
};

struct statfs {
    char     f_fsname[12];
    uint32_t f_blocks;
    uint32_t f_bfree;
    uint32_t f_bsize;
    uint32_t f_files;
    uint32_t f_ffree;
};

int stat(const char *pathname, struct stat *st);
int fstat(int fd, struct stat *st);
int mkdir(const char *pathname, uint32_t mode);
int chmod(const char *pathname, uint32_t mode);
int statfs(const char *path, struct statfs *out);
int mount(const char *dev, const char *mountpoint, const char *fstype);
int umount(const char *mountpoint);

#endif
