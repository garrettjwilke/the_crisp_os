/*
 * Boot Manager page for /bin/crisp-settings
 *
 * Reads and writes Block 31 (BOOTCFG_OFFSET) on /dev/boot so the user can
 * choose the default startup disk, boot menu timeout, skip-menu behavior
 * (Space/Option still opens the menu), and quiet-vs-verbose startup logs.
 */
#include "boot_page.h"
#include <crisp_user.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "../../boot/layout.h"

#define BOOT_MAX_ENTRIES 8
#define OS_CRISP         1
#define OS_MACOS         2

typedef struct {
    uint8_t  scsi_id;
    uint8_t  os_type;
    uint32_t part_start;
    char     label[48];
} boot_dev_t;

static const char *const g_timeout_items[] = {
    "1 second", "3 seconds", "5 seconds", "10 seconds", "15 seconds", "30 seconds"
};
static const uint16_t g_timeout_secs[] = { 1, 3, 5, 10, 15, 30 };

static int           g_loaded;
static int           g_has_boot_dev;
static bootcfg_t     g_cfg;
static boot_dev_t    g_devs[BOOT_MAX_ENTRIES];
static const char   *g_dev_ptrs[BOOT_MAX_ENTRIES];
static int           g_ndevs;
static ui_list_t     g_dev_list;
static ui_dropdown_t g_to_dd;
static char          g_status[64];

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static void wr_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void wr_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static int read_sectors(int fd, uint32_t lba, uint32_t count, void *buf)
{
    uint32_t bytes = count * 512U;
    ssize_t n = pread(fd, buf, bytes, (off_t)(lba * 512U));
    return (n == (ssize_t)bytes) ? 0 : -1;
}

static int timeout_index(uint16_t secs)
{
    int i, best = 2, best_d = 1000;
    for (i = 0; i < 6; i++) {
        int d = (int)secs - (int)g_timeout_secs[i];
        if (d < 0)
            d = -d;
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

static int load_bootcfg(bootcfg_t *cfg)
{
    uint8_t sec[512];
    int fd;

    memset(cfg, 0, sizeof(*cfg));
    cfg->magic = BOOTCFG_MAGIC;
    cfg->version = BOOTCFG_VERSION;
    cfg->timeout_sec = 5;
    cfg->last_scsi = 0xFF;

    fd = open("/dev/boot", O_RDONLY);
    if (fd < 0)
        return -1;
    g_has_boot_dev = 1;
    if (pread(fd, sec, sizeof(sec), BOOTCFG_OFFSET) != (ssize_t)sizeof(sec)) {
        close(fd);
        return -1;
    }
    close(fd);

    if (be32(sec + 0) != BOOTCFG_MAGIC)
        return 0;

    cfg->magic         = be32(sec + 0);
    cfg->version       = be16(sec + 4);
    cfg->timeout_sec   = be16(sec + 6);
    cfg->next_action   = sec[8];
    cfg->target_scsi   = sec[9];
    cfg->last_scsi     = sec[10];
    cfg->flags         = sec[11];
    cfg->last_part_lba = be32(sec + 12);
    cfg->target_part   = be32(sec + 16);
    cfg->drv_start     = be32(sec + 20);
    cfg->drv_blocks    = be16(sec + 24);
    cfg->drv_entry     = be16(sec + 26);
    if (cfg->timeout_sec == 0 || cfg->timeout_sec > 30)
        cfg->timeout_sec = 5;
    return 0;
}

static int save_bootcfg(void)
{
    uint8_t sec[512];
    int fd;

    memset(sec, 0, sizeof(sec));
    wr_be32(sec + 0,  BOOTCFG_MAGIC);
    wr_be16(sec + 4,  BOOTCFG_VERSION);
    wr_be16(sec + 6,  g_cfg.timeout_sec ? g_cfg.timeout_sec : 5);
    sec[8]  = g_cfg.next_action;
    sec[9]  = g_cfg.target_scsi;
    sec[10] = g_cfg.last_scsi;
    sec[11] = g_cfg.flags;
    wr_be32(sec + 12, g_cfg.last_part_lba);
    wr_be32(sec + 16, g_cfg.target_part);
    wr_be32(sec + 20, g_cfg.drv_start);
    wr_be16(sec + 24, g_cfg.drv_blocks);
    wr_be16(sec + 26, g_cfg.drv_entry);

    fd = open("/dev/boot", O_RDWR);
    if (fd < 0) {
        strcpy(g_status, "Cannot open /dev/boot to save.");
        return -1;
    }
    if (lseek(fd, BOOTCFG_OFFSET, SEEK_SET) != BOOTCFG_OFFSET ||
        write(fd, sec, sizeof(sec)) != (ssize_t)sizeof(sec)) {
        close(fd);
        strcpy(g_status, "Failed to write boot config.");
        return -1;
    }
    close(fd);
    strcpy(g_status, "Saved. Takes effect on next boot.");
    return 0;
}

static void scan_boot_devs(void)
{
    static uint8_t sec[512];
    static uint8_t bb[1024];
    static uint8_t mdb[512];
    int id;

    g_ndevs = 0;

    for (id = 6; id >= 0 && g_ndevs < BOOT_MAX_ENTRIES; id--) {
        char path[16];
        int fd;
        uint16_t drv_blocks = 0;
        uint32_t pcount, i;

        snprintf(path, sizeof(path), "/dev/sd%d", id);
        fd = open(path, O_RDONLY);
        if (fd < 0)
            continue;

        if (read_sectors(fd, 0, 1, sec) != 0 || sec[0] != 'E' || sec[1] != 'R') {
            close(fd);
            continue;
        }

        {
            uint16_t dcnt = be16(sec + 16);
            uint16_t d;
            if (dcnt > 8)
                dcnt = 8;
            for (d = 0; d < dcnt; d++) {
                uint32_t off = 18U + (uint32_t)d * 8U;
                if (be16(sec + off + 6) == 1) {
                    drv_blocks = be16(sec + off + 4);
                    break;
                }
            }
        }

        if (read_sectors(fd, 1, 1, sec) != 0 || sec[0] != 'P' || sec[1] != 'M') {
            close(fd);
            continue;
        }
        pcount = be32(sec + 4);
        if (pcount > 16)
            pcount = 16;

        for (i = 1; i <= pcount; i++) {
            if (read_sectors(fd, i, 1, sec) != 0 || sec[0] != 'P' || sec[1] != 'M')
                break;
            if (strncmp((const char *)(sec + 48), "Apple_Driver", 12) == 0 &&
                drv_blocks == 0) {
                drv_blocks = (uint16_t)be32(sec + 12);
            }
        }

        for (i = 1; i <= pcount && g_ndevs < BOOT_MAX_ENTRIES; i++) {
            uint32_t pstart;
            const char *pname;
            int is_crisp = 0;

            if (read_sectors(fd, i, 1, sec) != 0 || sec[0] != 'P' || sec[1] != 'M')
                break;
            if (strncmp((const char *)(sec + 48), "Apple_HFS", 9) != 0)
                continue;

            pstart = be32(sec + 8);
            pname  = (const char *)(sec + 16);

            if (read_sectors(fd, pstart, 2, bb) != 0 || bb[0] != 'L' || bb[1] != 'K')
                continue;
            if (read_sectors(fd, pstart + 2, 1, mdb) != 0 || mdb[0] != 'B' || mdb[1] != 'D')
                continue;

            if (strncmp(pname, "the crisp boot", 14) == 0 ||
                (bb[0x8A + 2] == 'C' && bb[0x8A + 3] == 'R' &&
                 bb[0x8A + 4] == 'S' && bb[0x8A + 5] == 'P')) {
                is_crisp = 1;
            }

            if (is_crisp) {
                boot_dev_t *e = &g_devs[g_ndevs];
                e->scsi_id = (uint8_t)id;
                e->os_type = OS_CRISP;
                e->part_start = pstart;
                snprintf(e->label, sizeof(e->label), "the crisp OS (SCSI %d)", id);
                g_dev_ptrs[g_ndevs] = e->label;
                g_ndevs++;
            } else if (be32(mdb + 92) != 0 && drv_blocks > 0) {
                boot_dev_t *e = &g_devs[g_ndevs];
                char vol[28];
                uint8_t vlen = mdb[36];
                if (vlen > 27)
                    vlen = 27;
                if (vlen > 0) {
                    memcpy(vol, mdb + 37, vlen);
                    vol[vlen] = '\0';
                } else {
                    strcpy(vol, "Macintosh OS");
                }
                e->scsi_id = (uint8_t)id;
                e->os_type = OS_MACOS;
                e->part_start = pstart;
                snprintf(e->label, sizeof(e->label), "%s (Mac OS, SCSI %d)", vol, id);
                g_dev_ptrs[g_ndevs] = e->label;
                g_ndevs++;
            }
        }
        close(fd);
    }
}

static void boot_ensure_loaded(void)
{
    int i, sel = 0;

    if (g_loaded)
        return;
    g_loaded = 1;
    g_has_boot_dev = 0;
    g_status[0] = '\0';

    load_bootcfg(&g_cfg);
    scan_boot_devs();

    if (g_cfg.last_scsi != 0xFF) {
        for (i = 0; i < g_ndevs; i++) {
            if (g_devs[i].scsi_id == g_cfg.last_scsi &&
                g_devs[i].part_start == g_cfg.last_part_lba) {
                sel = i;
                break;
            }
        }
    }

    memset(&g_dev_list, 0, sizeof(g_dev_list));
    g_dev_list.items = g_dev_ptrs;
    g_dev_list.count = (int16_t)g_ndevs;
    g_dev_list.selected = (int16_t)(g_ndevs > 0 ? sel : -1);
    g_dev_list.row_h = 15;
    g_dev_list.sb.step = 1;
    g_dev_list.sb.viewport = 4;
    g_dev_list.sb.content = (int32_t)g_ndevs;

    memset(&g_to_dd, 0, sizeof(g_to_dd));
    g_to_dd.items = g_timeout_items;
    g_to_dd.count = 6;
    g_to_dd.selected = (int16_t)timeout_index(g_cfg.timeout_sec);

    if (!g_has_boot_dev)
        strcpy(g_status, "No SCSI /dev/boot partition found.");
    else
        strcpy(g_status, "Changes take effect on next boot.");
}

static void boot_geom(const gfx_rect_t *page,
                      gfx_rect_t *list_r, gfx_rect_t *dd_r,
                      int *y_skip, int *y_verbose, int *y_status)
{
    int y = page->y + 4;
    ui_metrics_t m;
    ui_get_metrics(&m);

    y += m.header_font_h + 6; /* past header */
    y += 14;                  /* past "Default startup disk" */

    list_r->x = page->x;
    list_r->y = (int16_t)y;
    list_r->w = (int16_t)(page->w - 4);
    list_r->h = 62;
    y += list_r->h + 10;

    dd_r->x = (int16_t)(page->x + 90);
    dd_r->y = (int16_t)y;
    dd_r->w = (int16_t)(page->w - 94);
    if (dd_r->w < 72)
        dd_r->w = 72;
    dd_r->h = 16;
    y += 24;

    *y_skip = y;
    y += 32;

    *y_verbose = y;
    y += 34;

    *y_status = y;
}

void settings_boot_init(void)
{
    g_loaded = 0;
}

static void draw_boot_check(int x, int y, const char *label, int checked)
{
    gfx_rect_t r;
    ui_checkbox_t cb;

    r.x = (int16_t)x;
    r.y = (int16_t)y;
    r.w = 12;
    r.h = 12;
    memset(&cb, 0, sizeof(cb));
    cb.label = label;
    cb.checked = checked ? 1 : 0;
    ui_w_checkbox_draw(&r, &cb);
}

void settings_boot_draw(const gfx_rect_t *page)
{
    gfx_rect_t list_r, dd_r;
    int y_skip, y_verbose, y_status;
    ui_metrics_t m;

    boot_ensure_loaded();
    ui_get_metrics(&m);
    boot_geom(page, &list_r, &dd_r, &y_skip, &y_verbose, &y_status);

    gfx_draw_header(page->x, page->y + 4, "Boot Manager");
    gfx_draw_bold(page->x, page->y + 4 + m.header_font_h + 6, "Default startup disk");

    if (g_ndevs > 0) {
        ui_w_list_draw(&list_r, &g_dev_list);
    } else {
        gfx_fill_rect(&list_r, GFX_PAT_WHITE);
        gfx_frame_rect(&list_r);
        gfx_draw_text(list_r.x + 6, list_r.y + 6, "No bootable SCSI disks found");
    }

    gfx_draw_text(page->x, dd_r.y + 3, "Menu timeout:");
    ui_w_dropdown_draw(&dd_r, &g_to_dd);

    draw_boot_check(page->x, y_skip, "Skip boot menu",
                    (g_cfg.flags & BOOTCFG_FLAG_SKIP_MENU) ? 1 : 0);
    gfx_draw_text(page->x + 18, y_skip + 15, "Hold Space or Option at boot to show.");

    draw_boot_check(page->x, y_verbose, "Show boot logs on startup",
                    (g_cfg.flags & BOOTCFG_FLAG_VERBOSE) ? 1 : 0);
    gfx_draw_text(page->x + 18, y_verbose + 15, "Disables loading screen (or hold V).");

    if (g_status[0])
        gfx_draw_text(page->x, y_status, g_status);
}

void settings_boot_draw_overlay(const gfx_rect_t *page)
{
    gfx_rect_t list_r, dd_r;
    int y_skip, y_verbose, y_status;

    if (!g_to_dd.open)
        return;
    boot_geom(page, &list_r, &dd_r, &y_skip, &y_verbose, &y_status);
    ui_w_dropdown_draw_popup(&dd_r, &g_to_dd);
}

int settings_boot_overlay_open(void)
{
    return g_to_dd.open ? 1 : 0;
}

int settings_boot_event(const gfx_rect_t *page, const ui_event_t *ev)
{
    gfx_rect_t list_r, dd_r;
    int y_skip, y_verbose, y_status;
    int was_open;
    int16_t old_sel;

    boot_ensure_loaded();
    boot_geom(page, &list_r, &dd_r, &y_skip, &y_verbose, &y_status);

    /* Timeout dropdown (takes priority when open or swallowing MOUSE_UP) */
    was_open = g_to_dd.open;
    old_sel = g_to_dd.selected;
    if (ui_w_dropdown_event(&dd_r, &g_to_dd, ev)) {
        if (g_to_dd.selected != old_sel &&
            g_to_dd.selected >= 0 && g_to_dd.selected < 6) {
            g_cfg.timeout_sec = g_timeout_secs[g_to_dd.selected];
            save_bootcfg();
        }
        return 1;
    }
    if (was_open)
        return 1;

    /* Default startup disk list */
    if (g_ndevs > 0) {
        old_sel = g_dev_list.selected;
        if (ui_w_list_event(&list_r, &g_dev_list, ev)) {
            if (g_dev_list.selected != old_sel &&
                g_dev_list.selected >= 0 && g_dev_list.selected < g_ndevs) {
                g_cfg.last_scsi = g_devs[g_dev_list.selected].scsi_id;
                g_cfg.last_part_lba = g_devs[g_dev_list.selected].part_start;
                save_bootcfg();
            }
            return 1;
        }
    }

    /* Checkboxes */
    if (ev->type == UI_EV_MOUSE_UP &&
        ev->x >= page->x && ev->x < page->x + page->w) {
        if (ev->y >= y_skip && ev->y < y_skip + 16) {
            g_cfg.flags ^= BOOTCFG_FLAG_SKIP_MENU;
            save_bootcfg();
            return 1;
        }
        if (ev->y >= y_verbose && ev->y < y_verbose + 16) {
            g_cfg.flags ^= BOOTCFG_FLAG_VERBOSE;
            save_bootcfg();
            return 1;
        }
    }

    return 0;
}
