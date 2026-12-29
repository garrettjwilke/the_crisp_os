/*
 * the crisp kernel — /dev virtual filesystem (devfs)
 *
 * Exposes character devices (null, zero, tty0, ttyS0) and all probed SCSI
 * block devices (sd0..sd6, root).
 */
#include "crisp.h"
#include "vfs.h"
#include "kstring.h"
#include "floppy.h"
#include "gui.h"
#include "pty.h"
#include "rand.h"

enum {
    DEV_INO_ROOT = 1,
    DEV_INO_NULL = 2,
    DEV_INO_ZERO = 3,
    DEV_INO_TTY0 = 4,
    DEV_INO_TTYS0 = 5,
    DEV_INO_FD0 = 6,
    DEV_INO_FD1 = 7,
    DEV_INO_DSP = 8,
    DEV_INO_PTMX = 9,
    DEV_INO_PTS_DIR = 10,
    DEV_INO_URANDOM = 11,
    DEV_INO_PTS_BASE = 32,
    DEV_INO_BLK_BASE = 16
};

static int devfs_mount(vfs_mount_t *mnt, blk_dev_t *dev)
{
    (void)mnt;
    (void)dev;
    return 0;
}

static int devfs_stat(vfs_mount_t *mnt, const char *rel, vfs_stat_t *st)
{
    (void)mnt;
    kmemset(st, 0, sizeof(*st));
    if (rel[0] == '/')
        rel++;

    if (rel[0] == '\0') {
        st->ino = DEV_INO_ROOT;
        st->mode = S_IFDIR | 0755U;
        st->links = 2;
        return 0;
    }
    if (kstrcmp(rel, "null") == 0) {
        st->ino = DEV_INO_NULL;
        st->mode = S_IFCHR | 0666U;
        st->links = 1;
        return 0;
    }
    if (kstrcmp(rel, "zero") == 0) {
        st->ino = DEV_INO_ZERO;
        st->mode = S_IFCHR | 0666U;
        st->links = 1;
        return 0;
    }
    if (kstrcmp(rel, "tty0") == 0) {
        st->ino = DEV_INO_TTY0;
        st->mode = S_IFCHR | 0620U;
        st->links = 1;
        return 0;
    }
    if (kstrcmp(rel, "ttyS0") == 0) {
        st->ino = DEV_INO_TTYS0;
        st->mode = S_IFCHR | 0620U;
        st->links = 1;
        return 0;
    }
    if (kstrcmp(rel, "dsp") == 0) {
        st->ino = DEV_INO_DSP;
        st->mode = S_IFCHR | 0666U;
        st->links = 1;
        return 0;
    }
    if (kstrcmp(rel, "ptmx") == 0) {
        st->ino = DEV_INO_PTMX;
        st->mode = S_IFCHR | 0666U;
        st->links = 1;
        return 0;
    }
    if (kstrcmp(rel, "urandom") == 0) {
        st->ino = DEV_INO_URANDOM;
        st->mode = S_IFCHR | 0444U;
        st->links = 1;
        return 0;
    }
    if (kstrcmp(rel, "pts") == 0) {
        st->ino = DEV_INO_PTS_DIR;
        st->mode = S_IFDIR | 0755U;
        st->links = 2;
        return 0;
    }
    {
        int pi = pty_index_from_name(rel);
        if (pi >= 0) {
            st->ino = (uint32_t)(DEV_INO_PTS_BASE + pi);
            st->mode = S_IFCHR | 0620U;
            st->links = 1;
            return 0;
        }
    }
    if (kstrcmp(rel, "fd0") == 0 && floppy_drive_present(0)) {
        st->ino = DEV_INO_FD0;
        st->mode = S_IFBLK | 0660U;
        st->links = 1;
        st->size = 1600U * 512U;
        return 0;
    }
    if (kstrcmp(rel, "fd1") == 0 && floppy_drive_present(1)) {
        st->ino = DEV_INO_FD1;
        st->mode = S_IFBLK | 0660U;
        st->links = 1;
        st->size = 1600U * 512U;
        return 0;
    }

    for (int i = 0; i < blk_count(); i++) {
        blk_dev_t *b = blk_get(i);
        if (b && kstrcmp(rel, b->name) == 0) {
            st->ino = (uint32_t)(DEV_INO_BLK_BASE + i);
            st->mode = S_IFBLK | 0660U;
            st->links = 1;
            st->size = b->num_sectors * 512U;
            return 0;
        }
    }
    return -1;
}

static int devfs_readdir(vfs_mount_t *mnt, const char *rel, uint32_t index, vfs_dirent_t *out)
{
    (void)mnt;
    if (rel[0] == '/')
        rel++;
    if (kstrcmp(rel, "pts") == 0) {
        if (index >= (uint32_t)PTY_MAX)
            return -1;
        out->ino = (uint32_t)(DEV_INO_PTS_BASE + index);
        out->mode = S_IFCHR | 0620U;
        out->size = 0;
        out->mtime = 0;
        out->name[0] = (char)('0' + index);
        out->name[1] = '\0';
        return 0;
    }
    if (rel[0] != '\0')
        return -1;

    static const struct {
        const char *name;
        uint32_t ino;
        uint16_t mode;
    } fixed[] = {
        { "null",  DEV_INO_NULL,  S_IFCHR | 0666U },
        { "zero",  DEV_INO_ZERO,  S_IFCHR | 0666U },
        { "tty0",  DEV_INO_TTY0,  S_IFCHR | 0620U },
        { "ttyS0", DEV_INO_TTYS0, S_IFCHR | 0620U },
        { "fd0",   DEV_INO_FD0,   S_IFBLK | 0660U },
        { "fd1",   DEV_INO_FD1,   S_IFBLK | 0660U },
        { "dsp",   DEV_INO_DSP,   S_IFCHR | 0666U },
        { "ptmx",    DEV_INO_PTMX,    S_IFCHR | 0666U },
        { "pts",     DEV_INO_PTS_DIR, S_IFDIR | 0755U },
        { "urandom", DEV_INO_URANDOM, S_IFCHR | 0444U },
    };

    {
        /* Hide floppy nodes for drives that are not installed. */
        uint32_t seen = 0, j;
        for (j = 0; j < 10; j++) {
            if (fixed[j].ino == DEV_INO_FD0 && !floppy_drive_present(0))
                continue;
            if (fixed[j].ino == DEV_INO_FD1 && !floppy_drive_present(1))
                continue;
            if (seen++ == index)
                break;
        }
        index = (j < 10) ? j : index - seen + 10;
    }
    if (index < 10) {
        out->ino = fixed[index].ino;
        out->mode = fixed[index].mode;
        out->size = 0;
        out->mtime = 0;
        kstrcpy(out->name, fixed[index].name);
        return 0;
    }

    int bi = (int)(index - 10);
    blk_dev_t *b = blk_get(bi);
    if (!b)
        return -1;

    out->ino = (uint32_t)(DEV_INO_BLK_BASE + bi);
    out->mode = S_IFBLK | 0660U;
    out->size = b->num_sectors * 512U;
    out->mtime = 0;
    kstrncpy(out->name, b->name, VFS_MAX_NAME - 1);
    out->name[VFS_MAX_NAME - 1] = '\0';
    return 0;
}

static int devfs_read(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, void *buf, uint32_t len)
{
    (void)mnt;
    if (ino == DEV_INO_NULL)
        return 0;
    if (ino == DEV_INO_ZERO) {
        kmemset(buf, 0, len);
        return (int)len;
    }
    if (ino == DEV_INO_TTY0) {
        if (len == 0)
            return 0;
        ((char *)buf)[0] = kbd_getc();
        return 1;
    }
    if (ino == DEV_INO_DSP)
        return 0;
    if (ino == DEV_INO_URANDOM) {
        krand_bytes(buf, len);
        return (int)len;
    }
    if (ino == DEV_INO_TTYS0) {
        int c = scc_getc_poll();
        if (c < 0)
            return 0;
        ((char *)buf)[0] = (char)c;
        return 1;
    }
    if (ino == DEV_INO_FD0 || ino == DEV_INO_FD1) {
        if ((offset & 511U) || (len & 511U))
            return -1;
        uint8_t *dst = (uint8_t *)buf;
        uint32_t lba = offset >> 9;
        uint32_t nsec = len >> 9;
        for (uint32_t i = 0; i < nsec; i++) {
            if (floppy_read(ino == DEV_INO_FD1, lba + i, dst + i * 512U) != 0)
                return -1;
        }
        return (int)len;
    }
    if (ino >= DEV_INO_BLK_BASE) {
        blk_dev_t *b = blk_get((int)(ino - DEV_INO_BLK_BASE));
        if (!b || (offset & 511U) || (len & 511U))
            return -1;
        if (blk_read(b, offset >> 9, len >> 9, buf) != 0)
            return -1;
        return (int)len;
    }
    return -1;
}

static int devfs_write(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, const void *buf, uint32_t len)
{
    (void)mnt;
    (void)offset;
    if (ino == DEV_INO_NULL || ino == DEV_INO_ZERO)
        return (int)len;
    if (ino == DEV_INO_TTY0) {
        fb_console_write((const char *)buf, len);
        return (int)len;
    }
    if (ino == DEV_INO_DSP)
        return snd_write(buf, len);
    if (ino == DEV_INO_TTYS0) {
        const char *s = (const char *)buf;
        for (uint32_t i = 0; i < len; i++)
            scc_putc(s[i]);
        return (int)len;
    }
    if (ino == DEV_INO_FD0 || ino == DEV_INO_FD1) {
        if ((offset & 511U) || (len & 511U))
            return -1;
        const uint8_t *src = (const uint8_t *)buf;
        uint32_t lba = offset >> 9;
        uint32_t nsec = len >> 9;
        for (uint32_t i = 0; i < nsec; i++) {
            if (floppy_write(ino == DEV_INO_FD1, lba + i, src + i * 512U) != 0)
                return -1;
        }
        return (int)len;
    }
    if (ino >= DEV_INO_BLK_BASE) {
        blk_dev_t *b = blk_get((int)(ino - DEV_INO_BLK_BASE));
        if (!b || (offset & 511U) || (len & 511U))
            return -1;
        uint32_t lba = offset >> 9;
        uint32_t nsec = len >> 9;
        if (lba > b->num_sectors || nsec > b->num_sectors - lba)
            return -1;
        if (blk_write(b, lba, nsec, buf) != 0)
            return -1;
        return (int)len;
    }
    return -1;
}

static void devfs_release(vfs_mount_t *mnt, uint32_t ino)
{
    (void)mnt;
    if (ino == DEV_INO_FD0 || ino == DEV_INO_FD1)
        floppy_sync();
}

static int devfs_statfs(vfs_mount_t *mnt, vfs_statfs_t *out)
{
    (void)mnt;
    kmemset(out, 0, sizeof(*out));
    kstrcpy(out->fs_name, "devfs");
    out->block_size = 512;
    return 0;
}

const fs_ops_t devfs_ops = {
    .name     = "devfs",
    .mount    = devfs_mount,
    .umount   = NULL,
    .stat     = devfs_stat,
    .readdir  = devfs_readdir,
    .read     = devfs_read,
    .write    = devfs_write,
    .create   = NULL,
    .truncate = NULL,
    .unlink   = NULL,
    .rename   = NULL,
    .rmdir    = NULL,
    .chmod    = NULL,
    .symlink  = NULL,
    .readlink = NULL,
    .statfs   = devfs_statfs,
    .release  = devfs_release,
};
