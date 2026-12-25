/* All Apps dock popup: 32x32 icon grid with API overflow scrolling */
#include "desktop.h"
#include <crisp_desktop.h>
#include <string.h>

#define APPS_COLS          4
#define APPS_MAX_ROWS      3
#define APPS_CELL_W        64
#define APPS_CELL_H        50
#define APPS_LIST_W        168
#define APPS_LIST_ROW_H    20
#define APPS_LIST_MAX_ROWS 7
#define APPS_PAD           6

static crisp_app_ent_t g_apps[CRISP_APP_MAX];
static char g_labels[CRISP_APP_MAX][CRISP_APP_NAME];
static int16_t g_label_w[CRISP_APP_MAX];
static int g_napps;
static int g_hot = -1;
static int g_held = -1;
static int g_last_cursor = -1;

int apps_popup_is_open(void)
{
    return g_apps_win > 0;
}

void apps_popup_close(void)
{
    if (g_apps_win > 0) {
        ui_win_destroy(g_apps_win);
        g_apps_win = 0;
    }
    g_hot = -1;
    g_held = -1;
    if (g_last_cursor != UI_CURSOR_ARROW) {
        g_last_cursor = UI_CURSOR_ARROW;
        ui_set_cursor(UI_CURSOR_ARROW);
    }
}

static void apps_scan(void)
{
    crisp_app_ent_t all[CRISP_APP_MAX];
    int n = crisp_app_scan(all, CRISP_APP_MAX);
    int i;

    g_napps = 0;
    if (n < 0)
        n = 0;
    for (i = 0; i < n && g_napps < CRISP_APP_MAX; i++) {
        int len, tw;
        if (!all[i].name[0] || strcmp(all[i].name, "desktop") == 0)
            continue;
        g_apps[g_napps] = all[i];
        strncpy(g_labels[g_napps], all[i].name, CRISP_APP_NAME - 1);
        g_labels[g_napps][CRISP_APP_NAME - 1] = '\0';
        len = (int)strlen(g_labels[g_napps]);
        tw = gfx_measure_text(g_labels[g_napps]);
        while (tw > APPS_CELL_W - 4 && len > 2) {
            g_labels[g_napps][--len] = '\0';
            tw = gfx_measure_text(g_labels[g_napps]);
        }
        g_label_w[g_napps] = (int16_t)tw;
        g_napps++;
    }
}

static void cell_rect(int idx, gfx_rect_t *r)
{
    if (g_prefs.dock_apps_view) {
        r->x = APPS_PAD;
        r->y = (int16_t)(APPS_PAD + idx * APPS_LIST_ROW_H);
        r->w = APPS_LIST_W - APPS_PAD * 2;
        r->h = APPS_LIST_ROW_H;
        return;
    }
    {
        int col = idx % APPS_COLS;
        int row = idx / APPS_COLS;
        r->x = (int16_t)(APPS_PAD + col * APPS_CELL_W);
        r->y = (int16_t)(APPS_PAD + row * APPS_CELL_H);
        r->w = APPS_CELL_W;
        r->h = APPS_CELL_H;
    }
}

static int hit_cell(int x, int y)
{
    int idx;
    if (x < APPS_PAD || y < APPS_PAD)
        return -1;
    if (g_prefs.dock_apps_view) {
        if (x >= APPS_LIST_W - APPS_PAD)
            return -1;
        idx = (y - APPS_PAD) / APPS_LIST_ROW_H;
    } else {
        int col = (x - APPS_PAD) / APPS_CELL_W;
        int row = (y - APPS_PAD) / APPS_CELL_H;
        if (col < 0 || col >= APPS_COLS || row < 0)
            return -1;
        idx = row * APPS_COLS + col;
    }
    return (idx >= 0 && idx < g_napps) ? idx : -1;
}

static void set_hot(int h)
{
    int old = g_hot;
    gfx_rect_t r;

    if (h == old)
        return;
    g_hot = h;
    if (g_apps_win <= 0)
        return;
    if (old >= 0 && old < g_napps) {
        cell_rect(old, &r);
        ui_win_xor_rect(g_apps_win, &r);
    }
    if (h >= 0 && h < g_napps) {
        cell_rect(h, &r);
        ui_win_xor_rect(g_apps_win, &r);
    }
}

void apps_popup_toggle(void)
{
    ui_win_desc_t d;
    int rows, vis_rows, need_sb;
    int cw, ch, w, h, x, y;
    int dx, dy, dw, dh;

    if (g_apps_win > 0) {
        apps_popup_close();
        return;
    }

    dock_clear_hot();
    apps_scan();

    if (g_prefs.dock_apps_view) {
        rows = g_napps > 0 ? g_napps : 1;
        vis_rows = rows > APPS_LIST_MAX_ROWS ? APPS_LIST_MAX_ROWS : rows;
        need_sb = rows > vis_rows;
        cw = APPS_LIST_W;
        ch = rows * APPS_LIST_ROW_H + APPS_PAD * 2;
        w = cw + 2 + (need_sb ? (int)g_m.scrollbar_w : 0);
        h = vis_rows * APPS_LIST_ROW_H + APPS_PAD * 2 + 2;
    } else {
        rows = (g_napps + APPS_COLS - 1) / APPS_COLS;
        if (rows < 1)
            rows = 1;
        vis_rows = rows > APPS_MAX_ROWS ? APPS_MAX_ROWS : rows;
        need_sb = rows > vis_rows;

        cw = APPS_COLS * APPS_CELL_W + APPS_PAD * 2;
        ch = rows * APPS_CELL_H + APPS_PAD * 2;
        w = cw + 2 + (need_sb ? (int)g_m.scrollbar_w : 0);
        h = vis_rows * APPS_CELL_H + APPS_PAD * 2 + 2;
    }

    if (w > (int)g_fb.width - 8)
        w = (int)g_fb.width - 8;
    if (h > (int)g_fb.height - 24)
        h = (int)g_fb.height - 24;

    dock_geom(&dx, &dy, &dw, &dh);
    x = dx + (dw - w) / 2;
    if (x < 4)
        x = 4;
    if (x + w > (int)g_fb.width - 4)
        x = (int)g_fb.width - 4 - w;
    y = dy - h - 4;
    if (y < 4)
        y = 4;

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_POPUP;
    d.flags = UI_WF_CUSTOM | UI_WF_BORDER | UI_WF_SHADOW |
              UI_WF_NO_ACTIVATE | UI_WF_DISMISS_OUTSIDE |
              UI_WF_CONFINED | UI_WF_NO_MARGIN;
    d.x = (int16_t)x;
    d.y = (int16_t)y;
    d.w = (int16_t)w;
    d.h = (int16_t)h;
    d.min_w = 64;
    d.min_h = 48;

    g_hot = -1;
    g_held = -1;
    g_last_cursor = -1;
    g_apps_win = ui_win_create(&d);
    if (g_apps_win > 0 && need_sb) {
        ui_win_set_overflow(g_apps_win, UI_OVERFLOW_SCROLL);
        ui_win_set_content_size(g_apps_win, 0, ch);
    }
}

void apps_popup_draw(void)
{
    gfx_rect_t c, r;
    int rows, total_h, i;

    if (g_apps_win <= 0)
        return;
    if (ui_win_begin_draw(g_apps_win) != 0)
        return;
    if (ui_win_content(g_apps_win, &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    if (g_prefs.dock_apps_view) {
        rows = g_napps > 0 ? g_napps : 1;
        total_h = rows * APPS_LIST_ROW_H + APPS_PAD * 2;
    } else {
        rows = (g_napps + APPS_COLS - 1) / APPS_COLS;
        if (rows < 1)
            rows = 1;
        total_h = rows * APPS_CELL_H + APPS_PAD * 2;
    }
    if (total_h < c.h)
        total_h = c.h;

    do {
        gfx_rect_t fill = { 0, 0, c.w, (int16_t)total_h };
        gfx_fill_rect(&fill, GFX_PAT_WHITE);

        if (g_napps <= 0) {
            gfx_draw_text(APPS_PAD + 4, APPS_PAD + 4, "No GUI apps found");
            continue;
        }
        for (i = 0; i < g_napps; i++) {
            cell_rect(i, &r);
            if (g_prefs.dock_apps_view) {
                gfx_draw_icon_size(r.x + 2, r.y + 2,
                                   crisp_app_icon(g_apps[i].name), GFX_ICON_SMALL);
                gfx_draw_text(r.x + 22, r.y + 4, g_apps[i].name);
            } else {
                int cx = r.x + r.w / 2;
                gfx_draw_icon_size(cx - 16, r.y + 3,
                                   crisp_app_icon(g_apps[i].name), GFX_ICON_LARGE);
                gfx_draw_text(cx - g_label_w[i] / 2, r.y + 37, g_labels[i]);
            }
            if (i == g_hot)
                gfx_invert_rect(&r);
        }
    } while (ui_win_more_draw(g_apps_win));
    ui_win_end_draw();
}

static void launch_app_idx(int idx)
{
    ui_win_info_t wins[16];
    int n, i;
    const char *name;
    const char *path;

    if (idx < 0 || idx >= g_napps)
        return;
    name = g_apps[idx].name;
    path = g_apps[idx].path;

    n = ui_session_list(wins, 16);
    for (i = 0; i < n; i++) {
        if (wins[i].app[0] && strcmp(wins[i].app, name) == 0 && wins[i].pid) {
            ui_app_focus(wins[i].pid);
            apps_popup_close();
            dock_rebuild();
            return;
        }
    }
    desk_launch_path(path, name);
    apps_popup_close();
    dock_rebuild();
}

void apps_popup_event(const ui_event_t *ev)
{
    int hit;

    if (!ev || g_apps_win <= 0)
        return;
    if (ev->type == UI_EV_CLOSE ||
        (ev->type == UI_EV_KEY && ev->key == UI_KEY_ESC)) {
        apps_popup_close();
        return;
    }
    if (ev->win != (uint16_t)g_apps_win)
        return;

    hit = hit_cell(ev->x, ev->y);
    if (ev->type == UI_EV_MOUSE_MOVE) {
        int cur = hit >= 0 ? UI_CURSOR_HAND : UI_CURSOR_ARROW;
        set_hot(hit);
        if (cur != g_last_cursor) {
            g_last_cursor = cur;
            ui_set_cursor(cur);
        }
        return;
    }
    if (ev->type == UI_EV_MOUSE_DOWN) {
        g_held = hit;
        set_hot(hit);
        return;
    }
    if (ev->type == UI_EV_MOUSE_UP) {
        int i = g_held;
        g_held = -1;
        if (i >= 0 && hit == i) {
            launch_app_idx(i);
            return;
        }
        set_hot(hit);
    }
}
