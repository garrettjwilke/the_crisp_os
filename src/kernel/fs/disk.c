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

static int g_img_seq;

static int disk_copy_name(char *dst, uint32_t cap, const char *src)
{
    if (!dst || cap == 0)
        return -1;
    kstrncpy(dst, src ? src : "", cap - 1);
    dst[cap - 1] = '\0';
    return 0;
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
        n++;
    }
    if (floppy_drive_present(1) && n < max) {
        kmemset(&out[n], 0, sizeof(out[n]));
        disk_copy_name(out[n].name, sizeof(out[n].name), "fd1");
        disk_copy_name(out[n].vendor, sizeof(out[n].vendor), "Sony floppy");
        out[n].sectors = floppy_blk(1) ? floppy_blk(1)->num_sectors : 1600;
        out[n].removable = 1;
        out[n].present = (uint8_t)(refresh ? floppy_refresh(1) : floppy_present(1));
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
        if (!mount_floppy && disks[i].name[0] == 'f' && disks[i].name[1] == 'd')
            continue;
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
    /* Boot mounts SCSI volumes only. The desktop mounts fd0 after the
     * slot stays occupied, so an empty drive cannot stall startup. */
    return disk_automount_ex(0);
}

static int vol_eject(const char *path)
{
    const vfs_mount_t *m = NULL;
    int i;
    char mp[VFS_MAX_PATH];
    blk_dev_t *dev;

    if (!path)
        return -1;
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
    if (vfs_umount(mp) != 0)
        return -1;
    if (dev && dev->name[0] == 'f' && dev->name[1] == 'd' && !dev->image)
        floppy_eject(dev->name[2] == '1');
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
    uint32_t i, n;

    if (!a || !b)
        return -1;
    dev = blk_find(to_image ? b : a);
    if (!dev)
        return -1;
    fd = vfs_open(to_image ? a : b, to_image ? O_RDONLY : (O_WRONLY | O_CREAT | O_TRUNC));
    if (fd < 0)
        return -1;
    n = dev->num_sectors;
    for (i = 0; i < n; i++) {
        if (to_image) {
            if (vfs_read(fd, buf, 512) != 512) {
                vfs_close(fd);
                return -1;
            }
            if (blk_write(dev, i, 1, buf) != 0) {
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
    }
    vfs_close(fd);
    return 0;
}

int disk_ctl(uint32_t cmd, uint32_t a1, uint32_t a2, uint32_t a3)
{
    switch (cmd) {
    case DISKCTL_LIST:
        return disk_list_ex((disk_info_t *)(uintptr_t)a1, (int)a2, a3 ? 0 : 1);
    case DISKCTL_FSTYPES:
        return disk_fstypes((fs_type_info_t *)(uintptr_t)a1, (int)a2);
    case DISKCTL_PROBE:
        return vfs_probe((const char *)(uintptr_t)a1, (char *)(uintptr_t)a2, a3);
    case DISKCTL_FORMAT: {
        const disk_format_req_t *r = (const disk_format_req_t *)(uintptr_t)a1;
        int i;
        if (!r)
            return -1;
        for (i = 0; i < VFS_MAX_MOUNTS; i++) {
            const vfs_mount_t *m = vfs_get_mount(i);
            if (m && m->dev && kstrcmp(m->dev->name, r->dev) == 0) {
                if (kstrcmp(m->path, "/") == 0)
                    return -1;
                if (vfs_mount_busy(m->path) || vfs_umount(m->path) != 0)
                    return -1;
                break;
            }
        }
        if (r->dev[0] == 'f' && r->dev[1] == 'd') {
            int tries;
            int drive = (r->dev[2] == '1') ? 1 : 0;
            for (tries = 0; tries < 10 && !floppy_refresh(drive); tries++) {
                uint32_t start = via_get_ticks();
                while ((via_get_ticks() - start) < 12U)
                    ;
            }
        }
        if (vfs_format(r->dev, r->fstype, r->label) != 0) {
            uint32_t start = via_get_ticks();
            while ((via_get_ticks() - start) < 20U)
                ;
            if (vfs_format(r->dev, r->fstype, r->label) != 0) {
                kprintf("disk: format %s as %s failed\n", r->dev, r->fstype);
                return -1;
            }
        }
        if (floppy_sync() != 0) {
            kprintf("disk: format sync %s failed\n", r->dev);
            return -1;
        }
        if (mount_media(r->dev, r->fstype) != 0) {
            kprintf("disk: format %s as %s did not remount\n",
                    r->dev, r->fstype);
            disk_automount_all();
            return -1;
        }
        return 0;
    }
    case DISKCTL_VOLLIST:
        return vol_list((vol_info_t *)(uintptr_t)a1, (int)a2);
    case DISKCTL_EJECT:
        return vol_eject((const char *)(uintptr_t)a1);
    case DISKCTL_IMG_ATTACH:
        return img_attach((const disk_image_req_t *)(uintptr_t)a1);
    case DISKCTL_IMG_DETACH:
        return vol_eject((const char *)(uintptr_t)a1);
    case DISKCTL_IMG_WRITE:
        return img_copy((const char *)(uintptr_t)a1, (const char *)(uintptr_t)a2, 1);
    case DISKCTL_IMG_READ:
        return img_copy((const char *)(uintptr_t)a1, (const char *)(uintptr_t)a2, 0);
    case DISKCTL_AUTOMOUNT:
        return disk_automount_all();
    default:
        return -1;
    }
}
