/*
 * the crisp OS — disk / volume / image / floppy-swap userland API
 */
#include <stdio.h>
#include <string.h>
#include <crisp_gui.h>
#include <crisp_disk.h>

extern int32_t sys_call4(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);
extern int32_t sys_call3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);
extern int32_t sys_call1(uint32_t num, uint32_t a1);

static int diskctl(uint32_t cmd, uint32_t a1, uint32_t a2, uint32_t a3)
{
    return (int)sys_call4(SYS_DISKCTL, cmd, a1, a2, a3);
}

int disk_list(disk_info_t *out, int max)
{
    return diskctl(DISKCTL_LIST, (uint32_t)(uintptr_t)out, (uint32_t)max, 0);
}

int disk_list_cached(disk_info_t *out, int max)
{
    return diskctl(DISKCTL_LIST, (uint32_t)(uintptr_t)out, (uint32_t)max, 1);
}

int disk_fstypes(fs_type_info_t *out, int max)
{
    return diskctl(DISKCTL_FSTYPES, (uint32_t)(uintptr_t)out, (uint32_t)max, 0);
}

int disk_probe(const char *dev, char *fs_out, uint32_t cap)
{
    return diskctl(DISKCTL_PROBE, (uint32_t)(uintptr_t)dev,
                   (uint32_t)(uintptr_t)fs_out, cap);
}

int disk_format(const char *dev, const char *fstype, const char *label)
{
    disk_format_req_t req;
    memset(&req, 0, sizeof(req));
    if (dev)
        strncpy(req.dev, dev, sizeof(req.dev) - 1);
    if (fstype)
        strncpy(req.fstype, fstype, sizeof(req.fstype) - 1);
    if (label)
        strncpy(req.label, label, sizeof(req.label) - 1);
    return diskctl(DISKCTL_FORMAT, (uint32_t)(uintptr_t)&req, 0, 0) < 0 ? -1 : 0;
}

int disk_rename(const char *dev, const char *label)
{
    disk_format_req_t req;
    memset(&req, 0, sizeof(req));
    if (!dev || !label || strlen(label) >= sizeof(req.label))
        return -1;
    strncpy(req.dev, dev, sizeof(req.dev) - 1);
    strcpy(req.label, label);
    return diskctl(DISKCTL_RENAME, (uint32_t)(uintptr_t)&req, 0, 0) < 0 ? -1 : 0;
}

int disk_mount(const char *dev)
{
    return diskctl(DISKCTL_MOUNT, (uint32_t)(uintptr_t)dev, 0, 0) < 0 ? -1 : 0;
}

int vol_list(vol_info_t *out, int max)
{
    return diskctl(DISKCTL_VOLLIST, (uint32_t)(uintptr_t)out, (uint32_t)max, 0);
}

int vol_eject(const char *mountpoint)
{
    return diskctl(DISKCTL_EJECT, (uint32_t)(uintptr_t)mountpoint, 0, 0);
}

int disk_eject(const char *target, int force)
{
    return diskctl(DISKCTL_EJECT, (uint32_t)(uintptr_t)target,
                   force ? DISK_EJECT_FORCE : 0, 0);
}

const char *disk_eject_error(int rc)
{
    if (rc == DISK_E_BUSY)
        return "The disk is in use.";
    if (rc == DISK_E_FLUSH)
        return "Changes could not be written to the disk.";
    return "Could not eject that disk.";
}

int disk_eject_ui(const char *target)
{
    int rc;

    ui_busy_begin("Ejecting disk...", UI_BUSY_CRITICAL);
    rc = disk_eject(target, 0);
    ui_busy_end();
    if (rc == DISK_E_FLUSH) {
        if (!ui_confirm_ex("Eject", "Changes could not be written to the disk. Eject anyway?",
                           "Eject", "Cancel"))
            return rc;
        ui_busy_begin("Ejecting disk...", UI_BUSY_CRITICAL);
        rc = disk_eject(target, 1);
        ui_busy_end();
    }
    if (rc != 0)
        ui_alert("Eject", disk_eject_error(rc));
    return rc;
}

int disk_poll(int drive, disk_poll_t *out, uint32_t flags)
{
    return diskctl(DISKCTL_POLL, (uint32_t)drive, (uint32_t)(uintptr_t)out, flags);
}

int disk_fddiag(fd_diag_t *req, void *out)
{
    return diskctl(DISKCTL_FDDIAG, (uint32_t)(uintptr_t)req, (uint32_t)(uintptr_t)out, 0);
}

int disk_automount(void)
{
    return diskctl(DISKCTL_AUTOMOUNT, 0, 0, 0);
}

int disk_image_attach(const char *path, const char *name)
{
    disk_image_req_t req;
    memset(&req, 0, sizeof(req));
    if (path)
        strncpy(req.path, path, sizeof(req.path) - 1);
    if (name)
        strncpy(req.name, name, sizeof(req.name) - 1);
    return diskctl(DISKCTL_IMG_ATTACH, (uint32_t)(uintptr_t)&req, 0, 0);
}

int disk_image_detach(const char *mountpoint)
{
    return diskctl(DISKCTL_IMG_DETACH, (uint32_t)(uintptr_t)mountpoint, 0, 0);
}

int disk_image_write(const char *image_path, const char *dev)
{
    return diskctl(DISKCTL_IMG_WRITE, (uint32_t)(uintptr_t)image_path,
                   (uint32_t)(uintptr_t)dev, 0);
}

int disk_image_read(const char *dev, const char *image_path)
{
    return diskctl(DISKCTL_IMG_READ, (uint32_t)(uintptr_t)dev,
                   (uint32_t)(uintptr_t)image_path, 0);
}

int crisp_boot_from_floppy(void)
{
    sys_hwinfo_t hw;
    memset(&hw, 0, sizeof(hw));
    if (sys_call1(SYS_HWINFO, (uint32_t)(uintptr_t)&hw) != 0)
        return 0;
    return hw.boot_from_floppy ? 1 : 0;
}

int crisp_boot_from_ramdisk(void)
{
    sys_hwinfo_t hw;
    memset(&hw, 0, sizeof(hw));
    if (sys_call1(SYS_HWINFO, (uint32_t)(uintptr_t)&hw) != 0)
        return 0;
    return hw.boot_from_ramdisk ? 1 : 0;
}

int floppy_swap_wait(const char *disk_name)
{
    char msg[96];
    vol_info_t vols[16];
    int n, i, tries;

    snprintf(msg, sizeof(msg), "Insert the disk named %s.",
             disk_name && disk_name[0] ? disk_name : "the next disk");
    if (ui_alert("Floppy", msg) != 0)
        return -1;
    for (tries = 0; tries < 300; tries++) {
        disk_automount();
        n = vol_list(vols, 16);
        for (i = 0; i < n; i++) {
            if (!disk_name || !disk_name[0] ||
                strcmp(vols[i].label, disk_name) == 0 ||
                strcmp(vols[i].dev, "fd0") == 0)
                return 0;
        }
    }
    ui_alert("Floppy", "The requested disk was not inserted.");
    return -1;
}
