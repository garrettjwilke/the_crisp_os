/*
 * the crisp kernel — disk, volume, image, and format control
 */
#include "crisp.h"
#include "disk.h"
#include "vfs.h"
#include "blk.h"
#include "floppy.h"
#include "kstring.h"
#include "kalloc.h"
#include "proc.h"
#include "gui.h"

static int g_img_seq;

/* Automount bookkeeping: each inserted disk is tried once. */
static struct {
    uint32_t gen;
    uint8_t  state;
} g_auto[2];
static int g_auto_on = 1;

static int fd_by_name(const char *name)
{
    return name ? floppy_index(blk_find(name)) : -1;
}

static const vfs_mount_t *fd_mount(int d)
{
    blk_dev_t *dev = floppy_blk(d);
    int i;

    for (i = 0; dev && i < VFS_MAX_MOUNTS; i++) {
        const vfs_mount_t *m = vfs_get_mount(i);
        if (m && m->dev == dev)
            return m;
    }
    return NULL;
}

static void auto_note(int d, int state)
{
    if (d < 0)
        return;
    g_auto[d].gen = floppy_generation(d);
    g_auto[d].state = (uint8_t)state;
}

/* Drop the mount of a disk that is gone without touching the drive. */
static void fd_forget(int d)
{
    const vfs_mount_t *m = fd_mount(d);
    char mp[VFS_MAX_PATH];

    if (!m)
        return;
    kstrcpy(mp, m->path);
    floppy_ignore_writes(1);
    vfs_umount(mp);
    floppy_ignore_writes(0);
}

static int disk_copy_name(char *dst, uint32_t cap, const char *src)
{
    if (!dst || cap == 0)
        return -1;
    kstrncpy(dst, src ? src : "", cap - 1);
    dst[cap - 1] = '\0';
    return 0;
}

static int path_is_system(const char *path)
{
    if (!path || !path[0])
        return 1;
    return kstrcmp(path, "/") == 0 ||
           kstrcmp(path, "/dev") == 0 ||
           kstrcmp(path, "/home") == 0 ||
           kstrcmp(path, "/apps") == 0 ||
           kstrcmp(path, "/wiki") == 0;
}

static const vfs_mount_t *dev_mount(const blk_dev_t *dev)
{
    int i;

    for (i = 0; dev && i < VFS_MAX_MOUNTS; i++) {
        const vfs_mount_t *m = vfs_get_mount(i);
        if (m && m->dev == dev)
            return m;
    }
    return NULL;
}

/* The system disks (HD00, HD10, HD20, HD30) and anything mounted at a
 * system path are never formatted, overwritten, or renamed. */
static int dev_is_protected(blk_dev_t *dev)
{
    const vfs_mount_t *m;

    if (!dev)
        return 0;
    m = dev_mount(dev);
    if (m && path_is_system(m->path))
        return 1;
    return !dev->image && floppy_index(dev) < 0 && dev->scsi_id <= 3;
}

static int dev_is_container(const blk_dev_t *dev)
{
    int i;

    if (dev->start_lba || dev->image || dev->ram_base)
        return 0;
    for (i = 0; i < blk_count(); i++) {
        const blk_dev_t *p = blk_get(i);
        if (p && p != dev && p->start_lba && !p->image && !p->ram_base &&
            p->scsi_id == dev->scsi_id)
            return 1;
    }
    return 0;
}

static uint8_t dev_flags(blk_dev_t *dev, int present)
{
    uint8_t f = 0;
    int d;

    if (!dev)
        return 0;
    d = floppy_index(dev);
    if (dev_is_protected(dev))
        f |= DISK_F_PROTECTED;
    if (d >= 0 && present && floppy_write_protected(d))
        f |= DISK_F_LOCKED;
    if (d < 0 && dev_is_container(dev))
        f |= DISK_F_CONTAINER;
    return f;
}

static int disk_list_ex(disk_info_t *out, int max, int refresh)
{
    int n = 0, i;

    if (!out || max <= 0)
        return -1;
    if (floppy_drive_present(0) && n < max) {
        kmemset(&out[n], 0, sizeof(out[n]));
        disk_copy_name(out[n].name, sizeof(out[n].name), "fd0");
        disk_copy_name(out[n].vendor, sizeof(out[n].vendor), "Sony floppy");
        out[n].sectors = floppy_blk(0) ? floppy_blk(0)->num_sectors : 1600;
        out[n].removable = 1;
        out[n].present = (uint8_t)(refresh ? floppy_refresh(0) : floppy_present(0));
        out[n].flags = dev_flags(floppy_blk(0), out[n].present);
        n++;
    }
    if (floppy_drive_present(1) && n < max) {
        kmemset(&out[n], 0, sizeof(out[n]));
        disk_copy_name(out[n].name, sizeof(out[n].name), "fd1");
        disk_copy_name(out[n].vendor, sizeof(out[n].vendor), "Sony floppy");
        out[n].sectors = floppy_blk(1) ? floppy_blk(1)->num_sectors : 1600;
        out[n].removable = 1;
        out[n].present = (uint8_t)(refresh ? floppy_refresh(1) : floppy_present(1));
        out[n].flags = dev_flags(floppy_blk(1), out[n].present);
        n++;
    }
    for (i = 0; i < blk_count() && n < max; i++) {
        blk_dev_t *d = blk_get(i);
        if (!d || !d->name[0])
            continue;
        kmemset(&out[n], 0, sizeof(out[n]));
        disk_copy_name(out[n].name, sizeof(out[n].name), d->name);
        disk_copy_name(out[n].vendor, sizeof(out[n].vendor), d->vendor);
        out[n].sectors = d->num_sectors;
        out[n].removable = d->removable;
        out[n].image = d->image;
        out[n].present = d->present ? 1 : 0;
        out[n].flags = dev_flags(d, out[n].present);
        n++;
    }
    return n;
}

static int disk_list(disk_info_t *out, int max)
{
    return disk_list_ex(out, max, 1);
}

static int disk_fstypes(fs_type_info_t *out, int max)
{
    int n = 0, i, count = vfs_fs_count();
    if (!out || max <= 0)
        return -1;
    for (i = 0; i < count && n < max; i++) {
        const fs_ops_t *ops = vfs_fs_ops(i);
        if (!ops)
            continue;
        kmemset(&out[n], 0, sizeof(out[n]));
        disk_copy_name(out[n].name, sizeof(out[n].name), ops->name);
        out[n].can_format = ops->format ? 1 : 0;
        n++;
    }
    return n;
}

static int dev_is_system(const blk_dev_t *dev)
{
    if (!dev || !dev->name[0])
        return 0;
    return kstrcmp(dev->name, "root") == 0 ||
           kstrcmp(dev->name, "hdroot") == 0 ||
           kstrcmp(dev->name, "boot") == 0 ||
           kstrcmp(dev->name, "sd0") == 0;
}

static int vol_is_user(const vfs_mount_t *m)
{
    const blk_dev_t *dev;

    if (!m || path_is_system(m->path))
        return 0;
    dev = m->dev;
    if (dev_is_system(dev))
        return 0;
    if (dev && (dev->image ||
                (dev->name[0] == 'f' && dev->name[1] == 'd')))
        return 1;
    if (kstrncmp(m->path, "/media/", 7) == 0)
        return 1;
    if (kstrcmp(m->path, "/mnt") == 0 || kstrncmp(m->path, "/mnt/", 5) == 0)
        return 1;
    return 0;
}

/* Older images carry no volume name. Name them after their role. */
static const char *system_name(const char *path)
{
    if (kstrcmp(path, "/") == 0)
        return "crisp OS";
    if (kstrcmp(path, "/apps") == 0)
        return "crisp Apps";
    if (kstrcmp(path, "/home") == 0)
        return "crisp Home";
    if (kstrcmp(path, "/wiki") == 0)
        return "nugwiki";
    return NULL;
}

static int vol_can_rename(const vfs_mount_t *m)
{
    return m->dev && m->ops && m->ops->set_label &&
           !(dev_flags(m->dev, 1) & (DISK_F_PROTECTED | DISK_F_LOCKED));
}

static int vol_list(vol_info_t *out, int max)
{
    int n = 0, i;
    if (!out || max <= 0)
        return -1;
    for (i = 0; i < VFS_MAX_MOUNTS && n < max; i++) {
        const vfs_mount_t *m = vfs_get_mount(i);
        if (!m)
            continue;
        kmemset(&out[n], 0, sizeof(out[n]));
        disk_copy_name(out[n].dev, sizeof(out[n].dev),
                       m->dev ? m->dev->name : "none");
        disk_copy_name(out[n].path, sizeof(out[n].path), m->path);
        disk_copy_name(out[n].type, sizeof(out[n].type),
                       (m->ops && m->ops->name) ? m->ops->name : "?");
        if (vfs_vol_label(m->path, out[n].label, sizeof(out[n].label)) != 0)
            disk_copy_name(out[n].label, sizeof(out[n].label), out[n].dev);
        if (m->dev && system_name(m->path) &&
            (!out[n].label[0] || kstrcmp(out[n].label, out[n].dev) == 0 ||
             kstrcmp(out[n].label, "NO NAME") == 0))
            disk_copy_name(out[n].label, sizeof(out[n].label), system_name(m->path));
        out[n].can_rename = vol_can_rename(m) ? 1 : 0;
        out[n].ejectable = vol_is_user(m) ? 1 : 0;
        out[n].removable = (m->dev && (m->dev->removable || m->dev->image ||
                            (m->dev->name[0] == 'f' && m->dev->name[1] == 'd'))) ? 1 : 0;
        n++;
    }
    return n;
}

static void sanitize_label(char *dst, uint32_t cap, const char *src)
{
    uint32_t i, n = 0;
    if (!src || !src[0])
        src = "disk";
    for (i = 0; src[i] && n + 1 < cap; i++) {
        char c = src[i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_')
            dst[n++] = c;
    }
    if (n == 0)
        dst[n++] = 'd';
    dst[n] = '\0';
}

static int mount_media(const char *dev, const char *fstype)
{
    char fs[12];
    char label[32];
    char mp[64];
    char real[32];
    char mp2[64];
    const char *type = fstype;

    if (!dev || !dev[0])
        return -1;
    {
        int i;
        for (i = 0; i < VFS_MAX_MOUNTS; i++) {
            const vfs_mount_t *m = vfs_get_mount(i);
            if (m && m->dev && kstrcmp(m->dev->name, dev) == 0)
                return 0;
        }
    }
    if (!type || !type[0] || kstrcmp(type, "auto") == 0) {
        if (vfs_probe(dev, fs, sizeof(fs)) != 0)
            return -1;
        type = fs;
    }
    vfs_mkdir("/media");
    sanitize_label(label, sizeof(label), dev);
    kstrcpy(mp, "/media/");
    kstrncpy(mp + 7, label, sizeof(mp) - 8);
    mp[sizeof(mp) - 1] = '\0';
    vfs_mkdir(mp);
    if (vfs_mount(dev, mp, type) != 0)
        return -1;
    if (vfs_vol_label(mp, real, sizeof(real)) == 0 && real[0]) {
        sanitize_label(label, sizeof(label), real);
        kstrcpy(mp2, "/media/");
        kstrncpy(mp2 + 7, label, sizeof(mp2) - 8);
        mp2[sizeof(mp2) - 1] = '\0';
        if (kstrcmp(mp, mp2) != 0) {
            vfs_umount(mp);
            vfs_mkdir(mp2);
            if (vfs_mount(dev, mp2, type) != 0) {
                vfs_mkdir(mp);
                if (vfs_mount(dev, mp, type) != 0)
                    return -1;
            }
        }
    }
    {
        int i;
        for (i = 0; i < VFS_MAX_MOUNTS; i++) {
            const vfs_mount_t *m = vfs_get_mount(i);
            if (m && m->dev && kstrcmp(m->dev->name, dev) == 0)
                return 0;
        }
    }
    return -1;
}

static int fd_auto(int d)
{
    blk_dev_t *dev = floppy_blk(d);
    char fs[12];
    int state, rc;

    if (fd_mount(d)) {
        state = DISK_MEDIA_IDLE;
        auto_note(d, state);
        return DISK_MEDIA_MOUNTED;
    }
    {
        static uint8_t probe[512];
        rc = floppy_read(d, 0, probe);
        if (rc == FD_OK)
            rc = floppy_read(d, 2, probe);
    }
    if (rc == FD_ENOMEDIA)
        return DISK_MEDIA_EMPTY;
    if (rc == FD_EBLANK)
        state = DISK_MEDIA_BLANK;
    else if (rc != FD_OK)
        state = DISK_MEDIA_ERROR;
    else if (vfs_probe(dev->name, fs, sizeof(fs)) != 0)
        state = DISK_MEDIA_BLANK;
    else if (mount_media(dev->name, fs) != 0)
        state = DISK_MEDIA_ERROR;
    else
        state = DISK_MEDIA_MOUNTED;
    /* Once mounted, a later unmount by the user is respected. */
    auto_note(d, state == DISK_MEDIA_MOUNTED ? DISK_MEDIA_IDLE : state);
    return state;
}

static int disk_poll(int d, disk_poll_t *out, uint32_t flags)
{
    const vfs_mount_t *m;
    int in;

    if (!out || d < 0 || d > 1)
        return -1;
    kmemset(out, 0, sizeof(*out));
    kstrcpy(out->dev, d ? "fd1" : "fd0");
    if (!floppy_drive_present(d)) {
        out->state = DISK_MEDIA_NODRIVE;
        return 0;
    }
    if (floppy_busy()) {
        out->state = DISK_MEDIA_BUSY;
        return 0;
    }
    in = (flags & DISK_POLL_RETRY) ? floppy_refresh(d) : floppy_poll(d);
    out->generation = floppy_generation(d);
    m = fd_mount(d);
    if (m && (!in || (g_auto[d].state && g_auto[d].gen != out->generation))) {
        fd_forget(d);
        m = NULL;
    }
    if (!in) {
        out->state = DISK_MEDIA_EMPTY;
        return 0;
    }
    out->write_protected = (uint8_t)floppy_write_protected(d);
    if (m) {
        auto_note(d, DISK_MEDIA_IDLE);
        out->state = DISK_MEDIA_MOUNTED;
    } else if (flags & DISK_POLL_RETRY) {
        out->state = (uint8_t)fd_auto(d);
    } else if (g_auto[d].gen == out->generation && g_auto[d].state) {
        out->state = g_auto[d].state;
    } else if (!g_auto_on) {
        out->state = DISK_MEDIA_IDLE;
    } else if (flags & DISK_POLL_QUERY) {
        out->state = DISK_MEDIA_PENDING;
    } else {
        out->state = (uint8_t)fd_auto(d);
    }
    out->generation = floppy_generation(d);
    m = fd_mount(d);
    if (m) {
        disk_copy_name(out->path, sizeof(out->path), m->path);
        if (vfs_vol_label(m->path, out->label, sizeof(out->label)) != 0 || !out->label[0])
            disk_copy_name(out->label, sizeof(out->label), out->dev);
    }
    return 0;
}

static int disk_automount_ex(int mount_floppy)
{
    int i, mounted = 0;
    disk_info_t disks[16];
    int nd = disk_list(disks, 16);

    vfs_mkdir("/media");
    for (i = 0; i < nd; i++) {
        int j, already = 0;
        if (!disks[i].present)
            continue;
        if (kstrcmp(disks[i].name, "root") == 0 ||
            kstrcmp(disks[i].name, "hdroot") == 0 ||
            kstrcmp(disks[i].name, "sd0") == 0 ||
            kstrcmp(disks[i].name, "boot") == 0)
            continue;
        if (fd_by_name(disks[i].name) >= 0) {
            int d = fd_by_name(disks[i].name);
            if (!mount_floppy || !g_auto_on)
                continue;
            /* Leave a disk alone once it was handled for this insertion. */
            if (g_auto[d].gen == floppy_generation(d) && g_auto[d].state)
                continue;
            if (fd_auto(d) == DISK_MEDIA_MOUNTED)
                mounted++;
            continue;
        }
        for (j = 0; j < VFS_MAX_MOUNTS; j++) {
            const vfs_mount_t *m = vfs_get_mount(j);
            if (m && m->dev && kstrcmp(m->dev->name, disks[i].name) == 0) {
                already = 1;
                break;
            }
        }
        if (already)
            continue;
        if (mount_media(disks[i].name, "auto") == 0)
            mounted++;
    }
    return mounted;
}

int disk_automount_all(void)
{
    return disk_automount_ex(1);
}

int disk_automount_fixed(void)
{
    /* Boot mounts SCSI volumes only. The desktop mounts floppies later. */
    return disk_automount_ex(0);
}

static int fd_eject(int d, int force)
{
    const vfs_mount_t *m = fd_mount(d);

    if (m) {
        char mp[VFS_MAX_PATH];
        kstrcpy(mp, m->path);
        if (path_is_system(mp))
            return DISK_E_FAIL;
        if (vfs_mount_busy(mp))
            return DISK_E_BUSY;
        if (!force && vfs_sync_mount(mp) != 0)
            return DISK_E_FLUSH;
        fd_forget(d);
    } else if (!force && floppy_sync() != 0) {
        return DISK_E_FLUSH;
    }
    return floppy_eject(d, force) == FD_OK ? 0 : DISK_E_FAIL;
}

static int vol_eject(const char *path, int force)
{
    const vfs_mount_t *m = NULL;
    int i;
    char mp[VFS_MAX_PATH];
    blk_dev_t *dev;

    if (!path)
        return -1;
    if (fd_by_name(path) >= 0)
        return fd_eject(fd_by_name(path), force);
    /* An attached image can also be ejected by device name. */
    if (path[0] != '/' && (dev = blk_find(path)) != NULL && dev->image) {
        m = dev_mount(dev);
        if (!m)
            return blk_unregister(dev->name) == 0 ? 0 : -1;
        path = m->path;
    }
    vfs_resolve_path(path, mp, sizeof(mp));
    if (path_is_system(mp))
        return -1;
    if (vfs_mount_busy(mp))
        return -2;
    for (i = 0; i < VFS_MAX_MOUNTS; i++) {
        m = vfs_get_mount(i);
        if (m && kstrcmp(m->path, mp) == 0)
            break;
        m = NULL;
    }
    if (!m || !vol_is_user(m))
        return -1;
    dev = m ? m->dev : NULL;
    if (floppy_index(dev) >= 0)
        return fd_eject(floppy_index(dev), force);
    if (vfs_umount(mp) != 0)
        return -1;
    if (dev && dev->image)
        blk_unregister(dev->name);
    return 0;
}

static int img_attach(const disk_image_req_t *req)
{
    vfs_stat_t st;
    int fd;
    char name[12];
    uint32_t sectors;

    if (!req || !req->path[0])
        return -1;
    if (vfs_stat(req->path, &st) != 0 || st.size < 512)
        return -1;
    fd = vfs_open(req->path, O_RDWR);
    if (fd < 0)
        fd = vfs_open(req->path, O_RDONLY);
    if (fd < 0)
        return -1;
    sectors = st.size / 512U;
    if (req->name[0])
        disk_copy_name(name, sizeof(name), req->name);
    else {
        name[0] = 'i';
        name[1] = 'm';
        name[2] = (char)('0' + (g_img_seq % 10));
        name[3] = '\0';
        g_img_seq++;
    }
    if (blk_register_image(name, fd, sectors, 1) != 0) {
        vfs_close(fd);
        return -1;
    }
    disk_automount_all();
    return 0;
}

static int img_copy(const char *a, const char *b, int to_image)
{
    blk_dev_t *dev;
    int fd;
    uint8_t buf[512];
    uint32_t i, n, step;

    if (!a || !b)
        return -1;
    dev = blk_find(to_image ? b : a);
    if (!dev || (to_image && dev_is_protected(dev)))
        return -1;
    fd = vfs_open(to_image ? a : b, to_image ? O_RDONLY : (O_WRONLY | O_CREAT | O_TRUNC));
    if (fd < 0)
        return -1;
    n = dev->num_sectors;
    if (to_image && floppy_index(dev) >= 0) {
        vfs_stat_t st;
        int d = floppy_index(dev);
        if (vfs_stat(a, &st) != 0 || st.size < n * 512U || fd_mount(d) ||
            !floppy_refresh(d) || floppy_write_protected(d)) {
            vfs_close(fd);
            return -1;
        }
        floppy_format_mode(d, 1);
    }
    step = n / 100U;
    if (step < 1U)
        step = 1U;
    if (n)
        ui_busy_progress(0, 0, (int)n);
    for (i = 0; i < n; i++) {
        if (to_image) {
            if (vfs_read(fd, buf, 512) != 512 || blk_write(dev, i, 1, buf) != 0) {
                floppy_format_mode(floppy_index(dev), 0);
                vfs_close(fd);
                return -1;
            }
        } else {
            if (blk_read(dev, i, 1, buf) != 0 &&
                blk_read(dev, i, 1, buf) != 0) {
                vfs_close(fd);
                return -1;
            }
            if (vfs_write(fd, buf, 512) != 512) {
                vfs_close(fd);
                return -1;
            }
        }
        if ((i + 1U) % step == 0U || i + 1U == n)
            ui_busy_progress(0, (int)(i + 1U), (int)n);
    }
    vfs_close(fd);
    if (to_image && floppy_index(dev) >= 0) {
        int d = floppy_index(dev);
        int rc = floppy_sync();
        floppy_format_mode(d, 0);
        auto_note(d, 0);
        return rc == FD_OK ? 0 : -1;
    }
    return 0;
}

static int disk_format(const disk_format_req_t *r)
{
    int i, d, rc;

    if (!r || dev_is_protected(blk_find(r->dev)))
        return -1;
    d = fd_by_name(r->dev);
    for (i = 0; i < VFS_MAX_MOUNTS; i++) {
        const vfs_mount_t *m = vfs_get_mount(i);
        if (m && m->dev && kstrcmp(m->dev->name, r->dev) == 0) {
            if (kstrcmp(m->path, "/") == 0)
                return -1;
            if (vfs_mount_busy(m->path))
                return -1;
            if (d >= 0)
                fd_forget(d);
            else if (vfs_umount(m->path) != 0)
                return -1;
            break;
        }
    }
    if (d >= 0) {
        if (!floppy_refresh(d) || floppy_write_protected(d))
            return -1;
        floppy_format_mode(d, 1);
        rc = vfs_format(r->dev, r->fstype, r->label);
        if (rc == 0)
            rc = floppy_sync();
        floppy_format_mode(d, 0);
        if (rc != 0) {
            kprintf("disk: format %s as %s failed\n", r->dev, r->fstype);
            auto_note(d, DISK_MEDIA_IDLE);
            return -1;
        }
        rc = mount_media(r->dev, r->fstype);
        auto_note(d, rc == 0 ? DISK_MEDIA_IDLE : DISK_MEDIA_ERROR);
        return rc == 0 ? 0 : -1;
    }
    if (vfs_format(r->dev, r->fstype, r->label) != 0) {
        kprintf("disk: format %s as %s failed\n", r->dev, r->fstype);
        return -1;
    }
    if (mount_media(r->dev, r->fstype) != 0) {
        kprintf("disk: format %s as %s did not remount\n", r->dev, r->fstype);
        disk_automount_all();
        return -1;
    }
    return 0;
}

static int disk_rename(const disk_format_req_t *r)
{
    const vfs_mount_t *m;
    uint32_t i;

    if (!r || !r->label[0])
        return -1;
    for (i = 0; i < sizeof(r->label) && r->label[i]; i++) {
        if ((uint8_t)r->label[i] < 0x20 || (uint8_t)r->label[i] > 0x7E)
            return -1;
    }
    if (i == sizeof(r->label))
        return -1;
    m = dev_mount(blk_find(r->dev));
    if (!m || !vol_can_rename(m))
        return -1;
    /* The mount path stays put so open files and folders keep working. */
    return vfs_vol_set_label(m->path, r->label) == 0 ? 0 : -1;
}

static int disk_mount(const char *name)
{
    blk_dev_t *dev = name ? blk_find(name) : NULL;
    int d;

    if (!dev || dev_is_system(dev))
        return -1;
    d = floppy_index(dev);
    if (d >= 0) {
        if (!floppy_refresh(d))
            return -1;
        return fd_auto(d) == DISK_MEDIA_MOUNTED ? 0 : -1;
    }
    return mount_media(dev->name, "auto");
}

static int disk_fddiag(fd_diag_t *q, void *out)
{
    if (!q)
        return -1;
    if (q->op == FDDIAG_AUTO) {
        if (q->arg <= 1U)
            g_auto_on = (int)q->arg;
        q->result = (uint32_t)g_auto_on;
        q->rc = 0;
        return 0;
    }
    if (q->op == FDDIAG_WRITE && fd_mount(q->drive)) {
        q->rc = FD_EIO;
        q->result = 0xFFFFFFFFUL;   /* mounted */
        return 0;
    }
    return floppy_diag(q, out);
}

static int disk_ctl_run(uint32_t cmd, uint32_t a1, uint32_t a2, uint32_t a3)
{
    switch (cmd) {
    case DISKCTL_LIST:
        return disk_list_ex((disk_info_t *)(uintptr_t)a1, (int)a2, a3 ? 0 : 1);
    case DISKCTL_FSTYPES:
        return disk_fstypes((fs_type_info_t *)(uintptr_t)a1, (int)a2);
    case DISKCTL_PROBE:
        return vfs_probe((const char *)(uintptr_t)a1, (char *)(uintptr_t)a2, a3);
    case DISKCTL_FORMAT:
        return disk_format((const disk_format_req_t *)(uintptr_t)a1);
    case DISKCTL_VOLLIST:
        return vol_list((vol_info_t *)(uintptr_t)a1, (int)a2);
    case DISKCTL_EJECT:
        return vol_eject((const char *)(uintptr_t)a1, (a2 & DISK_EJECT_FORCE) ? 1 : 0);
    case DISKCTL_IMG_ATTACH:
        return img_attach((const disk_image_req_t *)(uintptr_t)a1);
    case DISKCTL_IMG_DETACH:
        return vol_eject((const char *)(uintptr_t)a1, 0);
    case DISKCTL_IMG_WRITE:
        return img_copy((const char *)(uintptr_t)a1, (const char *)(uintptr_t)a2, 1);
    case DISKCTL_IMG_READ:
        return img_copy((const char *)(uintptr_t)a1, (const char *)(uintptr_t)a2, 0);
    case DISKCTL_AUTOMOUNT:
        return disk_automount_all();
    case DISKCTL_RENAME:
        return disk_rename((const disk_format_req_t *)(uintptr_t)a1);
    case DISKCTL_MOUNT:
        return disk_mount((const char *)(uintptr_t)a1);
    case DISKCTL_FDDIAG:
        return disk_fddiag((fd_diag_t *)(uintptr_t)a1, (void *)(uintptr_t)a2);
    default:
        return -1;
    }
}

int disk_ctl(uint32_t cmd, uint32_t a1, uint32_t a2, uint32_t a3)
{
    int rc;

    if (cmd == DISKCTL_LIST || cmd == DISKCTL_FSTYPES || cmd == DISKCTL_VOLLIST)
        return disk_ctl_run(cmd, a1, a2, a3);
    /* Run each operation to completion so the automounter and other disk
     * operations never overlap, and an interrupted one leaves no state. */
    preempt_disable();
    if (cmd == DISKCTL_POLL)
        rc = disk_poll((int)a1, (disk_poll_t *)(uintptr_t)a2, a3);
    else
        rc = disk_ctl_run(cmd, a1, a2, a3);
    preempt_enable();
    return rc;
}
