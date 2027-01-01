/*
 * the crisp kernel — Virtual File System (VFS) interface
 */
#ifndef THE_CRISP_VFS_H
#define THE_CRISP_VFS_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "blk.h"

#define VFS_MAX_PATH     512
#define VFS_MAX_NAME     256
#define VFS_MAX_MOUNTS   16
#define VFS_MAX_FDS      48

/* File types (stored in mode) */
#define S_IFMT           0xF000U
#define S_IFREG          0x8000U
#define S_IFDIR          0x4000U
#define S_IFCHR          0x2000U
#define S_IFBLK          0x6000U
#define S_IFLNK          0xA000U

#define S_ISREG(m)       (((m) & S_IFMT) == S_IFREG)
#define S_ISDIR(m)       (((m) & S_IFMT) == S_IFDIR)
#define S_ISCHR(m)       (((m) & S_IFMT) == S_IFCHR)
#define S_ISBLK(m)       (((m) & S_IFMT) == S_IFBLK)
#define S_ISLNK(m)       (((m) & S_IFMT) == S_IFLNK)

/* Open flags */
#define O_RDONLY         0x0000
#define O_WRONLY         0x0001
#define O_RDWR           0x0002
#define O_CREAT          0x0040
#define O_TRUNC          0x0200
#define O_APPEND         0x0400

/* lseek whence */
#define SEEK_SET         0
#define SEEK_CUR         1
#define SEEK_END         2

typedef struct {
    uint32_t ino;
    uint16_t mode;
    uint16_t links;
    uint32_t size;
    uint32_t mtime;
} vfs_stat_t;

typedef struct {
    uint32_t ino;
    uint16_t mode;
    uint32_t size;
    uint32_t mtime;
    char     name[VFS_MAX_NAME];
} vfs_dirent_t;

typedef struct {
    char     fs_name[12];
    uint32_t total_blocks;
    uint32_t free_blocks;
    uint32_t block_size;
    uint32_t total_inodes;
    uint32_t free_inodes;
} vfs_statfs_t;

struct vfs_mount;

typedef struct fs_ops {
    const char *name;
    int (*mount)(struct vfs_mount *mnt, blk_dev_t *dev);
    int (*umount)(struct vfs_mount *mnt);
    int (*stat)(struct vfs_mount *mnt, const char *rel_path, vfs_stat_t *st);
    int (*readdir)(struct vfs_mount *mnt, const char *rel_path, uint32_t index, vfs_dirent_t *out);
    int (*readdir_batch)(struct vfs_mount *mnt, const char *rel_path, uint32_t start_index,
                         vfs_dirent_t *out, uint32_t max_count);
    int (*read)(struct vfs_mount *mnt, uint32_t ino, uint32_t offset, void *buf, uint32_t len);
    int (*write)(struct vfs_mount *mnt, uint32_t ino, uint32_t offset, const void *buf, uint32_t len);
    int (*create)(struct vfs_mount *mnt, const char *rel_path, uint16_t mode, uint32_t *out_ino);
    int (*truncate)(struct vfs_mount *mnt, uint32_t ino, uint32_t new_size);
    int (*unlink)(struct vfs_mount *mnt, const char *rel_path);
    int (*rename)(struct vfs_mount *mnt, const char *old_rel, const char *new_rel);
    int (*rmdir)(struct vfs_mount *mnt, const char *rel_path);
    int (*chmod)(struct vfs_mount *mnt, const char *rel_path, uint16_t mode);
    int (*symlink)(struct vfs_mount *mnt, const char *target, const char *rel_path);
    int (*readlink)(struct vfs_mount *mnt, const char *rel_path, char *buf, uint32_t cap);
    int (*statfs)(struct vfs_mount *mnt, vfs_statfs_t *out);
    int (*sync)(struct vfs_mount *mnt);
    /* Optional: pin/unpin an inode while a VFS fd holds it (FAT icache). */
    int (*retain)(struct vfs_mount *mnt, uint32_t ino);
    void (*release)(struct vfs_mount *mnt, uint32_t ino);
    int (*format)(blk_dev_t *dev, const char *label);
    int (*label)(struct vfs_mount *mnt, char *out, uint32_t cap);
    /* Optional: change the volume name of a mounted volume. */
    int (*set_label)(struct vfs_mount *mnt, const char *label);
} fs_ops_t;

typedef struct vfs_mount {
    bool            active;
    char            path[64];             /* e.g. "/", "/dev", "/mnt" */
    blk_dev_t      *dev;
    const fs_ops_t *ops;
    void           *fs_data;
} vfs_mount_t;

/* Core VFS lifecycle */
void vfs_init(void);
int  vfs_mount(const char *dev_name, const char *mountpoint, const char *fs_type);
int  vfs_umount(const char *mountpoint);
int  vfs_sync_mount(const char *mountpoint);
void vfs_umount_all(void);
const vfs_mount_t *vfs_get_mount(int index);
bool               vfs_is_mounted(const char *mountpoint);

/* Path & working directory */
const char *vfs_getcwd(void);
int         vfs_chdir(const char *path);
void        vfs_resolve_path(const char *input, char *out, size_t out_size);

/* Unix file operations */
int vfs_open(const char *path, int flags);
int vfs_close(int fd);
int vfs_read(int fd, void *buf, uint32_t len);
int vfs_write(int fd, const void *buf, uint32_t len);
int vfs_lseek(int fd, int32_t offset, int whence);
int vfs_ftruncate(int fd, uint32_t new_size);

int vfs_stat(const char *path, vfs_stat_t *st);
int vfs_readdir(const char *path, uint32_t index, vfs_dirent_t *out);
int vfs_readdir_batch(const char *path, uint32_t start_index, vfs_dirent_t *out, uint32_t max_count);
int vfs_mkdir(const char *path);
int vfs_unlink(const char *path);
int vfs_rename(const char *old_path, const char *new_path);
int vfs_rmdir(const char *path);
int vfs_chmod(const char *path, uint16_t mode);
int vfs_symlink(const char *target, const char *path);
int vfs_readlink(const char *path, char *buf, uint32_t cap);
int vfs_statfs(const char *path, vfs_statfs_t *out);
void vfs_ref(int fd);

/* Built-in filesystem drivers */
extern const fs_ops_t devfs_ops;
extern const fs_ops_t crispfs_ops;
extern const fs_ops_t fat_ops;
extern const fs_ops_t hfs_ops;
extern const fs_ops_t hfsplus_ops;

const fs_ops_t *vfs_fs_ops(int index);
int             vfs_fs_count(void);
int             vfs_format(const char *dev_name, const char *fs_type, const char *label);
int             vfs_probe(const char *dev_name, char *fs_out, uint32_t cap);
int             vfs_vol_label(const char *mountpoint, char *out, uint32_t cap);
int             vfs_vol_set_label(const char *mountpoint, const char *label);
int             vfs_mount_busy(const char *mountpoint);
void            crispfs_io_enter(void);
void            crispfs_io_leave(void);

#endif /* THE_CRISP_VFS_H */
