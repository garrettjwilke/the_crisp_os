/* Cmd-Space overlay launcher: in-memory substring search, 16x16 icons */
#include "desktop.h"
#include <crisp_desktop.h>
#include <string.h>

static crisp_app_ent_t g_apps[CRISP_APP_MAX];
static int g_napps;
static char g_use_nm[CRISP_LAUNCH_MAX][CRISP_APP_NAME];
static uint16_t g_use_ct[CRISP_LAUNCH_MAX];
static int g_nuses;
static char g_query[LAUNCH_QMAX + 1];
static int g_qlen;
static int g_res[CRISP_APP_MAX];
static int g_nres;
static int g_sel;
static int g_top;
static ui_win_info_t g_run[16];
static int g_nrun;
static char g_tf_buf[LAUNCH_QMAX + 1];
static ui_textfield_t g_tf;

int launch_is_open(void)
{
    return g_launch > 0;
}

static int icmp_contains(const char *name, const char *q)
{
    if (!q[0])
        return 1;
    return strcasestr(name, q) != NULL;
}

/* Friendly names and search words for apps whose binary name differs. */
static const struct {
    const char *bin;
    const char *title;
    const char *words;
} g_titles[] = {
    { "crisp-disk", "Disk Utility", "format erase floppy" },
    { "crisp-wordle", "Wordle", "game word puzzle guess" },
    { "crisp-minesweeper", "the crisp minesweep", "game puzzle mine flag" },
    { "crisp-picross", "the crisp picross", "game puzzle nonogram chisel" },
};

static const char *app_title(const char *name)
{
    unsigned i;
    for (i = 0; i < sizeof(g_titles) / sizeof(g_titles[0]); i++) {
        if (strcmp(g_titles[i].bin, name) == 0)
            return g_titles[i].title;
    }
    return name;
}

static int app_matches(const char *name, const char *q)
{
    unsigned i;
    if (icmp_contains(name, q))
        return 1;
    for (i = 0; i < sizeof(g_titles) / sizeof(g_titles[0]); i++) {
        if (strcmp(g_titles[i].bin, name) == 0)
            return icmp_contains(g_titles[i].title, q) ||
                   icmp_contains(g_titles[i].words, q);
    }
    return 0;
}

static uint16_t uses_of(const char *name)
{
    int i;
    for (i = 0; i < g_nuses; i++) {
        if (strcmp(g_use_nm[i], name) == 0)
            return g_use_ct[i];
    }
    return 0;
}

static void launch_filter(void)
{
    int i, j;

    g_nres = 0;
    g_sel = 0;
    g_top = 0;
    if (!g_qlen) {
        g_nrun = ui_session_list(g_run, 16);
        if (g_nrun < 0)
            g_nrun = 0;
        g_nres = g_nrun;
        return;
    }
    for (i = 0; i < g_napps && g_nres < CRISP_APP_MAX; i++) {
        if (app_matches(g_apps[i].name, g_query))
            g_res[g_nres++] = i;
    }
    for (i = 1; i < g_nres; i++) {
        int k = g_res[i];
        uint16_t u = uses_of(g_apps[k].name);
        for (j = i; j > 0 && uses_of(g_apps[g_res[j - 1]].name) < u; j--)
            g_res[j] = g_res[j - 1];
        g_res[j] = k;
    }
}

static void launch_sync_query(void)
{
    if (strcmp(g_query, g_tf_buf) == 0)
        return;
    strncpy(g_query, g_tf_buf, LAUNCH_QMAX);
    g_query[LAUNCH_QMAX] = '\0';
    g_qlen = (int)strlen(g_query);
    launch_filter();
}

void launch_close(void)
{
    if (g_launch > 0) {
        ui_win_destroy(g_launch);
        g_launch = 0;
    }
}

void launch_toggle(void)
{
    ui_win_desc_t d;
    gfx_rect_t wa;
    int w = 280;
    int h;

    if (g_launch > 0) {
        launch_close();
        return;
    }
    g_napps = crisp_app_scan(g_apps, CRISP_APP_MAX);
    if (g_napps < 0)
        g_napps = 0;
    g_nuses = crisp_launch_uses_load(g_use_nm, g_use_ct, CRISP_LAUNCH_MAX);
    if (g_nuses < 0)
        g_nuses = 0;
    memset(&g_tf, 0, sizeof(g_tf));
    g_tf_buf[0] = '\0';
    g_tf.buf = g_tf_buf;
    g_tf.cap = sizeof(g_tf_buf);
    g_tf.flags = UI_W_FOCUSED;
    g_tf.caret_on = 1;
    g_query[0] = '\0';
    g_qlen = 0;
    launch_filter();

    ui_get_work_area(&wa);
    h = 28 + LAUNCH_ROWS * 18 + 8;
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_OVERLAY;
    d.w = (int16_t)w;
    d.h = (int16_t)h;
    d.x = (int16_t)(wa.x + (wa.w - w) / 2);
    d.y = (int16_t)(wa.y + 16);
    g_launch = ui_win_create(&d);
    if (g_launch > 0)
        ui_timer_set(g_launch, DESK_TIMER_CARET, 500);
}

static const char *row_label(int i)
{
    if (!g_qlen) {
        if (i >= 0 && i < g_nrun)
            return g_run[i].app[0] ? g_run[i].app : g_run[i].title;
        return "";
    }
    if (i >= 0 && i < g_nres)
        return g_apps[g_res[i]].name;
    return "";
}

void launch_draw(void)
{
    gfx_rect_t c, tf;
    int i, y;

    if (g_launch <= 0)
        return;
    if (ui_win_begin_draw(g_launch) != 0)
        return;
    if (ui_win_content(g_launch, &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }
    do {
        gfx_rect_t fill = { 0, 0, c.w, c.h };
        gfx_fill_rect(&fill, GFX_PAT_WHITE);
        tf.x = 6;
        tf.y = 6;
        tf.w = (int16_t)(c.w - 12);
        tf.h = 16;
        ui_w_textfield_draw(&tf, &g_tf);
        gfx_hline(4, 26, c.w - 8);
        if (g_qlen && !g_nres) {
            gfx_draw_text(10, 32, "No matching apps");
        }
        for (i = 0; i < LAUNCH_ROWS && g_top + i < g_nres; i++) {
            int ri = g_top + i;
            const char *lab = row_label(ri);
            y = 30 + i * 18;
            if (ri == g_sel) {
                gfx_rect_t hi = { 4, (int16_t)y, (int16_t)(c.w - 8), 17 };
                gfx_fill_rect(&hi, GFX_PAT_BLACK);
                gfx_draw_icon_size(8, y, crisp_app_icon(lab), GFX_ICON_SMALL);
                gfx_draw_text_ex(28, y + 2, app_title(lab), -1, UI_FONT_BODY, GFX_TEXT_INVERT);
            } else {
                gfx_draw_icon_size(8, y, crisp_app_icon(lab), GFX_ICON_SMALL);
                gfx_draw_text(28, y + 2, app_title(lab));
            }
        }
    } while (ui_win_more_draw(g_launch));
    ui_win_end_draw();
}

static void launch_activate(void)
{
    if (g_sel < 0 || g_sel >= g_nres)
        return;
    if (!g_qlen) {
        uint16_t pid = (g_sel < g_nrun) ? g_run[g_sel].pid : 0;
        launch_close();
        if (pid)
            ui_app_focus(pid);
    } else {
        char path[CRISP_APP_PATH];
        char name[CRISP_APP_NAME];
        crisp_app_ent_t *a = &g_apps[g_res[g_sel]];
        strncpy(path, a->path, sizeof(path) - 1);
        path[sizeof(path) - 1] = '\0';
        strncpy(name, a->name, sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';
        launch_close();
        desk_redraw_now();
        desk_launch_path(path, name);
    }
    dock_rebuild();
    if (g_dock > 0)
        ui_win_invalidate(g_dock, 0);
}

void launch_event(const ui_event_t *ev)
{
    gfx_rect_t c, tf;
    int i, y;

    if (!ev || g_launch <= 0)
        return;
    if (ev->type == UI_EV_CLOSE ||
        (ev->type == UI_EV_KEY && ev->key == UI_KEY_ESC)) {
        launch_close();
        return;
    }
    if (ev->win != (uint16_t)g_launch && ev->type != UI_EV_HOTKEY) {
        if (ev->type == UI_EV_MOUSE_UP)
            launch_close();
        return;
    }
    if (ui_win_content(g_launch, &c) != 0)
        return;
    tf.x = 6;
    tf.y = 6;
    tf.w = (int16_t)(c.w - 12);
    tf.h = 16;

    if (ev->type == UI_EV_TIMER && ev->key == DESK_TIMER_CARET) {
        g_tf.caret_on = !g_tf.caret_on;
        ui_win_invalidate(g_launch, &tf);
        ui_timer_set(g_launch, DESK_TIMER_CARET, 500);
        return;
    }
    if (ev->type == UI_EV_KEY) {
        if (ev->key == UI_KEY_UP) {
            if (g_nres) {
                g_sel = g_sel > 0 ? g_sel - 1 : g_nres - 1;
                if (g_sel < g_top)
                    g_top = g_sel;
                ui_win_invalidate(g_launch, 0);
            }
            return;
        }
        if (ev->key == UI_KEY_DOWN || ev->key == UI_KEY_TAB) {
            if (g_nres) {
                g_sel = g_sel + 1 < g_nres ? g_sel + 1 : 0;
                if (g_sel >= g_top + LAUNCH_ROWS)
                    g_top = g_sel - LAUNCH_ROWS + 1;
                if (g_sel < g_top)
                    g_top = g_sel;
                ui_win_invalidate(g_launch, 0);
            }
            return;
        }
        if (ev->key == UI_KEY_ENTER || ev->key == '\r' || ev->key == '\n') {
            launch_activate();
            return;
        }
    }
    if (ui_w_textfield_event(&tf, &g_tf, ev)) {
        gfx_rect_t c, list;

        launch_sync_query();
        if (ui_win_content(g_launch, &c) == 0) {
            list.x = 0;
            list.y = 26;
            list.w = c.w;
            list.h = (int16_t)(c.h - 26);
            if (list.h > 0)
                ui_win_invalidate(g_launch, &list);
        } else {
            ui_win_invalidate(g_launch, 0);
        }
        return;
    }
    if (ev->type == UI_EV_MOUSE_UP) {
        for (i = 0; i < LAUNCH_ROWS && g_top + i < g_nres; i++) {
            y = 30 + i * 18;
            if (ev->y >= y && ev->y < y + 17) {
                g_sel = g_top + i;
                launch_activate();
                return;
            }
        }
    }
}
