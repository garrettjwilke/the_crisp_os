/*
 * /bin/settings — sidebar System Settings for the crisp desktop
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <crisp_config.h>
#include <crisp_net.h>
#include <crisp_help.h>
#include <gen_icons.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>

enum {
    PG_DESK = 0,
    PG_DOCK,
    PG_PANEL,
    PG_WIN,
    PG_USER,
    PG_TIME,
    PG_MOUSE,
    PG_SOUND,
    PG_DISPLAY,
    PG_NET,
    PG_COUNT
};

static const ui_sidebar_item_t g_items[] = {
    { "Desktop", 0, 0 },
    { "Dock", 0, 0 },
    { "Status Panel", 0, 0 },
    { "Windows", 0, 0 },
    { "User", 0, 0 },
    { "Date & Time", 0, 0 },
    { "Mouse", 0, 0 },
    { "Sound", 0, 0 },
    { "Display", 0, 0 },
    { "Network", 0, 0 }
};

static const char *const g_corner_names[] = {
    "Top-Left", "Top-Right", "Bottom-Left", "Bottom-Right", "Disabled"
};

static const char *const g_wall_names[] = {
    "White", "Black", "Gray", "Light Gray", "Dark Gray",
    "Stripes", "Diagonal", "Dots", "Wave", "Brick", "Tile"
};

static int g_win;
static int g_quit;

enum { CMD_CLOSE = 1 };

static const ui_menu_item_t g_file_items[] = {
    { CMD_CLOSE, 0, "Close", 'w', UI_MOD_CMD, 0, 0 }
};

static const ui_menu_t g_menus[] = {
    { "File", g_file_items, 1 }
};
static ui_metrics_t g_m;
static ui_sidebar_t g_sb;
static crisp_desk_prefs_t g_prefs;
static char g_user[24];
static ui_textfield_t g_user_tf;
static char g_user_buf[24];
static int g_time_field; /* 0=hour 1=min 2=year 3=mon 4=day */
static int g_time_dirty;
static struct tm g_tm;
static char g_panel_pins[CRISP_PANEL_PIN_MAX][CRISP_PANEL_ID_MAX];
static int g_npanel_pins;
static int g_capturing_key;

static int panel_pin_has(const char *id)
{
    int i;
    for (i = 0; i < g_npanel_pins; i++) {
        if (strcmp(g_panel_pins[i], id) == 0)
            return 1;
    }
    return 0;
}

static void panel_pin_toggle(const char *id)
{
    int i;
    for (i = 0; i < g_npanel_pins; i++) {
        if (strcmp(g_panel_pins[i], id) == 0) {
            for (; i + 1 < g_npanel_pins; i++)
                strcpy(g_panel_pins[i], g_panel_pins[i + 1]);
            g_npanel_pins--;
            crisp_panel_pins_save(g_panel_pins, g_npanel_pins);
            return;
        }
    }
    if (g_npanel_pins < CRISP_PANEL_PIN_MAX) {
        strncpy(g_panel_pins[g_npanel_pins], id, CRISP_PANEL_ID_MAX - 1);
        g_panel_pins[g_npanel_pins][CRISP_PANEL_ID_MAX - 1] = '\0';
        g_npanel_pins++;
        crisp_panel_pins_save(g_panel_pins, g_npanel_pins);
    }
}

static void format_hotkey(int key, char *out, size_t cap)
{
    if (g_capturing_key) {
        strncpy(out, "Press key...", cap - 1);
        out[cap - 1] = '\0';
        return;
    }
    if (key <= 0)
        snprintf(out, cap, "Off");
    else
        snprintf(out, cap, "Cmd-%c", (char)key);
}

static void load_user(void)
{
    int fd = open("/home/.crisp_user", O_RDONLY);
    int n;
    g_user[0] = '\0';
    if (fd < 0)
        return;
    n = (int)read(fd, g_user, sizeof(g_user) - 1);
    close(fd);
    if (n < 0)
        n = 0;
    g_user[n] = '\0';
    while (n > 0 && (g_user[n - 1] == '\n' || g_user[n - 1] == '\r'))
        g_user[--n] = '\0';
    strncpy(g_user_buf, g_user, sizeof(g_user_buf) - 1);
    g_user_buf[sizeof(g_user_buf) - 1] = '\0';
}

static void save_user(void)
{
    int fd;
    if (!g_user_buf[0])
        return;
    fd = open("/home/.crisp_user", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return;
    write(fd, g_user_buf, strlen(g_user_buf));
    write(fd, "\n", 1);
    close(fd);
}

static void save_prefs(void)
{
    crisp_desk_prefs_save(&g_prefs);
    crisp_desk_prefs_apply(&g_prefs);
}

static void layout(const gfx_rect_t *c, gfx_rect_t *side, gfx_rect_t *page)
{
    *side = *c;
    side->w = 92;
    *page = *c;
    page->x = (int16_t)(c->x + 96);
    page->w = (int16_t)(c->w - 96);
}

static void draw_radio(int x, int y, const char *label, int16_t value, int16_t group)
{
    gfx_rect_t r;
    ui_radio_t rb;

    r.x = (int16_t)x;
    r.y = (int16_t)y;
    r.w = 12;
    r.h = 12;
    memset(&rb, 0, sizeof(rb));
    rb.label = label;
    rb.value = value;
    ui_w_radio_draw(&r, &rb, group);
}

static void draw_check(int x, int y, const char *label, int checked)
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

static void draw_page(const gfx_rect_t *page)
{
    int y = 4;
    int i;
    char line[48];
    gfx_rect_t r;

    switch (g_sb.selected) {
    case PG_DESK:
        gfx_draw_header(page->x, page->y + y, "Wallpaper");
        y += g_m.header_font_h + 6;
        for (i = 0; i < GFX_PAT_COUNT; i++) {
            draw_radio(page->x, page->y + y, g_wall_names[i], (int16_t)i,
                       (int16_t)g_prefs.wallpaper);
            y += 16;
        }
        break;
    case PG_DOCK:
        gfx_draw_header(page->x, page->y + y, "Dock icons");
        y += g_m.header_font_h + 6;
        draw_radio(page->x, page->y + y, "32 x 32", 32, (int16_t)g_prefs.dock_icon);
        y += 16;
        draw_radio(page->x, page->y + y, "16 x 16", 16, (int16_t)g_prefs.dock_icon);
        y += 22;
        gfx_draw_header(page->x, page->y + y, "Edit button");
        y += g_m.header_font_h + 6;
        draw_radio(page->x, page->y + y, "Left", 0, (int16_t)g_prefs.dock_edit_side);
        y += 16;
        draw_radio(page->x, page->y + y, "Right", 1, (int16_t)g_prefs.dock_edit_side);
        y += 22;
        gfx_draw_header(page->x, page->y + y, "Auto-hide");
        y += g_m.header_font_h + 6;
        draw_check(page->x, page->y + y, "Smart auto-hide", g_prefs.dock_autohide);
        y += 18;
        if (g_prefs.dock_autohide) {
            static const char *delays[] = { "Fast (1s)", "Normal (2s)", "Slow (3s)" };
            for (i = 0; i < 3; i++) {
                draw_radio(page->x + 12, page->y + y, delays[i], (int16_t)i,
                           (int16_t)g_prefs.dock_autohide_delay);
                y += 16;
            }
        }
        break;
    case PG_PANEL: {
        const crisp_panel_setting_t *cat = 0;
        int ncat = crisp_panel_settings_catalog(&cat);
        int corner = g_prefs.panel_corner;
        char hk[20];

        if (corner < 0 || corner > CRISP_PANEL_OFF)
            corner = CRISP_PANEL_TL;
        gfx_draw_header(page->x, page->y + y, "Status Panel");
        y += g_m.header_font_h + 4;

        gfx_draw_text(page->x, page->y + y + 2, "Corner:");
        snprintf(line, sizeof(line), "%s >", g_corner_names[corner]);
        r.x = (int16_t)(page->x + 68);
        r.y = (int16_t)(page->y + y);
        r.w = 112;
        r.h = 16;
        ui_draw_button(&r, line, 0);
        y += 20;

        gfx_draw_text(page->x, page->y + y + 2, "Shortcut:");
        format_hotkey(g_prefs.panel_hotkey, hk, sizeof(hk));
        r.x = (int16_t)(page->x + 68);
        r.y = (int16_t)(page->y + y);
        r.w = 112;
        r.h = 16;
        ui_draw_button(&r, hk, g_capturing_key ? UI_BUTTON_PRESSED : 0);
        y += 21;

        draw_check(page->x, page->y + y, "Show corner nub", g_prefs.panel_indicator);
        y += 18;

        gfx_draw_bold(page->x, page->y + y, "Pinned Quick Settings");
        y += 15;
        for (i = 0; i < ncat; i++) {
            draw_check(page->x, page->y + y, cat[i].label, panel_pin_has(cat[i].id));
            y += 15;
        }
        break;
    }
    case PG_WIN:
        gfx_draw_header(page->x, page->y + y, "Title buttons");
        y += g_m.header_font_h + 8;
        draw_radio(page->x, page->y + y, "Left", 0, (int16_t)g_prefs.title_side);
        y += 18;
        draw_radio(page->x, page->y + y, "Right", 1, (int16_t)g_prefs.title_side);
        y += 24;
        gfx_draw_header(page->x, page->y + y, "Title double-click");
        y += g_m.header_font_h + 8;
        draw_radio(page->x, page->y + y, "None", 0, (int16_t)g_prefs.title_dbl);
        y += 18;
        draw_radio(page->x, page->y + y, "Shade", 1, (int16_t)g_prefs.title_dbl);
        y += 18;
        draw_radio(page->x, page->y + y, "Maximize", 2, (int16_t)g_prefs.title_dbl);
        break;
    case PG_USER:
        gfx_draw_header(page->x, page->y + y, "User name");
        y += g_m.header_font_h + 8;
        r.x = page->x;
        r.y = (int16_t)(page->y + y);
        r.w = (int16_t)(page->w - 8);
        r.h = 16;
        ui_w_textfield_draw(&r, &g_user_tf);
        gfx_draw_text(page->x, page->y + y + 22, "Saved to /home/.crisp_user");
        break;
    case PG_TIME:
        gfx_draw_header(page->x, page->y + y, "Date & Time");
        y += g_m.header_font_h + 8;
        strftime(line, sizeof(line), "%Y-%m-%d  %H:%M:%S", &g_tm);
        gfx_draw_text(page->x, page->y + y, line);
        y += 20;
        gfx_draw_text(page->x, page->y + y, "Left/Right field, Up/Down change");
        y += 16;
        snprintf(line, sizeof(line), "Field: %s",
                 g_time_field == 0 ? "Hour" : g_time_field == 1 ? "Min" :
                 g_time_field == 2 ? "Year" : g_time_field == 3 ? "Month" : "Day");
        gfx_draw_text(page->x, page->y + y, line);
        y += 20;
        r.x = page->x; r.y = (int16_t)(page->y + y); r.w = 64; r.h = g_m.button_h;
        ui_draw_button(&r, "Set", 0);
        break;
    case PG_MOUSE:
        gfx_draw_header(page->x, page->y + y, "Mouse speed");
        y += g_m.header_font_h + 8;
        for (i = 0; i < 4; i++) {
            static const char *labs[] = { "Slow", "Normal", "Fast", "Faster" };
            draw_radio(page->x, page->y + y, labs[i], (int16_t)i,
                       (int16_t)g_prefs.mouse_speed);
            y += 18;
        }
        break;
    case PG_SOUND:
        gfx_draw_header(page->x, page->y + y, "Sound");
        y += g_m.header_font_h + 8;
        gfx_draw_text(page->x, page->y + y, "Alert beep");
        y += 20;
        r.x = page->x; r.y = (int16_t)(page->y + y); r.w = 72; r.h = g_m.button_h;
        ui_draw_button(&r, "Test", 0);
        break;
    case PG_DISPLAY: {
        gfx_info_t gi;
        gfx_rect_t wa;
        gfx_draw_header(page->x, page->y + y, "Display");
        y += g_m.header_font_h + 8;
        memset(&gi, 0, sizeof(gi));
        gfx_get_info(&gi);
        ui_get_work_area(&wa);
        snprintf(line, sizeof(line), "Screen: %ux%u  %u bpp",
                 (unsigned)gi.width, (unsigned)gi.height, (unsigned)gi.bpp);
        gfx_draw_text(page->x, page->y + y, line);
        y += 16;
        snprintf(line, sizeof(line), "Work area: %d x %d", (int)wa.w, (int)wa.h);
        gfx_draw_text(page->x, page->y + y, line);
        y += 16;
        snprintf(line, sizeof(line), "Origin: %d, %d", (int)wa.x, (int)wa.y);
        gfx_draw_text(page->x, page->y + y, line);
        break;
    }
    default: {
        char path[512];
        char method[24], addr[24], ip[20];
        sys_netif_info_t ni;
        gfx_draw_header(page->x, page->y + y, "Network");
        y += g_m.header_font_h + 8;
        crisp_config_path("network/iface", path, sizeof(path));
        method[0] = addr[0] = '\0';
        crisp_config_get(path, "method", method, sizeof(method));
        crisp_config_get(path, "address", addr, sizeof(addr));
        snprintf(line, sizeof(line), "Method: %s", method[0] ? method : "(unset)");
        gfx_draw_text(page->x, page->y + y, line);
        y += 16;
        snprintf(line, sizeof(line), "Saved: %s", addr[0] ? addr : "(unset)");
        gfx_draw_text(page->x, page->y + y, line);
        y += 16;
        memset(&ni, 0, sizeof(ni));
        if (net_info(&ni) == 0) {
            snprintf(line, sizeof(line), "Link: %s  %s",
                     ni.present ? (ni.link ? "up" : "down") : "none",
                     ni.up ? "iface up" : "iface down");
            gfx_draw_text(page->x, page->y + y, line);
            y += 16;
            net_format_ip(ni.ip, ip, sizeof(ip));
            snprintf(line, sizeof(line), "Live IP: %s", ni.ip ? ip : "(none)");
            gfx_draw_text(page->x, page->y + y, line);
            y += 16;
            snprintf(line, sizeof(line), "DHCP: %s", ni.dhcp ? "bound" : "no");
            gfx_draw_text(page->x, page->y + y, line);
        } else {
            gfx_draw_text(page->x, page->y + y, "Live status unavailable");
        }
        y += 20;
        gfx_draw_text(page->x, page->y + y, "Use net / crisp-network");
        gfx_draw_text(page->x, page->y + y + 14, "to join and save links.");
        break;
    }
    }
}

static void draw(void)
{
    gfx_rect_t c, side, page;
    if (ui_win_begin_draw(g_win) != 0)
        return;
    if (ui_win_content(g_win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        layout(&c, &side, &page);
        ui_w_sidebar_draw(&side, &g_sb);
        gfx_vline(side.w + 2, 0, c.h);
        draw_page(&page);
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
}

static int hit_radio_col(const gfx_rect_t *page, int x, int y, int y0, int n, int row_h)
{
    int i;
    for (i = 0; i < n; i++) {
        int ry = page->y + y0 + i * row_h;
        if (y >= ry && y < ry + 14 && x >= page->x && x < page->x + page->w)
            return i;
    }
    return -1;
}

static int click_page(const gfx_rect_t *page, int x, int y)
{
    int i;
    int y0;

    switch (g_sb.selected) {
    case PG_DESK:
        y0 = 4 + g_m.header_font_h + 6;
        i = hit_radio_col(page, x, y, y0, GFX_PAT_COUNT, 16);
        if (i >= 0 && g_prefs.wallpaper != i) {
            g_prefs.wallpaper = i;
            save_prefs();
            return 1;
        }
        return 0;
    case PG_DOCK:
        y0 = 4 + g_m.header_font_h + 6;
        i = hit_radio_col(page, x, y, y0, 2, 16);
        if (i == 0 && g_prefs.dock_icon != 32) {
            g_prefs.dock_icon = 32;
            save_prefs();
            return 1;
        }
        if (i == 1 && g_prefs.dock_icon != 16) {
            g_prefs.dock_icon = 16;
            save_prefs();
            return 1;
        }
        if (i >= 0)
            return 0;
        y0 += 16 + 22 + g_m.header_font_h + 6;
        i = hit_radio_col(page, x, y, y0, 2, 16);
        if (i >= 0) {
            if (g_prefs.dock_edit_side != i) {
                g_prefs.dock_edit_side = i;
                save_prefs();
                return 1;
            }
            return 0;
        }
        y0 += 16 + 22 + g_m.header_font_h + 6;
        if (y >= page->y + y0 && y < page->y + y0 + 14 &&
            x >= page->x && x < page->x + page->w) {
            g_prefs.dock_autohide = !g_prefs.dock_autohide;
            save_prefs();
            return 1;
        }
        if (g_prefs.dock_autohide) {
            y0 += 18;
            i = hit_radio_col(page, x, y, y0, 3, 16);
            if (i >= 0 && g_prefs.dock_autohide_delay != i) {
                g_prefs.dock_autohide_delay = i;
                save_prefs();
                return 1;
            }
        }
        return 0;
    case PG_PANEL: {
        const crisp_panel_setting_t *cat = 0;
        int ncat = crisp_panel_settings_catalog(&cat);
        int py = page->y + 4 + g_m.header_font_h + 4;
        gfx_rect_t br;
        int was_cap = g_capturing_key;

        g_capturing_key = 0;
        br.x = (int16_t)(page->x + 68);
        br.y = (int16_t)py;
        br.w = 112;
        br.h = 16;
        if (gfx_rect_contains(&br, x, y)) {
            g_prefs.panel_corner = (g_prefs.panel_corner + 1) % (CRISP_PANEL_OFF + 1);
            save_prefs();
            return 1;
        }
        py += 20;
        br.y = (int16_t)py;
        if (gfx_rect_contains(&br, x, y)) {
            g_capturing_key = 1;
            return 1;
        }
        py += 21;
        if (y >= py && y < py + 14 && x >= page->x && x < page->x + page->w) {
            g_prefs.panel_indicator = !g_prefs.panel_indicator;
            save_prefs();
            return 1;
        }
        py += 18 + 15;
        for (i = 0; i < ncat; i++) {
            int ry = py + i * 15;
            if (y >= ry && y < ry + 14 && x >= page->x && x < page->x + page->w) {
                panel_pin_toggle(cat[i].id);
                return 1;
            }
        }
        return was_cap ? 1 : 0;
    }
    case PG_WIN:
        y0 = 4 + g_m.header_font_h + 8;
        i = hit_radio_col(page, x, y, y0, 2, 18);
        if (i >= 0) {
            if (g_prefs.title_side != i) {
                g_prefs.title_side = i;
                save_prefs();
                return 1;
            }
            return 0;
        }
        y0 = y0 + 2 * 18 + 6 + g_m.header_font_h + 8;
        i = hit_radio_col(page, x, y, y0, 3, 18);
        if (i >= 0 && g_prefs.title_dbl != i) {
            g_prefs.title_dbl = i;
            save_prefs();
            return 1;
        }
        return 0;
    case PG_MOUSE:
        y0 = 4 + g_m.header_font_h + 8;
        i = hit_radio_col(page, x, y, y0, 4, 18);
        if (i >= 0 && g_prefs.mouse_speed != i) {
            g_prefs.mouse_speed = i;
            save_prefs();
            return 1;
        }
        return 0;
    case PG_TIME: {
        int by = page->y + 4 + g_m.header_font_h + 8 + 20 + 16 + 20;
        if (y >= by && y < by + g_m.button_h && x >= page->x && x < page->x + 64) {
            time_t t;
            g_tm.tm_isdst = -1;
            t = mktime(&g_tm);
            if (t > 0) {
                crisp_set_time(t);
                g_time_dirty = 0;
            }
            return 1;
        }
        return 0;
    }
    case PG_SOUND: {
        int by = page->y + 4 + g_m.header_font_h + 8 + 20;
        if (y >= by && y < by + g_m.button_h && x >= page->x && x < page->x + 72)
            crisp_beep();
        return 0;
    }
    default:
        return 0;
    }
}

static void time_nudge(int dir)
{
    if (g_time_field == 0)
        g_tm.tm_hour = (g_tm.tm_hour + dir + 24) % 24;
    else if (g_time_field == 1)
        g_tm.tm_min = (g_tm.tm_min + dir + 60) % 60;
    else if (g_time_field == 2)
        g_tm.tm_year += dir;
    else if (g_time_field == 3)
        g_tm.tm_mon = (g_tm.tm_mon + dir + 12) % 12;
    else
        g_tm.tm_mday = g_tm.tm_mday + dir;
    if (g_tm.tm_mday < 1)
        g_tm.tm_mday = 1;
    if (g_tm.tm_mday > 31)
        g_tm.tm_mday = 31;
    g_time_dirty = 1;
}

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa, c, side, page;
    time_t now;

    if (crisp_maybe_help(argc, argv, "settings"))
        return 0;
    if (ui_init() != 0)
        return 1;
    ui_get_metrics(&g_m);
    ui_get_work_area(&wa);
    crisp_desk_prefs_load(&g_prefs);
    g_npanel_pins = crisp_panel_pins_load(g_panel_pins, CRISP_PANEL_PIN_MAX);
    if (g_npanel_pins < 0)
        g_npanel_pins = 0;
    load_user();
    now = time(NULL);
    if (localtime(&now))
        g_tm = *localtime(&now);

    memset(&g_sb, 0, sizeof(g_sb));
    g_sb.items = g_items;
    g_sb.count = PG_COUNT;
    g_sb.selected = 0;

    memset(&g_user_tf, 0, sizeof(g_user_tf));
    g_user_tf.buf = g_user_buf;
    g_user_tf.cap = sizeof(g_user_buf);
    g_user_tf.len = (uint16_t)strlen(g_user_buf);
    g_user_tf.cursor = g_user_tf.len;
    g_user_tf.sel = g_user_tf.cursor;
    g_user_tf.flags = UI_W_FOCUSED;

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_SETTINGS;
    d.w = 340;
    d.h = 260;
    d.x = (int16_t)(wa.x + 20);
    d.y = (int16_t)(wa.y + 16);
    d.title = "Settings";
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_icon(g_win, crisp_app_icon("settings"));
    ui_win_set_menu(g_win, g_menus, 1, 0);
    ui_win_menu_show(g_win, 1);

    while (!g_quit) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)g_win)
            break;
        if (ev.type == UI_EV_MENU && ev.key == CMD_CLOSE)
            break;
        if (ev.type == UI_EV_REDRAW) {
            if (g_sb.selected == PG_TIME && !g_time_dirty) {
                now = time(NULL);
                if (localtime(&now))
                    g_tm = *localtime(&now);
            }
            draw();
            continue;
        }
        if (ui_win_content(g_win, &c) != 0)
            continue;
        layout(&c, &side, &page);
        if (ui_w_sidebar_event(&side, &g_sb, &ev)) {
            g_capturing_key = 0;
            ui_win_invalidate(g_win, 0);
            continue;
        }
        if (g_sb.selected == PG_USER) {
            gfx_rect_t tf = { page.x, (int16_t)(page.y + 4 + g_m.header_font_h + 8),
                              (int16_t)(page.w - 8), 16 };
            if (ui_w_textfield_event(&tf, &g_user_tf, &ev)) {
                save_user();
                ui_win_invalidate(g_win, 0);
                continue;
            }
        }
        if (ev.type == UI_EV_MOUSE_UP && ev.win == (uint16_t)g_win) {
            if (click_page(&page, ev.x, ev.y))
                ui_win_invalidate(g_win, &page);
        }
        if (ev.type == UI_EV_KEY && g_sb.selected == PG_PANEL && g_capturing_key) {
            if (ev.key == UI_KEY_ESC) {
                g_capturing_key = 0;
            } else if (ev.key == UI_KEY_BACK || ev.key == UI_KEY_DEL) {
                g_prefs.panel_hotkey = 0;
                g_capturing_key = 0;
                save_prefs();
            } else if (ev.key >= 33 && ev.key <= 126) {
                int k = (int)ev.key;
                if (k >= 'A' && k <= 'Z')
                    k += 'a' - 'A';
                if (k != ' ' && k != 'q') {
                    g_prefs.panel_hotkey = k;
                    save_prefs();
                }
                g_capturing_key = 0;
            }
            ui_win_invalidate(g_win, 0);
            continue;
        }
        if (ev.type == UI_EV_KEY && g_sb.selected == PG_TIME) {
            if (ev.key == UI_KEY_LEFT)
                g_time_field = (g_time_field + 4) % 5;
            else if (ev.key == UI_KEY_RIGHT)
                g_time_field = (g_time_field + 1) % 5;
            else if (ev.key == UI_KEY_UP)
                time_nudge(1);
            else if (ev.key == UI_KEY_DOWN)
                time_nudge(-1);
            ui_win_invalidate(g_win, 0);
        }
        if (ev.type == UI_EV_KEY && (ev.key == UI_KEY_ESC || ev.key == 'q'))
            break;
    }
    ui_win_destroy(g_win);
    ui_shutdown();
    return 0;
}
