/*
 * /bin/desktop — the crisp desktop shell
 *
 * Owns the GUI session, paints the wallpaper, hosts the dock and
 * Cmd-Space launcher, and returns to the text console on quit.
 */
#include "desktop.h"
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_xdg.h>
#include <crisp_net.h>
#include <crisp_netcfg.h>
#include <gen_icons.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include "syscall.h"
#include <crisp_disk.h>
#include <crisp_config.h>
#include <crisp_saver.h>

extern int32_t sys_call1(uint32_t num, uint32_t a1);
extern int32_t sys_call2(uint32_t num, uint32_t a1, uint32_t a2);

int g_desk;
int g_dock;
int g_launch;
int g_apps_win;
int g_quit;
crisp_desk_prefs_t g_prefs;
ui_metrics_t g_m;
gfx_info_t g_fb;

static uint32_t g_prefs_mtime;
static int g_net_pid = -1;
static int g_net_done;
static uint32_t g_dsel_mask;
static int g_drag_sel;
static int g_drag_moved;
static int16_t g_drag_x0;
static int16_t g_drag_y0;
static uint32_t g_drag_base_mask;
static int g_panel_hotkey_reg;
static int g_ctx_icon = -1;
static int16_t g_ptr_x;
static int16_t g_ptr_y;

#define DESK_DISK_MAX DISK_MAX_FLOPPIES
enum { DI_HOME = 0, DI_TRASH = 1, DI_DISK_BASE = 2, DI_COUNT = DI_DISK_BASE + DESK_DISK_MAX };

typedef struct {
    int  shown;
    int  mounted;
    int  drv;        /* 0..fdN, -1 for an image, -2 for none */
    int  boot;       /* physical floppy holding the boot RAM disk */
    char mp[64];
    char label[32];
} desk_disk_t;

static desk_disk_t g_disks[DESK_DISK_MAX];
static int g_boot_floppy;

static int desk_is_disk_icon(int i)
{
    return i >= DI_DISK_BASE && i < DI_COUNT;
}

static int16_t g_icon_x[DI_COUNT];
static int16_t g_icon_y[DI_COUNT];
static uint8_t g_icon_placed[DI_COUNT];
static int g_icon_drag;
static int g_icon_drag_id = -1;
static int16_t g_icon_dx;
static int16_t g_icon_dy;
enum { DESK_FILE_MAX = 8 };

static char g_desk_files[DESK_FILE_MAX][64];
static int g_desk_file_n;
static int g_desk_file_sel = -1;

static void desk_reload_files(void)
{
    char home[512], dir[512];
    DIR *d;
    struct dirent *ent;

    g_desk_file_n = 0;
    crisp_xdg_home(home, sizeof(home));
    snprintf(dir, sizeof(dir), "%s/Desktop", home);
    mkdir(dir, 0755);
    d = opendir(dir);
    if (!d)
        return;
    while ((ent = readdir(d)) != NULL && g_desk_file_n < DESK_FILE_MAX) {
        if (ent->d_name[0] == '.')
            continue;
        strncpy(g_desk_files[g_desk_file_n], ent->d_name, 63);
        g_desk_files[g_desk_file_n][63] = '\0';
        g_desk_file_n++;
    }
    closedir(d);
}

static void desk_file_geom(int i, const gfx_rect_t *c, gfx_rect_t *icon, int *cx, int *ly)
{
    int col = i / 4;
    int row = i % 4;
    icon->x = (int16_t)(16 + col * 72);
    icon->y = (int16_t)(16 + row * 56);
    icon->w = 32;
    icon->h = 32;
    *cx = icon->x + 16;
    *ly = icon->y + 34;
    (void)c;
}

static int desk_hit_file(int x, int y)
{
    gfx_rect_t c, icon;
    int i, cx, ly;

    if (ui_win_content(g_desk, &c) != 0)
        return -1;
    for (i = 0; i < g_desk_file_n; i++) {
        desk_file_geom(i, &c, &icon, &cx, &ly);
        if (x >= icon.x && x < icon.x + icon.w && y >= icon.y && y < icon.y + icon.h)
            return i;
        if (x >= cx - 32 && x < cx + 32 && y >= ly && y < ly + 12)
            return i;
    }
    return -1;
}

enum {
    DESK_CMD_OPEN = 1,
    DESK_CMD_EJECT
};

static ui_menu_item_t g_desk_ctx[] = {
    { DESK_CMD_OPEN, 0, "Open", 0, 0, 0, 0 },
    { DESK_CMD_EJECT, 0, "Eject", 0, 0, 0, 0 }
};

static int desk_icon_visible(int i)
{
    if (desk_is_disk_icon(i))
        return g_disks[i - DI_DISK_BASE].shown;
    return 1;
}

static const char *desk_icon_name(int i)
{
    if (i == DI_HOME)
        return "Home";
    if (i == DI_TRASH)
        return "Trash";
    if (desk_is_disk_icon(i)) {
        const desk_disk_t *d = &g_disks[i - DI_DISK_BASE];
        if (d->label[0])
            return d->label;
    }
    return "Disk";
}

static void desk_icon_defaults(const gfx_rect_t *c)
{
    int dock = dock_height() + 10;
    int iy, s;

    if (!g_icon_placed[DI_HOME]) {
        g_icon_x[DI_HOME] = (int16_t)(c->w - 48);
        g_icon_y[DI_HOME] = 16;
    }
    for (s = 0; s < DESK_DISK_MAX; s++) {
        int id = DI_DISK_BASE + s;
        int col = s / 2;
        int row = s % 2;
        if (g_icon_placed[id])
            continue;
        g_icon_x[id] = (int16_t)(c->w - 48 - col * 72);
        g_icon_y[id] = (int16_t)(16 + (row + 1) * 56);
    }
    if (!g_icon_placed[DI_TRASH]) {
        iy = c->h - dock - 50;
        if (iy < 128)
            iy = 128;
        g_icon_x[DI_TRASH] = (int16_t)(c->w - 48);
        g_icon_y[DI_TRASH] = (int16_t)iy;
    }
}

static void desk_icons_path(char *out, size_t cap)
{
    if (crisp_config_app_path("desktop", "icons", out, cap) != 0)
        out[0] = '\0';
}

static void desk_icons_load(void)
{
    char path[256];
    FILE *fp;
    char line[64];

    desk_icons_path(path, sizeof(path));
    if (!path[0])
        return;
    fp = fopen(path, "r");
    if (!fp)
        return;
    while (fgets(line, (int)sizeof(line), fp)) {
        char name[16];
        int x, y;
        int id = -1;
        if (sscanf(line, "%15s %d %d", name, &x, &y) != 3)
            continue;
        if (!strcmp(name, "home"))
            id = DI_HOME;
        else if (!strcmp(name, "disk"))
            id = DI_DISK_BASE;
        else if (!strcmp(name, "trash"))
            id = DI_TRASH;
        else if (!strncmp(name, "disk", 4) && name[4] >= '1' && name[4] <= '9' && !name[5]) {
            int slot = name[4] - '0';
            if (slot < DESK_DISK_MAX)
                id = DI_DISK_BASE + slot;
        }
        if (id < 0)
            continue;
        g_icon_x[id] = (int16_t)x;
        g_icon_y[id] = (int16_t)y;
        g_icon_placed[id] = 1;
    }
    fclose(fp);
}

static void desk_icons_save(void)
{
    char path[256];
    FILE *fp;

    desk_icons_path(path, sizeof(path));
    if (!path[0])
        return;
    fp = fopen(path, "w");
    if (!fp)
        return;
    fprintf(fp, "home %d %d\n", g_icon_x[DI_HOME], g_icon_y[DI_HOME]);
    fprintf(fp, "disk %d %d\n", g_icon_x[DI_DISK_BASE], g_icon_y[DI_DISK_BASE]);
    {
        int s;
        for (s = 1; s < DESK_DISK_MAX; s++)
            fprintf(fp, "disk%d %d %d\n", s,
                    g_icon_x[DI_DISK_BASE + s], g_icon_y[DI_DISK_BASE + s]);
    }
    fprintf(fp, "trash %d %d\n", g_icon_x[DI_TRASH], g_icon_y[DI_TRASH]);
    fclose(fp);
    g_icon_placed[DI_HOME] = 1;
    {
        int s;
        for (s = 0; s < DESK_DISK_MAX; s++)
            g_icon_placed[DI_DISK_BASE + s] = 1;
    }
    g_icon_placed[DI_TRASH] = 1;
}

static const gfx_icon_set_t *desk_icon_set(int i)
{
    if (i == DI_HOME)
        return ui_app_icon("folder");
    if (i == DI_TRASH)
        return ui_app_icon("trash");
    return ui_app_icon("disk");
}

static void desk_icon_geom(int i, const gfx_rect_t *c, gfx_rect_t *icon,
                           int *cx, int *ly)
{
    desk_icon_defaults(c);
    icon->x = g_icon_x[i];
    icon->y = g_icon_y[i];
    icon->w = 32;
    icon->h = 32;
    *cx = icon->x + 16;
    *ly = icon->y + 34;
}

static int desk_icon_hit(int i, const gfx_rect_t *c, int x, int y)
{
    gfx_rect_t icon;
    int cx, ly, lw;
    const char *name = desk_icon_name(i);

    desk_icon_geom(i, c, &icon, &cx, &ly);
    if (x >= icon.x && x < icon.x + icon.w && y >= icon.y && y < icon.y + icon.h)
        return 1;
    lw = gfx_measure_text(name);
    if (x >= cx - lw / 2 - 4 && x < cx + lw / 2 + 4 &&
        y >= ly && y < ly + gfx_font_height() + 2)
        return 1;
    return 0;
}

static int desk_hit_icon(int x, int y)
{
    gfx_rect_t c;
    int i;

    if (ui_win_content(g_desk, &c) != 0)
        return -1;
    for (i = 0; i < DI_COUNT; i++) {
        if (desk_icon_visible(i) && desk_icon_hit(i, &c, x, y))
            return i;
    }
    return -1;
}

static void desk_invalidate_icon(int i)
{
    gfx_rect_t c, icon, r;
    int cx, ly;

    if (i < 0 || g_desk <= 0 || !desk_icon_visible(i))
        return;
    if (ui_win_content(g_desk, &c) != 0)
        return;
    desk_icon_geom(i, &c, &icon, &cx, &ly);
    r.x = (int16_t)(icon.x - 8);
    r.y = icon.y;
    r.w = 48;
    r.h = (int16_t)(34 + gfx_font_height() + 4);
    ui_win_invalidate(g_desk, &r);
}

static void desk_icon_bounds(int i, const gfx_rect_t *c, gfx_rect_t *out)
{
    gfx_rect_t icon;
    int cx, ly, lw, lx0, lx1, x0, x1, y1;
    const char *name = desk_icon_name(i);

    desk_icon_geom(i, c, &icon, &cx, &ly);
    lw = gfx_measure_text(name);
    lx0 = cx - lw / 2 - 4;
    lx1 = cx + lw / 2 + 4;
    x0 = icon.x < lx0 ? icon.x : lx0;
    x1 = (icon.x + icon.w) > lx1 ? (icon.x + icon.w) : lx1;
    y1 = ly + gfx_font_height() + 2;
    out->x = (int16_t)x0;
    out->y = icon.y;
    out->w = (int16_t)(x1 - x0);
    out->h = (int16_t)(y1 - icon.y);
}

static void desk_set_mask(uint32_t mask)
{
    uint32_t diff = g_dsel_mask ^ mask;
    int i;

    if (!diff)
        return;
    g_dsel_mask = mask;
    for (i = 0; i < DI_COUNT; i++) {
        if (diff & (1u << i))
            desk_invalidate_icon(i);
    }
}

static void desk_marquee_rect(const gfx_rect_t *c, int x0, int y0, int x1, int y1,
                              gfx_rect_t *out)
{
    int max_y = dock_is_hidden() ? c->h : (c->h - dock_height());
    int rx0, ry0, rx1, ry1;

    if (max_y < 1)
        max_y = c->h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x0 >= c->w) x0 = c->w - 1;
    if (y0 >= max_y) y0 = max_y - 1;
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x1 >= c->w) x1 = c->w - 1;
    if (y1 >= max_y) y1 = max_y - 1;
    rx0 = x0 < x1 ? x0 : x1;
    rx1 = x0 > x1 ? x0 : x1;
    ry0 = y0 < y1 ? y0 : y1;
    ry1 = y0 > y1 ? y0 : y1;
    out->x = (int16_t)rx0;
    out->y = (int16_t)ry0;
    out->w = (int16_t)(rx1 - rx0 + 1);
    out->h = (int16_t)(ry1 - ry0 + 1);
}

static void desk_handle_drop(int x, int y);
static void desk_open_files(const char *arg);
static void desk_open_icon(int i);

static void desk_open_files(const char *arg)
{
    ui_app_launch_arg("/bin/crisp-files", arg);
    crisp_launch_uses_bump("files");
}

static crisp_saver_host_t g_saver;

static void desk_refresh_ctx(void);
static void desk_pending_check(void);

#define DESK_FLOPPY_MS 2000

static uint32_t g_asked_gen[DISK_MAX_FLOPPIES];
static int g_asked[DISK_MAX_FLOPPIES];

static void desk_fd_name(int d, char *out)
{
    out[0] = 'f';
    out[1] = 'd';
    if (d < 10) {
        out[2] = (char)('0' + d);
        out[3] = '\0';
    } else {
        out[2] = (char)('0' + (d / 10));
        out[3] = (char)('0' + (d % 10));
        out[4] = '\0';
    }
}

static int desk_disk_update(int slot, int shown, int mounted, int drv, int boot,
                            const char *label, const char *mp)
{
    desk_disk_t *d;
    desk_disk_t old;

    if (slot < 0 || slot >= DESK_DISK_MAX)
        return 0;
    d = &g_disks[slot];
    old = *d;
    if (!shown) {
        memset(d, 0, sizeof(*d));
        d->drv = -2;
    } else {
        memset(d, 0, sizeof(*d));
        d->shown = 1;
        d->mounted = mounted ? 1 : 0;
        d->drv = drv;
        d->boot = boot ? 1 : 0;
        if (label) {
            strncpy(d->label, label, sizeof(d->label) - 1);
        }
        if (mp) {
            strncpy(d->mp, mp, sizeof(d->mp) - 1);
        }
    }
    if (!shown && old.shown)
        g_dsel_mask &= ~(1u << (DI_DISK_BASE + slot));
    if (old.shown != d->shown || old.mounted != d->mounted ||
        old.drv != d->drv || old.boot != d->boot ||
        strcmp(old.label, d->label) != 0 || strcmp(old.mp, d->mp) != 0)
        return 1;
    return 0;
}

static int desk_floppy_eject_slot(int slot)
{
    char target[64];
    int was_boot = 0;
    int rc;

    if (slot < 0 || slot >= DESK_DISK_MAX || !g_disks[slot].shown)
        return -1;
    if (g_disks[slot].drv >= 0)
        desk_fd_name(g_disks[slot].drv, target);
    else if (g_disks[slot].mp[0])
        strncpy(target, g_disks[slot].mp, sizeof(target) - 1);
    else
        return -1;
    target[sizeof(target) - 1] = '\0';
    was_boot = g_disks[slot].boot;
    rc = disk_eject_ui(target);
    if (rc == 0) {
        desk_disk_update(slot, 0, 0, -2, 0, "", "");
        if (was_boot)
            g_boot_floppy = 0;
        crisp_app_catalog_invalidate();
        desk_refresh_ctx();
        if (g_desk > 0)
            ui_win_invalidate(g_desk, 0);
    }
    return rc;
}

static void desk_floppy_eject_icon(int icon)
{
    if (desk_is_disk_icon(icon))
        desk_floppy_eject_slot(icon - DI_DISK_BASE);
}

static int booted_from_floppy(void)
{
    return crisp_boot_from_floppy();
}

static int desk_cpu_is_68020(void)
{
    sys_hwinfo_t hw;

    memset(&hw, 0, sizeof(hw));
    if (sys_call1(SYS_HWINFO, (uint32_t)(uintptr_t)&hw) != 0)
        return 0;
    return hw.is_68020 ? 1 : 0;
}

static void desk_open_disk_utility(const char *dev)
{
    struct stat st;
    const char *path = "/bin/crisp-disk";

    if (stat(path, &st) != 0) {
        path = "/apps/bin/crisp-disk";
        /* SE/Classic are 68000. The 68020 build uses opcodes that halt a 68000. */
        if (desk_cpu_is_68020() && stat("/apps/bin020/crisp-disk", &st) == 0)
            path = "/apps/bin020/crisp-disk";
    }
    ui_app_launch_arg(path, dev);
}

static void desk_floppy_mount(int d, disk_poll_t *p, uint32_t flags)
{
    ui_busy_begin("Reading disk...", UI_BUSY_CRITICAL);
    disk_poll(d, p, flags);
    ui_busy_end();
}

static void desk_floppy_ask(int d, const disk_poll_t *p, int slot)
{
    int eject = 0;

    g_asked[d] = 1;
    g_asked_gen[d] = p->generation;
    if (p->state == DISK_MEDIA_BLANK && !p->write_protected) {
        int r = ui_confirm3("Disk", "Format disk? This disk is blank or has an unknown format.",
                            "Format", "Eject", "Cancel");
        if (r == UI_SAVE_YES)
            desk_open_disk_utility(p->dev);
        eject = r == UI_SAVE_DISCARD;
    } else {
        eject = ui_confirm_ex("Disk",
                              p->state == DISK_MEDIA_BLANK
                                  ? "This locked disk has an unknown format."
                                  : "This disk could not be read.",
                              "Eject", "Cancel");
    }
    if (eject)
        desk_floppy_eject_slot(slot);
}

static int desk_floppy_poll(void)
{
    int changed = 0;
    int d, s, ask_drv = -1, ask_slot = -1;
    int retry = 0;
    disk_poll_t p, ask;

    /* Wait for the screen saver to end before mounting or prompting. */
    if (crisp_saver_host_active(&g_saver)) {
        ui_timer_set(g_desk, DESK_TIMER_FLOPPY, DESK_FLOPPY_MS);
        return 0;
    }

    for (d = 0; d < DISK_MAX_FLOPPIES; d++) {
        if (g_boot_floppy && d == 0) {
            if (disk_poll(0, &p, DISK_POLL_QUERY) != 0 ||
                p.state == DISK_MEDIA_NODRIVE || p.state == DISK_MEDIA_EMPTY) {
                g_boot_floppy = 0;
            } else {
                changed |= desk_disk_update(0, 1, 0, 0, 1, "crisp OS", "");
                continue;
            }
        }
        if (disk_poll(d, &p, DISK_POLL_QUERY) != 0 || p.state == DISK_MEDIA_NODRIVE) {
            changed |= desk_disk_update(d, 0, 0, -2, 0, "", "");
            continue;
        }
        if (p.state == DISK_MEDIA_PENDING)
            desk_floppy_mount(d, &p, 0);
        if (p.state == DISK_MEDIA_BUSY) {
            retry = 1;
            continue;
        }
        if (p.state == DISK_MEDIA_EMPTY) {
            changed |= desk_disk_update(d, 0, 0, -2, 0, "", "");
            continue;
        }
        if ((p.state == DISK_MEDIA_BLANK || p.state == DISK_MEDIA_ERROR) &&
            ask_drv < 0 && !(g_asked[d] && g_asked_gen[d] == p.generation)) {
            ask = p;
            ask_drv = d;
            ask_slot = d;
        }
        changed |= desk_disk_update(d, 1, p.state == DISK_MEDIA_MOUNTED, d, 0,
                                    (p.state == DISK_MEDIA_MOUNTED && p.label[0])
                                        ? p.label : "Disk",
                                    p.state == DISK_MEDIA_MOUNTED ? p.path : "");
    }

    /* Attached disk image fallback when no floppy occupies a slot. */
    {
        vol_info_t vols[16];
        int n = vol_list(vols, 16), i, imslot = -1;
        for (s = 0; s < DESK_DISK_MAX; s++) {
            if (g_disks[s].shown && g_disks[s].drv == -1) {
                imslot = s;
                break;
            }
        }
        if (imslot < 0) {
            for (s = 0; s < DESK_DISK_MAX; s++) {
                if (!g_disks[s].shown && !(g_boot_floppy && s == 0)) {
                    imslot = s;
                    break;
                }
            }
        }
        if (imslot >= 0) {
            int found = 0;
            for (i = 0; i < n; i++) {
                if (strcmp(vols[i].dev, "im0") == 0) {
                    changed |= desk_disk_update(imslot, 1, 1, -1, 0,
                                                vols[i].label[0] ? vols[i].label : "Disk",
                                                vols[i].path);
                    found = 1;
                    break;
                }
            }
            if (!found && g_disks[imslot].drv == -1)
                changed |= desk_disk_update(imslot, 0, 0, -2, 0, "", "");
        }
    }

    if (changed) {
        crisp_app_catalog_invalidate();
        desk_refresh_ctx();
        ui_win_invalidate(g_desk, 0);
    }
    desk_pending_check();
    if (ask_drv >= 0)
        desk_floppy_ask(ask_drv, &ask, ask_slot);
    ui_timer_set(g_desk, DESK_TIMER_FLOPPY, retry ? 400 : DESK_FLOPPY_MS);
    return 1;
}

static void desk_floppy_open(int slot)
{
    disk_poll_t p;
    int d;

    if (slot < 0 || slot >= DESK_DISK_MAX || !g_disks[slot].shown)
        return;
    if (g_disks[slot].boot) {
        desk_open_files("/");
        return;
    }
    d = g_disks[slot].drv;
    if (d < 0) {
        if (g_disks[slot].mp[0])
            desk_open_files(g_disks[slot].mp);
        return;
    }
    if (disk_poll(d, &p, DISK_POLL_QUERY) != 0 || p.state == DISK_MEDIA_BUSY)
        return;
    if (p.state != DISK_MEDIA_MOUNTED && p.state != DISK_MEDIA_EMPTY)
        desk_floppy_mount(d, &p, DISK_POLL_RETRY);
    if (p.state == DISK_MEDIA_EMPTY || p.state == DISK_MEDIA_NODRIVE) {
        desk_disk_update(slot, 0, 0, -2, 0, "", "");
    } else {
        desk_disk_update(slot, 1, p.state == DISK_MEDIA_MOUNTED, d, 0,
                         (p.state == DISK_MEDIA_MOUNTED && p.label[0]) ? p.label : "Disk",
                         p.state == DISK_MEDIA_MOUNTED ? p.path : "");
    }
    crisp_app_catalog_invalidate();
    desk_refresh_ctx();
    ui_win_invalidate(g_desk, 0);
    if (p.state == DISK_MEDIA_MOUNTED)
        desk_open_files(p.path);
    else if (p.state == DISK_MEDIA_BLANK || p.state == DISK_MEDIA_ERROR)
        desk_floppy_ask(d, &p, slot);
}

static void desk_refresh_ctx(void)
{
    int n = 1;
    int disk_ok = desk_is_disk_icon(g_ctx_icon) &&
                  g_disks[g_ctx_icon - DI_DISK_BASE].shown;
    g_desk_ctx[1].flags = disk_ok ? 0 : UI_MI_DISABLED;
    if (disk_ok)
        n = 2;
    ui_win_set_context_menu(g_desk, g_desk_ctx, n);
}

static void desk_handle_menu(int cmd)
{
    if (cmd == DESK_CMD_OPEN && g_ctx_icon >= 0)
        desk_open_icon(g_ctx_icon);
    else if (cmd == DESK_CMD_EJECT)
        desk_floppy_eject_icon(g_ctx_icon);
}

static int desk_copy_file(const char *src, const char *dst)
{
    int in, out;
    char buf[512];
    int n;

    in = open(src, O_RDONLY);
    if (in < 0)
        return -1;
    out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        close(in);
        return -1;
    }
    while ((n = (int)read(in, buf, sizeof(buf))) > 0) {
        if (write(out, buf, (size_t)n) != n) {
            close(in);
            close(out);
            return -1;
        }
    }
    close(in);
    close(out);
    return 0;
}

static void desk_handle_drop(int x, int y)
{
    char buf[1024];
    char mime[UI_MIME_MAX_LEN];
    char home[512], dest_dir[512], dest[512];
    gfx_rect_t c;
    int n, hit;
    char *p;

    n = ui_dnd_get_ex(buf, sizeof(buf) - 1, mime, sizeof(mime));
    if (n <= 0)
        return;
    buf[n] = '\0';
    if (ui_win_content(g_desk, &c) != 0)
        return;
    hit = desk_hit_icon(x, y);
    if (desk_is_disk_icon(hit) &&
        g_disks[hit - DI_DISK_BASE].mounted &&
        g_disks[hit - DI_DISK_BASE].mp[0])
        strncpy(dest_dir, g_disks[hit - DI_DISK_BASE].mp, sizeof(dest_dir) - 1);
    else if (hit == DI_TRASH) {
        crisp_xdg_home(home, sizeof(home));
        snprintf(dest_dir, sizeof(dest_dir), "%s/.Trash", home);
        mkdir(dest_dir, 0755);
    } else {
        crisp_xdg_home(home, sizeof(home));
        snprintf(dest_dir, sizeof(dest_dir), "%s/Desktop", home);
        mkdir(dest_dir, 0755);
    }
    dest_dir[sizeof(dest_dir) - 1] = '\0';
    p = buf;
    while (*p) {
        char *nl = strchr(p, '\n');
        const char *base;
        if (nl)
            *nl = '\0';
        if (p[0] == '/') {
            base = strrchr(p, '/');
            base = base ? base + 1 : p;
            snprintf(dest, sizeof(dest), "%s/%s", dest_dir, base);
            desk_copy_file(p, dest);
        }
        if (!nl)
            break;
        p = nl + 1;
    }
    desk_reload_files();
    ui_win_invalidate(g_desk, 0);
}

static void desk_open_icon(int i)
{
    char home[512];

    if (desk_is_disk_icon(i)) {
        desk_floppy_open(i - DI_DISK_BASE);
    }
    else if (i == DI_HOME) {
        crisp_xdg_home(home, sizeof(home));
        desk_open_files(home);
    } else if (i == DI_TRASH)
        desk_open_files("--trash");
}

static char g_prefs_path[512];

static int g_ins_win;
static char g_pending_name[CRISP_APP_NAME];
static char g_pending_floppy[CRISP_APP_FLOPPY];

static void desk_pending_clear(void)
{
    if (g_ins_win > 0) {
        ui_win_destroy(g_ins_win);
        g_ins_win = 0;
    }
    g_pending_name[0] = '\0';
    g_pending_floppy[0] = '\0';
}

static void desk_insert_rect(int win, gfx_rect_t *cancel)
{
    gfx_rect_t c;

    if (ui_win_content(win, &c) != 0) {
        memset(cancel, 0, sizeof(*cancel));
        return;
    }
    cancel->x = (int16_t)(c.w - 72);
    cancel->y = (int16_t)(c.h - 24);
    cancel->w = 64;
    cancel->h = 18;
}

static void desk_insert_draw(void)
{
    gfx_rect_t c, cancel;
    char line[128];

    if (g_ins_win <= 0)
        return;
    if (ui_win_begin_draw(g_ins_win) != 0)
        return;
    if (ui_win_content(g_ins_win, &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }
    do {
        gfx_fill_rect(&c, GFX_PAT_WHITE);
        snprintf(line, sizeof(line), "Insert floppy \"%s\"", g_pending_floppy);
        gfx_draw_bold(10, 8, line);
        snprintf(line, sizeof(line), "to open %s.", g_pending_name);
        gfx_draw_text(10, 24, line);
        gfx_draw_text(10, 38, "It will open automatically.");
        desk_insert_rect(g_ins_win, &cancel);
        ui_draw_button(&cancel, "Cancel", 0);
    } while (ui_win_more_draw(g_ins_win));
    ui_win_end_draw();
}

static void desk_pending_prompt(const char *name, const char *floppy)
{
    ui_win_desc_t d;

    if (g_ins_win > 0)
        desk_pending_clear();
    strncpy(g_pending_name, name ? name : "app", sizeof(g_pending_name) - 1);
    g_pending_name[sizeof(g_pending_name) - 1] = '\0';
    strncpy(g_pending_floppy, floppy ? floppy : "disk", sizeof(g_pending_floppy) - 1);
    g_pending_floppy[sizeof(g_pending_floppy) - 1] = '\0';
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_SETTINGS;
    d.title = "Insert Floppy";
    d.w = 280;
    d.h = 96;
    ui_win_center(&d, 280, 96);
    g_ins_win = ui_win_create(&d);
    if (g_ins_win <= 0)
        desk_pending_clear();
    if (g_desk > 0)
        ui_win_invalidate(g_desk, 0);
}

static void desk_insert_event(const ui_event_t *ev)
{
    gfx_rect_t cancel;

    if (!ev || g_ins_win <= 0)
        return;
    if (ev->type == UI_EV_CLOSE ||
        (ev->type == UI_EV_KEY && ev->key == UI_KEY_ESC)) {
        desk_pending_clear();
        return;
    }
    if (ev->win != (uint16_t)g_ins_win)
        return;
    if (ev->type == UI_EV_MOUSE_UP) {
        desk_insert_rect(g_ins_win, &cancel);
        if (gfx_rect_contains(&cancel, ev->x, ev->y))
            desk_pending_clear();
    }
}

static void desk_pending_check(void)
{
    crisp_app_ent_t ent;
    struct stat st;

    /* The open launcher reads the shared catalog; retry on a later poll. */
    if (!g_pending_name[0] || !g_pending_floppy[0] || launch_is_open())
        return;
    if (crisp_app_find(g_pending_name, NULL, &ent) != 0)
        return;
    if (stat(ent.path, &st) != 0 || !S_ISREG(st.st_mode))
        return;
    {
        char path[CRISP_APP_PATH], name[CRISP_APP_NAME];
        strncpy(path, ent.path, sizeof(path) - 1);
        path[sizeof(path) - 1] = '\0';
        strncpy(name, ent.name, sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';
        desk_pending_clear();
        desk_launch_path(path, name);
    }
}

static uint32_t prefs_mtime(void)
{
    struct stat st;
    if (!g_prefs_path[0] &&
        crisp_config_app_path("desktop", "prefs", g_prefs_path, sizeof(g_prefs_path)) != 0)
        return 0;
    if (stat(g_prefs_path, &st) != 0)
        return 0;
    return st.st_mtime;
}

static void desk_launch_exec(const char *path, const char *name)
{
    const char *bn = strrchr(path, '/');
    bn = bn ? bn + 1 : path;
    if (strcmp(bn, "crisp-ota") == 0 || (name && strcmp(name, "crisp-ota") == 0))
        ui_app_launch_arg(path, "--gui");
    else
        ui_app_launch(path);
}

void desk_launch_path(const char *path, const char *name)
{
    struct stat st;
    crisp_app_ent_t ent;

    if (!path || !path[0])
        return;
    if (stat(path, &st) == 0) {
        dock_hide_now();
        desk_launch_exec(path, name);
        if (name && name[0])
            crisp_launch_uses_bump(name);
        return;
    }
    if (crisp_app_find(name, path, &ent) == 0) {
        if (stat(ent.path, &st) == 0) {
            dock_hide_now();
            desk_launch_exec(ent.path, ent.name);
            crisp_launch_uses_bump(ent.name);
            return;
        }
        if (ent.floppy[0]) {
            dock_hide_now();
            desk_pending_prompt(name && name[0] ? name : ent.name, ent.floppy);
            return;
        }
    }
    dock_hide_now();
    desk_launch_exec(path, name);
    if (name && name[0])
        crisp_launch_uses_bump(name);
}

static void sync_panel_hotkey(void)
{
    if (g_panel_hotkey_reg == g_prefs.panel_hotkey)
        return;
    if (g_panel_hotkey_reg > 0)
        ui_hotkey_unregister((uint16_t)g_panel_hotkey_reg, UI_MOD_CMD);
    g_panel_hotkey_reg = g_prefs.panel_hotkey;
    if (g_panel_hotkey_reg > 0)
        ui_hotkey_register((uint16_t)g_panel_hotkey_reg, UI_MOD_CMD);
}

static int saver_index(void)
{
    int idx = crisp_saver_find(g_prefs.saver_id);
    if (idx < 0 || idx >= CRISP_SAVER_COUNT)
        idx = 0;
    return idx;
}

static void saver_prefs_changed(void)
{
    int idx = saver_index();
    if (g_prefs.saver_delay <= 0) {
        crisp_saver_host_stop(&g_saver);
        return;
    }
    if (crisp_saver_host_active(&g_saver) &&
        !crisp_saver_host_matches(&g_saver, idx, g_prefs.saver_param[idx])) {
        crisp_saver_host_stop(&g_saver);
        crisp_saver_host_start(&g_saver, idx, g_prefs.saver_param[idx], 0);
    }
}

static void saver_idle_check(void)
{
    ui_idle_info_t info;
    int idx;
    if (crisp_saver_host_active(&g_saver) || g_prefs.saver_delay <= 0)
        return;
    memset(&info, 0, sizeof(info));
    ui_idle_query(&info);
    if (info.busy)
        return;
    if (info.idle_ms < (uint32_t)g_prefs.saver_delay * 1000u)
        return;
    idx = saver_index();
    crisp_saver_host_start(&g_saver, idx, g_prefs.saver_param[idx], 0);
}

void desk_prefs_reload(int apply_theme)
{
    crisp_desk_prefs_t old = g_prefs;
    int first = (g_desk <= 0);

    crisp_desk_prefs_load(&g_prefs);
    if (apply_theme)
        crisp_desk_prefs_apply(&g_prefs);
    g_prefs_mtime = prefs_mtime();
    sync_panel_hotkey();
    if (first)
        return;

    if (g_dock > 0 && old.dock_icon != g_prefs.dock_icon) {
        apps_popup_close();
        ui_float_label_hide();
        ui_win_destroy(g_dock);
        g_dock = 0;
        dock_create();
    } else if (g_dock > 0 && (old.dock_autohide != g_prefs.dock_autohide ||
                              old.dock_hide_on_max != g_prefs.dock_hide_on_max)) {
        dock_autohide_apply();
        dock_rebuild();
    }
    if (g_desk > 0 &&
        (old.wallpaper != g_prefs.wallpaper ||
         strcmp(old.desktop_pat, g_prefs.desktop_pat) != 0)) {
        ui_win_invalidate(g_desk, 0);
    }
    if (g_dock > 0 && !dock_is_hidden() &&
        old.dock_edit_side != g_prefs.dock_edit_side) {
        ui_win_invalidate(g_dock, 0);
    }
    if (g_panel > 0) {
        if (old.panel_corner != g_prefs.panel_corner) {
            panel_close();
            panel_open();
        } else {
            panel_refresh();
            ui_win_invalidate(g_panel, 0);
        }
    }
    saver_prefs_changed();
}

void desk_draw(void)
{
    gfx_rect_t c;
    ui_theme_pats_t pats;

    if (g_desk <= 0)
        return;
    ui_get_theme_pats(&pats);
    if (pats.desktop_pat < GFX_PAT_COUNT)
        g_prefs.wallpaper = (int)pats.desktop_pat;
    if (ui_win_begin_draw(g_desk) != 0)
        return;
    if (ui_win_content(g_desk, &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }
    do {
        gfx_rect_t fill = { 0, 0, c.w, c.h };
        if (pats.desktop_custom)
            gfx_fill_pattern(&fill, pats.desktop_custom);
        else
            gfx_fill_rect(&fill, (uint32_t)g_prefs.wallpaper);
        {
            int i;
            desk_reload_files();
            for (i = 0; i < g_desk_file_n; i++) {
                gfx_rect_t icon;
                int cx, ly;
                desk_file_geom(i, &c, &icon, &cx, &ly);
                gfx_draw_icon_size(icon.x, icon.y, ui_file_icon(g_desk_files[i], 0), GFX_ICON_LARGE);
                if (g_desk_file_sel == i)
                    gfx_invert_rect(&icon);
                gfx_draw_icon_label(cx, ly, g_desk_files[i], g_desk_file_sel == i);
            }
            for (i = 0; i < DI_COUNT; i++) {
                gfx_rect_t icon;
                int cx, ly;
                int sel = (g_dsel_mask & (1u << i)) != 0;
                if (!desk_icon_visible(i))
                    continue;
                desk_icon_geom(i, &c, &icon, &cx, &ly);
                gfx_draw_icon_size(icon.x, icon.y, desk_icon_set(i), GFX_ICON_LARGE);
                if (sel)
                    gfx_invert_rect(&icon);
                gfx_draw_icon_label(cx, ly, desk_icon_name(i), sel);
            }
        }
    } while (ui_win_more_draw(g_desk));
    ui_win_end_draw();
}

void desk_event(const ui_event_t *ev)
{
    gfx_rect_t c;
    int hit;

    if (!ev || ev->win != (uint16_t)g_desk)
        return;
    if (ev->type == UI_EV_MOUSE_MOVE) {
        g_ptr_x = ev->x;
        g_ptr_y = ev->y;
        g_ctx_icon = desk_hit_icon(ev->x, ev->y);
        desk_refresh_ctx();
        dock_clear_hot();
        if (g_icon_drag && g_icon_drag_id >= 0) {
            int nx, ny;
            if (!(ev->buttons & 1)) {
                ui_capture_release();
                g_icon_drag = 0;
                g_icon_drag_id = -1;
                return;
            }
            if (ui_win_content(g_desk, &c) != 0)
                return;
            nx = ev->x - g_icon_dx;
            ny = ev->y - g_icon_dy;
            if (nx < 4)
                nx = 4;
            if (ny < 4)
                ny = 4;
            if (nx > c.w - 36)
                nx = c.w - 36;
            if (ny > c.h - 48)
                ny = c.h - 48;
            if (!g_drag_moved &&
                (nx - g_icon_x[g_icon_drag_id] > 2 || g_icon_x[g_icon_drag_id] - nx > 2 ||
                 ny - g_icon_y[g_icon_drag_id] > 2 || g_icon_y[g_icon_drag_id] - ny > 2))
                g_drag_moved = 1;
            if (g_drag_moved) {
                desk_invalidate_icon(g_icon_drag_id);
                g_icon_x[g_icon_drag_id] = (int16_t)nx;
                g_icon_y[g_icon_drag_id] = (int16_t)ny;
                desk_invalidate_icon(g_icon_drag_id);
            }
            return;
        }
        if (g_drag_sel) {
            gfx_rect_t box;
            uint32_t mask;
            int i;
            if (!(ev->buttons & 1)) {
                ui_outline_hide();
                ui_capture_release();
                g_drag_sel = 0;
                g_drag_moved = 0;
                return;
            }
            if (ui_win_content(g_desk, &c) != 0)
                return;
            desk_marquee_rect(&c, g_drag_x0, g_drag_y0, ev->x, ev->y, &box);
            if (!g_drag_moved && box.w < 3 && box.h < 3)
                return;
            g_drag_moved = 1;
            ui_outline_show(g_desk, &box);
            mask = g_drag_base_mask;
            for (i = 0; i < DI_COUNT; i++) {
                gfx_rect_t ib;
                if (!desk_icon_visible(i))
                    continue;
                desk_icon_bounds(i, &c, &ib);
                if (gfx_rect_intersect(0, &box, &ib))
                    mask |= (1u << i);
            }
            desk_set_mask(mask);
        }
        return;
    }
    if (ev->type == UI_EV_MOUSE_UP) {
        if (g_icon_drag) {
            int drop;
            ui_capture_release();
            drop = desk_hit_icon(ev->x, ev->y);
            if (g_drag_moved && desk_is_disk_icon(g_icon_drag_id) && drop == DI_TRASH)
                desk_floppy_eject_icon(g_icon_drag_id);
            else if (g_drag_moved)
                desk_icons_save();
            g_icon_drag = 0;
            g_icon_drag_id = -1;
            g_drag_moved = 0;
            return;
        }
        if (g_drag_sel) {
            gfx_rect_t c;
            int drop;
            ui_outline_hide();
            ui_capture_release();
            if (ui_win_content(g_desk, &c) == 0) {
                drop = desk_hit_icon(ev->x, ev->y);
                if (g_drag_moved && drop == DI_TRASH) {
                    int i;
                    for (i = DI_DISK_BASE; i < DI_COUNT; i++) {
                        if (g_dsel_mask & (1u << i))
                            desk_floppy_eject_icon(i);
                    }
                }
            }
            g_drag_sel = 0;
            g_drag_moved = 0;
        }
        return;
    }
    if (ev->type == UI_EV_KEY) {
        if ((ev->mods & UI_MOD_CMD) && (ev->key == 'a' || ev->key == 'A')) {
            int i;
            uint32_t mask = (1u << DI_HOME) | (1u << DI_TRASH);
            for (i = DI_DISK_BASE; i < DI_COUNT; i++) {
                if (desk_icon_visible(i))
                    mask |= (1u << i);
            }
            desk_set_mask(mask);
        } else if (ev->key == UI_KEY_ENTER && g_dsel_mask) {
            int i;
            for (i = 0; i < DI_COUNT; i++) {
                if (g_dsel_mask & (1u << i))
                    desk_open_icon(i);
            }
        }
        return;
    }
    if (ev->type == UI_EV_CONTEXT || ev->type == UI_EV_MENU) {
        int cx = (ev->type == UI_EV_CONTEXT) ? ev->x : g_ptr_x;
        int cy = (ev->type == UI_EV_CONTEXT) ? ev->y : g_ptr_y;
        g_ctx_icon = desk_hit_icon(cx, cy);
        if (g_ctx_icon >= 0)
            desk_set_mask(1u << g_ctx_icon);
        desk_refresh_ctx();
        if (ev->type == UI_EV_MENU)
            desk_handle_menu(ev->key);
        return;
    }
    if (ev->type != UI_EV_MOUSE_DOWN && ev->type != UI_EV_DOUBLE_CLICK)
        return;
    g_ptr_x = ev->x;
    g_ptr_y = ev->y;
    hit = desk_hit_icon(ev->x, ev->y);
    if (hit < 0) {
        int fi = desk_hit_file(ev->x, ev->y);
        if (fi >= 0) {
            char home[512], path[576];
            g_desk_file_sel = fi;
            ui_win_invalidate(g_desk, 0);
            if (ev->type == UI_EV_DOUBLE_CLICK) {
                crisp_xdg_home(home, sizeof(home));
                snprintf(path, sizeof(path), "%s/Desktop/%s", home, g_desk_files[fi]);
                desk_open_files(path);
            }
            return;
        }
        g_desk_file_sel = -1;
    }
    if (ev->type == UI_EV_MOUSE_DOWN) {
        int mod = (ev->mods & (UI_MOD_SHIFT | UI_MOD_CMD)) != 0;
        if (hit >= 0) {
            if (mod)
                desk_set_mask(g_dsel_mask ^ (1u << hit));
            else
                desk_set_mask(1u << hit);
            g_icon_drag = 1;
            g_icon_drag_id = hit;
            g_drag_moved = 0;
            if (ui_win_content(g_desk, &c) == 0) {
                gfx_rect_t icon;
                int cx, ly;
                desk_icon_geom(hit, &c, &icon, &cx, &ly);
                g_icon_dx = (int16_t)(ev->x - icon.x);
                g_icon_dy = (int16_t)(ev->y - icon.y);
            } else {
                g_icon_dx = 16;
                g_icon_dy = 16;
            }
            ui_capture_set(g_desk);
            return;
        }
        g_drag_sel = 1;
        g_drag_moved = 0;
        g_drag_x0 = ev->x;
        g_drag_y0 = ev->y;
        g_drag_base_mask = mod ? g_dsel_mask : 0;
        if (!mod)
            desk_set_mask(0);
        ui_capture_set(g_desk);
        return;
    }
    if (hit >= 0) {
        desk_set_mask(1u << hit);
        desk_open_icon(hit);
    }
}

static void draw_all(void)
{
    int ids[16];
    int n, i;

    n = ui_win_order(ids, 16);
    if (n < 0)
        n = 0;
    for (i = 0; i < n; i++) {
        if (ids[i] == g_desk)
            desk_draw();
        else if (ids[i] == g_dock)
            dock_draw();
        else if (ids[i] == g_apps_win)
            apps_popup_draw();
        else if (ids[i] == g_launch)
            launch_draw();
        else if (ids[i] == g_panel)
            panel_draw();
        else if (ids[i] == g_ins_win)
            desk_insert_draw();
    }
}

void desk_redraw_now(void)
{
    ui_frame_begin();
    draw_all();
    ui_frame_end();
}

static void desk_net_toast(const char *msg)
{
    ui_toast_desc_t td;

    memset(&td, 0, sizeof(td));
    td.title = "Network";
    td.msg = msg;
    td.action = UI_TOAST_ACT_LAUNCH;
    td.app_path = "/bin/crisp-settings";
    td.app_arg = "network";
    ui_toast_ex(&td);
}

static void desk_net_toast_result(int ok)
{
    sys_netif_info_t ni;
    sys_wifi_ap_t w;
    char ip[20], msg[48];

    memset(&ni, 0, sizeof(ni));
    net_info(&ni);
    if (ok && ni.ip) {
        net_format_ip(ni.ip, ip, sizeof(ip));
        memset(&w, 0, sizeof(w));
        if (ni.wifi && net_wifi_info(&w) == 0 && w.ssid[0])
            snprintf(msg, sizeof(msg), "%s  %s", w.ssid, ip);
        else
            snprintf(msg, sizeof(msg), "Ethernet  %s", ip);
        desk_net_toast(msg);
    } else {
        desk_net_toast("Auto-connect failed");
    }
}

static void desk_net_start(void)
{
    sys_netif_info_t ni;
    char *nargv[3];

    if (g_net_done)
        return;
    g_net_done = 1;
    memset(&ni, 0, sizeof(ni));
    if (net_info(&ni) != 0 || !ni.present)
        return;
    if (!crisp_netcfg_get_auto())
        return;
    if (ni.up && ni.ip)
        return;
    nargv[0] = "net";
    nargv[1] = "up";
    nargv[2] = "--auto";
    g_net_pid = crisp_spawnp("net", 3, nargv, 0);
    if (g_net_pid < 0) {
        desk_net_toast("Could not start auto-connect");
        return;
    }
    ui_timer_set(g_desk, DESK_TIMER_NETPOLL, 250);
}

#include <dirent.h>
#include <signal.h>
#include <crisp_xdg.h>
#include <crisp_config.h>

static int g_svcs_started;

static void trim_nl(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' '))
        s[--n] = '\0';
}

static int proc_is_running(const char *name)
{
    sys_procinfo_t procs[16];
    int n, i;
    if (!name || !name[0])
        return 0;
    n = crisp_proc_list(procs, 16);
    for (i = 0; i < n; i++) {
        if (strcmp(procs[i].name, name) == 0 && procs[i].state != 4)
            return 1;
    }
    return 0;
}

static void autostart_dir(const char *dir_path)
{
    DIR *d = opendir(dir_path);
    struct dirent *de;
    if (!d)
        return;
    while ((de = readdir(d)) != NULL) {
        size_t nlen = strlen(de->d_name);
        char full[256], line[160];
        char binary[96], cfg_rel[64], svc[24], id[24];
        int def_auto = 1, want_auto;
        FILE *fp;
        struct stat st;

        if (nlen < 6 || strcmp(de->d_name + nlen - 5, ".conf") != 0)
            continue;
        snprintf(full, sizeof(full), "%s/%s", dir_path, de->d_name);
        fp = fopen(full, "r");
        if (!fp)
            continue;
        binary[0] = cfg_rel[0] = svc[0] = id[0] = '\0';
        while (fgets(line, (int)sizeof(line), fp)) {
            char *eq;
            trim_nl(line);
            if (!line[0] || line[0] == '#')
                continue;
            eq = strchr(line, '=');
            if (!eq)
                continue;
            *eq++ = '\0';
            if (strcmp(line, "id") == 0) strncpy(id, eq, sizeof(id) - 1);
            else if (strcmp(line, "binary") == 0) strncpy(binary, eq, sizeof(binary) - 1);
            else if (strcmp(line, "config") == 0) strncpy(cfg_rel, eq, sizeof(cfg_rel) - 1);
            else if (strcmp(line, "service") == 0) strncpy(svc, eq, sizeof(svc) - 1);
            else if (strcmp(line, "default_autostart") == 0) def_auto = atoi(eq) ? 1 : 0;
        }
        fclose(fp);
        if (!binary[0] || stat(binary, &st) != 0)
            continue;
        if (!svc[0]) {
            const char *bn = strrchr(binary, '/');
            strncpy(svc, bn ? (bn + 1) : binary, sizeof(svc) - 1);
        }
        want_auto = def_auto;
        {
            char base[128], cpath[256], val[16];
            crisp_xdg_config(base, sizeof(base));
            snprintf(cpath, sizeof(cpath), "%s/%s", base, cfg_rel[0] ? cfg_rel : id);
            if (crisp_config_get(cpath, "autostart", val, sizeof(val)) == 0)
                want_auto = atoi(val) ? 1 : 0;
        }
        if (want_auto && !proc_is_running(svc)) {
            char *sargv[2] = { svc, 0 };
            crisp_spawnp(svc, 1, sargv, 0);
        }
    }
    closedir(d);
}

static void desk_autostart_services(void)
{
    if (g_svcs_started)
        return;
    g_svcs_started = 1;
    autostart_dir("/apps/etc/settings");
    autostart_dir("/etc/settings");
}

static void desk_net_poll(void)
{
    int status = 0;
    pid_t rc;

    if (g_net_pid < 0)
        return;
    rc = waitpid(g_net_pid, &status, WNOHANG);
    if (rc == 0) {
        ui_timer_set(g_desk, DESK_TIMER_NETPOLL, 250);
        return;
    }
    g_net_pid = -1;
    {
        sys_netif_info_t ni;
        memset(&ni, 0, sizeof(ni));
        net_info(&ni);
        desk_net_toast_result(ni.ip != 0);
    }
    (void)status;
}

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_event_t ev;
    int burst = 0;

    if (argc > 1 && argv[1] && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        puts("desktop - the crisp desktop shell");
        puts("  desktop          start the desktop");
        puts("  Cmd-Space        app launcher");
        puts("  Cmd-Q            quit the focused app");
        puts("  Home/Trash       click to select, double-click to open");
        puts("  Disk             shown only when a floppy is inserted");
        return 0;
    }

    if (ui_init() != 0)
        return 1;
    if (!ui_is_owner()) {
        ui_shutdown();
        puts("desktop: another GUI session is already running");
        return 1;
    }

    ui_get_metrics(&g_m);
    gfx_get_info(&g_fb);
    desk_prefs_reload(1);
    desk_icons_load();

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_DESKTOP;
    g_desk = ui_win_create(&d);
    if (g_desk < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_drop_enabled(g_desk, 1);
    ui_win_accept_drop_mime(g_desk, "text/uri-list");
    dock_create();
    ui_hotkey_register(' ', UI_MOD_CMD);
    ui_hotkey_register(' ', UI_MOD_CTRL);
    ui_hotkey_register(' ', UI_MOD_CMD | UI_MOD_CTRL);
    sync_panel_hotkey();
    ui_timer_set(g_desk, DESK_TIMER_PREFS, 1000);
    ui_timer_set(g_desk, DESK_TIMER_NETSTART, 200);
    ui_timer_set(g_desk, DESK_TIMER_SAVER, 1000);
    crisp_saver_host_init(&g_saver);
    /* Paint first, then look for a floppy from the event loop. */
    g_boot_floppy = booted_from_floppy();
    desk_refresh_ctx();
    desk_redraw_now();
    ui_timer_set(g_desk, DESK_TIMER_FLOPPY, 500);

    while (!g_quit) {
        /* Handle queued input first so a burst of keys paints once. */
        if (launch_pending() && burst < 16 && ui_poll_event(&ev) > 0) {
            burst++;
        } else {
            burst = 0;
            launch_flush();
            if (ui_wait_event(&ev) <= 0)
                continue;
        }
        if (ev.type == UI_EV_REDRAW && crisp_saver_host_active(&g_saver)) {
            crisp_saver_host_event(&g_saver, &ev);
            /* Covered windows still need the redraw so their dirty flags
             * clear. A fully covered window paints nothing, and the saver
             * is painted again afterward in case a window was exposed. */
            draw_all();
            crisp_saver_host_event(&g_saver, &ev);
            continue;
        }
        if (crisp_saver_host_event(&g_saver, &ev))
            continue;
        if (panel_power_event(&ev))
            continue;
        if (ev.type == UI_EV_HOTKEY) {
            if (ev.key == ' ' || ev.key == 0) {
                panel_close();
                launch_toggle();
            } else if (g_panel_hotkey_reg > 0 && ev.key == (uint16_t)g_panel_hotkey_reg) {
                panel_toggle();
            }
            continue;
        }
        if (ev.type == UI_EV_TIMER && ev.win == (uint16_t)g_desk) {
            if (ev.key == DESK_TIMER_PREFS) {
                uint32_t mt = prefs_mtime();
                if (mt != g_prefs_mtime)
                    desk_prefs_reload(1);
                dock_refresh_running();
                ui_timer_set(g_desk, DESK_TIMER_PREFS, 1000);
            } else if (ev.key == DESK_TIMER_AUTOHIDE) {
                dock_autohide_tick();
            } else if (ev.key == DESK_TIMER_NETSTART) {
                desk_net_start();
                desk_autostart_services();
            } else if (ev.key == DESK_TIMER_NETPOLL) {
                desk_net_poll();
            } else if (ev.key == DESK_TIMER_FLOPPY) {
                if (desk_floppy_poll())
                    launch_prepare();
            } else if (ev.key == DESK_TIMER_SAVER) {
                saver_idle_check();
                ui_timer_set(g_desk, DESK_TIMER_SAVER, 1000);
            }
            continue;
        }
        if (launch_is_open()) {
            launch_event(&ev);
            if (ev.type == UI_EV_REDRAW)
                draw_all();
            continue;
        }
        if (panel_is_open() &&
            (ev.win == (uint16_t)g_panel || ev.type == UI_EV_CLOSE ||
             (ev.type == UI_EV_KEY && ev.key == UI_KEY_ESC))) {
            panel_event(&ev);
            if (ev.type == UI_EV_REDRAW)
                draw_all();
            continue;
        }
        if (ev.type == UI_EV_REDRAW) {
            draw_all();
            continue;
        }
        if (g_ins_win > 0 &&
            (ev.win == (uint16_t)g_ins_win || ev.type == UI_EV_CLOSE)) {
            desk_insert_event(&ev);
            continue;
        }
        if (apps_popup_is_open() &&
            (ev.win == (uint16_t)g_apps_win || ev.type == UI_EV_KEY)) {
            apps_popup_event(&ev);
            if (!apps_popup_is_open() && g_dock > 0 && !dock_is_hidden())
                ui_win_invalidate(g_dock, 0);
            continue;
        }
        if (ev.win == (uint16_t)g_dock) {
            dock_event(&ev);
            continue;
        }
        if (ev.type == UI_EV_DROP && ev.win == (uint16_t)g_desk) {
            desk_handle_drop(ev.x, ev.y);
            continue;
        }
        if (ev.win == (uint16_t)g_desk)
            desk_event(&ev);
    }

    apps_popup_close();
    ui_float_label_hide();
    panel_close();
    launch_close();
    desk_pending_clear();
    crisp_saver_host_stop(&g_saver);
    /* Leaving the desktop: close open GUI apps so none remain orphaned on console */
    {
        ui_win_info_t wins[16];
        int nw = ui_session_list(wins, 16);
        uint16_t self = (uint16_t)getpid();
        int i;
        for (i = 0; i < nw; i++) {
            if (wins[i].pid > 1 && wins[i].pid != self)
                kill((int)wins[i].pid, SIGTERM);
        }
    }
    ui_shutdown();
    return 0;
}
