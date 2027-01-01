/*
 * the crisp kernel — Virtual File System (VFS) core
 */
#include "crisp.h"
#include "vfs.h"
#include "kstring.h"
#include "proc.h"
#include "floppy.h"
#include "blk.h"

typedef struct {
    bool         used;
    uint16_t     refs;
    vfs_mount_t *mnt;
    uint32_t     ino;
    uint16_t     mode;
    int          flags;
    uint32_t     offset;
    uint32_t     size;
} vfs_fd_t;

static vfs_mount_t g_mounts[VFS_MAX_MOUNTS];
static vfs_fd_t    g_fds[VFS_MAX_FDS];

void vfs_init(void)
{
    kmemset(g_mounts, 0, sizeof(g_mounts));
    kmemset(g_fds, 0, sizeof(g_fds));
}

const char *vfs_getcwd(void)
{
    proc_t *p = proc_current();
    if (p && p->cwd[0])
        return p->cwd;
    return "/";
}

void vfs_resolve_path(const char *input, char *out, size_t out_size)
{
    char raw[VFS_MAX_PATH * 2];
    const char *cwd = vfs_getcwd();
    if (!input || input[0] == '\0') {
        kstrncpy(out, cwd, out_size - 1);
        out[out_size - 1] = '\0';
        return;
    }

    if (input[0] == '/') {
        kstrncpy(raw, input, sizeof(raw) - 1);
        raw[sizeof(raw) - 1] = '\0';
    } else {
        size_t clen = kstrlen(cwd);
        kstrncpy(raw, cwd, sizeof(raw) - 2);
        raw[sizeof(raw) - 2] = '\0';
        if (clen == 0 || raw[clen - 1] != '/') {
            raw[clen++] = '/';
            raw[clen] = '\0';
        }
        kstrncpy(raw + clen, input, sizeof(raw) - clen - 1);
        raw[sizeof(raw) - 1] = '\0';
    }

    /* Split and normalize '.' and '..' components */
    const char *parts[32];
    size_t lens[32];
    int nparts = 0;

    const char *p = raw;
    while (*p) {
        while (*p == '/')
            p++;
        if (!*p)
            break;
        const char *start = p;
        while (*p && *p != '/')
            p++;
        size_t len = (size_t)(p - start);
        if (len == 1 && start[0] == '.') {
            continue;
        } else if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (nparts > 0)
                nparts--;
        } else if (nparts < 32) {
            parts[nparts] = start;
            lens[nparts] = len;
            nparts++;
        }
    }

    if (nparts == 0) {
        out[0] = '/';
        out[1] = '\0';
        return;
    }

    size_t pos = 0;
    for (int i = 0; i < nparts; i++) {
        if (pos + 1 + lens[i] >= out_size)
            break;
        out[pos++] = '/';
        kmemcpy(out + pos, parts[i], lens[i]);
        pos += lens[i];
    }
    out[pos] = '\0';
}

/* Longest-prefix mount lookup */
static vfs_mount_t *find_mount(const char *abs_path, const char **rel_out)
{
    vfs_mount_t *best = NULL;
    size_t best_len = 0;

    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!g_mounts[i].active)
            continue;
        const char *mp = g_mounts[i].path;
        size_t mlen = kstrlen(mp);
        if (mlen == 1 && mp[0] == '/') {
            if (best == NULL) {
                best = &g_mounts[i];
                best_len = 1;
            }
        } else if (kstrncmp(abs_path, mp, mlen) == 0 &&
                   (abs_path[mlen] == '\0' || abs_path[mlen] == '/')) {
            if (mlen > best_len) {
                best = &g_mounts[i];
                best_len = mlen;
            }
        }
    }

    if (!best)
        return NULL;

    if (rel_out) {
        if (best_len == 1) {
            *rel_out = abs_path;
        } else {
            const char *r = abs_path + best_len;
            *rel_out = (*r == '\0') ? "/" : r;
        }
    }
    return best;
}

static const fs_ops_t *g_fs_reg[8];
static int g_fs_n;

static void vfs_register_fs(const fs_ops_t *ops)
{
    if (!ops || g_fs_n >= 8)
        return;
    g_fs_reg[g_fs_n++] = ops;
}

static void vfs_fs_init(void)
{
    if (g_fs_n)
        return;
    vfs_register_fs(&crispfs_ops);
    vfs_register_fs(&hfs_ops);
    vfs_register_fs(&hfsplus_ops);
    vfs_register_fs(&fat_ops);
}

const fs_ops_t *vfs_fs_ops(int index)
{
    vfs_fs_init();
    if (index < 0 || index >= g_fs_n)
        return NULL;
    return g_fs_reg[index];
}

int vfs_fs_count(void)
{
    vfs_fs_init();
    return g_fs_n;
}

static const fs_ops_t *lookup_fs_ops(const char *fs_type)
{
    int i;

    vfs_fs_init();
    if (!fs_type)
        return NULL;
    if (kstrcmp(fs_type, "devfs") == 0)
        return &devfs_ops;
    if (kstrcmp(fs_type, "fat12") == 0 || kstrcmp(fs_type, "fat16") == 0 ||
        kstrcmp(fs_type, "fat32") == 0)
        return &fat_ops;
    if (kstrcmp(fs_type, "hfs+") == 0)
        return &hfsplus_ops;
    for (i = 0; i < g_fs_n; i++) {
        if (kstrcmp(fs_type, g_fs_reg[i]->name) == 0)
            return g_fs_reg[i];
    }
    return NULL;
}

static uint8_t g_probe_sec[512];

static int vfs_fat_bpb(const uint8_t *sec)
{
    uint16_t bps;
    uint8_t spc;
    uint16_t rsvd;
    uint8_t nfats;

    if (sec[510] != 0x55 || sec[511] != 0xAA)
        return 0;
    bps = (uint16_t)sec[11] | ((uint16_t)sec[12] << 8);
    spc = sec[13];
    rsvd = (uint16_t)sec[14] | ((uint16_t)sec[15] << 8);
    nfats = sec[16];
    return bps == 512 && spc != 0 && (spc & (spc - 1)) == 0 &&
           rsvd != 0 && nfats != 0;
}

static int vfs_identify_fs(blk_dev_t *dev, char *fs_out, uint32_t cap)
{
    if (!dev || blk_read(dev, 0, 1, g_probe_sec) != 0)
        return -1;
    if (kmemcmp(g_probe_sec, "CRSPFS02", 8) == 0) {
        if (fs_out && cap) {
            kstrncpy(fs_out, "crispfs", cap - 1);
            fs_out[cap - 1] = '\0';
        }
        return 0;
    }
    if (vfs_fat_bpb(g_probe_sec)) {
        if (fs_out && cap) {
            kstrncpy(fs_out, "fat", cap - 1);
            fs_out[cap - 1] = '\0';
        }
        return 0;
    }
    if (blk_read(dev, 2, 1, g_probe_sec) != 0)
        return -1;
    if (g_probe_sec[0] == 'B' && g_probe_sec[1] == 'D') {
        if (fs_out && cap) {
            kstrncpy(fs_out, "hfs", cap - 1);
            fs_out[cap - 1] = '\0';
        }
        return 0;
    }
    if (g_probe_sec[0] == 'H' && g_probe_sec[1] == '+') {
        if (fs_out && cap) {
            kstrncpy(fs_out, "hfs+", cap - 1);
            fs_out[cap - 1] = '\0';
        }
        return 0;
    }
    return -1;
}

int vfs_mount(const char *dev_name, const char *mountpoint, const char *fs_type)
{
    char mp[VFS_MAX_PATH];
    vfs_resolve_path(mountpoint, mp, sizeof(mp));

    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (g_mounts[i].active && kstrcmp(g_mounts[i].path, mp) == 0)
            return -1; /* already mounted */
    }
    if (dev_name) {
        blk_dev_t *already = blk_find(dev_name);
        if (already) {
            for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
                if (g_mounts[i].active && g_mounts[i].dev == already)
                    return -1;
            }
        }
    }

    vfs_mount_t *slot = NULL;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!g_mounts[i].active) {
            slot = &g_mounts[i];
            break;
        }
    }
    if (!slot)
        return -1;

    blk_dev_t *dev = dev_name ? blk_find(dev_name) : NULL;
    if (dev_name && !dev && (!fs_type || kstrcmp(fs_type, "devfs") != 0))
        return -1;

    kmemset(slot, 0, sizeof(*slot));
    kstrncpy(slot->path, mp, sizeof(slot->path) - 1);
    slot->path[sizeof(slot->path) - 1] = '\0';
    slot->dev = dev;

    /* Explicit fs_type or auto-probe the registered filesystem table */
    vfs_fs_init();
    if (fs_type && fs_type[0] != '\0' && kstrcmp(fs_type, "auto") != 0) {
        const fs_ops_t *ops = lookup_fs_ops(fs_type);
        if (!ops) {
            kmemset(slot, 0, sizeof(*slot));
            return -1;
        }
        slot->ops = ops;
        if (ops->mount(slot, dev) != 0) {
            kmemset(slot, 0, sizeof(*slot));
            return -1;
        }
    } else {
        bool ok = false;
        int i;
        if (dev && vfs_identify_fs(dev, NULL, 0) != 0) {
            kmemset(slot, 0, sizeof(*slot));
            return -1;
        }
        for (i = 0; i < g_fs_n; i++) {
            slot->ops = g_fs_reg[i];
            slot->fs_data = NULL;
            if (g_fs_reg[i]->mount(slot, dev) == 0) {
                ok = true;
                break;
            }
        }
        if (!ok) {
            kmemset(slot, 0, sizeof(*slot));
            return -1;
        }
    }

    slot->active = true;
    return 0;
}

/* Sync a filesystem and push any cached floppy track to the disk. */
static int vfs_mnt_sync(vfs_mount_t *mnt)
{
    int rc = 0;

    if (mnt->ops && mnt->ops->sync)
        rc = mnt->ops->sync(mnt);
    if (floppy_index(mnt->dev) >= 0 && floppy_sync() != 0 && rc == 0)
        rc = -1;
    return rc;
}

int vfs_sync_mount(const char *mountpoint)
{
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (g_mounts[i].active && kstrcmp(g_mounts[i].path, mountpoint) == 0)
            return vfs_mnt_sync(&g_mounts[i]);
    }
    return -1;
}

int vfs_umount(const char *mountpoint)
{
    char mp[VFS_MAX_PATH];
    vfs_resolve_path(mountpoint, mp, sizeof(mp));
    if (kstrcmp(mp, "/") == 0)
        return -1;

    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (g_mounts[i].active && kstrcmp(g_mounts[i].path, mp) == 0) {
            vfs_mnt_sync(&g_mounts[i]);
            if (g_mounts[i].ops && g_mounts[i].ops->umount)
                g_mounts[i].ops->umount(&g_mounts[i]);
            if (floppy_index(g_mounts[i].dev) >= 0)
                floppy_sync();
            g_mounts[i].active = false;
            /* Drop the empty automount directory so later writes cannot land
             * on the root filesystem under a stale /media name. */
            if (kstrncmp(mp, "/media/", 7) == 0)
                vfs_rmdir(mp);
            return 0;
        }
    }
    return -1;
}

void vfs_umount_all(void)
{
    /* Close and flush any open VFS file descriptors */
    for (int i = 0; i < VFS_MAX_FDS; i++) {
        if (!g_fds[i].used)
            continue;
        vfs_mount_t *mnt = g_fds[i].mnt;
        uint32_t ino = g_fds[i].ino;
        g_fds[i].used = false;
        g_fds[i].refs = 0;
        if (mnt && mnt->ops && mnt->ops->release)
            mnt->ops->release(mnt, ino);
        if (mnt)
            vfs_mnt_sync(mnt);
    }

    /* Unmount all non-root filesystems first */
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!g_mounts[i].active || kstrcmp(g_mounts[i].path, "/") == 0)
            continue;
        vfs_mnt_sync(&g_mounts[i]);
        if (g_mounts[i].ops && g_mounts[i].ops->umount)
            g_mounts[i].ops->umount(&g_mounts[i]);
        g_mounts[i].active = false;
    }

    /* Finally sync and unmount root filesystem */
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!g_mounts[i].active)
            continue;
        vfs_mnt_sync(&g_mounts[i]);
        if (g_mounts[i].ops && g_mounts[i].ops->umount)
            g_mounts[i].ops->umount(&g_mounts[i]);
        g_mounts[i].active = false;
    }
    floppy_sync();
}

const vfs_mount_t *vfs_get_mount(int index)
{
    if (index < 0 || index >= VFS_MAX_MOUNTS || !g_mounts[index].active)
        return NULL;
    return &g_mounts[index];
}

int vfs_mount_busy(const char *mountpoint)
{
    char mp[VFS_MAX_PATH];
    int i;

    vfs_resolve_path(mountpoint, mp, sizeof(mp));
    for (i = 0; i < VFS_MAX_FDS; i++) {
        if (g_fds[i].used && g_fds[i].mnt &&
            kstrcmp(g_fds[i].mnt->path, mp) == 0)
            return 1;
    }
    return 0;
}

int vfs_vol_label(const char *mountpoint, char *out, uint32_t cap)
{
    char mp[VFS_MAX_PATH];
    int i;

    if (!out || cap == 0)
        return -1;
    out[0] = '\0';
    vfs_resolve_path(mountpoint, mp, sizeof(mp));
    for (i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (g_mounts[i].active && kstrcmp(g_mounts[i].path, mp) == 0) {
            if (g_mounts[i].ops && g_mounts[i].ops->label)
                return g_mounts[i].ops->label(&g_mounts[i], out, cap);
            if (g_mounts[i].dev)
                kstrncpy(out, g_mounts[i].dev->name, cap - 1);
            return 0;
        }
    }
    return -1;
}

int vfs_vol_set_label(const char *mountpoint, const char *label)
{
    int i, rc;

    if (!mountpoint || !label || !label[0])
        return -1;
    for (i = 0; i < VFS_MAX_MOUNTS; i++) {
        vfs_mount_t *m = &g_mounts[i];
        if (!m->active || kstrcmp(m->path, mountpoint) != 0)
            continue;
        if (!m->ops || !m->ops->set_label)
            return -1;
        rc = m->ops->set_label(m, label);
        return rc == 0 ? vfs_mnt_sync(m) : rc;
    }
    return -1;
}

int vfs_probe(const char *dev_name, char *fs_out, uint32_t cap)
{
    blk_dev_t *dev = blk_find(dev_name);
    int i;

    if (!dev || !fs_out || cap == 0)
        return -1;
    /* An empty floppy slot must not start a motor read or look unformatted. */
    if (floppy_index(dev) >= 0 && !floppy_refresh(floppy_index(dev)))
        return -1;
    vfs_fs_init();
    for (i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (g_mounts[i].active && g_mounts[i].dev == dev &&
            g_mounts[i].ops && g_mounts[i].ops->name) {
            kstrncpy(fs_out, g_mounts[i].ops->name, cap - 1);
            fs_out[cap - 1] = '\0';
            return 0;
        }
    }
    /* Identify from volume signatures. A full mount is unnecessary here
     * and is expensive on floppy media. */
    return vfs_identify_fs(dev, fs_out, cap);
}

int vfs_format(const char *dev_name, const char *fs_type, const char *label)
{
    blk_dev_t *dev = blk_find(dev_name);
    const fs_ops_t *ops = lookup_fs_ops(fs_type);
    int i;

    if (!dev || !ops || !ops->format) {
        kprintf("vfs: format %s as %s rejected (dev/ops)\n",
                dev_name ? dev_name : "?", fs_type ? fs_type : "?");
        return -1;
    }
    for (i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (g_mounts[i].active && g_mounts[i].dev == dev) {
            kprintf("vfs: format %s rejected (mounted on %s)\n",
                    dev_name, g_mounts[i].path);
            return -1;
        }
    }
    /* crispfs is available on every drive. Other types follow media size. */
    if (kstrcmp(ops->name, "crispfs") != 0) {
        uint32_t secs = dev->num_sectors;
        if (kstrcmp(ops->name, "fat") == 0) {
            if (secs > 2880U)
                return -1;
        } else if (kstrcmp(ops->name, "hfs") == 0) {
            if (secs != 1600U && secs != 2880U)
                return -1;
        } else if (kstrcmp(ops->name, "hfs+") == 0) {
            if (secs <= 2880U)
                return -1;
        }
    }
    return ops->format(dev, label);
}

bool vfs_is_mounted(const char *mountpoint)
{
    char mp[VFS_MAX_PATH];
    vfs_resolve_path(mountpoint, mp, sizeof(mp));
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (g_mounts[i].active && kstrcmp(g_mounts[i].path, mp) == 0)
            return true;
    }
    return false;
}

int vfs_chdir(const char *path)
{
    char abs[VFS_MAX_PATH];
    vfs_resolve_path(path, abs, sizeof(abs));
    vfs_stat_t st;
    if (vfs_stat(abs, &st) != 0 || !S_ISDIR(st.mode))
        return -1;
    proc_t *p = proc_current();
    if (!p)
        return -1;
    if (kstrlen(abs) >= PROC_CWD_MAX)
        return -1;
    kstrcpy(p->cwd, abs);
    return 0;
}

int vfs_stat(const char *path, vfs_stat_t *st)
{
    char abs[VFS_MAX_PATH];
    const char *rel = NULL;
    vfs_resolve_path(path, abs, sizeof(abs));
    vfs_mount_t *mnt = find_mount(abs, &rel);
    if (!mnt || !mnt->ops || !mnt->ops->stat)
        return -1;
    return mnt->ops->stat(mnt, rel, st);
}

int vfs_readdir(const char *path, uint32_t index, vfs_dirent_t *out)
{
    char abs[VFS_MAX_PATH];
    const char *rel = NULL;
    vfs_resolve_path(path, abs, sizeof(abs));
    vfs_mount_t *mnt = find_mount(abs, &rel);
    if (!mnt || !mnt->ops || !mnt->ops->readdir)
        return -1;
    return mnt->ops->readdir(mnt, rel, index, out);
}

int vfs_readdir_batch(const char *path, uint32_t start_index, vfs_dirent_t *out, uint32_t max_count)
{
    if (!out || max_count == 0)
        return 0;
    char abs[VFS_MAX_PATH];
    const char *rel = NULL;
    vfs_resolve_path(path, abs, sizeof(abs));
    vfs_mount_t *mnt = find_mount(abs, &rel);
    if (!mnt || !mnt->ops)
        return -1;
    if (mnt->ops->readdir_batch)
        return mnt->ops->readdir_batch(mnt, rel, start_index, out, max_count);
    if (!mnt->ops->readdir)
        return -1;
    uint32_t got = 0;
    while (got < max_count) {
        if (mnt->ops->readdir(mnt, rel, start_index + got, &out[got]) != 0)
            break;
        got++;
    }
    return (int)got;
}

int vfs_mkdir(const char *path)
{
    char abs[VFS_MAX_PATH];
    const char *rel = NULL;
    vfs_resolve_path(path, abs, sizeof(abs));
    vfs_mount_t *mnt = find_mount(abs, &rel);
    if (!mnt || !mnt->ops || !mnt->ops->create)
        return -1;
    uint32_t ino = 0;
    if (mnt->ops->create(mnt, rel, S_IFDIR | 0755U, &ino) != 0)
        return -1;
    if (vfs_mnt_sync(mnt) != 0)
        return -1;
    return 0;
}

int vfs_unlink(const char *path)
{
    char abs[VFS_MAX_PATH];
    const char *rel = NULL;
    vfs_resolve_path(path, abs, sizeof(abs));
    vfs_mount_t *mnt = find_mount(abs, &rel);
    if (!mnt || !mnt->ops || !mnt->ops->unlink)
        return -1;
    if (mnt->ops->unlink(mnt, rel) != 0)
        return -1;
    if (vfs_mnt_sync(mnt) != 0)
        return -1;
    return 0;
}

int vfs_rename(const char *old_path, const char *new_path)
{
    char old_abs[VFS_MAX_PATH], new_abs[VFS_MAX_PATH];
    const char *old_rel = NULL, *new_rel = NULL;
    vfs_resolve_path(old_path, old_abs, sizeof(old_abs));
    vfs_resolve_path(new_path, new_abs, sizeof(new_abs));
    vfs_mount_t *om = find_mount(old_abs, &old_rel);
    vfs_mount_t *nm = find_mount(new_abs, &new_rel);
    if (!om || om != nm || !om->ops || !om->ops->rename)
        return -1;
    if (om->ops->rename(om, old_rel, new_rel) != 0)
        return -1;
    if (vfs_mnt_sync(om) != 0)
        return -1;
    return 0;
}

int vfs_rmdir(const char *path)
{
    char abs[VFS_MAX_PATH];
    const char *rel = NULL;
    vfs_resolve_path(path, abs, sizeof(abs));
    vfs_mount_t *mnt = find_mount(abs, &rel);
    if (!mnt || !mnt->ops || !mnt->ops->rmdir)
        return -1;
    if (mnt->ops->rmdir(mnt, rel) != 0)
        return -1;
    if (vfs_mnt_sync(mnt) != 0)
        return -1;
    return 0;
}

int vfs_chmod(const char *path, uint16_t mode)
{
    char abs[VFS_MAX_PATH];
    const char *rel = NULL;
    vfs_resolve_path(path, abs, sizeof(abs));
    vfs_mount_t *mnt = find_mount(abs, &rel);
    if (!mnt || !mnt->ops || !mnt->ops->chmod)
        return -1;
    return mnt->ops->chmod(mnt, rel, mode);
}

int vfs_symlink(const char *target, const char *path)
{
    char abs[VFS_MAX_PATH];
    const char *rel = NULL;
    vfs_resolve_path(path, abs, sizeof(abs));
    vfs_mount_t *mnt = find_mount(abs, &rel);
    if (!mnt || !mnt->ops || !mnt->ops->symlink)
        return -1;
    return mnt->ops->symlink(mnt, target, rel);
}

int vfs_readlink(const char *path, char *buf, uint32_t cap)
{
    char abs[VFS_MAX_PATH];
    const char *rel = NULL;
    vfs_resolve_path(path, abs, sizeof(abs));
    vfs_mount_t *mnt = find_mount(abs, &rel);
    if (!mnt || !mnt->ops || !mnt->ops->readlink)
        return -1;
    return mnt->ops->readlink(mnt, rel, buf, cap);
}

int vfs_statfs(const char *path, vfs_statfs_t *out)
{
    char abs[VFS_MAX_PATH];
    const char *rel = NULL;
    vfs_resolve_path(path, abs, sizeof(abs));
    vfs_mount_t *mnt = find_mount(abs, &rel);
    if (!mnt || !mnt->ops || !mnt->ops->statfs)
        return -1;
    return mnt->ops->statfs(mnt, out);
}

int vfs_open(const char *path, int flags)
{
    char abs[VFS_MAX_PATH];
    const char *rel = NULL;
    vfs_resolve_path(path, abs, sizeof(abs));
    vfs_mount_t *mnt = find_mount(abs, &rel);
    if (!mnt || !mnt->ops || !mnt->ops->stat)
        return -1;

    int fd = -1;
    for (int i = 0; i < VFS_MAX_FDS; i++) {
        if (!g_fds[i].used) {
            fd = i;
            break;
        }
    }
    if (fd < 0)
        return -1;

    vfs_stat_t st;
    int r = mnt->ops->stat(mnt, rel, &st);
    if (r != 0) {
        if ((flags & O_CREAT) && mnt->ops->create) {
            uint32_t ino = 0;
            if (mnt->ops->create(mnt, rel, S_IFREG | 0644U, &ino) != 0)
                return -1;
            if (mnt->ops->stat(mnt, rel, &st) != 0)
                return -1;
        } else {
            return -1;
        }
    }

    if ((flags & O_TRUNC) && S_ISREG(st.mode) && mnt->ops->truncate) {
        mnt->ops->truncate(mnt, st.ino, 0);
        st.size = 0;
    }

    g_fds[fd].used = true;
    g_fds[fd].refs = 1;
    g_fds[fd].mnt = mnt;
    g_fds[fd].ino = st.ino;
    g_fds[fd].mode = st.mode;
    g_fds[fd].flags = flags;
    g_fds[fd].offset = (flags & O_APPEND) ? st.size : 0;
    g_fds[fd].size = st.size;
    if (mnt->ops->retain && mnt->ops->retain(mnt, st.ino) != 0) {
        g_fds[fd].used = false;
        g_fds[fd].refs = 0;
        return -1;
    }
    return fd;
}

void vfs_ref(int fd)
{
    if (fd >= 0 && fd < VFS_MAX_FDS && g_fds[fd].used)
        g_fds[fd].refs++;
}

int vfs_close(int fd)
{
    if (fd < 0 || fd >= VFS_MAX_FDS || !g_fds[fd].used)
        return -1;
    if (g_fds[fd].refs > 1) {
        g_fds[fd].refs--;
        return 0;
    }
    {
        vfs_mount_t *mnt = g_fds[fd].mnt;
        uint32_t ino = g_fds[fd].ino;
        g_fds[fd].used = false;
        g_fds[fd].refs = 0;
        if (mnt && mnt->ops && mnt->ops->release)
            mnt->ops->release(mnt, ino);
        if (mnt)
            vfs_mnt_sync(mnt);
    }
    return 0;
}

int vfs_read(int fd, void *buf, uint32_t len)
{
    if (fd < 0 || fd >= VFS_MAX_FDS || !g_fds[fd].used)
        return -1;
    vfs_fd_t *f = &g_fds[fd];
    if (!f->mnt->ops->read)
        return -1;
    int n = f->mnt->ops->read(f->mnt, f->ino, f->offset, buf, len);
    if (n > 0)
        f->offset += (uint32_t)n;
    return n;
}

int vfs_write(int fd, const void *buf, uint32_t len)
{
    if (fd < 0 || fd >= VFS_MAX_FDS || !g_fds[fd].used)
        return -1;
    vfs_fd_t *f = &g_fds[fd];
    if (!f->mnt->ops->write)
        return -1;
    int n = f->mnt->ops->write(f->mnt, f->ino, f->offset, buf, len);
    if (n > 0) {
        f->offset += (uint32_t)n;
        if (f->offset > f->size)
            f->size = f->offset;
    }
    return n;
}

int vfs_lseek(int fd, int32_t offset, int whence)
{
    if (fd < 0 || fd >= VFS_MAX_FDS || !g_fds[fd].used)
        return -1;
    vfs_fd_t *f = &g_fds[fd];
    int32_t target = 0;
    if (whence == SEEK_SET)
        target = offset;
    else if (whence == SEEK_CUR)
        target = (int32_t)f->offset + offset;
    else if (whence == SEEK_END)
        target = (int32_t)f->size + offset;
    else
        return -1;
    if (target < 0)
        return -1;
    f->offset = (uint32_t)target;
    return (int)f->offset;
}

int vfs_ftruncate(int fd, uint32_t new_size)
{
    if (fd < 0 || fd >= VFS_MAX_FDS || !g_fds[fd].used)
        return -1;
    vfs_fd_t *f = &g_fds[fd];
    if (!f->mnt || !f->mnt->ops || !f->mnt->ops->truncate)
        return -1;
    if (f->mnt->ops->truncate(f->mnt, f->ino, new_size) != 0)
        return -1;
    f->size = new_size;
    if (f->offset > new_size)
        f->offset = new_size;
    return 0;
}
