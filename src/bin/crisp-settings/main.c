/*
 * /bin/settings — sidebar System Settings for the crisp desktop
 */
#include "pat_editor.h"
#include "net_page.h"
#include "ext_page.h"
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_desktop.h>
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
    PG_SOUND,
    PG_DISPLAY,
    PG_NET,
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
    { "Sound", 0, 0 },
    { "Display", 0, 0 },
    { "Network", 0, 0 }
};

static ui_sidebar_item_t g_all_items[PG_COUNT + EXT_PAGE_MAX];
static int g_total_pages;

static const char *const g_corner_names[] = {
    "Top-Left", "Top-Right", "Bottom-Left", "Bottom-Right", "Disabled"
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

#define CUSTOM_PAT_MAX 19
#define THEME_LIST_MAX 20

static crisp_pat_t g_cpats[CUSTOM_PAT_MAX];
static int g_ncpats;
static char g_themes[THEME_LIST_MAX][CRISP_THEME_NAME_MAX];
static const char *g_theme_ptrs[THEME_LIST_MAX];
static int g_nthemes;
static ui_list_t g_theme_list;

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
    ui_get_metrics(&g_m);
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
        gfx_rect_t lr = { page->x, (int16_t)(page->y + 4 + g_m.header_font_h + 4),
                          (int16_t)(page->w - 4), 60 };
        int sy, fy, bw;

        gfx_draw_header(page->x, page->y + y, "Themes");
        ui_w_list_draw(&lr, &g_theme_list);

        /* 4 pattern preview swatches */
        sy = lr.y + lr.h + 6;
        bw = (page->w - 16) / 4;
        for (i = 0; i < 4; i++) {
            gfx_rect_t sr;
            sr.x = (int16_t)(page->x + i * (bw + 4));
            sr.y = (int16_t)sy;
            sr.w = (int16_t)bw;
            sr.h = 20;
            draw_pat_swatch_ref(&sr, pat_target_ref(i), 0);
            gfx_draw_text(sr.x + 2, sr.y + 22, slot_lbls[i]);
        }

        /* UI Font selectors */
        fy = sy + 38;
        gfx_draw_text(page->x, fy + 2, "Body:");
        snprintf(line, sizeof(line), "%s >",
                 font_display_name(g_prefs.body_font, UI_FONT_BODY, ftmp, sizeof(ftmp)));
        r.x = (int16_t)(page->x + 56); r.y = (int16_t)fy;
        r.w = (int16_t)(page->w - 60); r.h = 16;
        ui_draw_button(&r, line, 0);

        fy += 19;
        gfx_draw_text(page->x, fy + 2, "Header:");
        snprintf(line, sizeof(line), "%s >",
                 font_display_name(g_prefs.header_font, UI_FONT_HEADER, ftmp, sizeof(ftmp)));
        r.y = (int16_t)fy;
        ui_draw_button(&r, line, 0);

        fy += 19;
        gfx_draw_text(page->x, fy + 2, "Title:");
        snprintf(line, sizeof(line), "%s >",
                 font_display_name(g_prefs.chrome_font, UI_FONT_CHROME, ftmp, sizeof(ftmp)));
        r.y = (int16_t)fy;
        ui_draw_button(&r, line, 0);

        fy += 22;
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

        {
            int col2 = page->x + page->w / 2;
            int sz = (g_prefs.panel_indicator_size == CRISP_PANEL_NUB_SMALL)
                ? CRISP_PANEL_NUB_SMALL
                : CRISP_PANEL_NUB_BIG;
            draw_radio(page->x, page->y + y, "Big (16x16)", CRISP_PANEL_NUB_BIG, (int16_t)sz);
            draw_radio(col2, page->y + y, "Small (8x8)", CRISP_PANEL_NUB_SMALL, (int16_t)sz);
        }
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
        y += 46;
        draw_check(page->x, page->y + y, "Start desktop at boot", g_prefs.boot_desktop);
        y += 18;
        gfx_draw_text(page->x, page->y + y, "Takes effect on next boot.");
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
    case PG_NET:
        settings_net_draw(page);
        break;
    default:
        if (g_sb.selected >= PG_COUNT)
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
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
}

void settings_redraw_parent(void)
{
    draw();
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
    case PG_THEME: {
        static const char *const slot_titles[4] = {
            "Wallpaper Pattern",
            "Active Title Pattern",
            "Inactive Title Pattern",
            "Slim Title Pattern"
        };
        int lr_y = page->y + 4 + g_m.header_font_h + 4;
        int sy = lr_y + 60 + 6;
        int bw = (page->w - 16) / 4;
        int fy = sy + 38;
        gfx_rect_t r;

        for (i = 0; i < 4; i++) {
            r.x = (int16_t)(page->x + i * (bw + 4));
            r.y = (int16_t)sy;
            r.w = (int16_t)bw;
            r.h = 34;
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
        r.y = (int16_t)(fy + 19);
        if (gfx_rect_contains(&r, x, y)) {
            if (font_pick_target("Header Font", g_prefs.header_font,
                                 (int)sizeof(g_prefs.header_font), UI_FONT_HEADER)) {
                strcpy(g_prefs.theme_name, "Custom");
                save_prefs();
            }
            ui_win_invalidate(g_win, 0);
            return 1;
        }
        r.y = (int16_t)(fy + 38);
        if (gfx_rect_contains(&r, x, y)) {
            if (font_pick_target("Title Font", g_prefs.chrome_font,
                                 (int)sizeof(g_prefs.chrome_font), UI_FONT_CHROME)) {
                strcpy(g_prefs.theme_name, "Custom");
                save_prefs();
            }
            ui_win_invalidate(g_win, 0);
            return 1;
        }
        if (y >= fy + 60 && y < fy + 76 &&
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
        py += 18;
        if (y >= py && y < py + 14 && x >= page->x && x < page->x + page->w) {
            int col2 = page->x + page->w / 2;
            int want = (x >= col2) ? CRISP_PANEL_NUB_SMALL : CRISP_PANEL_NUB_BIG;
            if (g_prefs.panel_indicator_size != want) {
                g_prefs.panel_indicator_size = want;
                save_prefs();
                return 1;
            }
            return 0;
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
    case PG_NET:
        (void)x;
        (void)y;
        return 0;
    default:
        if (g_sb.selected >= PG_COUNT)
            return ext_page_click(g_sb.selected - PG_COUNT, page, x, y);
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
    else if (strcmp(name, "sound") == 0)
        g_sb.selected = PG_SOUND;
    else if (strcmp(name, "display") == 0)
        g_sb.selected = PG_DISPLAY;
    else {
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
    ext_pages_init();
    now = time(NULL);
    if (localtime(&now))
        g_tm = *localtime(&now);

    {
        int pi;
        for (pi = 0; pi < PG_COUNT; pi++)
            g_all_items[pi] = g_items[pi];
        for (pi = 0; pi < ext_pages_count(); pi++) {
            memset(&g_all_items[PG_COUNT + pi], 0, sizeof(g_all_items[0]));
            g_all_items[PG_COUNT + pi].label = ext_page_title(pi);
        }
        g_total_pages = PG_COUNT + ext_pages_count();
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

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_SETTINGS;
    d.w = 440;
    d.h = 300;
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
    ui_win_menu_show(g_win, 1);

    while (!g_quit) {
        if (ui_wait_event(&ev) <= 0)
            continue;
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
        if (g_sb.selected == PG_THEME) {
            gfx_rect_t lr = { page.x, (int16_t)(page.y + 4 + g_m.header_font_h + 4),
                              (int16_t)(page.w - 4), 60 };
            if (ui_w_list_event(&lr, &g_theme_list, &ev)) {
                if (g_theme_list.selected >= 0 && g_theme_list.selected < g_nthemes) {
                    crisp_theme_t th;
                    if (crisp_theme_load(g_themes[g_theme_list.selected], &th) == 0) {
                        crisp_theme_to_prefs(&th, &g_prefs);
                        save_prefs();
                    }
                }
                ui_win_invalidate(g_win, 0);
                continue;
            }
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
        if (g_sb.selected == PG_NET && ev.win == (uint16_t)g_win) {
            if (settings_net_event(&page, &ev)) {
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
