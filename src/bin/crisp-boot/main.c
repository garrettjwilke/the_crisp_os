/*
 * /bin/crisp-boot — the crisp OS graphical multi-OS bootloader
 *
 * Built on the shared crisp API (libcrisp.a). Scans /dev/sd6..sd0 for bootable
 * the crisp OS and Classic Mac OS HFS partitions, shows a graphical boot picker
 * when 2+ OSes are present (or Space/Option was held at startup, or --force is
 * passed), persists the last-booted OS to Block 31 of /dev/boot, and triggers
 * Stage 2's one-shot Mac ROM chainloader when booting Classic Mac OS.
 */
#include <crisp_user.h>
#include <crisp_help.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "syscall.h"
#include "../../boot/layout.h"

extern int32_t sys_call0(uint32_t num);
extern int32_t sys_call1(uint32_t num, uint32_t a1);

#define MAX_BOOT_ENTRIES 8
#define OS_CRISP         1
#define OS_MACOS         2

#define TIMER_COUNTDOWN  1
#define ROW_H            24

typedef struct {
    uint8_t  scsi_id;
    uint8_t  os_type;
    uint8_t  is_self;
    uint8_t  pad;
    uint32_t part_start;
    uint32_t part_size;
    uint32_t drv_start;
    uint16_t drv_blocks;
    uint16_t drv_entry;
    char     label[32];
} boot_entry_t;

static boot_entry_t g_entries[MAX_BOOT_ENTRIES];
static int g_count = 0;
static int g_sel = 0;
static int g_win = -1;
static int g_done = 0;
static int g_cancelled = 0;
static int g_countdown = 0;
static int g_force_mode = 0;
static int g_boot_card = 0;
static ui_button_t g_boot_btn = { "Boot", UI_W_DEFAULT, 0, 0 };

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
    if (pread(fd, sec, sizeof(sec), BOOTCFG_OFFSET) != (ssize_t)sizeof(sec)) {
        close(fd);
        return -1;
    }
    close(fd);

    if (be32(sec + 0) != BOOTCFG_MAGIC)
        return -1;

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

static int save_bootcfg(const bootcfg_t *cfg)
{
    uint8_t sec[512];
    int fd;

    memset(sec, 0, sizeof(sec));
    wr_be32(sec + 0,  BOOTCFG_MAGIC);
    wr_be16(sec + 4,  BOOTCFG_VERSION);
    wr_be16(sec + 6,  cfg->timeout_sec ? cfg->timeout_sec : 5);
    sec[8]  = cfg->next_action;
    sec[9]  = cfg->target_scsi;
    sec[10] = cfg->last_scsi;
    sec[11] = cfg->flags;
    wr_be32(sec + 12, cfg->last_part_lba);
    wr_be32(sec + 16, cfg->target_part);
    wr_be32(sec + 20, cfg->drv_start);
    wr_be16(sec + 24, cfg->drv_blocks);
    wr_be16(sec + 26, cfg->drv_entry);

    fd = open("/dev/boot", O_RDWR);
    if (fd < 0)
        return -1;
    if (lseek(fd, BOOTCFG_OFFSET, SEEK_SET) != BOOTCFG_OFFSET) {
        close(fd);
        return -1;
    }
    if (write(fd, sec, sizeof(sec)) != (ssize_t)sizeof(sec)) {
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

static void scan_boot_targets(int is_68020)
{
    static uint8_t sec[512];
    static uint8_t bb[1024];
    static uint8_t mdb[512];
    int id;

    g_count = 0;

    /* Scan in Mac ROM priority order: SCSI ID 6 down to 0 */
    for (id = 6; id >= 0 && g_count < MAX_BOOT_ENTRIES; id--) {
        char path[16];
        int fd;
        uint32_t drv_start = 0;
        uint16_t drv_blocks = 0;
        uint16_t drv_entry = 0;
        uint32_t pcount, i;

        snprintf(path, sizeof(path), "/dev/sd%d", id);
        fd = open(path, O_RDONLY);
        if (fd < 0)
            continue;

        /* Check Apple Driver Descriptor Map ('ER') */
        if (read_sectors(fd, 0, 1, sec) != 0 || sec[0] != 'E' || sec[1] != 'R') {
            close(fd);
            continue;
        }

        /* Extract default type-1 (Mac 68k) driver from DDM */
        {
            uint16_t dcnt = be16(sec + 16);
            uint16_t d;
            if (dcnt > 8)
                dcnt = 8;
            for (d = 0; d < dcnt; d++) {
                uint32_t off = 18U + (uint32_t)d * 8U;
                uint16_t dtype = be16(sec + off + 6);
                if (dtype == 1) {
                    drv_start  = be32(sec + off);
                    drv_blocks = be16(sec + off + 4);
                    break;
                }
            }
        }

        /* Read APM entry 1 to get partition count */
        if (read_sectors(fd, 1, 1, sec) != 0 || sec[0] != 'P' || sec[1] != 'M') {
            close(fd);
            continue;
        }
        pcount = be32(sec + 4);
        if (pcount > 16)
            pcount = 16;

        /* Pass 1: check Apple_Driver partition for exact pmBootEntry */
        for (i = 1; i <= pcount; i++) {
            if (read_sectors(fd, i, 1, sec) != 0 || sec[0] != 'P' || sec[1] != 'M')
                break;
            if (strncmp((const char *)(sec + 48), "Apple_Driver", 12) == 0 &&
                drv_start == 0) {
                drv_start  = be32(sec + 8);
                drv_blocks = (uint16_t)be32(sec + 12);
                drv_entry  = (uint16_t)be32(sec + 104);
            } else if (strncmp((const char *)(sec + 48), "Apple_Driver", 12) == 0 &&
                       be32(sec + 8) == drv_start) {
                drv_entry = (uint16_t)be32(sec + 104);
            }
        }

        /* Pass 2: inspect every Apple_HFS partition */
        for (i = 1; i <= pcount && g_count < MAX_BOOT_ENTRIES; i++) {
            uint32_t pstart, psize;
            const char *pname;
            int is_crisp = 0;

            if (read_sectors(fd, i, 1, sec) != 0 || sec[0] != 'P' || sec[1] != 'M')
                break;
            if (strncmp((const char *)(sec + 48), "Apple_HFS", 9) != 0)
                continue;

            pstart = be32(sec + 8);
            psize  = be32(sec + 12);
            pname  = (const char *)(sec + 16);

            /* Read boot blocks (0-1) and HFS MDB (2) */
            if (read_sectors(fd, pstart, 2, bb) != 0)
                continue;
            if (bb[0] != 'L' || bb[1] != 'K')
                continue;
            if (read_sectors(fd, pstart + 2, 1, mdb) != 0)
                continue;
            if (mdb[0] != 'B' || mdb[1] != 'D')
                continue;

            if (strncmp(pname, "the crisp boot", 14) == 0 ||
                (bb[0x8A + 2] == 'C' && bb[0x8A + 3] == 'R' &&
                 bb[0x8A + 4] == 'S' && bb[0x8A + 5] == 'P')) {
                is_crisp = 1;
            }

            if (is_crisp) {
                boot_entry_t *e = &g_entries[g_count++];
                memset(e, 0, sizeof(*e));
                e->scsi_id    = (uint8_t)id;
                e->os_type    = OS_CRISP;
                e->is_self    = 1;
                e->part_start = pstart;
                e->part_size  = psize;
                e->drv_start  = drv_start;
                e->drv_blocks = drv_blocks;
                e->drv_entry  = drv_entry;
                snprintf(e->label, sizeof(e->label), "the crisp OS (%s)",
                         is_68020 ? "68020" : "68000");
            } else if (be32(mdb + 92) != 0 && drv_blocks > 0) {
                /* Blessed Mac OS System Folder (drFndrInfo[0] != 0) */
                boot_entry_t *e = &g_entries[g_count++];
                uint8_t vlen = mdb[36];
                memset(e, 0, sizeof(*e));
                e->scsi_id    = (uint8_t)id;
                e->os_type    = OS_MACOS;
                e->is_self    = 0;
                e->part_start = pstart;
                e->part_size  = psize;
                e->drv_start  = drv_start;
                e->drv_blocks = drv_blocks;
                e->drv_entry  = drv_entry;
                if (vlen > 27)
                    vlen = 27;
                if (vlen > 0) {
                    memcpy(e->label, mdb + 37, vlen);
                    e->label[vlen] = '\0';
                } else {
                    strcpy(e->label, "Macintosh OS");
                }
            }
        }
        close(fd);
    }
}

static void layout(const gfx_rect_t *c, gfx_rect_t *list_r, gfx_rect_t *btn_r)
{
    int pad_x = g_boot_card ? 16 : 12;
    int list_top = g_boot_card ? 94 : 44;
    int bottom_pad = g_boot_card ? 14 : 10;
    int list_h = g_count * ROW_H + 4;
    int max_h = c->h - list_top - bottom_pad - 30;
    if (list_h < 52)
        list_h = 52;
    if (list_h > max_h)
        list_h = max_h;

    list_r->x = (int16_t)(c->x + pad_x);
    list_r->y = (int16_t)(c->y + list_top);
    list_r->w = (int16_t)(c->w - pad_x * 2);
    list_r->h = (int16_t)list_h;

    btn_r->w = 84;
    btn_r->h = 20;
    btn_r->x = (int16_t)(c->x + c->w - pad_x - btn_r->w);
    btn_r->y = (int16_t)(c->y + c->h - bottom_pad - btn_r->h);
}

static void draw_centered(int cx, int y, int font_id, const char *text)
{
    int w = gfx_measure_text_ex(text, -1, font_id, GFX_TEXT_NORMAL);
    gfx_draw_text_ex(cx - w / 2, y, text, -1, font_id, GFX_TEXT_NORMAL);
}

static void draw(void)
{
    gfx_rect_t c, list_r, btn_r;
    int i;

    if (ui_win_begin_draw(g_win) != 0)
        return;
    if (ui_win_content(g_win, &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }
    layout(&c, &list_r, &btn_r);

    do {
        gfx_rect_t fill = { 0, 0, c.w, c.h };
        char status[64];

        if (g_boot_card) {
            const gfx_icon_set_t *ic = ui_app_icon("crisp-desktop");
            int cx = c.x + c.w / 2;

            gfx_fill_rect(&fill, GFX_PAT_WHITE);
            gfx_box(&fill, GFX_BOX_DOUBLE, GFX_PAT_WHITE);
            if (ic)
                gfx_draw_icon_size(cx - 16, c.y + 16, ic, 32);
            draw_centered(cx, c.y + 56, UI_FONT_CHROME, "Select Startup Disk");
            draw_centered(cx, c.y + 76, UI_FONT_BODY,
                          "Choose an OS (Up/Down, 1-9, Enter, or click)");
        } else {
            gfx_fill_rect(&fill, GFX_PAT_WHITE);
            gfx_draw_header(c.x + 12, c.y + 8, "Select Startup Disk");
            gfx_draw_text(c.x + 12, c.y + 26,
                          "Choose an OS (Up/Down, 1-9, Enter, or click):");
        }

        /* Framed OS list box */
        gfx_fill_rect(&list_r, GFX_PAT_WHITE);
        gfx_frame_rect(&list_r);

        for (i = 0; i < g_count; i++) {
            gfx_rect_t row;
            char left[48];
            char right[24];
            int rw, rx, ty;

            row.x = (int16_t)(list_r.x + 2);
            row.y = (int16_t)(list_r.y + 2 + i * ROW_H);
            row.w = (int16_t)(list_r.w - 4);
            row.h = ROW_H;
            if (row.y + row.h > list_r.y + list_r.h - 1)
                break;

            snprintf(left, sizeof(left), "%d.  %s", i + 1, g_entries[i].label);
            snprintf(right, sizeof(right), "%s  SCSI %u",
                     g_entries[i].os_type == OS_CRISP ? "Crisp" : "Mac OS",
                     (unsigned)g_entries[i].scsi_id);

            ty = row.y + (ROW_H - 12) / 2;
            rw = gfx_measure_text(right);
            rx = row.x + row.w - rw - 8;

            if (i == g_sel) {
                gfx_fill_rect(&row, GFX_PAT_BLACK);
                gfx_draw_text_ex(row.x + 8, ty, left, -1,
                                 UI_FONT_BODY, GFX_TEXT_BOLD | GFX_TEXT_INVERT);
                gfx_draw_text_ex(rx, ty, right, -1,
                                 UI_FONT_BODY, GFX_TEXT_INVERT);
            } else {
                gfx_draw_bold(row.x + 8, ty, left);
                gfx_draw_text(rx, ty, right);
            }
        }

        if (g_countdown > 0)
            snprintf(status, sizeof(status), "Booting in %ds...", g_countdown);
        else
            snprintf(status, sizeof(status), "Press Enter or click Boot");

        gfx_draw_text(list_r.x, btn_r.y + 4, status);
        ui_w_button_draw(&btn_r, &g_boot_btn);
    } while (ui_win_more_draw(g_win));

    ui_win_end_draw();
}

static void cancel_countdown(void)
{
    if (g_countdown > 0) {
        g_countdown = 0;
        ui_timer_cancel(g_win, TIMER_COUNTDOWN);
    }
}

static int hit_row(const gfx_rect_t *list_r, int x, int y)
{
    int idx;
    if (x < list_r->x + 2 || x >= list_r->x + list_r->w - 2)
        return -1;
    if (y < list_r->y + 2 || y >= list_r->y + list_r->h - 2)
        return -1;
    idx = (y - (list_r->y + 2)) / ROW_H;
    if (idx < 0 || idx >= g_count)
        return -1;
    return idx;
}

int main(int argc, char **argv)
{
    sys_hwinfo_t hw;
    bootcfg_t cfg;
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa;
    int i, win_h;

    if (crisp_maybe_help(argc, argv, "crisp-boot"))
        return 0;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--force") == 0 || strcmp(argv[i], "-f") == 0)
            g_force_mode = 1;
    }

    memset(&hw, 0, sizeof(hw));
    (void)sys_call1(SYS_HWINFO, (uint32_t)(uintptr_t)&hw);

    /* Floppy boots skip the multi-OS picker unless explicitly forced */
    if (hw.boot_from_ramdisk && !g_force_mode)
        return 0;

    scan_boot_targets(hw.is_68020);
    if (g_count == 0)
        return 0;

    load_bootcfg(&cfg);

    /* Pre-select remembered default OS if still present */
    g_sel = 0;
    if (cfg.last_scsi != 0xFF) {
        for (i = 0; i < g_count; i++) {
            if (g_entries[i].scsi_id == cfg.last_scsi &&
                g_entries[i].part_start == cfg.last_part_lba) {
                g_sel = i;
                break;
            }
        }
    }

    /* Fast-boot with zero delay when only 1 OS is present or skip-menu is set
     * (unless Space/Option hotkey was held or --force was passed). */
    if (!g_force_mode && !hw.boot_menu_hotkey &&
        (g_count < 2 || (cfg.flags & BOOTCFG_FLAG_SKIP_MENU))) {
        const boot_entry_t *chosen = &g_entries[g_sel];
        if (chosen->os_type == OS_MACOS) {
            cfg.next_action = BOOT_ACT_MACOS;
            cfg.target_scsi = chosen->scsi_id;
            cfg.target_part = chosen->part_start;
            cfg.drv_start   = chosen->drv_start;
            cfg.drv_blocks  = chosen->drv_blocks;
            cfg.drv_entry   = chosen->drv_entry;
            save_bootcfg(&cfg);
            sys_call0(SYS_REBOOT);
        }
        return 0;
    }

    if (ui_init() != 0)
        return 0;
    ui_get_work_area(&wa);

    g_boot_card = (!g_force_mode && ui_is_owner());

    memset(&d, 0, sizeof(d));
    if (g_boot_card) {
        win_h = 94 + (g_count * ROW_H + 4) + 46;
        if (win_h < 196)
            win_h = 196;
        if (win_h > wa.h - 16)
            win_h = wa.h - 16;
        d.type  = UI_WIN_OVERLAY;
        d.flags = UI_WF_CUSTOM | UI_WF_NO_MARGIN;
        d.w = 320;
        d.h = (int16_t)win_h;
    } else {
        win_h = 24 + 44 + (g_count * ROW_H + 4) + 46;
        if (win_h < 180)
            win_h = 180;
        if (win_h > wa.h - 16)
            win_h = wa.h - 16;
        d.type  = UI_WIN_SETTINGS;
        d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_MOVABLE |
                  UI_WF_BORDER | UI_WF_SHADOW;
        if (g_force_mode)
            d.flags |= UI_WF_CLOSE_BTN;
        d.w = 376;
        d.h = (int16_t)win_h;
        d.title = "the crisp bootloader";
    }
    if (d.w > wa.w - 16)
        d.w = (int16_t)(wa.w - 16);
    d.x = (int16_t)(wa.x + (wa.w - d.w) / 2);
    d.y = (int16_t)(wa.y + (wa.h - d.h) / 2);

    g_win = ui_win_create(&d);
    if (g_win < 0) {
        ui_shutdown();
        return 0;
    }

    /* Start 5s countdown unless user explicitly opened picker with --force or hotkey */
    if (!g_force_mode && !hw.boot_menu_hotkey) {
        g_countdown = (int)cfg.timeout_sec;
        ui_timer_set(g_win, TIMER_COUNTDOWN, 1000);
    }

    draw();

    while (!g_done) {
        gfx_rect_t c, list_r, btn_r;
        int rc = ui_wait_event(&ev);
        if (rc <= 0)
            continue;

        if (ev.type == UI_EV_REDRAW) {
            draw();
            continue;
        }
        if (ev.type == UI_EV_CLOSE && g_force_mode) {
            g_cancelled = 1;
            g_done = 1;
            continue;
        }
        if (ev.type == UI_EV_TIMER && ev.key == TIMER_COUNTDOWN) {
            if (g_countdown > 1) {
                g_countdown--;
                ui_timer_set(g_win, TIMER_COUNTDOWN, 1000);
                draw();
            } else if (g_countdown == 1) {
                g_countdown = 0;
                g_done = 1;
            }
            continue;
        }
        if (ev.type == UI_EV_KEY) {
            if (ev.key == UI_KEY_UP) {
                cancel_countdown();
                if (g_sel > 0)
                    g_sel--;
                else
                    g_sel = g_count - 1;
                draw();
            } else if (ev.key == UI_KEY_DOWN) {
                cancel_countdown();
                g_sel = (g_sel + 1) % g_count;
                draw();
            } else if (ev.key == '\r' || ev.key == '\n') {
                cancel_countdown();
                g_done = 1;
            } else if (ev.key == 27) {
                if (g_force_mode) {
                    g_cancelled = 1;
                    g_done = 1;
                } else {
                    cancel_countdown();
                    draw();
                }
            } else if (ev.key >= '1' && ev.key <= '9') {
                int idx = (int)(ev.key - '1');
                if (idx < g_count) {
                    cancel_countdown();
                    g_sel = idx;
                    g_done = 1;
                }
            }
            continue;
        }

        if (ui_win_content(g_win, &c) == 0) {
            layout(&c, &list_r, &btn_r);
            if (ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_DOUBLE_CLICK) {
                int idx = hit_row(&list_r, ev.x, ev.y);
                if (idx >= 0) {
                    cancel_countdown();
                    g_sel = idx;
                    if (ev.type == UI_EV_DOUBLE_CLICK)
                        g_done = 1;
                    else
                        draw();
                    continue;
                }
            }
            if (ui_w_button_event(&btn_r, &g_boot_btn, &ev) == 2) {
                cancel_countdown();
                g_done = 1;
                continue;
            }
            if (ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_UP)
                draw();
        }
    }

    ui_timer_cancel(g_win, TIMER_COUNTDOWN);
    if (!g_boot_card)
        ui_win_destroy(g_win);
    ui_shutdown();

    if (g_cancelled)
        return 0;

    {
        const boot_entry_t *chosen = &g_entries[g_sel];
        int changed = (cfg.last_scsi != chosen->scsi_id ||
                       cfg.last_part_lba != chosen->part_start);

        cfg.last_scsi     = chosen->scsi_id;
        cfg.last_part_lba = chosen->part_start;

        if (chosen->os_type == OS_MACOS) {
            cfg.next_action = BOOT_ACT_MACOS;
            cfg.target_scsi = chosen->scsi_id;
            cfg.target_part = chosen->part_start;
            cfg.drv_start   = chosen->drv_start;
            cfg.drv_blocks  = chosen->drv_blocks;
            cfg.drv_entry   = chosen->drv_entry;
            save_bootcfg(&cfg);
            sys_call0(SYS_REBOOT);
        } else {
            cfg.next_action = BOOT_ACT_NONE;
            if (changed)
                save_bootcfg(&cfg);
        }
    }

    return 0;
}
