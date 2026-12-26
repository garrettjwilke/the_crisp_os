/* All Apps & Dock Folder popup: Icons (32x32) or List (16x16), per-folder sort */
#include "desktop.h"
#include <crisp_desktop.h>
#include <crisp_xdg.h>
#include <gen_icons.h>
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>

#define APPS_COLS          4
#define APPS_MAX_ROWS      3
#define APPS_CELL_W        64
#define APPS_CELL_H        50
#define APPS_LIST_W        184
#define APPS_LIST_ROW_H    20
#define APPS_LIST_MAX_ROWS 11  /* Top bar (Open in Files) + 10 folder items */
#define APPS_FOLDER_CAP    10
#define APPS_PAD           6
#define POPUP_MAX          48
#define SORT_BTN_W         32

enum {
    PI_APP = 0,
    PI_DIR,
    PI_FILE,
    PI_UP,
    PI_OPEN_FILES
};

enum {
    IK_APP = 0,
    IK_FOLDER,
    IK_UP,
    IK_TXT,
    IK_BIN,
    IK_FILES
};

typedef struct {
    char     name[28];
    char     label[28];
    char     path[120];
    uint32_t mtime;
    int16_t  label_w;
    uint8_t  kind;
    uint8_t  icon_kind;
} popup_item_t;

static popup_item_t g_items[POPUP_MAX];
static int g_nitems;
static int g_dir_mode;
static int g_sort_recent; /* 0 = A-Z top-down, 1 = Most Recent bottom-up (max 10) */
static char g_root_dir[120];
static char g_cur_dir[120];
static int g_anchor_x;
static int g_popup_x;
static int g_popup_y;
static int g_sort_hot;
static int g_hot = -1;
static int g_held = -1;
static int g_last_cursor = -1;

int apps_popup_is_open(void)
{
    return g_apps_win > 0;
}

int apps_popup_is_apps_mode(void)
{
    return g_apps_win > 0 && !g_dir_mode;
}

void apps_popup_close(void)
{
    if (g_apps_win > 0) {
        ui_win_destroy(g_apps_win);
        g_apps_win = 0;
    }
    g_dir_mode = 0;
    g_root_dir[0] = '\0';
    g_cur_dir[0] = '\0';
    g_hot = -1;
    g_held = -1;
    if (g_sort_hot) {
        g_sort_hot = 0;
        ui_float_label_hide();
    }
    if (g_last_cursor != UI_CURSOR_ARROW) {
        g_last_cursor = UI_CURSOR_ARROW;
        ui_set_cursor(UI_CURSOR_ARROW);
    }
}

static void prepare_label(popup_item_t *it)
{
    int len, tw;
    strncpy(it->label, it->name, sizeof(it->label) - 1);
    it->label[sizeof(it->label) - 1] = '\0';
    len = (int)strlen(it->label);
    tw = gfx_measure_text(it->label);
    while (tw > APPS_CELL_W - 4 && len > 2) {
        it->label[--len] = '\0';
        tw = gfx_measure_text(it->label);
    }
    it->label_w = (int16_t)tw;
}

static uint8_t file_icon_kind(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (dot && (!strcmp(dot, ".txt") || !strcmp(dot, ".md") ||
                !strcmp(dot, ".log") || !strcmp(dot, ".c") ||
                !strcmp(dot, ".h") || !strcmp(dot, ".sh") ||
                !strcmp(dot, ".conf") || !strcmp(dot, ".pat") ||
                !strcmp(dot, ".thm") || !strcmp(dot, ".json")))
        return IK_TXT;
    return IK_BIN;
}

static const gfx_icon_set_t *item_icon(const popup_item_t *it)
{
    if (it->icon_kind == IK_FOLDER) return &g_icon_folder;
    if (it->icon_kind == IK_UP)     return &g_icon_up;
    if (it->icon_kind == IK_TXT)    return &g_icon_file_txt;
    if (it->icon_kind == IK_BIN)    return &g_icon_file_bin;
    if (it->icon_kind == IK_FILES)  return &g_icon_files;
    return crisp_app_icon(it->name);
}

static void load_apps_items(void)
{
    crisp_app_ent_t all[CRISP_APP_MAX];
    int n = crisp_app_scan(all, CRISP_APP_MAX);
    int i;

    g_nitems = 0;
    if (n < 0)
        n = 0;
    for (i = 0; i < n && g_nitems < POPUP_MAX; i++) {
        popup_item_t *it;
        if (!all[i].name[0] || strcmp(all[i].name, "desktop") == 0)
            continue;
        it = &g_items[g_nitems++];
        memset(it, 0, sizeof(*it));
        strncpy(it->name, all[i].name, sizeof(it->name) - 1);
        strncpy(it->path, all[i].path, sizeof(it->path) - 1);
        it->kind = PI_APP;
        it->icon_kind = IK_APP;
        prepare_label(it);
    }
}

static void load_dir_items(void)
{
    DIR *d;
    struct dirent *ent;
    int start, i, j, count;

    g_nitems = 0;
    /* 1. Always put "Open in Files" at the top */
    {
        popup_item_t *it = &g_items[g_nitems++];
        memset(it, 0, sizeof(*it));
        strcpy(it->name, "Open in Files");
        strncpy(it->path, g_cur_dir, sizeof(it->path) - 1);
        it->kind = PI_OPEN_FILES;
        it->icon_kind = IK_FILES;
        prepare_label(it);
    }
    /* 2. ".." Up row when inside a nested folder */
    if (strcmp(g_cur_dir, g_root_dir) != 0 && g_nitems < POPUP_MAX) {
        popup_item_t *it = &g_items[g_nitems++];
        memset(it, 0, sizeof(*it));
        strcpy(it->name, "..");
        it->kind = PI_UP;
        it->icon_kind = IK_UP;
        prepare_label(it);
    }
    start = g_nitems;
    d = opendir(g_cur_dir);
    if (d) {
        while ((ent = readdir(d)) != NULL && g_nitems < POPUP_MAX) {
            popup_item_t *it;
            if (ent->d_name[0] == '.')
                continue;
            it = &g_items[g_nitems++];
            memset(it, 0, sizeof(*it));
            strncpy(it->name, ent->d_name, sizeof(it->name) - 1);
            if (strcmp(g_cur_dir, "/") == 0)
                snprintf(it->path, sizeof(it->path), "/%s", ent->d_name);
            else
                snprintf(it->path, sizeof(it->path), "%s/%s", g_cur_dir, ent->d_name);
            it->mtime = ent->d_mtime;
            if (S_ISDIR(ent->d_mode)) {
                it->kind = PI_DIR;
                it->icon_kind = IK_FOLDER;
            } else {
                it->kind = PI_FILE;
                it->icon_kind = file_icon_kind(ent->d_name);
            }
            prepare_label(it);
        }
        closedir(d);
    }

    if (g_sort_recent) {
        /* Sort newest first by mtime (tie-break alphabetical) */
        for (i = start + 1; i < g_nitems; i++) {
            popup_item_t tmp = g_items[i];
            for (j = i; j > start; j--) {
                if (g_items[j - 1].mtime > tmp.mtime)
                    break;
                if (g_items[j - 1].mtime == tmp.mtime &&
                    strcmp(g_items[j - 1].name, tmp.name) <= 0)
                    break;
                g_items[j] = g_items[j - 1];
            }
            g_items[j] = tmp;
        }
        /* Keep at most 10 most recent items (no scrollbar in recent mode) */
        count = g_nitems - start;
        if (count > APPS_FOLDER_CAP) {
            count = APPS_FOLDER_CAP;
            g_nitems = start + count;
        }
        /* Reverse so newest item is at the bottom (closest to dock/mouse) */
        for (i = 0; i < count / 2; i++) {
            popup_item_t tmp = g_items[start + i];
            g_items[start + i] = g_items[start + count - 1 - i];
            g_items[start + count - 1 - i] = tmp;
        }
    } else {
        /* Alphabetical top-down: directories first, then files A-Z */
        for (i = start + 1; i < g_nitems; i++) {
            popup_item_t tmp = g_items[i];
            int tmp_dir = (tmp.kind == PI_DIR);
            for (j = i; j > start; j--) {
                int prev_dir = (g_items[j - 1].kind == PI_DIR);
                if (prev_dir > tmp_dir)
                    break;
                if (prev_dir == tmp_dir && strcmp(g_items[j - 1].name, tmp.name) <= 0)
                    break;
                g_items[j] = g_items[j - 1];
            }
            g_items[j] = tmp;
        }
    }
}

static void sort_btn_rect(int content_w, gfx_rect_t *r)
{
    r->w = SORT_BTN_W;
    r->h = 16;
    r->x = (int16_t)(content_w - APPS_PAD - SORT_BTN_W);
    r->y = (int16_t)(APPS_PAD + 2);
}

static void cell_rect(int idx, gfx_rect_t *r)
{
    if (g_prefs.dock_apps_view) {
        r->x = APPS_PAD;
        r->y = (int16_t)(APPS_PAD + idx * APPS_LIST_ROW_H);
        r->w = APPS_LIST_W - APPS_PAD * 2;
        if (g_dir_mode && idx == 0)
            r->w = (int16_t)(r->w - SORT_BTN_W - 4);
        r->h = APPS_LIST_ROW_H;
        return;
    }
    {
        int col = idx % APPS_COLS;
        int row = idx / APPS_COLS;
        int top_off = g_dir_mode ? (APPS_LIST_ROW_H + 4) : 0;
        if (g_dir_mode && idx == 0) {
            r->x = APPS_PAD;
            r->y = APPS_PAD;
            r->w = (int16_t)(APPS_COLS * APPS_CELL_W - SORT_BTN_W - 4);
            r->h = APPS_LIST_ROW_H;
            return;
        }
        if (g_dir_mode) {
            col = (idx - 1) % APPS_COLS;
            row = (idx - 1) / APPS_COLS;
        }
        r->x = (int16_t)(APPS_PAD + col * APPS_CELL_W);
        r->y = (int16_t)(APPS_PAD + top_off + row * APPS_CELL_H);
        r->w = APPS_CELL_W;
        r->h = APPS_CELL_H;
    }
}

static int hit_cell(int x, int y)
{
    int i;
    gfx_rect_t r;
    for (i = 0; i < g_nitems; i++) {
        cell_rect(i, &r);
        if (gfx_rect_contains(&r, x, y))
            return i;
    }
    return -1;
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
    if (old >= 0 && old < g_nitems) {
        cell_rect(old, &r);
        ui_win_xor_rect(g_apps_win, &r);
    }
    if (h >= 0 && h < g_nitems) {
        cell_rect(h, &r);
        ui_win_xor_rect(g_apps_win, &r);
    }
}

static void popup_open_or_resize(void)
{
    ui_win_desc_t d;
    int rows, vis_rows, need_sb;
    int cw, ch, w, h, x, y;
    int dx, dy, dw, dh;

    if (g_prefs.dock_apps_view) {
        int max_vis = g_dir_mode ? (g_sort_recent ? (APPS_FOLDER_CAP + 2) : APPS_LIST_MAX_ROWS) : 8;
        rows = g_nitems > 0 ? g_nitems : 1;
        vis_rows = rows > max_vis ? max_vis : rows;
        need_sb = (!g_dir_mode || !g_sort_recent) && (rows > vis_rows);
        cw = APPS_LIST_W;
        ch = rows * APPS_LIST_ROW_H + APPS_PAD * 2;
        w = cw + 2 + (need_sb ? (int)g_m.scrollbar_w : 0);
        h = vis_rows * APPS_LIST_ROW_H + APPS_PAD * 2 + 2;
    } else {
        int grid_n = g_dir_mode ? (g_nitems > 0 ? g_nitems - 1 : 0) : g_nitems;
        int top_off = g_dir_mode ? (APPS_LIST_ROW_H + 4) : 0;
        rows = (grid_n + APPS_COLS - 1) / APPS_COLS;
        if (rows < 1)
            rows = 1;
        vis_rows = rows > APPS_MAX_ROWS ? APPS_MAX_ROWS : rows;
        need_sb = (!g_dir_mode || !g_sort_recent) && (rows > vis_rows);
        cw = APPS_COLS * APPS_CELL_W + APPS_PAD * 2;
        ch = top_off + rows * APPS_CELL_H + APPS_PAD * 2;
        w = cw + 2 + (need_sb ? (int)g_m.scrollbar_w : 0);
        h = top_off + vis_rows * APPS_CELL_H + APPS_PAD * 2 + 2;
    }

    if (w > (int)g_fb.width - 8)
        w = (int)g_fb.width - 8;
    if (h > (int)g_fb.height - 24)
        h = (int)g_fb.height - 24;

    dock_geom(&dx, &dy, &dw, &dh);
    x = g_anchor_x > 0 ? (g_anchor_x - w / 2) : (dx + (dw - w) / 2);
    if (x < 4)
        x = 4;
    if (x + w > (int)g_fb.width - 4)
        x = (int)g_fb.width - 4 - w;
    y = dy - h - 4;
    if (y < 4)
        y = 4;

    g_popup_x = x;
    g_popup_y = y;
    g_hot = -1;
    g_held = -1;
    if (g_sort_hot) {
        g_sort_hot = 0;
        ui_float_label_hide();
    }
    if (g_apps_win > 0) {
        gfx_rect_t geom = { (int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h };
        ui_win_set_geom(g_apps_win, &geom);
        ui_win_set_overflow(g_apps_win, need_sb ? UI_OVERFLOW_SCROLL : UI_OVERFLOW_CLIP);
        if (need_sb)
            ui_win_set_content_size(g_apps_win, 0, ch);
        ui_win_invalidate(g_apps_win, 0);
        return;
    }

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

    g_last_cursor = -1;
    g_apps_win = ui_win_create(&d);
    if (g_apps_win > 0 && need_sb) {
        ui_win_set_overflow(g_apps_win, UI_OVERFLOW_SCROLL);
        ui_win_set_content_size(g_apps_win, 0, ch);
    }
}

void apps_popup_toggle(void)
{
    if (g_apps_win > 0 && !g_dir_mode) {
        apps_popup_close();
        return;
    }
    if (g_apps_win > 0)
        apps_popup_close();
    dock_clear_hot();
    g_dir_mode = 0;
    g_anchor_x = 0;
    load_apps_items();
    popup_open_or_resize();
}

void apps_popup_toggle_dir(const char *dir_path, int anchor_x)
{
    if (!dir_path || !dir_path[0])
        return;
    if (g_apps_win > 0 && g_dir_mode && strcmp(g_root_dir, dir_path) == 0) {
        apps_popup_close();
        return;
    }
    if (g_apps_win > 0)
        apps_popup_close();
    dock_clear_hot();
    g_dir_mode = 1;
    g_anchor_x = anchor_x;
    strncpy(g_root_dir, dir_path, sizeof(g_root_dir) - 1);
    g_root_dir[sizeof(g_root_dir) - 1] = '\0';
    strncpy(g_cur_dir, dir_path, sizeof(g_cur_dir) - 1);
    g_cur_dir[sizeof(g_cur_dir) - 1] = '\0';
    g_sort_recent = crisp_folder_sort_get(g_root_dir);
    load_dir_items();
    popup_open_or_resize();
}

void apps_popup_draw(void)
{
    gfx_rect_t c, r, sb_r;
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
        rows = g_nitems > 0 ? g_nitems : 1;
        total_h = rows * APPS_LIST_ROW_H + APPS_PAD * 2;
    } else {
        int grid_n = g_dir_mode ? (g_nitems > 0 ? g_nitems - 1 : 0) : g_nitems;
        int top_off = g_dir_mode ? (APPS_LIST_ROW_H + 4) : 0;
        rows = (grid_n + APPS_COLS - 1) / APPS_COLS;
        if (rows < 1)
            rows = 1;
        total_h = top_off + rows * APPS_CELL_H + APPS_PAD * 2;
    }
    if (total_h < c.h)
        total_h = c.h;

    do {
        gfx_rect_t fill = { 0, 0, c.w, (int16_t)total_h };
        gfx_fill_rect(&fill, GFX_PAT_WHITE);

        if (g_nitems <= 0) {
            gfx_draw_text(APPS_PAD + 4, APPS_PAD + 4,
                          g_dir_mode ? "Empty folder" : "No GUI apps found");
            continue;
        }
        for (i = 0; i < g_nitems; i++) {
            const gfx_icon_set_t *ic = item_icon(&g_items[i]);
            cell_rect(i, &r);
            if (g_prefs.dock_apps_view || (g_dir_mode && i == 0)) {
                gfx_draw_icon_size(r.x + 2, r.y + 2, ic, GFX_ICON_SMALL);
                gfx_draw_text(r.x + 22, r.y + 4, g_items[i].name);
            } else {
                int cx = r.x + r.w / 2;
                gfx_draw_icon_size(cx - 16, r.y + 3, ic, GFX_ICON_LARGE);
                gfx_draw_text(cx - g_items[i].label_w / 2, r.y + 37, g_items[i].label);
            }
            if (i == g_hot)
                gfx_invert_rect(&r);
        }
        if (g_dir_mode) {
            int cw = g_prefs.dock_apps_view ? APPS_LIST_W : (APPS_COLS * APPS_CELL_W + APPS_PAD * 2);
            sort_btn_rect(cw, &sb_r);
            ui_draw_button(&sb_r, g_sort_recent ? "123" : "A-Z", 0);
            gfx_hline(APPS_PAD, APPS_PAD + APPS_LIST_ROW_H + 1, cw - APPS_PAD * 2);
        }
    } while (ui_win_more_draw(g_apps_win));
    ui_win_end_draw();
}

static void activate_item(int idx)
{
    popup_item_t *it;
    if (idx < 0 || idx >= g_nitems)
        return;
    it = &g_items[idx];

    if (it->kind == PI_UP) {
        char *slash = strrchr(g_cur_dir, '/');
        if (slash && slash > g_cur_dir)
            *slash = '\0';
        else
            strncpy(g_cur_dir, g_root_dir, sizeof(g_cur_dir) - 1);
        if (strlen(g_cur_dir) < strlen(g_root_dir))
            strncpy(g_cur_dir, g_root_dir, sizeof(g_cur_dir) - 1);
        load_dir_items();
        popup_open_or_resize();
        return;
    }
    if (it->kind == PI_DIR) {
        strncpy(g_cur_dir, it->path, sizeof(g_cur_dir) - 1);
        g_cur_dir[sizeof(g_cur_dir) - 1] = '\0';
        load_dir_items();
        popup_open_or_resize();
        return;
    }
    if (it->kind == PI_FILE) {
        char path[120];
        strncpy(path, it->path, sizeof(path) - 1);
        path[sizeof(path) - 1] = '\0';
        apps_popup_close();
        desk_redraw_now();
        crisp_open_file(path);
        return;
    }
    if (it->kind == PI_OPEN_FILES) {
        char path[120];
        strncpy(path, it->path, sizeof(path) - 1);
        path[sizeof(path) - 1] = '\0';
        apps_popup_close();
        desk_redraw_now();
        ui_app_launch_arg("/bin/files", path);
        crisp_launch_uses_bump("files");
        return;
    }

    /* PI_APP */
    {
        char path[120];
        char name[28];
        ui_win_info_t wins[16];
        int n = ui_session_list(wins, 16);
        int i;

        strncpy(path, it->path, sizeof(path) - 1);
        path[sizeof(path) - 1] = '\0';
        strncpy(name, it->name, sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';

        for (i = 0; i < n; i++) {
            if (wins[i].app[0] && strcmp(wins[i].app, name) == 0 && wins[i].pid) {
                apps_popup_close();
                ui_app_focus(wins[i].pid);
                dock_rebuild();
                return;
            }
        }
        apps_popup_close();
        desk_redraw_now();
        desk_launch_path(path, name);
        dock_rebuild();
    }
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

    if (g_dir_mode) {
        gfx_rect_t sb_r;
        int cw = g_prefs.dock_apps_view ? APPS_LIST_W : (APPS_COLS * APPS_CELL_W + APPS_PAD * 2);
        sort_btn_rect(cw, &sb_r);
        if (gfx_rect_contains(&sb_r, ev->x, ev->y)) {
            if (ev->type == UI_EV_MOUSE_MOVE) {
                set_hot(-1);
                if (!g_sort_hot) {
                    int cx = g_popup_x + 1 + sb_r.x + sb_r.w / 2;
                    int by = g_popup_y - 3;
                    g_sort_hot = 1;
                    ui_float_label_show(cx, by, "Folder sort");
                }
                if (g_last_cursor != UI_CURSOR_HAND) {
                    g_last_cursor = UI_CURSOR_HAND;
                    ui_set_cursor(UI_CURSOR_HAND);
                }
            } else if (ev->type == UI_EV_MOUSE_UP) {
                if (g_sort_hot) {
                    g_sort_hot = 0;
                    ui_float_label_hide();
                }
                g_sort_recent = !g_sort_recent;
                crisp_folder_sort_set(g_root_dir, g_sort_recent);
                load_dir_items();
                popup_open_or_resize();
            }
            return;
        }
        if (g_sort_hot) {
            g_sort_hot = 0;
            ui_float_label_hide();
        }
    }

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
            activate_item(i);
            return;
        }
        set_hot(hit);
    }
}
