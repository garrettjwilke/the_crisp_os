/*
 * /bin/desktop — corner-activated Status Panel
 *
 * Replaces a traditional menu bar with a crisp tabbed overlay card
 * spawned by clicking the configured screen corner (default Top-Left)
 * or pressing the configured Cmd+<key> shortcut.
 */
#include "desktop.h"
#include <crisp_user.h>
#include <crisp_net.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>

#define PANEL_W          264
#define PANEL_H          242
#define PANEL_MAX_APPS   4
#define PANEL_QUICK_MAX  5

enum {
    PTAB_QUICK = 0,
    PTAB_SYSTEM,
    PTAB_APPS
};

typedef struct {
    uint16_t pid;
    char     app[16];
    int      nopts;
    crisp_app_panel_opt_t opts[CRISP_APP_PANEL_MAX];
} app_panel_entry_t;

int g_panel;
int g_nub;

void panel_toggle(void);

static ui_tabs_t g_tabs;
static const char *g_tab_labels[3];

static char g_pins[CRISP_PANEL_PIN_MAX][CRISP_PANEL_ID_MAX];
static int  g_npins;

static app_panel_entry_t g_app_panels[PANEL_MAX_APPS];
static int g_napp_panels;

/* Live status cache */
static char g_clock_str[24];
static char g_net_badge[12];
static char g_net_line[40];
static int  g_net_present;
static int  g_net_up;
static char g_cpu_line[40];
static char g_ram_line[44];
static char g_disk_line[44];
static ui_progress_t g_ram_bar;
static uint32_t g_last_ticks;
static uint32_t g_last_busy;

/* Installed dynamic service status (e.g. SSH when /apps/bin/sshd exists) */
static int  g_svc_installed;
static int  g_svc_running;
static char g_svc_id[24];
static char g_svc_title[16];
static char g_svc_line[40];

static void refresh_installed_service(const sys_procinfo_t *procs, int nproc)
{
    static const char *const dirs[2] = { "/apps/etc/settings", "/etc/settings" };
    int di, i;

    g_svc_installed = 0;
    g_svc_running = 0;
    g_svc_id[0] = '\0';
    g_svc_title[0] = '\0';
    g_svc_line[0] = '\0';

    for (di = 0; di < 2 && !g_svc_installed; di++) {
        DIR *d = opendir(dirs[di]);
        struct dirent *de;
        if (!d)
            continue;
        while ((de = readdir(d)) != NULL && !g_svc_installed) {
            size_t nlen = strlen(de->d_name);
            char full[256], line[160];
            char id[24], title[16], binary[96], svc[24];
            FILE *fp;
            struct stat st;

            if (nlen < 6 || strcmp(de->d_name + nlen - 5, ".conf") != 0)
                continue;
            snprintf(full, sizeof(full), "%s/%s", dirs[di], de->d_name);
            fp = fopen(full, "r");
            if (!fp)
                continue;
            id[0] = title[0] = binary[0] = svc[0] = '\0';
            while (fgets(line, (int)sizeof(line), fp)) {
                size_t ln = strlen(line);
                char *eq;
                while (ln > 0 && (line[ln - 1] == '\n' || line[ln - 1] == '\r' || line[ln - 1] == ' '))
                    line[--ln] = '\0';
                if (!line[0] || line[0] == '#')
                    continue;
                eq = strchr(line, '=');
                if (!eq)
                    continue;
                *eq++ = '\0';
                if (strcmp(line, "id") == 0) strncpy(id, eq, sizeof(id) - 1);
                else if (strcmp(line, "title") == 0) strncpy(title, eq, sizeof(title) - 1);
                else if (strcmp(line, "binary") == 0) strncpy(binary, eq, sizeof(binary) - 1);
                else if (strcmp(line, "service") == 0) strncpy(svc, eq, sizeof(svc) - 1);
            }
            fclose(fp);
            if (!id[0] || !title[0] || !binary[0] || stat(binary, &st) != 0)
                continue;
            if (!svc[0]) {
                const char *bn = strrchr(binary, '/');
                strncpy(svc, bn ? (bn + 1) : binary, sizeof(svc) - 1);
            }
            g_svc_installed = 1;
            strncpy(g_svc_id, id, sizeof(g_svc_id) - 1);
            strncpy(g_svc_title, title, sizeof(g_svc_title) - 1);
            for (i = 0; i < nproc; i++) {
                if (strcmp(procs[i].name, svc) == 0 && procs[i].state != 4) {
                    g_svc_running = 1;
                    break;
                }
            }
            snprintf(g_svc_line, sizeof(g_svc_line), "%s: %s",
                     g_svc_title, g_svc_running ? "Running" : "Stopped");
        }
        closedir(d);
    }
}

static const char *const g_wall_short[] = {
    "White", "Black", "Gray", "LtGray", "DkGray",
    "Stripe", "Diag", "Dots", "Wave", "Brick", "Tile"
};

static const char *const g_mouse_labs[] = {
    "Slow", "Normal", "Fast", "Faster"
};

static const char *const g_dbl_labs[] = {
    "None", "Shade", "Max"
};

int panel_is_open(void)
{
    return g_panel > 0;
}

static int panel_nub_sz(void)
{
    return (g_prefs.panel_indicator_size == CRISP_PANEL_NUB_SMALL)
        ? CRISP_PANEL_NUB_SMALL
        : CRISP_PANEL_NUB_BIG;
}

int panel_hit_indicator(const gfx_rect_t *c, int x, int y)
{
    int sz;

    if (!c || g_prefs.panel_corner == CRISP_PANEL_OFF)
        return 0;
    sz = panel_nub_sz();
    switch (g_prefs.panel_corner) {
    case CRISP_PANEL_TL:
        return x >= 0 && x < sz && y >= 0 && y < sz;
    case CRISP_PANEL_TR:
        return x >= c->w - sz && x < c->w && y >= 0 && y < sz;
    case CRISP_PANEL_BL:
        return x >= 0 && x < sz && y >= c->h - sz && y < c->h;
    case CRISP_PANEL_BR:
        return x >= c->w - sz && x < c->w && y >= c->h - sz && y < c->h;
    default:
        return 0;
    }
}

static void panel_draw_nub_icon(const gfx_icon_t *icon, int right, int bottom)
{
    int x, y;

    if (!icon || !icon->bits || !icon->mask || icon->w == 0 || icon->h == 0)
        return;
    for (y = 0; y < (int)icon->h; y++) {
        for (x = 0; x < (int)icon->w; x++) {
            int bit = 7 - (x & 7);
            int byte = y * (int)icon->stride + (x >> 3);
            int dx = right ? ((int)icon->w - 1 - x) : x;
            int dy = bottom ? ((int)icon->h - 1 - y) : y;
            gfx_rect_t px;

            if ((icon->mask[byte] & (1 << bit)) == 0)
                continue;
            if (icon->bits[byte] & (1 << bit)) {
                gfx_hline(dx, dy, 1);
            } else {
                px.x = (int16_t)dx;
                px.y = (int16_t)dy;
                px.w = 1;
                px.h = 1;
                gfx_fill_rect(&px, GFX_PAT_WHITE);
            }
        }
    }
}

void panel_draw_indicator(const gfx_rect_t *c)
{
    const gfx_icon_t *icon;
    int right, bottom;

    if (!c || !g_prefs.panel_indicator || g_prefs.panel_corner == CRISP_PANEL_OFF)
        return;

    right = (g_prefs.panel_corner == CRISP_PANEL_TR ||
             g_prefs.panel_corner == CRISP_PANEL_BR);
    bottom = (g_prefs.panel_corner == CRISP_PANEL_BL ||
              g_prefs.panel_corner == CRISP_PANEL_BR);
    {
        const gfx_icon_set_t *set = ui_app_icon("panel_nub");
        if (!set)
            return;
        icon = (panel_nub_sz() <= CRISP_PANEL_NUB_SMALL)
            ? (set->small ? set->small : set->large)
            : (set->large ? set->large : set->small);
    }
    panel_draw_nub_icon(icon, right, bottom);
}

void panel_nub_close(void)
{
    if (g_nub > 0) {
        ui_win_destroy(g_nub);
        g_nub = 0;
    }
}

void panel_nub_sync(void)
{
    ui_win_desc_t d;
    gfx_rect_t geom;
    int sz;
    int x = 0;
    int y = 0;

    if (g_prefs.panel_corner == CRISP_PANEL_OFF || !g_prefs.panel_indicator) {
        panel_nub_close();
        return;
    }

    sz = panel_nub_sz();
    if (g_prefs.panel_corner == CRISP_PANEL_TR ||
        g_prefs.panel_corner == CRISP_PANEL_BR)
        x = (int)g_fb.width - sz;
    if (g_prefs.panel_corner == CRISP_PANEL_BL ||
        g_prefs.panel_corner == CRISP_PANEL_BR)
        y = (int)g_fb.height - sz;

    geom.x = (int16_t)x;
    geom.y = (int16_t)y;
    geom.w = (int16_t)sz;
    geom.h = (int16_t)sz;

    if (g_nub > 0) {
        ui_win_set_geom(g_nub, &geom);
        ui_win_invalidate(g_nub, 0);
        return;
    }

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_OVERLAY;
    d.flags = UI_WF_CUSTOM | UI_WF_NO_ACTIVATE | UI_WF_NO_MARGIN |
              UI_WF_CONFINED | UI_WF_HUD;
    d.x = geom.x;
    d.y = geom.y;
    d.w = geom.w;
    d.h = geom.h;
    d.min_w = (int16_t)sz;
    d.min_h = (int16_t)sz;
    g_nub = ui_win_create(&d);
}

void panel_nub_draw(void)
{
    gfx_rect_t c;

    if (g_nub <= 0)
        return;
    if (ui_win_begin_draw(g_nub) != 0)
        return;
    if (ui_win_content(g_nub, &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }
    do {
        panel_draw_indicator(&c);
    } while (ui_win_more_draw(g_nub));
    ui_win_end_draw();
}

void panel_nub_event(const ui_event_t *ev)
{
    if (!ev || ev->win != (uint16_t)g_nub)
        return;
    if (ev->type == UI_EV_MOUSE_DOWN)
        panel_toggle();
}

static void refresh_app_panels(void)
{
    ui_win_info_t wins[16];
    int n, i, j;

    g_napp_panels = 0;
    n = ui_session_list(wins, 16);
    if (n < 0)
        n = 0;
    for (i = 0; i < n && g_napp_panels < PANEL_MAX_APPS; i++) {
        int dup = 0;
        app_panel_entry_t *e;
        int nopts;

        if (!wins[i].pid)
            continue;
        for (j = 0; j < g_napp_panels; j++) {
            if (g_app_panels[j].pid == wins[i].pid) {
                dup = 1;
                break;
            }
        }
        if (dup)
            continue;
        e = &g_app_panels[g_napp_panels];
        memset(e, 0, sizeof(*e));
        nopts = crisp_app_panel_read(wins[i].pid, e->app, sizeof(e->app),
                                     e->opts, CRISP_APP_PANEL_MAX);
        if (nopts <= 0)
            continue;
        e->pid = wins[i].pid;
        e->nopts = nopts;
        if (!e->app[0])
            strncpy(e->app, wins[i].app[0] ? wins[i].app : "App",
                    sizeof(e->app) - 1);
        g_napp_panels++;
    }

    g_tab_labels[0] = "Quick";
    g_tab_labels[1] = "System";
    if (g_napp_panels == 1)
        g_tab_labels[2] = g_app_panels[0].app;
    else
        g_tab_labels[2] = "Apps";
    g_tabs.labels = g_tab_labels;
    g_tabs.count = (int16_t)(g_napp_panels > 0 ? 3 : 2);
    if (g_tabs.selected >= g_tabs.count)
        g_tabs.selected = PTAB_QUICK;
}

void panel_refresh(void)
{
    time_t now;
    struct tm *tm;
    sys_netif_info_t ni;
    sys_procinfo_t procs[16];
    sys_meminfo_t mi;
    struct statfs sfs;
    uint32_t ticks, busy = 0;
    int nproc, i;

    /* Reload pinned settings */
    g_npins = crisp_panel_pins_load(g_pins, CRISP_PANEL_PIN_MAX);
    if (g_npins < 0)
        g_npins = 0;

    /* Clock */
    now = time(NULL);
    tm = localtime(&now);
    if (tm && strftime(g_clock_str, sizeof(g_clock_str), "%H:%M  %b %d", tm) > 0)
        ;
    else
        strcpy(g_clock_str, "--:--");

    /* Network */
    memset(&ni, 0, sizeof(ni));
    if (net_info(&ni) == 0) {
        char ip[20];
        g_net_present = ni.present ? 1 : 0;
        g_net_up = (ni.present && ni.link && ni.up) ? 1 : 0;
        if (g_net_up) {
            strcpy(g_net_badge, "NET up");
            net_format_ip(ni.ip, ip, sizeof(ip));
            snprintf(g_net_line, sizeof(g_net_line), "Net: %s",
                     ni.ip ? ip : "link up");
        } else if (ni.present) {
            strcpy(g_net_badge, "NET dn");
            strcpy(g_net_line, "Net: link down");
        } else {
            strcpy(g_net_badge, "NET --");
            strcpy(g_net_line, "Net: no adapter");
        }
    } else {
        g_net_present = 0;
        g_net_up = 0;
        strcpy(g_net_badge, "NET --");
        strcpy(g_net_line, "Net: unavailable");
    }

    /* System stats */
    ticks = get_ticks();
    nproc = crisp_proc_list(procs, 16);
    if (nproc < 0)
        nproc = 0;
    for (i = 0; i < nproc; i++)
        busy += procs[i].ticks;
    if (g_last_ticks > 0 && ticks > g_last_ticks) {
        uint32_t dt = ticks - g_last_ticks;
        uint32_t db = busy > g_last_busy ? busy - g_last_busy : 0;
        uint32_t pct = dt ? (db * 100U) / dt : 0;
        if (pct > 100)
            pct = 100;
        snprintf(g_cpu_line, sizeof(g_cpu_line), "CPU: %lu%% busy  (%d procs)",
                 (unsigned long)pct, nproc);
    } else {
        snprintf(g_cpu_line, sizeof(g_cpu_line), "CPU: --%%  (%d procs)", nproc);
    }
    g_last_ticks = ticks;
    g_last_busy = busy;

    memset(&mi, 0, sizeof(mi));
    meminfo(&mi);
    g_ram_bar.max = (int32_t)(mi.total_bytes ? mi.total_bytes : 1);
    g_ram_bar.value = (int32_t)mi.used_bytes;
    snprintf(g_ram_line, sizeof(g_ram_line), "RAM: %lu / %lu KB",
             (unsigned long)(mi.used_bytes / 1024UL),
             (unsigned long)(mi.total_bytes / 1024UL));

    memset(&sfs, 0, sizeof(sfs));
    if (statfs("/", &sfs) == 0) {
        snprintf(g_disk_line, sizeof(g_disk_line), "Disk /: %lu / %lu blks",
                 (unsigned long)(sfs.f_blocks - sfs.f_bfree),
                 (unsigned long)sfs.f_blocks);
    } else {
        strcpy(g_disk_line, "Disk /: unavailable");
    }

    /* Installed dynamic service status (e.g. SSH) */
    refresh_installed_service(procs, nproc);

    /* Dynamic open-app panel options */
    refresh_app_panels();
}

void panel_close(void)
{
    if (g_panel > 0) {
        ui_timer_cancel(g_panel, DESK_TIMER_PANEL);
        ui_win_destroy(g_panel);
        g_panel = 0;
    }
}

void panel_open(void)
{
    ui_win_desc_t d;
    int x = 6, y = 6;
    int corner = g_prefs.panel_corner;
    int bot_pad;

    if (g_panel > 0)
        return;
    if (launch_is_open())
        launch_close();

    if (corner == CRISP_PANEL_OFF)
        corner = CRISP_PANEL_TL;

    bot_pad = (!dock_is_hidden() && g_dock > 0) ? (dock_height() + 8) : 6;
    if (corner == CRISP_PANEL_TR || corner == CRISP_PANEL_BR)
        x = (int)g_fb.width - PANEL_W - 6;
    if (corner == CRISP_PANEL_BL || corner == CRISP_PANEL_BR)
        y = (int)g_fb.height - PANEL_H - bot_pad;
    if (x < 4) x = 4;
    if (y < 4) y = 4;

    memset(&g_tabs, 0, sizeof(g_tabs));
    g_last_ticks = 0;
    g_last_busy = 0;
    panel_refresh();

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_OVERLAY;
    d.x = (int16_t)x;
    d.y = (int16_t)y;
    d.w = PANEL_W;
    d.h = PANEL_H;
    g_panel = ui_win_create(&d);
    if (g_panel > 0)
        ui_timer_set(g_panel, DESK_TIMER_PANEL, 1000);
}

void panel_toggle(void)
{
    if (g_panel > 0)
        panel_close();
    else
        panel_open();
}

/* ---- Pinned quick-setting lookup & mutation ---- */

static const crisp_panel_setting_t *find_catalog(const char *id)
{
    const crisp_panel_setting_t *cat = 0;
    int n = crisp_panel_settings_catalog(&cat);
    int i;
    for (i = 0; i < n; i++) {
        if (strcmp(cat[i].id, id) == 0)
            return &cat[i];
    }
    return 0;
}

static int setting_toggle_val(const char *id)
{
    if (strcmp(id, "dock_autohide") == 0)
        return g_prefs.dock_autohide;
    if (strcmp(id, "dock_icon") == 0)
        return g_prefs.dock_icon == CRISP_DOCK_ICON_16;
    if (strcmp(id, "title_side") == 0)
        return g_prefs.title_side;
    return 0;
}

static const char *setting_cycle_text(const char *id)
{
    if (strcmp(id, "theme") == 0) {
        return g_prefs.theme_name[0] ? g_prefs.theme_name : "Custom";
    }
    if (strcmp(id, "wallpaper") == 0) {
        if (strncmp(g_prefs.desktop_pat, "custom:", 7) == 0 && g_prefs.desktop_pat[7])
            return g_prefs.desktop_pat + 7;
        int v = g_prefs.wallpaper;
        if (v < 0 || v >= GFX_PAT_COUNT) v = 0;
        return g_wall_short[v];
    }
    if (strcmp(id, "mouse_speed") == 0) {
        int v = g_prefs.mouse_speed;
        if (v < 0 || v > 3) v = 1;
        return g_mouse_labs[v];
    }
    if (strcmp(id, "title_dbl") == 0) {
        int v = g_prefs.title_dbl;
        if (v < 0 || v > 2) v = 0;
        return g_dbl_labs[v];
    }
    return "?";
}

static void setting_activate(const char *id)
{
    int dirty = 0;

    if (strcmp(id, "theme") == 0) {
        char themes[24][CRISP_THEME_NAME_MAX];
        int nt = crisp_theme_list(themes, 24);
        if (nt > 0) {
            int cur = -1, next, i;
            crisp_theme_t th;
            for (i = 0; i < nt; i++) {
                if (strcmp(themes[i], g_prefs.theme_name) == 0) {
                    cur = i;
                    break;
                }
            }
            next = (cur + 1) % nt;
            if (crisp_theme_load(themes[next], &th) == 0) {
                crisp_theme_to_prefs(&th, &g_prefs);
                dirty = 1;
            }
        }
    } else if (strcmp(id, "dock_autohide") == 0) {
        g_prefs.dock_autohide = !g_prefs.dock_autohide;
        dirty = 1;
    } else if (strcmp(id, "dock_icon") == 0) {
        if (g_prefs.dock_icon == CRISP_DOCK_ICON_16) {
            char pins[CRISP_DOCK_MAX][CRISP_APP_PATH];
            int np = crisp_dock_load(pins, CRISP_DOCK_MAX);
            if (np > CRISP_DOCK_MAX_32) {
                char msg[80];
                snprintf(msg, sizeof(msg),
                         "Remove %d dock item%s to switch to 32x32.",
                         np - CRISP_DOCK_MAX_32,
                         (np - CRISP_DOCK_MAX_32) == 1 ? "" : "s");
                ui_alert("Dock Too Full", msg);
                return;
            }
            g_prefs.dock_icon = CRISP_DOCK_ICON_32;
        } else {
            g_prefs.dock_icon = CRISP_DOCK_ICON_16;
        }
        dirty = 1;
    } else if (strcmp(id, "title_side") == 0) {
        g_prefs.title_side = !g_prefs.title_side;
        dirty = 1;
    } else if (strcmp(id, "wallpaper") == 0) {
        g_prefs.wallpaper = (g_prefs.wallpaper + 1) % GFX_PAT_COUNT;
        snprintf(g_prefs.desktop_pat, sizeof(g_prefs.desktop_pat), "%d", g_prefs.wallpaper);
        dirty = 1;
    } else if (strcmp(id, "mouse_speed") == 0) {
        g_prefs.mouse_speed = (g_prefs.mouse_speed + 1) % 4;
        dirty = 1;
    } else if (strcmp(id, "title_dbl") == 0) {
        g_prefs.title_dbl = (g_prefs.title_dbl + 1) % 3;
        dirty = 1;
    } else if (strcmp(id, "sound_beep") == 0) {
        crisp_beep();
    }

    if (dirty) {
        crisp_desk_prefs_save(&g_prefs);
        desk_prefs_reload(1);
    }
}

/* ---- Layout helpers ---- */

static void header_rects(const gfx_rect_t *c, gfx_rect_t *cfg_r, gfx_rect_t *close_r)
{
    close_r->w = 18;
    close_r->h = 16;
    close_r->x = (int16_t)(c->w - 22);
    close_r->y = 3;

    cfg_r->w = 30;
    cfg_r->h = 16;
    cfg_r->x = (int16_t)(close_r->x - 34);
    cfg_r->y = 3;
}

static void tabs_rect(const gfx_rect_t *c, gfx_rect_t *r)
{
    r->x = 6;
    r->y = 25;
    r->w = (int16_t)(c->w - 12);
    r->h = 18;
}

static void footer_rects(const gfx_rect_t *c, gfx_rect_t *quit_r,
                         gfx_rect_t *reboot_r, gfx_rect_t *power_r)
{
    int bw = (c->w - 16 - 12) / 3;
    int y = c->h - 22;

    quit_r->x = 8;
    quit_r->y = (int16_t)y;
    quit_r->w = (int16_t)bw;
    quit_r->h = 18;

    reboot_r->x = (int16_t)(8 + bw + 6);
    reboot_r->y = (int16_t)y;
    reboot_r->w = (int16_t)bw;
    reboot_r->h = 18;

    power_r->x = (int16_t)(8 + 2 * (bw + 6));
    power_r->y = (int16_t)y;
    power_r->w = (int16_t)(c->w - 8 - power_r->x);
    power_r->h = 18;
}

static void panel_request_power(int action)
{
    ui_win_info_t wins[16];
    int n, i;

    panel_close();
    n = ui_session_list(wins, 16);
    for (i = 0; i < n; i++) {
        if (wins[i].state_flags & UI_WINFO_UNSAVED) {
            ui_win_power_notify(wins[i].id, action);
            return;
        }
    }
    if (action == UI_POWER_REBOOT) {
        if (!ui_sys_confirm("Reboot", "Are you sure you want to reboot?",
                            "Reboot", "Cancel")) {
            desk_redraw_now();
            return;
        }
        crisp_reboot();
    } else {
        if (!ui_sys_confirm("Shut Down", "Are you sure you want to shut down?",
                            "Shut Down", "Cancel")) {
            desk_redraw_now();
            return;
        }
        crisp_poweroff();
    }
}

static const struct {
    const char *label;
    const char *path;
    const char *name;
} g_shortcuts[] = {
    { "Term",  "/bin/crisp-terminal",  "crisp-terminal"  },
    { "Files", "/bin/crisp-files",     "crisp-files"     },
    { "Edit",  "/bin/crisp-text-edit", "crisp-text-edit" },
    { "Mon",   "/bin/crisp-monitor",   "crisp-monitor"   }
};

/* ---- Drawing ---- */

static void draw_quick_tab(const gfx_rect_t *c)
{
    int i, y = 48;
    int shown = 0;
    gfx_rect_t r;

    for (i = 0; i < g_npins && shown < PANEL_QUICK_MAX; i++) {
        const crisp_panel_setting_t *s = find_catalog(g_pins[i]);
        if (!s)
            continue;
        if (s->kind == CRISP_POPT_TOGGLE) {
            ui_checkbox_t cb;
            memset(&cb, 0, sizeof(cb));
            cb.label = s->label;
            cb.checked = setting_toggle_val(s->id) ? 1 : 0;
            r.x = 8;
            r.y = (int16_t)y;
            r.w = 12;
            r.h = 12;
            ui_w_checkbox_draw(&r, &cb);
        } else if (s->kind == CRISP_POPT_CYCLE) {
            char valbuf[24];
            gfx_draw_text(8, y + 1, s->label);
            snprintf(valbuf, sizeof(valbuf), "%s >", setting_cycle_text(s->id));
            r.x = (int16_t)(c->w - 92);
            r.y = (int16_t)(y - 1);
            r.w = 84;
            r.h = 15;
            ui_draw_button(&r, valbuf, 0);
        } else {
            gfx_draw_text(8, y + 1, s->label);
            r.x = (int16_t)(c->w - 64);
            r.y = (int16_t)(y - 1);
            r.w = 56;
            r.h = 15;
            ui_draw_button(&r, "Run", 0);
        }
        y += 18;
        shown++;
    }
    if (shown == 0)
        gfx_draw_text(8, y, "No quick settings pinned.");

    /* Network strip */
    gfx_hline(6, 144, c->w - 12);
    gfx_draw_text(8, 151, g_net_line);
    if (g_net_present) {
        r.x = (int16_t)(c->w - 50);
        r.y = 148;
        r.w = 42;
        r.h = 16;
        ui_draw_button(&r, "DHCP", 0);
    }

    /* Quick app shortcuts */
    gfx_hline(6, 169, c->w - 12);
    {
        int bw = (c->w - 16 - 3 * 4) / 4;
        for (i = 0; i < 4; i++) {
            r.x = (int16_t)(8 + i * (bw + 4));
            r.y = 175;
            r.w = (int16_t)bw;
            r.h = 18;
            ui_draw_button(&r, g_shortcuts[i].label, 0);
        }
    }
}

static void draw_system_tab(const gfx_rect_t *c)
{
    gfx_rect_t bar, btn;
    int y = 50;

    gfx_draw_bold(8, y, "System Status");
    y += 18;
    gfx_draw_text(8, y, g_cpu_line);
    y += 18;
    gfx_draw_text(8, y, g_ram_line);
    y += 16;
    bar.x = 8;
    bar.y = (int16_t)y;
    bar.w = (int16_t)(c->w - 16);
    bar.h = 12;
    ui_w_progress_draw(&bar, &g_ram_bar);
    y += 20;
    gfx_draw_text(8, y, g_disk_line);
    y += 18;
    gfx_draw_text(8, y, g_net_line);
    if (g_svc_installed) {
        gfx_rect_t sbtn;
        y += 18;
        gfx_draw_text(8, y + 2, g_svc_line);
        sbtn.w = 78;
        sbtn.h = 16;
        sbtn.x = (int16_t)(c->w - sbtn.w - 8);
        sbtn.y = (int16_t)(y - 1);
        ui_draw_button(&sbtn, "Settings", 0);
    }

    btn.x = 8;
    btn.y = (int16_t)(c->h - 50);
    btn.w = 104;
    btn.h = 18;
    ui_draw_button(&btn, "Open Monitor", 0);
}

static void draw_apps_tab(const gfx_rect_t *c)
{
    int i, j, y = 48;
    gfx_rect_t r;

    if (g_napp_panels <= 0) {
        gfx_draw_text(8, y, "No open app options.");
        return;
    }
    for (i = 0; i < g_napp_panels && y < c->h - 44; i++) {
        app_panel_entry_t *e = &g_app_panels[i];
        gfx_draw_bold(8, y, e->app);
        y += 15;
        for (j = 0; j < e->nopts && y < c->h - 42; j++) {
            crisp_app_panel_opt_t *o = &e->opts[j];
            if (o->kind == CRISP_POPT_TOGGLE) {
                ui_checkbox_t cb;
                memset(&cb, 0, sizeof(cb));
                cb.label = o->label;
                cb.checked = o->value ? 1 : 0;
                r.x = 12;
                r.y = (int16_t)y;
                r.w = 12;
                r.h = 12;
                ui_w_checkbox_draw(&r, &cb);
            } else {
                r.x = 12;
                r.y = (int16_t)(y - 1);
                r.w = (int16_t)(c->w - 24);
                r.h = 16;
                ui_draw_button(&r, o->label, 0);
            }
            y += 18;
        }
        if (i + 1 < g_napp_panels && y < c->h - 16) {
            gfx_hline(8, y, c->w - 16);
            y += 5;
        }
    }
}

void panel_draw(void)
{
    gfx_rect_t c, cfg_r, close_r, tr, badge, quit_r, reboot_r, power_r;

    if (g_panel <= 0)
        return;
    if (ui_win_begin_draw(g_panel) != 0)
        return;
    if (ui_win_content(g_panel, &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }
    do {
        gfx_rect_t fill = { 0, 0, c.w, c.h };
        gfx_fill_rect(&fill, GFX_PAT_WHITE);

        /* Persistent Header */
        gfx_draw_bold(8, 5, g_clock_str);
        header_rects(&c, &cfg_r, &close_r);

        badge.w = 46;
        badge.h = 14;
        badge.x = (int16_t)(cfg_r.x - badge.w - 4);
        badge.y = 4;
        if (g_net_up) {
            gfx_fill_rect(&badge, GFX_PAT_BLACK);
            gfx_draw_text_ex(badge.x + 4, badge.y + 2, g_net_badge, -1,
                             UI_FONT_BODY, GFX_TEXT_INVERT);
        } else {
            gfx_frame_rect(&badge);
            gfx_draw_text(badge.x + 4, badge.y + 2, g_net_badge);
        }

        if (g_svc_installed) {
            gfx_rect_t sb;
            sb.w = 34;
            sb.h = 14;
            sb.x = (int16_t)(badge.x - sb.w - 4);
            sb.y = 4;
            if (g_svc_running) {
                gfx_fill_rect(&sb, GFX_PAT_BLACK);
                gfx_draw_text_ex(sb.x + 4, sb.y + 2, g_svc_title, -1,
                                 UI_FONT_BODY, GFX_TEXT_INVERT);
            } else {
                gfx_frame_rect(&sb);
                gfx_draw_text(sb.x + 4, sb.y + 2, g_svc_title);
            }
        }

        ui_draw_button(&cfg_r, "Cfg", 0);
        ui_draw_button(&close_r, "x", 0);
        gfx_hline(4, 22, c.w - 8);

        /* Tabs */
        tabs_rect(&c, &tr);
        ui_w_tabs_draw(&tr, &g_tabs);

        /* Active tab body */
        if (g_tabs.selected == PTAB_QUICK)
            draw_quick_tab(&c);
        else if (g_tabs.selected == PTAB_SYSTEM)
            draw_system_tab(&c);
        else
            draw_apps_tab(&c);

        /* Persistent Power Footer */
        gfx_hline(4, c.h - 27, c.w - 8);
        footer_rects(&c, &quit_r, &reboot_r, &power_r);
        ui_draw_button(&quit_r, "TTY shell", 0);
        ui_draw_button(&reboot_r, "Reboot", 0);
        ui_draw_button(&power_r, "Shut Down", 0);
    } while (ui_win_more_draw(g_panel));
    ui_win_end_draw();
}

/* ---- Event handling ---- */

static void click_quick_tab(const gfx_rect_t *c, int x, int y)
{
    int i, row_y = 48, shown = 0;
    gfx_rect_t r;

    for (i = 0; i < g_npins && shown < PANEL_QUICK_MAX; i++) {
        const crisp_panel_setting_t *s = find_catalog(g_pins[i]);
        if (!s)
            continue;
        if (y >= row_y - 2 && y < row_y + 16 && x >= 6 && x < c->w - 6) {
            setting_activate(s->id);
            panel_refresh();
            if (g_panel > 0)
                ui_win_invalidate(g_panel, 0);
            return;
        }
        row_y += 18;
        shown++;
    }

    if (g_net_present) {
        r.x = (int16_t)(c->w - 50);
        r.y = 148;
        r.w = 42;
        r.h = 16;
        if (gfx_rect_contains(&r, x, y)) {
            net_dhcp_start();
            panel_refresh();
            if (g_panel > 0)
                ui_win_invalidate(g_panel, 0);
            return;
        }
    }

    {
        int bw = (c->w - 16 - 3 * 4) / 4;
        for (i = 0; i < 4; i++) {
            r.x = (int16_t)(8 + i * (bw + 4));
            r.y = 175;
            r.w = (int16_t)bw;
            r.h = 18;
            if (gfx_rect_contains(&r, x, y)) {
                panel_close();
                desk_launch_path(g_shortcuts[i].path, g_shortcuts[i].name);
                dock_rebuild();
                return;
            }
        }
    }
}

static void click_system_tab(const gfx_rect_t *c, int x, int y)
{
    gfx_rect_t btn = { 8, (int16_t)(c->h - 50), 104, 18 };
    if (g_svc_installed && y >= 152 && y < 174 && x >= 6 && x < c->w - 6) {
        panel_close();
        ui_app_launch_arg("/bin/crisp-settings", g_svc_id);
        dock_rebuild();
        return;
    }
    if (gfx_rect_contains(&btn, x, y)) {
        panel_close();
        desk_launch_path("/bin/crisp-monitor", "crisp-monitor");
        dock_rebuild();
    }
}

static void click_apps_tab(const gfx_rect_t *c, int x, int y)
{
    int i, j, row_y = 48;

    for (i = 0; i < g_napp_panels && row_y < c->h - 44; i++) {
        app_panel_entry_t *e = &g_app_panels[i];
        row_y += 15;
        for (j = 0; j < e->nopts && row_y < c->h - 42; j++) {
            if (y >= row_y - 2 && y < row_y + 16 && x >= 8 && x < c->w - 8) {
                ipc_msg_t msg;
                crisp_app_panel_opt_t *o = &e->opts[j];
                uint8_t next_val = (o->kind == CRISP_POPT_TOGGLE) ? (uint8_t)!o->value : 0;
                memset(&msg, 0, sizeof(msg));
                msg.type = CRISP_IPC_PANEL_OPT;
                msg.a = o->id;
                msg.b = next_val;
                if (o->kind == CRISP_POPT_TOGGLE)
                    o->value = next_val;
                ipc_send(e->pid, &msg);
                ui_win_invalidate(g_panel, 0);
                return;
            }
            row_y += 18;
        }
        if (i + 1 < g_napp_panels)
            row_y += 5;
    }
}

void panel_event(const ui_event_t *ev)
{
    gfx_rect_t c, cfg_r, close_r, tr;

    if (!ev || g_panel <= 0)
        return;
    if (ev->type == UI_EV_CLOSE ||
        (ev->type == UI_EV_KEY && ev->key == UI_KEY_ESC)) {
        panel_close();
        return;
    }
    if (ev->type == UI_EV_TIMER && ev->win == (uint16_t)g_panel &&
        ev->key == DESK_TIMER_PANEL) {
        panel_refresh();
        ui_win_invalidate(g_panel, 0);
        ui_timer_set(g_panel, DESK_TIMER_PANEL, 1000);
        return;
    }
    if (ev->win != (uint16_t)g_panel)
        return;
    if (ui_win_content(g_panel, &c) != 0)
        return;

    tabs_rect(&c, &tr);
    if (ui_w_tabs_event(&tr, &g_tabs, ev)) {
        ui_win_invalidate(g_panel, 0);
        return;
    }

    if (ev->type == UI_EV_MOUSE_UP) {
        gfx_rect_t quit_r, reboot_r, power_r;
        header_rects(&c, &cfg_r, &close_r);
        if (gfx_rect_contains(&close_r, ev->x, ev->y)) {
            panel_close();
            return;
        }
        if (gfx_rect_contains(&cfg_r, ev->x, ev->y)) {
            panel_close();
            desk_launch_path("/bin/crisp-settings", "crisp-settings");
            dock_rebuild();
            return;
        }
        if (g_svc_installed) {
            gfx_rect_t sb;
            sb.w = 34;
            sb.h = 14;
            sb.x = (int16_t)(cfg_r.x - 46 - 4 - sb.w - 4);
            sb.y = 4;
            if (gfx_rect_contains(&sb, ev->x, ev->y)) {
                panel_close();
                ui_app_launch_arg("/bin/crisp-settings", g_svc_id);
                dock_rebuild();
                return;
            }
        }
        footer_rects(&c, &quit_r, &reboot_r, &power_r);
        if (gfx_rect_contains(&quit_r, ev->x, ev->y)) {
            panel_close();
            g_quit = 1;
            return;
        }
        if (gfx_rect_contains(&reboot_r, ev->x, ev->y)) {
            panel_request_power(UI_POWER_REBOOT);
            return;
        }
        if (gfx_rect_contains(&power_r, ev->x, ev->y)) {
            panel_request_power(UI_POWER_OFF);
            return;
        }
        if (g_tabs.selected == PTAB_QUICK)
            click_quick_tab(&c, ev->x, ev->y);
        else if (g_tabs.selected == PTAB_SYSTEM)
            click_system_tab(&c, ev->x, ev->y);
        else
            click_apps_tab(&c, ev->x, ev->y);
    }
}
