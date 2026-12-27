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

enum { DI_DISK = 0, DI_HOME, DI_TRASH, DI_COUNT };

static const char *desk_icon_name(int i)
{
    if (i == DI_HOME)
        return "Home";
    if (i == DI_TRASH)
        return "Trash";
    return "Disk";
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
    int dock = dock_height() + 10;
    int iy;

    icon->x = (int16_t)(c->w - 48);
    icon->w = 32;
    icon->h = 32;
    if (i == DI_DISK)
        iy = 16;
    else if (i == DI_HOME)
        iy = 72;
    else {
        iy = c->h - dock - 50;
        if (iy < 128)
            iy = 128;
    }
    icon->y = (int16_t)iy;
    *cx = c->w - 32;
    *ly = iy + 34;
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
        if (desk_icon_hit(i, &c, x, y))
            return i;
    }
    return -1;
}

static void desk_invalidate_icon(int i)
{
    gfx_rect_t c, icon, r;
    int cx, ly;

    if (i < 0 || g_desk <= 0)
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

static void desk_open_files(const char *arg)
{
    ui_app_launch_arg("/bin/crisp-files", arg);
    crisp_launch_uses_bump("files");
}

static void desk_open_icon(int i)
{
    char home[512];

    if (i == DI_DISK)
        desk_open_files("/");
    else if (i == DI_HOME) {
        crisp_xdg_home(home, sizeof(home));
        desk_open_files(home);
    } else if (i == DI_TRASH)
        desk_open_files("--trash");
}

static uint32_t prefs_mtime(void)
{
    char path[512];
    struct stat st;
    if (crisp_config_app_path("desktop", "prefs", path, sizeof(path)) != 0)
        return 0;
    if (stat(path, &st) != 0)
        return 0;
    return st.st_mtime;
}

void desk_launch_path(const char *path, const char *name)
{
    if (!path || !path[0])
        return;
    dock_hide_now();
    ui_app_launch(path);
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
         strcmp(old.desktop_pat, g_prefs.desktop_pat) != 0 ||
         old.panel_corner != g_prefs.panel_corner ||
         old.panel_indicator != g_prefs.panel_indicator ||
         old.panel_indicator_size != g_prefs.panel_indicator_size)) {
        ui_win_invalidate(g_desk, 0);
        panel_nub_sync();
    }
    if (g_dock > 0 && !dock_is_hidden() &&
        old.dock_edit_side != g_prefs.dock_edit_side) {
        ui_win_invalidate(g_dock, 0);
    }
    if (g_panel > 0) {
        panel_refresh();
        ui_win_invalidate(g_panel, 0);
    }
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
            for (i = 0; i < DI_COUNT; i++) {
                gfx_rect_t icon;
                int cx, ly;
                int sel = (g_dsel_mask & (1u << i)) != 0;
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
        dock_clear_hot();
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
                desk_icon_bounds(i, &c, &ib);
                if (gfx_rect_intersect(0, &box, &ib))
                    mask |= (1u << i);
            }
            desk_set_mask(mask);
        }
        return;
    }
    if (ev->type == UI_EV_MOUSE_UP) {
        if (g_drag_sel) {
            ui_outline_hide();
            ui_capture_release();
            g_drag_sel = 0;
            g_drag_moved = 0;
        }
        return;
    }
    if (ev->type == UI_EV_KEY) {
        if ((ev->mods & UI_MOD_CMD) && (ev->key == 'a' || ev->key == 'A')) {
            desk_set_mask((1u << DI_COUNT) - 1u);
        } else if (ev->key == UI_KEY_ENTER && g_dsel_mask) {
            int i;
            for (i = 0; i < DI_COUNT; i++) {
                if (g_dsel_mask & (1u << i))
                    desk_open_icon(i);
            }
        }
        return;
    }
    if (ev->type != UI_EV_MOUSE_DOWN && ev->type != UI_EV_DOUBLE_CLICK)
        return;
    if (ev->type == UI_EV_MOUSE_DOWN && ui_win_content(g_desk, &c) == 0 &&
        panel_hit_indicator(&c, ev->x, ev->y)) {
        panel_toggle();
        return;
    }
    hit = desk_hit_icon(ev->x, ev->y);
    if (ev->type == UI_EV_MOUSE_DOWN) {
        int mod = (ev->mods & (UI_MOD_SHIFT | UI_MOD_CMD)) != 0;
        if (hit >= 0) {
            if (mod)
                desk_set_mask(g_dsel_mask ^ (1u << hit));
            else
                desk_set_mask(1u << hit);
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
        else if (ids[i] == g_nub)
            panel_nub_draw();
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

    if (argc > 1 && argv[1] && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        puts("desktop - the crisp desktop shell");
        puts("  desktop          start the desktop");
        puts("  Cmd-Space        app launcher");
        puts("  Cmd-Q            quit to the text console");
        puts("  Disk/Home/Trash  click to select, double-click to open");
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

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_DESKTOP;
    g_desk = ui_win_create(&d);
    if (g_desk < 0) {
        ui_shutdown();
        return 1;
    }
    dock_create();
    panel_nub_sync();
    ui_hotkey_register(' ', UI_MOD_CMD);
    ui_hotkey_register(' ', UI_MOD_CTRL);
    ui_hotkey_register(' ', UI_MOD_CMD | UI_MOD_CTRL);
    ui_hotkey_register('q', UI_MOD_CMD);
    sync_panel_hotkey();
    ui_timer_set(g_desk, DESK_TIMER_PREFS, 1000);
    ui_timer_set(g_desk, DESK_TIMER_NETSTART, 200);
    desk_redraw_now();

    while (!g_quit) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_HOTKEY) {
            if (ev.key == ' ' || ev.key == 0) {
                panel_close();
                launch_toggle();
            } else if (g_panel_hotkey_reg > 0 && ev.key == (uint16_t)g_panel_hotkey_reg) {
                panel_toggle();
            } else if (ev.key == 'q' || ev.key == 'Q') {
                g_quit = 1;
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
        if (ev.win == (uint16_t)g_nub) {
            panel_nub_event(&ev);
            continue;
        }
        if (ev.win == (uint16_t)g_desk)
            desk_event(&ev);
        if (ev.type == UI_EV_KEY && (ev.mods & UI_MOD_CMD) &&
            (ev.key == 'q' || ev.key == 'Q'))
            g_quit = 1;
    }

    apps_popup_close();
    ui_float_label_hide();
    panel_close();
    panel_nub_close();
    launch_close();
    /* Intentional Cmd-Q: close open GUI apps so none remain orphaned on console */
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
