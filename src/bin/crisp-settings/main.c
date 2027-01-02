/*
 * /bin/settings — sidebar System Settings for the crisp desktop
 */
#include "pat_editor.h"
#include "net_page.h"
#include "boot_page.h"
#include "ext_page.h"
#include "wombat_page.h"
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <crisp_saver.h>
#include <crisp_help.h>
#include <gen_icons.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>

enum {
    PG_THEME = 0,
    PG_DOCK,
    PG_PANEL,
    PG_WIN,
    PG_USER,
    PG_TIME,
    PG_MOUSE,
    PG_SAVER,
    PG_SOUND,
    PG_NET,
    PG_BOOT,
    PG_COUNT
};

static const ui_sidebar_item_t g_items[] = {
    { "Themes", 0, 0 },
    { "Dock", 0, 0 },
    { "Status Panel", 0, 0 },
    { "Windows", 0, 0 },
    { "User", 0, 0 },
    { "Date & Time", 0, 0 },
    { "Mouse", 0, 0 },
    { "Screensaver", 0, 0 },
    { "Sound", 0, 0 },
    { "Network", 0, 0 },
    { "Boot", 0, 0 }
};

static ui_sidebar_item_t g_all_items[PG_COUNT + EXT_PAGE_MAX + 1];
static int g_total_pages;
static int g_wom_page = -1;

static const char *const g_corner_names[] = {
    "Top-Left", "Top-Right", "Bottom-Left", "Bottom-Right"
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
enum {
    TF_HOUR = 0,
    TF_MIN,
    TF_SEC,
    TF_YEAR,
    TF_MON,
    TF_DAY,
    TF_COUNT
};
static int g_time_dirty;
static int g_time_focus; /* -1 = none, else TF_* */
static struct tm g_tm;
static ui_textfield_t g_time_tf[TF_COUNT];
static char g_time_buf[TF_COUNT][8];
static char g_panel_pins[CRISP_PANEL_PIN_MAX][CRISP_PANEL_ID_MAX];
static int g_npanel_pins;
static int g_capturing_key;

#define CUSTOM_PAT_MAX 19
#define THEME_LIST_MAX 20

static crisp_pat_t g_cpats[CUSTOM_PAT_MAX];
static int g_ncpats;
static char g_themes[THEME_LIST_MAX][CRISP_THEME_NAME_MAX];
static const char *g_theme_ptrs[THEME_LIST_MAX];
static int g_nthemes;
static ui_list_t g_theme_list;
static const char *const g_date_fmt_labs[] = {
    "Dec 27", "27 Dec", "12/27", "27/12", "2026-12-27"
};
static ui_dropdown_t g_date_dd;
static int g_date_dd_hold;

static const char *const g_delay_items[] = {
    "Never", "1 minute", "2 minutes", "5 minutes", "10 minutes", "30 minutes"
};
static const int g_delay_secs[] = { 0, 60, 120, 300, 600, 1800 };
static ui_dropdown_t g_delay_dd;
static int g_delay_dd_hold;
static ui_list_t g_saver_list;
static const char *g_saver_names[CRISP_SAVER_COUNT];
static crisp_saver_host_t g_preview;

static int delay_index(int secs)
{
    int i, best = 3, best_d = 1000000;
    for (i = 0; i < 6; i++) {
        int d = secs - g_delay_secs[i];
        if (d < 0)
            d = -d;
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

static void saver_ui_init(void)
{
    int i, n, sel;
    n = crisp_saver_count();
    if (n > CRISP_SAVER_COUNT)
        n = CRISP_SAVER_COUNT;
    for (i = 0; i < n; i++)
        g_saver_names[i] = crisp_saver_get(i)->name;
    sel = crisp_saver_find(g_prefs.saver_id);
    if (sel < 0)
        sel = 0;
    memset(&g_saver_list, 0, sizeof(g_saver_list));
    g_saver_list.items = (const char *const *)g_saver_names;
    g_saver_list.count = (int16_t)n;
    g_saver_list.selected = (int16_t)sel;
    g_saver_list.row_h = 14;
    g_saver_list.sb.step = 1;
    g_saver_list.sb.viewport = (int32_t)n;
    g_saver_list.sb.content = (int32_t)n;
    memset(&g_delay_dd, 0, sizeof(g_delay_dd));
    g_delay_dd.items = g_delay_items;
    g_delay_dd.count = 6;
    g_delay_dd.selected = (int16_t)delay_index(g_prefs.saver_delay);
    crisp_saver_host_init(&g_preview);
}

static int saver_delay_y(const gfx_rect_t *page)
{
    return page->y + 4 + (int)g_m.header_font_h + 4;
}

static void saver_delay_geom(const gfx_rect_t *page, gfx_rect_t *r)
{
    r->x = (int16_t)(page->x + 48);
    r->y = (int16_t)saver_delay_y(page);
    r->w = (int16_t)(page->w - 52);
    if (r->w < 40)
        r->w = 40;
    r->h = 16;
}

static void saver_list_geom(const gfx_rect_t *page, gfx_rect_t *r)
{
    r->x = page->x;
    r->y = (int16_t)(saver_delay_y(page) + 22);
    r->w = page->w;
    r->h = (int16_t)(14 * CRISP_SAVER_COUNT + 2);
}

static int saver_param_y(const gfx_rect_t *page)
{
    gfx_rect_t lr;
    saver_list_geom(page, &lr);
    return lr.y + lr.h + 6;
}

static void saver_step_geom(const gfx_rect_t *page, int i, gfx_rect_t *minus, gfx_rect_t *plus)
{
    int y = saver_param_y(page) + i * 18;
    minus->x = (int16_t)(page->x + page->w - 78);
    minus->y = (int16_t)y;
    minus->w = 22;
    minus->h = 14;
    plus->x = (int16_t)(page->x + page->w - 22);
    plus->y = minus->y;
    plus->w = 22;
    plus->h = 14;
}

static void saver_preview_geom(const gfx_rect_t *page, gfx_rect_t *r)
{
    r->x = page->x;
    r->y = (int16_t)(saver_param_y(page) + CRISP_SAVER_PARAMS * 18 + 4);
    r->w = 72;
    r->h = g_m.button_h;
}

#define THEME_LIST_H 48

static void reload_custom_pats(void)
{
    char names[CUSTOM_PAT_MAX][CRISP_PAT_NAME_MAX];
    int n = crisp_pat_list(names, CUSTOM_PAT_MAX);
    int i;

    g_ncpats = 0;
    for (i = 0; i < n; i++) {
        if (crisp_pat_load(names[i], &g_cpats[g_ncpats]) == 0)
            g_ncpats++;
    }
}

static void reload_themes(void)
{
    int i;
    g_nthemes = crisp_theme_list(g_themes, THEME_LIST_MAX);
    g_theme_list.selected = -1;
    for (i = 0; i < g_nthemes; i++) {
        g_theme_ptrs[i] = g_themes[i];
        if (strcmp(g_themes[i], g_prefs.theme_name) == 0)
            g_theme_list.selected = (int16_t)i;
    }
    g_theme_list.items = g_theme_ptrs;
    g_theme_list.count = (int16_t)g_nthemes;
    g_theme_list.row_h = 14;
    g_theme_list.sb.step = 1;
    g_theme_list.sb.viewport = 4;
    g_theme_list.sb.content = g_nthemes;
}

static char *pat_target_ref(int tgt)
{
    if (tgt == 1) return g_prefs.active_title_pat;
    if (tgt == 2) return g_prefs.inactive_title_pat;
    if (tgt == 3) return g_prefs.slim_title_pat;
    return g_prefs.desktop_pat;
}

static void draw_pat_swatch_ref(const gfx_rect_t *r, const char *ref, int selected)
{
    gfx_rect_t inner = gfx_rect_inset(r, selected ? 2 : 1, selected ? 2 : 1);
    uint16_t bid = GFX_PAT_LTGRAY;
    crisp_pat_t cp;

    gfx_fill_rect(r, GFX_PAT_WHITE);
    if (crisp_pat_load_ref(ref, &bid, &cp))
        gfx_fill_pattern(&inner, &cp.pat);
    else
        gfx_fill_rect(&inner, bid);
    gfx_frame_rect(r);
    if (selected) {
        gfx_rect_t f2 = gfx_rect_inset(r, 1, 1);
        gfx_frame_rect(&f2);
    }
}

static const char *font_display_name(const char *stored, int fallback_id, char *tmp, size_t cap)
{
    const char *r = gfx_font_display_name(stored, fallback_id, tmp, (int)cap);
    return (r && r[0]) ? r : "Default";
}

static void fp_redraw_cb(void *ctx)
{
    (void)ctx;
    settings_redraw_parent();
}

static int font_pick_target(const char *title, char *buf, int cap, int fallback)
{
    return ui_font_picker(title, buf, cap, fallback, fp_redraw_cb, 0);
}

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
    if (strcmp(g_user_buf, g_user) == 0)
        return;
    fd = open("/home/.crisp_user", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return;
    write(fd, g_user_buf, strlen(g_user_buf));
    write(fd, "\n", 1);
    close(fd);
    strncpy(g_user, g_user_buf, sizeof(g_user) - 1);
    g_user[sizeof(g_user) - 1] = '\0';
}

#define SETTINGS_SAVE_TIMER 0x7E11
static int g_save_timer_armed;
static int g_prefs_dirty;

static void flush_prefs(void)
{
    if (g_save_timer_armed) {
        if (g_win > 0)
            ui_timer_cancel(g_win, SETTINGS_SAVE_TIMER);
        g_save_timer_armed = 0;
    }
    if (g_prefs_dirty) {
        crisp_desk_prefs_save(&g_prefs);
        g_prefs_dirty = 0;
    }
}

static void save_prefs(void)
{
    crisp_desk_prefs_apply(&g_prefs);
    ui_get_metrics(&g_m);
    g_prefs_dirty = 1;
    if (g_win > 0 && !g_save_timer_armed) {
        ui_timer_set(g_win, SETTINGS_SAVE_TIMER, 180);
        g_save_timer_armed = 1;
    }
}

#define SETTINGS_SIDE_W  92
#define SETTINGS_PAGE_PAD 8

static void layout(const gfx_rect_t *c, gfx_rect_t *side, gfx_rect_t *page)
{
    *side = *c;
    side->w = SETTINGS_SIDE_W;
    *page = *c;
    page->x = (int16_t)(c->x + SETTINGS_SIDE_W + SETTINGS_PAGE_PAD);
    page->w = (int16_t)(c->w - SETTINGS_SIDE_W - SETTINGS_PAGE_PAD - 6);
    if (page->w < 40)
        page->w = 40;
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

static int days_in_month(int year, int mon)
{
    static const int mdays[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int d;

    if (mon < 0)
        mon = 0;
    if (mon > 11)
        mon = 11;
    d = mdays[mon];
    if (mon == 1 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0))
        d = 29;
    return d;
}

static int hour_display(void)
{
    int h;

    if (g_prefs.clock_24)
        return g_tm.tm_hour;
    h = g_tm.tm_hour % 12;
    return h ? h : 12;
}

static void time_field_set_text(int i, const char *s)
{
    ui_textfield_t *tf = &g_time_tf[i];

    strncpy(g_time_buf[i], s, sizeof(g_time_buf[i]) - 1);
    g_time_buf[i][sizeof(g_time_buf[i]) - 1] = '\0';
    tf->len = (uint16_t)strlen(g_time_buf[i]);
    tf->cursor = tf->len;
    tf->sel = tf->cursor;
}

static void time_sync_fields(void)
{
    char s[8];
    int i;

    snprintf(s, sizeof(s), "%d", hour_display());
    time_field_set_text(TF_HOUR, s);
    snprintf(s, sizeof(s), "%02d", g_tm.tm_min);
    time_field_set_text(TF_MIN, s);
    snprintf(s, sizeof(s), "%02d", g_tm.tm_sec);
    time_field_set_text(TF_SEC, s);
    snprintf(s, sizeof(s), "%d", g_tm.tm_year + 1900);
    time_field_set_text(TF_YEAR, s);
    snprintf(s, sizeof(s), "%d", g_tm.tm_mon + 1);
    time_field_set_text(TF_MON, s);
    snprintf(s, sizeof(s), "%d", g_tm.tm_mday);
    time_field_set_text(TF_DAY, s);
    for (i = 0; i < TF_COUNT; i++) {
        if (i == g_time_focus) {
            g_time_tf[i].flags |= UI_W_FOCUSED;
            g_time_tf[i].caret_on = 1;
        } else {
            g_time_tf[i].flags &= (uint16_t)~UI_W_FOCUSED;
            g_time_tf[i].caret_on = 0;
        }
    }
}

static int parse_field_int(int i, int fallback)
{
    const char *s = g_time_buf[i];
    int v = 0;
    int any = 0;

    if (!s)
        return fallback;
    while (*s == ' ')
        s++;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        any = 1;
        s++;
    }
    return any ? v : fallback;
}

static void time_clamp_day(void)
{
    int maxd = days_in_month(g_tm.tm_year + 1900, g_tm.tm_mon);

    if (g_tm.tm_mday < 1)
        g_tm.tm_mday = 1;
    if (g_tm.tm_mday > maxd)
        g_tm.tm_mday = maxd;
}

static void time_commit_fields(void)
{
    int hour = parse_field_int(TF_HOUR, hour_display());
    int year = parse_field_int(TF_YEAR, g_tm.tm_year + 1900);
    int mon = parse_field_int(TF_MON, g_tm.tm_mon + 1);
    int day = parse_field_int(TF_DAY, g_tm.tm_mday);
    int min = parse_field_int(TF_MIN, g_tm.tm_min);
    int sec = parse_field_int(TF_SEC, g_tm.tm_sec);

    if (g_prefs.clock_24) {
        if (hour < 0)
            hour = 0;
        if (hour > 23)
            hour = 23;
        g_tm.tm_hour = hour;
    } else {
        int pm = g_tm.tm_hour >= 12;
        if (hour < 1)
            hour = 1;
        if (hour > 12)
            hour = 12;
        if (hour == 12)
            g_tm.tm_hour = pm ? 12 : 0;
        else
            g_tm.tm_hour = pm ? hour + 12 : hour;
    }
    if (min < 0)
        min = 0;
    if (min > 59)
        min = 59;
    if (sec < 0)
        sec = 0;
    if (sec > 59)
        sec = 59;
    if (year < 1970)
        year = 1970;
    if (year > 2099)
        year = 2099;
    if (mon < 1)
        mon = 1;
    if (mon > 12)
        mon = 12;
    g_tm.tm_min = min;
    g_tm.tm_sec = sec;
    g_tm.tm_year = year - 1900;
    g_tm.tm_mon = mon - 1;
    g_tm.tm_mday = day;
    time_clamp_day();
    time_sync_fields();
}

static void time_focus_field(int i)
{
    if (g_time_focus >= 0 && g_time_focus != i)
        time_commit_fields();
    g_time_focus = i;
    g_time_dirty = 1;
    time_sync_fields();
    if (i >= 0 && i < TF_COUNT) {
        g_time_tf[i].sel = 0;
        g_time_tf[i].cursor = g_time_tf[i].len;
        g_time_tf[i].flags |= UI_W_FOCUSED;
        g_time_tf[i].caret_on = 1;
    }
}

static void time_nudge_field(int i, int dir)
{
    time_commit_fields();
    if (i == TF_HOUR)
        g_tm.tm_hour = (g_tm.tm_hour + dir + 24) % 24;
    else if (i == TF_MIN)
        g_tm.tm_min = (g_tm.tm_min + dir + 60) % 60;
    else if (i == TF_SEC)
        g_tm.tm_sec = (g_tm.tm_sec + dir + 60) % 60;
    else if (i == TF_YEAR) {
        g_tm.tm_year += dir;
        if (g_tm.tm_year < 70)
            g_tm.tm_year = 70;
        if (g_tm.tm_year > 199)
            g_tm.tm_year = 199;
    } else if (i == TF_MON)
        g_tm.tm_mon = (g_tm.tm_mon + dir + 12) % 12;
    else if (i == TF_DAY) {
        int maxd = days_in_month(g_tm.tm_year + 1900, g_tm.tm_mon);
        g_tm.tm_mday += dir;
        if (g_tm.tm_mday < 1)
            g_tm.tm_mday = maxd;
        if (g_tm.tm_mday > maxd)
            g_tm.tm_mday = 1;
    }
    time_clamp_day();
    g_time_dirty = 1;
    g_time_focus = i;
    time_sync_fields();
}

static int time_page_y_time(void)
{
    return 4 + (int)g_m.header_font_h + 6;
}

static int time_page_y_time_labs(void)
{
    return time_page_y_time() + 12;
}

static int time_page_y_date(void)
{
    return time_page_y_time_labs() + 28;
}

static int time_page_y_date_labs(void)
{
    return time_page_y_date() + 12;
}

static int time_page_y_set(void)
{
    return time_page_y_date_labs() + 28;
}

static int time_page_y_clock(void)
{
    return time_page_y_set() + (int)g_m.button_h + 8;
}

static void time_date_dd_geom(const gfx_rect_t *page, gfx_rect_t *r)
{
    r->x = (int16_t)(page->x + 40);
    r->y = (int16_t)(page->y + time_page_y_clock() + 34);
    r->w = 118;
    r->h = 16;
}

static void theme_list_rect(const gfx_rect_t *page, gfx_rect_t *lr)
{
    lr->x = page->x;
    lr->y = (int16_t)(page->y + 4 + g_m.header_font_h + 4);
    lr->w = (int16_t)(page->w - 4);
    lr->h = THEME_LIST_H;
}

static int theme_swatch_y(const gfx_rect_t *page)
{
    return page->y + 4 + g_m.header_font_h + 4 + THEME_LIST_H + 6;
}

static int theme_font_y(const gfx_rect_t *page)
{
    return theme_swatch_y(page) + 34;
}

static void time_field_geom(const gfx_rect_t *page, int i,
                            gfx_rect_t *tf, gfx_rect_t *up, gfx_rect_t *dn)
{
    int col = i % 3;
    int row = i / 3;
    int col_w = page->w / 3;
    int x = page->x + col * col_w;
    int y = page->y + (row ? time_page_y_date_labs() : time_page_y_time_labs()) + 12;
    int fw = (i == TF_YEAR) ? 36 : 26;

    tf->x = (int16_t)x;
    tf->y = (int16_t)y;
    tf->w = (int16_t)fw;
    tf->h = 16;
    up->x = (int16_t)(x + fw + 1);
    up->y = (int16_t)y;
    up->w = 14;
    up->h = 16;
    dn->x = (int16_t)(x + fw + 16);
    dn->y = (int16_t)y;
    dn->w = 14;
    dn->h = 16;
}

static void time_ampm_geom(const gfx_rect_t *page, gfx_rect_t *r)
{
    gfx_rect_t tf, up, dn;

    time_field_geom(page, TF_HOUR, &tf, &up, &dn);
    r->x = (int16_t)(dn.x + dn.w + 2);
    r->y = dn.y;
    r->w = 26;
    r->h = 16;
}

static int time_apply_set(void)
{
    time_t t;

    time_commit_fields();
    g_tm.tm_isdst = -1;
    t = mktime(&g_tm);
    if (t > 0) {
        crisp_set_time(t);
        g_time_dirty = 0;
        g_time_focus = -1;
        time_sync_fields();
        return 1;
    }
    return 0;
}

static void on_theme_pat_picked(const char *new_ref, void *ctx)
{
    int slot = *(int *)ctx;
    char *dst = pat_target_ref(slot);
    strncpy(dst, new_ref, CRISP_PAT_REF_MAX - 1);
    dst[CRISP_PAT_REF_MAX - 1] = '\0';
    if (slot == 0) {
        uint16_t bid = GFX_PAT_LTGRAY;
        if (crisp_pat_load_ref(new_ref, &bid, 0) == 0)
            g_prefs.wallpaper = (int)bid;
    }
    strcpy(g_prefs.theme_name, "Custom");
    reload_custom_pats();
    save_prefs();
}

static void draw_page(const gfx_rect_t *page)
{
    int y = 4;
    int i;
    char line[48];
    gfx_rect_t r;

    switch (g_sb.selected) {
    case PG_THEME: {
        static const char *const slot_lbls[4] = { "Desk", "Active", "Inact", "Slim" };
        char ftmp[24];
        gfx_rect_t lr;
        int sy, fy, bw;

        theme_list_rect(page, &lr);
        gfx_draw_header(page->x, page->y + y, "Themes");
        ui_w_list_draw(&lr, &g_theme_list);

        /* 4 pattern preview swatches */
        sy = theme_swatch_y(page);
        bw = (page->w - 16) / 4;
        for (i = 0; i < 4; i++) {
            gfx_rect_t sr;
            sr.x = (int16_t)(page->x + i * (bw + 4));
            sr.y = (int16_t)sy;
            sr.w = (int16_t)bw;
            sr.h = 18;
            draw_pat_swatch_ref(&sr, pat_target_ref(i), 0);
            gfx_draw_text(sr.x + 2, sr.y + 20, slot_lbls[i]);
        }

        /* UI Font selectors */
        fy = theme_font_y(page);
        gfx_draw_text(page->x, fy + 2, "Body:");
        snprintf(line, sizeof(line), "%s...",
                 font_display_name(g_prefs.body_font, UI_FONT_BODY, ftmp, sizeof(ftmp)));
        r.x = (int16_t)(page->x + 56); r.y = (int16_t)fy;
        r.w = (int16_t)(page->w - 60); r.h = 16;
        ui_draw_button(&r, line, 0);

        fy += 18;
        gfx_draw_text(page->x, fy + 2, "Header:");
        snprintf(line, sizeof(line), "%s...",
                 font_display_name(g_prefs.header_font, UI_FONT_HEADER, ftmp, sizeof(ftmp)));
        r.y = (int16_t)fy;
        ui_draw_button(&r, line, 0);

        fy += 18;
        gfx_draw_text(page->x, fy + 2, "Title:");
        snprintf(line, sizeof(line), "%s...",
                 font_display_name(g_prefs.chrome_font, UI_FONT_CHROME, ftmp, sizeof(ftmp)));
        r.y = (int16_t)fy;
        ui_draw_button(&r, line, 0);

        fy += 20;
        draw_check(page->x, fy, "Thin titlebars", g_prefs.thin_title);

        /* Save Theme... button */
        r.w = 96; r.h = 18;
        r.x = (int16_t)(page->x + page->w - 4 - r.w);
        r.y = (int16_t)(page->y + page->h - 22);
        ui_draw_button(&r, "Save Theme...", UI_BUTTON_DEFAULT);
        break;
    }
    case PG_DOCK: {
        int col2 = page->x + page->w / 2;
        int y1 = y;
        gfx_draw_header(page->x, page->y + y1, "Dock icons");
        gfx_draw_header(col2, page->y + y1, "Edit button");
        y1 += g_m.header_font_h + 6;
        draw_radio(page->x, page->y + y1, "32 x 32", 32, (int16_t)g_prefs.dock_icon);
        draw_radio(col2, page->y + y1, "Left", 0, (int16_t)g_prefs.dock_edit_side);
        y1 += 16;
        draw_radio(page->x, page->y + y1, "16 x 16", 16, (int16_t)g_prefs.dock_icon);
        draw_radio(col2, page->y + y1, "Right", 1, (int16_t)g_prefs.dock_edit_side);
        y1 += 22;
        gfx_draw_header(page->x, page->y + y1, "Auto-hide");
        y1 += g_m.header_font_h + 6;
        draw_check(page->x, page->y + y1, "Smart auto-hide", g_prefs.dock_autohide);
        y1 += 18;
        draw_check(page->x, page->y + y1, "Hide dock when maximized", g_prefs.dock_hide_on_max);
        y1 += 18;
        if (g_prefs.dock_autohide) {
            static const char *delays[] = { "Fast (1s)", "Normal (2s)", "Slow (3s)" };
            for (i = 0; i < 3; i++) {
                draw_radio(page->x + 12, page->y + y1, delays[i], (int16_t)i,
                           (int16_t)g_prefs.dock_autohide_delay);
                y1 += 16;
            }
        }
        y1 += 6;
        gfx_draw_header(page->x, page->y + y1, "Folder view");
        y1 += g_m.header_font_h + 6;
        draw_radio(page->x, page->y + y1, "Icons", 0, (int16_t)g_prefs.dock_apps_view);
        draw_radio(col2, page->y + y1, "List", 1, (int16_t)g_prefs.dock_apps_view);
        break;
    }
    case PG_PANEL: {
        const crisp_panel_setting_t *cat = 0;
        int ncat = crisp_panel_settings_catalog(&cat);
        int corner = g_prefs.panel_corner;
        char hk[20];

        if (corner < CRISP_PANEL_TL || corner > CRISP_PANEL_BR)
            corner = CRISP_PANEL_TL;
        gfx_draw_header(page->x, page->y + y, "Status Panel");
        y += g_m.header_font_h + 4;

        gfx_draw_text(page->x, page->y + y, "Corner:");
        y += 14;
        {
            int col2 = page->x + page->w / 2;
            draw_radio(page->x, page->y + y, g_corner_names[0], 0, (int16_t)corner);
            draw_radio(col2, page->y + y, g_corner_names[1], 1, (int16_t)corner);
            y += 16;
            draw_radio(page->x, page->y + y, g_corner_names[2], 2, (int16_t)corner);
            draw_radio(col2, page->y + y, g_corner_names[3], 3, (int16_t)corner);
            y += 16;
        }
        y += 4;

        gfx_draw_text(page->x, page->y + y + 2, "Shortcut:");
        format_hotkey(g_prefs.panel_hotkey, hk, sizeof(hk));
        r.x = (int16_t)(page->x + 68);
        r.y = (int16_t)(page->y + y);
        r.w = 112;
        r.h = 16;
        ui_draw_button(&r, hk, g_capturing_key ? UI_BUTTON_PRESSED : 0);
        y += 21;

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
        y += 46;
        draw_check(page->x, page->y + y, "Start desktop at boot", g_prefs.boot_desktop);
        y += 18;
        gfx_draw_text(page->x, page->y + y, "Takes effect on next boot.");
        break;
    case PG_TIME: {
        static const char *const labs[TF_COUNT] = {
            "Hour", "Min", "Sec", "Year", "Month", "Day"
        };
        static const char *const mon_abbr[] = {
            "Jan", "Feb", "Mar", "Apr", "May", "Jun",
            "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
        };
        int col2 = page->x + page->w / 2;
        time_t nowt;
        struct tm live;
        int fi;

        gfx_draw_header(page->x, page->y + y, "Date & Time");
        nowt = time(NULL);
        if (localtime(&nowt)) {
            live = *localtime(&nowt);
            if (g_prefs.clock_24) {
                strftime(line, sizeof(line), "%H:%M:%S", &live);
            } else {
                int hour12 = live.tm_hour % 12;
                if (hour12 == 0)
                    hour12 = 12;
                snprintf(line, sizeof(line), "%d:%02d:%02d %s",
                         hour12, live.tm_min, live.tm_sec,
                         live.tm_hour < 12 ? "AM" : "PM");
            }
            gfx_draw_text(page->x + page->w - gfx_measure_text(line) - 4,
                          page->y + y + 2, line);
        }

        y = time_page_y_time();
        gfx_draw_bold(page->x, page->y + y, "Time");
        y = time_page_y_date();
        gfx_draw_bold(page->x, page->y + y, "Date");
        for (fi = 0; fi < TF_COUNT; fi++) {
            gfx_rect_t tf, up, dn;
            int col = fi % 3;
            int lab_y = page->y + ((fi < 3) ? time_page_y_time_labs() : time_page_y_date_labs());

            time_field_geom(page, fi, &tf, &up, &dn);
            gfx_draw_text(page->x + col * (page->w / 3), lab_y, labs[fi]);
            if (fi == TF_MON) {
                int mon = g_tm.tm_mon;
                if (mon < 0)
                    mon = 0;
                if (mon > 11)
                    mon = 11;
                gfx_draw_text(page->x + col * (page->w / 3) + 38, lab_y, mon_abbr[mon]);
            }
            ui_w_textfield_draw(&tf, &g_time_tf[fi]);
            ui_draw_button(&up, "+", 0);
            ui_draw_button(&dn, "-", 0);
        }
        if (!g_prefs.clock_24) {
            gfx_rect_t ap;
            time_ampm_geom(page, &ap);
            ui_draw_button(&ap, g_tm.tm_hour < 12 ? "AM" : "PM", 0);
        }

        r.x = page->x;
        r.y = (int16_t)(page->y + time_page_y_set());
        r.w = 80;
        r.h = g_m.button_h;
        ui_draw_button(&r, "Set Time", g_time_dirty ? UI_BUTTON_DEFAULT : 0);

        y = time_page_y_clock();
        gfx_draw_text(page->x, page->y + y, "Clock:");
        y += 14;
        draw_radio(page->x, page->y + y, "12-hour", 0, (int16_t)g_prefs.clock_24);
        draw_radio(col2, page->y + y, "24-hour", 1, (int16_t)g_prefs.clock_24);
        y += 20;
        gfx_draw_text(page->x, page->y + y + 3, "Date:");
        time_date_dd_geom(page, &r);
        g_date_dd.selected = (int16_t)g_prefs.date_fmt;
        ui_w_dropdown_draw(&r, &g_date_dd);
        break;
    }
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
    case PG_SAVER: {
        const crisp_saver_def_t *def;
        int sel = g_saver_list.selected;
        gfx_rect_t lr;
        gfx_draw_header(page->x, page->y + 4, "Screensaver");
        gfx_draw_text(page->x, saver_delay_y(page) + 2, "Delay:");
        saver_delay_geom(page, &r);
        g_delay_dd.selected = (int16_t)delay_index(g_prefs.saver_delay);
        ui_w_dropdown_draw(&r, &g_delay_dd);
        saver_list_geom(page, &lr);
        ui_w_list_draw(&lr, &g_saver_list);
        if (sel < 0 || sel >= crisp_saver_count())
            sel = 0;
        def = crisp_saver_get(sel);
        for (i = 0; i < def->nparams && i < CRISP_SAVER_PARAMS; i++) {
            gfx_rect_t minus, plus;
            char num[8];
            int py = saver_param_y(page) + i * 18;
            saver_step_geom(page, i, &minus, &plus);
            gfx_draw_text(page->x, py + 2, def->param[i].name);
            ui_draw_button(&minus, "-", 0);
            snprintf(num, sizeof(num), "%d", g_prefs.saver_param[sel][i]);
            gfx_draw_text(minus.x + 26, py + 2, num);
            ui_draw_button(&plus, "+", 0);
        }
        saver_preview_geom(page, &r);
        ui_draw_button(&r, "Preview", 0);
        break;
    }
    case PG_SOUND:
        gfx_draw_header(page->x, page->y + y, "Sound");
        y += g_m.header_font_h + 8;
        gfx_draw_text(page->x, page->y + y, "Alert beep");
        y += 20;
        r.x = page->x; r.y = (int16_t)(page->y + y); r.w = 72; r.h = g_m.button_h;
        ui_draw_button(&r, "Test", 0);
        break;
    case PG_NET:
        settings_net_draw(page);
        break;
    case PG_BOOT:
        settings_boot_draw(page);
        break;
    default:
        if (g_wom_page >= 0 && g_sb.selected == g_wom_page)
            settings_wombat_draw(page);
        else if (g_sb.selected >= PG_COUNT)
            ext_page_draw(g_sb.selected - PG_COUNT, page);
        break;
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
        gfx_fill_rect(&c, GFX_PAT_WHITE);
        ui_w_sidebar_draw(&side, &g_sb);
        draw_page(&page);
        if (g_sb.selected == PG_TIME && g_date_dd.open) {
            gfx_rect_t dd;
            time_date_dd_geom(&page, &dd);
            ui_w_dropdown_draw_popup(&dd, &g_date_dd);
        }
        if (g_sb.selected == PG_SAVER && g_delay_dd.open) {
            gfx_rect_t dd;
            saver_delay_geom(&page, &dd);
            ui_w_dropdown_draw_popup(&dd, &g_delay_dd);
        }
        if (g_sb.selected == PG_BOOT)
            settings_boot_draw_overlay(&page);
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
}

void settings_redraw_parent(void)
{
    draw();
}

static void settings_fast_page(void)
{
    gfx_rect_t c, side, page;

    if (ui_win_content(g_win, &c) != 0) {
        ui_win_invalidate(g_win, 0);
        return;
    }
    layout(&c, &side, &page);
    if (ui_win_begin_scroll(g_win) == 0) {
        gfx_fill_rect(&page, GFX_PAT_WHITE);
        draw_page(&page);
        if (g_sb.selected == PG_TIME && g_date_dd.open) {
            gfx_rect_t dd;
            time_date_dd_geom(&page, &dd);
            ui_w_dropdown_draw_popup(&dd, &g_date_dd);
        }
        if (g_sb.selected == PG_SAVER && g_delay_dd.open) {
            gfx_rect_t dd;
            saver_delay_geom(&page, &dd);
            ui_w_dropdown_draw_popup(&dd, &g_delay_dd);
        }
        if (g_sb.selected == PG_BOOT)
            settings_boot_draw_overlay(&page);
        ui_win_end_draw();
    } else {
        ui_win_invalidate(g_win, &page);
    }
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

static int time_page_event(const gfx_rect_t *page, const ui_event_t *ev)
{
    int i;

    if (!page || !ev)
        return 0;

    if (ev->type == UI_EV_MOUSE_DOWN) {
        for (i = 0; i < TF_COUNT; i++) {
            gfx_rect_t tf, up, dn;
            time_field_geom(page, i, &tf, &up, &dn);
            if (gfx_rect_contains(&tf, ev->x, ev->y)) {
                time_focus_field(i);
                ui_w_textfield_event(&tf, &g_time_tf[i], ev);
                g_time_tf[i].sel = 0;
                g_time_tf[i].cursor = g_time_tf[i].len;
                return 1;
            }
        }
        if (g_time_focus >= 0) {
            time_commit_fields();
            g_time_focus = -1;
            time_sync_fields();
            return 1;
        }
        return 0;
    }

    if (ev->type == UI_EV_KEY && g_time_focus >= 0) {
        gfx_rect_t tf, up, dn;
        int rc;

        if (ev->key == UI_KEY_TAB) {
            int next = g_time_focus + ((ev->mods & UI_MOD_SHIFT) ? TF_COUNT - 1 : 1);
            time_focus_field(next % TF_COUNT);
            return 1;
        }
        if (ev->key == UI_KEY_UP) {
            time_nudge_field(g_time_focus, 1);
            return 1;
        }
        if (ev->key == UI_KEY_DOWN) {
            time_nudge_field(g_time_focus, -1);
            return 1;
        }
        if (ev->key == UI_KEY_ENTER || ev->key == '\n') {
            time_apply_set();
            return 1;
        }
        if (ev->key >= 32 && ev->key < 127 &&
            (ev->key < '0' || ev->key > '9') &&
            !(ev->mods & UI_MOD_CMD))
            return 1;
        time_field_geom(page, g_time_focus, &tf, &up, &dn);
        rc = ui_w_textfield_event(&tf, &g_time_tf[g_time_focus], ev);
        if (rc) {
            g_time_dirty = 1;
            return 1;
        }
    }
    return 0;
}

static int click_page(const gfx_rect_t *page, int x, int y)
{
    int i;
    int y0;

    switch (g_sb.selected) {
    case PG_THEME: {
        static const char *const slot_titles[4] = {
            "Wallpaper Pattern",
            "Active Title Pattern",
            "Inactive Title Pattern",
            "Slim Title Pattern"
        };
        int sy = theme_swatch_y(page);
        int bw = (page->w - 16) / 4;
        int fy = theme_font_y(page);
        gfx_rect_t r;

        for (i = 0; i < 4; i++) {
            r.x = (int16_t)(page->x + i * (bw + 4));
            r.y = (int16_t)sy;
            r.w = (int16_t)bw;
            r.h = 32;
            if (gfx_rect_contains(&r, x, y)) {
                int slot = i;
                char tmp_ref[CRISP_PAT_REF_MAX];
                strncpy(tmp_ref, pat_target_ref(slot), sizeof(tmp_ref) - 1);
                tmp_ref[sizeof(tmp_ref) - 1] = '\0';
                settings_pat_picker_run(slot_titles[slot], tmp_ref, sizeof(tmp_ref),
                                        on_theme_pat_picked, &slot);
                reload_custom_pats();
                reload_themes();
                ui_win_invalidate(g_win, 0);
                return 1;
            }
        }
        r.x = (int16_t)(page->x + 56);
        r.w = (int16_t)(page->w - 60);
        r.h = 16;
        r.y = (int16_t)fy;
        if (gfx_rect_contains(&r, x, y)) {
            if (font_pick_target("Body Font", g_prefs.body_font,
                                 (int)sizeof(g_prefs.body_font), UI_FONT_BODY)) {
                strcpy(g_prefs.theme_name, "Custom");
                save_prefs();
            }
            ui_win_invalidate(g_win, 0);
            return 1;
        }
        r.y = (int16_t)(fy + 18);
        if (gfx_rect_contains(&r, x, y)) {
            if (font_pick_target("Header Font", g_prefs.header_font,
                                 (int)sizeof(g_prefs.header_font), UI_FONT_HEADER)) {
                strcpy(g_prefs.theme_name, "Custom");
                save_prefs();
            }
            ui_win_invalidate(g_win, 0);
            return 1;
        }
        r.y = (int16_t)(fy + 36);
        if (gfx_rect_contains(&r, x, y)) {
            if (font_pick_target("Title Font", g_prefs.chrome_font,
                                 (int)sizeof(g_prefs.chrome_font), UI_FONT_CHROME)) {
                strcpy(g_prefs.theme_name, "Custom");
                save_prefs();
            }
            ui_win_invalidate(g_win, 0);
            return 1;
        }
        if (y >= fy + 56 && y < fy + 72 &&
            x >= page->x && x < page->x + 120) {
            g_prefs.thin_title = !g_prefs.thin_title;
            strcpy(g_prefs.theme_name, "Custom");
            save_prefs();
            reload_themes();
            return 1;
        }
        r.w = 96; r.h = 18;
        r.x = (int16_t)(page->x + page->w - 4 - r.w);
        r.y = (int16_t)(page->y + page->h - 22);
        if (gfx_rect_contains(&r, x, y)) {
            char dir[128];
            char tname[CRISP_THEME_NAME_MAX];
            memset(tname, 0, sizeof(tname));
            if (strcmp(g_prefs.theme_name, "Custom") != 0)
                strncpy(tname, g_prefs.theme_name, sizeof(tname) - 1);
            if (crisp_theme_dir(dir, sizeof(dir)) == 0 &&
                ui_save_file_in_dir("Save Theme", dir, ".thm",
                                    tname, (int)sizeof(tname)) == 0) {
                crisp_theme_t th;
                crisp_theme_from_prefs(&g_prefs, &th);
                strncpy(th.name, tname, sizeof(th.name) - 1);
                if (crisp_theme_save(tname, &th) == 0) {
                    strncpy(g_prefs.theme_name, tname, sizeof(g_prefs.theme_name) - 1);
                    save_prefs();
                    reload_themes();
                }
            }
            return 1;
        }
        return 0;
    }
    case PG_DOCK: {
        int col2 = page->x + page->w / 2;
        y0 = 4 + g_m.header_font_h + 6;
        i = hit_radio_col(page, x, y, y0, 2, 16);
        if (i >= 0) {
            if (x < col2) {
                int want = (i == 0) ? 32 : 16;
                if (g_prefs.dock_icon != want) {
                    if (want == 32) {
                        char pins[CRISP_DOCK_MAX][CRISP_APP_PATH];
                        int np = crisp_dock_load(pins, CRISP_DOCK_MAX);
                        if (np > CRISP_DOCK_MAX_32) {
                            char msg[80];
                            snprintf(msg, sizeof(msg),
                                     "Remove %d dock item%s to switch to 32x32.",
                                     np - CRISP_DOCK_MAX_32,
                                     (np - CRISP_DOCK_MAX_32) == 1 ? "" : "s");
                            ui_alert("Dock Too Full", msg);
                            ui_win_invalidate(g_win, 0);
                            return 0;
                        }
                    }
                    g_prefs.dock_icon = want;
                    save_prefs();
                    return 1;
                }
            } else {
                if (g_prefs.dock_edit_side != i) {
                    g_prefs.dock_edit_side = i;
                    save_prefs();
                    return 1;
                }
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
        y0 += 18;
        if (y >= page->y + y0 && y < page->y + y0 + 14 &&
            x >= page->x && x < page->x + page->w) {
            g_prefs.dock_hide_on_max = !g_prefs.dock_hide_on_max;
            save_prefs();
            return 1;
        }
        y0 += 18;
        if (g_prefs.dock_autohide) {
            i = hit_radio_col(page, x, y, y0, 3, 16);
            if (i >= 0 && g_prefs.dock_autohide_delay != i) {
                g_prefs.dock_autohide_delay = i;
                save_prefs();
                return 1;
            }
            y0 += 3 * 16;
        }
        y0 += 6 + g_m.header_font_h + 6;
        if (y >= page->y + y0 && y < page->y + y0 + 14 &&
            x >= page->x && x < page->x + page->w) {
            int want = (x >= col2) ? 1 : 0;
            if (g_prefs.dock_apps_view != want) {
                g_prefs.dock_apps_view = want;
                save_prefs();
                return 1;
            }
            return 0;
        }
        return 0;
    }
    case PG_PANEL: {
        const crisp_panel_setting_t *cat = 0;
        int ncat = crisp_panel_settings_catalog(&cat);
        int py = page->y + 4 + g_m.header_font_h + 4;
        gfx_rect_t br;
        int was_cap = g_capturing_key;

        g_capturing_key = 0;
        py += 14;
        {
            int col2 = page->x + page->w / 2;
            int row;
            for (row = 0; row < 2; row++) {
                int ry = py + row * 16;
                if (y >= ry && y < ry + 14 && x >= page->x && x < page->x + page->w) {
                    int want = (x >= col2) ? (row * 2 + 1) : (row * 2);
                    if (g_prefs.panel_corner != want) {
                        g_prefs.panel_corner = want;
                        save_prefs();
                    }
                    return 1;
                }
            }
        }
        py += 2 * 16 + 4;
        br.x = (int16_t)(page->x + 68);
        br.w = 112;
        br.h = 16;
        br.y = (int16_t)py;
        if (gfx_rect_contains(&br, x, y)) {
            g_capturing_key = 1;
            return 1;
        }
        py += 21 + 15;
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
    case PG_USER: {
        int cy = page->y + 4 + g_m.header_font_h + 8 + 16 + 22 + 8;
        if (y >= cy && y < cy + 16 && x >= page->x && x < page->x + page->w) {
            g_prefs.boot_desktop = !g_prefs.boot_desktop;
            save_prefs();
            return 1;
        }
        return 0;
    }
    case PG_MOUSE:
        y0 = 4 + g_m.header_font_h + 8;
        i = hit_radio_col(page, x, y, y0, 4, 18);
        if (i >= 0 && g_prefs.mouse_speed != i) {
            g_prefs.mouse_speed = i;
            save_prefs();
            return 1;
        }
        return 0;
    case PG_SAVER: {
        const crisp_saver_def_t *def;
        int sel = g_saver_list.selected;
        gfx_rect_t preview;
        if (sel < 0 || sel >= crisp_saver_count())
            sel = 0;
        def = crisp_saver_get(sel);
        for (i = 0; i < def->nparams && i < CRISP_SAVER_PARAMS; i++) {
            gfx_rect_t minus, plus;
            int v = g_prefs.saver_param[sel][i];
            saver_step_geom(page, i, &minus, &plus);
            if (gfx_rect_contains(&minus, x, y))
                v--;
            else if (gfx_rect_contains(&plus, x, y))
                v++;
            else
                continue;
            if (v < def->param[i].min)
                v = def->param[i].min;
            if (v > def->param[i].max)
                v = def->param[i].max;
            if (v != g_prefs.saver_param[sel][i]) {
                g_prefs.saver_param[sel][i] = v;
                save_prefs();
            }
            return 1;
        }
        saver_preview_geom(page, &preview);
        if (gfx_rect_contains(&preview, x, y)) {
            crisp_saver_host_start(&g_preview, sel, g_prefs.saver_param[sel], 1);
            return 0;
        }
        return 0;
    }
    case PG_TIME: {
        int col2 = page->x + page->w / 2;
        int y0;
        int fi;
        int by = page->y + time_page_y_set();

        for (fi = 0; fi < TF_COUNT; fi++) {
            gfx_rect_t tf, up, dn;
            time_field_geom(page, fi, &tf, &up, &dn);
            if (gfx_rect_contains(&up, x, y)) {
                time_nudge_field(fi, 1);
                return 1;
            }
            if (gfx_rect_contains(&dn, x, y)) {
                time_nudge_field(fi, -1);
                return 1;
            }
        }
        if (!g_prefs.clock_24) {
            gfx_rect_t ap;
            time_ampm_geom(page, &ap);
            if (gfx_rect_contains(&ap, x, y)) {
                time_commit_fields();
                g_tm.tm_hour = (g_tm.tm_hour + 12) % 24;
                g_time_dirty = 1;
                time_sync_fields();
                return 1;
            }
        }
        if (y >= by && y < by + g_m.button_h && x >= page->x && x < page->x + 80) {
            time_apply_set();
            return 1;
        }
        y0 = time_page_y_clock() + 14;
        i = hit_radio_col(page, x, y, y0, 1, 18);
        if (i >= 0) {
            int want = (x < col2) ? 0 : 1;
            if (g_prefs.clock_24 != want) {
                time_commit_fields();
                g_prefs.clock_24 = want;
                save_prefs();
                time_sync_fields();
                return 1;
            }
            return 0;
        }
        return 0;
    }
    case PG_SOUND: {
        int by = page->y + 4 + g_m.header_font_h + 8 + 20;
        if (y >= by && y < by + g_m.button_h && x >= page->x && x < page->x + 72)
            crisp_beep();
        return 0;
    }
    case PG_NET:
    case PG_BOOT:
        (void)x;
        (void)y;
        return 0;
    default:
        if (g_wom_page >= 0 && g_sb.selected == g_wom_page)
            return 0;
        if (g_sb.selected >= PG_COUNT)
            return ext_page_click(g_sb.selected - PG_COUNT, page, x, y);
        return 0;
    }
}

static void select_page_by_name(const char *name)
{
    if (!name || !name[0])
        return;
    if (strcmp(name, "network") == 0)
        g_sb.selected = PG_NET;
    else if (strcmp(name, "user") == 0)
        g_sb.selected = PG_USER;
    else if (strcmp(name, "themes") == 0 || strcmp(name, "theme") == 0)
        g_sb.selected = PG_THEME;
    else if (strcmp(name, "dock") == 0)
        g_sb.selected = PG_DOCK;
    else if (strcmp(name, "panel") == 0)
        g_sb.selected = PG_PANEL;
    else if (strcmp(name, "windows") == 0)
        g_sb.selected = PG_WIN;
    else if (strcmp(name, "time") == 0)
        g_sb.selected = PG_TIME;
    else if (strcmp(name, "mouse") == 0)
        g_sb.selected = PG_MOUSE;
    else if (strcmp(name, "saver") == 0 || strcmp(name, "screensaver") == 0)
        g_sb.selected = PG_SAVER;
    else if (strcmp(name, "sound") == 0)
        g_sb.selected = PG_SOUND;
    else if (strcmp(name, "boot") == 0)
        g_sb.selected = PG_BOOT;
    else if (strcmp(name, "wombat") == 0 ||
             strcmp(name, "open-wombat") == 0 ||
             strcmp(name, "openwombat") == 0) {
        if (g_wom_page >= 0)
            g_sb.selected = (int16_t)g_wom_page;
    } else {
        int ei = ext_page_find_by_id(name);
        if (ei >= 0)
            g_sb.selected = (int16_t)(PG_COUNT + ei);
    }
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
    reload_custom_pats();
    reload_themes();
    g_npanel_pins = crisp_panel_pins_load(g_panel_pins, CRISP_PANEL_PIN_MAX);
    if (g_npanel_pins < 0)
        g_npanel_pins = 0;
    load_user();
    settings_net_init();
    settings_boot_init();
    ext_pages_init();
    settings_wombat_init();
    saver_ui_init();
    now = time(NULL);
    if (localtime(&now))
        g_tm = *localtime(&now);
    g_time_focus = -1;
    {
        int ti;
        for (ti = 0; ti < TF_COUNT; ti++) {
            memset(&g_time_tf[ti], 0, sizeof(g_time_tf[ti]));
            g_time_tf[ti].buf = g_time_buf[ti];
            g_time_tf[ti].cap = sizeof(g_time_buf[ti]);
        }
        time_sync_fields();
    }

    {
        int pi;
        int next = PG_COUNT;
        for (pi = 0; pi < PG_COUNT; pi++)
            g_all_items[pi] = g_items[pi];
        for (pi = 0; pi < ext_pages_count(); pi++, next++) {
            memset(&g_all_items[next], 0, sizeof(g_all_items[0]));
            g_all_items[next].label = ext_page_title(pi);
        }
        g_wom_page = -1;
        if (settings_wombat_present()) {
            memset(&g_all_items[next], 0, sizeof(g_all_items[0]));
            g_all_items[next].label = "open-wombat";
            g_wom_page = next;
            next++;
        }
        g_total_pages = next;
    }

    memset(&g_sb, 0, sizeof(g_sb));
    g_sb.items = g_all_items;
    g_sb.count = (int16_t)g_total_pages;
    g_sb.selected = 0;
    if (argc > 1 && argv[1])
        select_page_by_name(argv[1]);

    memset(&g_user_tf, 0, sizeof(g_user_tf));
    g_user_tf.buf = g_user_buf;
    g_user_tf.cap = sizeof(g_user_buf);
    g_user_tf.len = (uint16_t)strlen(g_user_buf);
    g_user_tf.cursor = g_user_tf.len;
    g_user_tf.sel = g_user_tf.cursor;
    g_user_tf.flags = UI_W_FOCUSED;

    memset(&g_date_dd, 0, sizeof(g_date_dd));
    g_date_dd.items = g_date_fmt_labs;
    g_date_dd.count = 5;
    g_date_dd.selected = (int16_t)g_prefs.date_fmt;

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_SETTINGS;
    d.w = 380;
    d.h = 282;
    if (d.w > wa.w - 12)
        d.w = (int16_t)(wa.w - 12);
    if (d.h > wa.h - 12)
        d.h = (int16_t)(wa.h - 12);
    d.x = (int16_t)(wa.x + 12);
    d.y = (int16_t)(wa.y + 8);
    d.title = "Settings";
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_icon(g_win, crisp_app_icon("settings"));
    ui_win_set_menu(g_win, g_menus, 1, 0);

    while (!g_quit) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_REDRAW && crisp_saver_host_active(&g_preview)) {
            crisp_saver_host_event(&g_preview, &ev);
            draw();
            crisp_saver_host_event(&g_preview, &ev);
            continue;
        }
        if (crisp_saver_host_event(&g_preview, &ev))
            continue;
        if (ev.type == UI_EV_TIMER && ev.win == (uint16_t)g_win &&
            ev.key == SETTINGS_SAVE_TIMER) {
            flush_prefs();
            continue;
        }
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)g_win)
            break;
        if (ev.type == UI_EV_MENU && ev.key == CMD_CLOSE)
            break;
        if (ev.type == UI_EV_OPEN) {
            char open_arg[64];
            if (ui_app_open_arg(open_arg, (int)sizeof(open_arg)) > 0) {
                select_page_by_name(open_arg);
                g_capturing_key = 0;
                ui_win_invalidate(g_win, 0);
            }
            continue;
        }
        if (ev.type == UI_EV_REDRAW) {
            if (g_sb.selected == PG_TIME && !g_time_dirty) {
                now = time(NULL);
                if (localtime(&now)) {
                    g_tm = *localtime(&now);
                    time_sync_fields();
                }
            }
            draw();
            continue;
        }
        if (ui_win_content(g_win, &c) != 0)
            continue;
        layout(&c, &side, &page);
        {
            int16_t old_sb_sel = g_sb.selected;
            int sbev = ui_w_sidebar_event(&side, &g_sb, &ev);
            /* A shared scroll preview/commit has already painted its region. */
            if (sbev == 1 && g_sb.selected == old_sb_sel)
                continue;
            if (sbev) {
                g_capturing_key = 0;
                g_time_focus = -1;
                g_date_dd.open = 0;
                g_date_dd_hold = 0;
                g_delay_dd.open = 0;
                g_delay_dd_hold = 0;
                ui_win_invalidate(g_win, 0);
                continue;
            }
        }
        if (g_wom_page >= 0 && g_sb.selected == g_wom_page &&
            ev.win == (uint16_t)g_win) {
            int wr = settings_wombat_event(&page, &ev);
            if (wr) {
                if (wr == 2)
                    ui_win_invalidate(g_win, 0);
                else
                    settings_fast_page();
                continue;
            }
        }
        if (g_sb.selected == PG_TIME) {
            gfx_rect_t dd;
            int16_t before = g_date_dd.selected;
            time_date_dd_geom(&page, &dd);
            if (g_date_dd_hold && ev.type == UI_EV_MOUSE_UP) {
                g_date_dd_hold = 0;
                continue;
            }
            if (ui_w_dropdown_event(&dd, &g_date_dd, &ev)) {
                if (g_date_dd.selected != before &&
                    g_date_dd.selected >= 0 &&
                    g_date_dd.selected <= CRISP_DATE_FMT_MAX) {
                    g_prefs.date_fmt = g_date_dd.selected;
                    save_prefs();
                }
                if (ev.type == UI_EV_MOUSE_DOWN)
                    g_date_dd_hold = 1;
                /* Closing uncovers the page under the popup. */
                if (!g_date_dd.open)
                    settings_fast_page();
                continue;
            }
        }
        if (g_sb.selected == PG_SAVER) {
            gfx_rect_t dd, lr;
            int16_t before = g_delay_dd.selected;
            int16_t old_sel = g_saver_list.selected;
            saver_delay_geom(&page, &dd);
            if (g_delay_dd_hold && ev.type == UI_EV_MOUSE_UP) {
                g_delay_dd_hold = 0;
                continue;
            }
            if (ui_w_dropdown_event(&dd, &g_delay_dd, &ev)) {
                if (g_delay_dd.selected != before &&
                    g_delay_dd.selected >= 0 && g_delay_dd.selected < 6) {
                    g_prefs.saver_delay = g_delay_secs[g_delay_dd.selected];
                    save_prefs();
                }
                if (ev.type == UI_EV_MOUSE_DOWN)
                    g_delay_dd_hold = 1;
                if (!g_delay_dd.open)
                    settings_fast_page();
                continue;
            }
            saver_list_geom(&page, &lr);
            if (ui_w_list_event(&lr, &g_saver_list, &ev)) {
                if (g_saver_list.selected != old_sel &&
                    g_saver_list.selected >= 0 &&
                    g_saver_list.selected < crisp_saver_count()) {
                    const crisp_saver_def_t *def = crisp_saver_get(g_saver_list.selected);
                    strncpy(g_prefs.saver_id, def->id, sizeof(g_prefs.saver_id) - 1);
                    g_prefs.saver_id[sizeof(g_prefs.saver_id) - 1] = '\0';
                    save_prefs();
                }
                settings_fast_page();
                continue;
            }
        }
        if (g_sb.selected == PG_TIME && time_page_event(&page, &ev)) {
            /* Typing is painted by the text-field API. Other edits still
             * need the page redrawn for focus rings, steppers, and Set Time. */
            if (!(ev.type == UI_EV_KEY && g_time_focus >= 0 &&
                  ev.key != UI_KEY_TAB && ev.key != UI_KEY_UP &&
                  ev.key != UI_KEY_DOWN && ev.key != UI_KEY_ENTER &&
                  ev.key != '\n'))
                settings_fast_page();
            continue;
        }
        if (g_sb.selected == PG_THEME) {
            gfx_rect_t lr;
            int16_t old_sel = g_theme_list.selected;
            theme_list_rect(&page, &lr);
            if (ui_w_list_event(&lr, &g_theme_list, &ev)) {
                if (g_theme_list.selected != old_sel &&
                    g_theme_list.selected >= 0 && g_theme_list.selected < g_nthemes) {
                    crisp_theme_t th;
                    if (crisp_theme_load(g_themes[g_theme_list.selected], &th) == 0) {
                        crisp_theme_to_prefs(&th, &g_prefs);
                        save_prefs();
                    }
                    ui_win_invalidate(g_win, 0);
                }
                continue;
            }
        }
        if (g_sb.selected == PG_USER) {
            gfx_rect_t tf = { page.x, (int16_t)(page.y + 4 + g_m.header_font_h + 8),
                              (int16_t)(page.w - 8), 16 };
            if (ui_w_textfield_event(&tf, &g_user_tf, &ev)) {
                save_user();
                continue;
            }
        }
        if (g_sb.selected == PG_BOOT && ev.win == (uint16_t)g_win) {
            int was_open = settings_boot_overlay_open();
            if (settings_boot_event(&page, &ev)) {
                if (was_open && !settings_boot_overlay_open())
                    ui_win_invalidate(g_win, 0);
                else
                    settings_fast_page();
                continue;
            }
        }
        if (g_sb.selected == PG_NET && ev.win == (uint16_t)g_win) {
            if (settings_net_event(&page, &ev)) {
                if (!(ev.type == UI_EV_KEY && ev.key != UI_KEY_ENTER &&
                      ev.key != '\n' && ev.key != UI_KEY_TAB &&
                      ev.key != UI_KEY_ESC))
                    settings_fast_page();
                continue;
            }
        }
        if (ev.type == UI_EV_MOUSE_UP && ev.win == (uint16_t)g_win &&
            !(g_wom_page >= 0 && g_sb.selected == g_wom_page)) {
            if (click_page(&page, ev.x, ev.y))
                settings_fast_page();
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
                if (k != ' ') {
                    g_prefs.panel_hotkey = k;
                    save_prefs();
                }
                g_capturing_key = 0;
            }
            ui_win_invalidate(g_win, 0);
            continue;
        }
        if (ev.type == UI_EV_KEY && (ev.key == UI_KEY_ESC ||
            (ev.key == 'q' && g_time_focus < 0)))
            break;
    }
    flush_prefs();
    ui_win_destroy(g_win);
    ui_shutdown();
    return 0;
}
