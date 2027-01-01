/* All Apps & Dock Folder popup: Icons (32x32) or List (16x16), per-folder sort */
#include "desktop.h"
#include <crisp_desktop.h>
#include <crisp_xdg.h>
#include <gen_icons.h>
#include <stdio.h>
#include <stdlib.h>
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
#define APPS_SCROLL_TIMER  0x7E10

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
    char     title[CRISP_APP_TITLE];
    char     label[28];
    char     path[120];
    uint32_t mtime;
    int16_t  label_w;
    uint8_t  kind;
    uint8_t  icon_kind;
} popup_item_t;

static popup_item_t *g_items;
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
static ui_scroll_view_t g_apps_scroll;
static ui_scrollbar_t g_apps_sb;
static gfx_rect_t g_apps_view_r;
static gfx_rect_t g_apps_bar_r;
static int g_apps_need_sb;
static int g_apps_content_h;
static int g_apps_view_w;

static void apps_scroll_sync(void);
static void apps_scroll_reset(void);
static void apps_paint_content(void *ctx, const gfx_rect_t *clip, int32_t pos);
static void apps_paint_chrome(void *ctx, int preview);
static void apps_redraw(void *ctx);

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
        ui_scroll_view_cancel(&g_apps_scroll);
        ui_win_destroy(g_apps_win);
        g_apps_win = 0;
    }
    g_apps_need_sb = 0;
    g_apps_content_h = 0;
    g_dir_mode = 0;
    g_nitems = 0;
    if (g_items) {
        free(g_items);
        g_items = NULL;
    }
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
    it->label_w = (int16_t)gfx_truncate_text(it->title, it->label,
                                             (int)sizeof(it->label),
                                             APPS_CELL_W - 4, NULL);
}

static uint8_t file_icon_kind(const char *name)
{
    return (ui_file_icon(name, 0) == ui_app_icon("file_txt")) ? IK_TXT : IK_BIN;
}

static const gfx_icon_set_t *item_icon(const popup_item_t *it)
{
    if (it->icon_kind == IK_FOLDER) return ui_app_icon("folder");
    if (it->icon_kind == IK_UP)     return ui_app_icon("up");
    if (it->icon_kind == IK_TXT)    return ui_app_icon("file_txt");
    if (it->icon_kind == IK_BIN)    return ui_app_icon("file_bin");
    if (it->icon_kind == IK_FILES)  return ui_app_icon("files");
    return crisp_app_icon(it->name);
}

static void load_apps_items(void)
{
    int n = 0;
    const crisp_app_ent_t *all = crisp_app_catalog(&n);
    int i;

    g_nitems = 0;
    if (!g_items) {
        g_items = (popup_item_t *)malloc(sizeof(popup_item_t) * POPUP_MAX);
        if (!g_items)
            return;
    }
    if (!all || n < 0)
        n = 0;
    for (i = 0; i < n && g_nitems < POPUP_MAX; i++) {
        popup_item_t *it;
        if (!all[i].name[0] || crisp_app_is_hidden(all[i].name))
            continue;
        it = &g_items[g_nitems++];
        memset(it, 0, sizeof(*it));
        strncpy(it->name, all[i].name, sizeof(it->name) - 1);
        strncpy(it->title, all[i].title, sizeof(it->title) - 1);
        strncpy(it->path, all[i].path, sizeof(it->path) - 1);
        it->kind = PI_APP;
        it->icon_kind = IK_APP;
        prepare_label(it);
    }
    {
        int j;
        for (i = 1; i < g_nitems; i++) {
            popup_item_t tmp = g_items[i];
            for (j = i; j > 0 && strcmp(g_items[j - 1].title, tmp.title) > 0; j--)
                g_items[j] = g_items[j - 1];
            g_items[j] = tmp;
        }
    }
}

static void load_dir_items(void)
{
    DIR *d;
    struct dirent *ent;
    int start, i, j, count;

    g_nitems = 0;
    if (!g_items) {
        g_items = (popup_item_t *)malloc(sizeof(popup_item_t) * POPUP_MAX);
        if (!g_items)
            return;
    }
    /* 1. Always put "Open in Files" at the top */
    {
        popup_item_t *it = &g_items[g_nitems++];
        memset(it, 0, sizeof(*it));
        strcpy(it->name, "Open in Files");
        strcpy(it->title, it->name);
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
        strcpy(it->title, it->name);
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
            strncpy(it->title, ent->d_name, sizeof(it->title) - 1);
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
    if (!gfx_rect_contains(&g_apps_view_r, x, y))
        return -1;
    y += (int)ui_scroll_view_pos(&g_apps_scroll);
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
    int32_t pos;
    gfx_rect_t r, vis;

    if (h == old)
        return;
    g_hot = h;
    if (g_apps_win <= 0)
        return;
    pos = ui_scroll_view_pos(&g_apps_scroll);
    if (old >= 0 && old < g_nitems) {
        cell_rect(old, &r);
        r.y = (int16_t)(r.y - pos);
        if (gfx_rect_intersect(&vis, &r, &g_apps_view_r))
            ui_win_xor_rect(g_apps_win, &vis);
    }
    if (h >= 0 && h < g_nitems) {
        cell_rect(h, &r);
        r.y = (int16_t)(r.y - pos);
        if (gfx_rect_intersect(&vis, &r, &g_apps_view_r))
            ui_win_xor_rect(g_apps_win, &vis);
    }
}

static void apps_scroll_reset(void)
{
    if (g_apps_win > 0)
        ui_scroll_view_cancel(&g_apps_scroll);
    g_apps_sb.pos = 0;
    g_apps_scroll.rendered_pos = 0;
    g_apps_scroll.pending = 0;
    g_apps_sb.drag_part = 0;
}

static void apps_scroll_sync(void)
{
    gfx_rect_t c, z = { 0, 0, 0, 0 };
    int sbw = (int)g_m.scrollbar_w;
    int max_pos;

    if (g_apps_win <= 0 || ui_win_content(g_apps_win, &c) != 0 ||
        c.w <= 0 || c.h <= 0)
        return;
    g_apps_view_w = c.w - (g_apps_need_sb ? sbw : 0);
    if (g_apps_view_w < 8)
        g_apps_view_w = 8;
    g_apps_view_r.x = 0;
    g_apps_view_r.y = 0;
    g_apps_view_r.w = (int16_t)g_apps_view_w;
    g_apps_view_r.h = c.h;
    if (g_apps_need_sb) {
        g_apps_bar_r.x = (int16_t)g_apps_view_w;
        g_apps_bar_r.y = 0;
        g_apps_bar_r.w = (int16_t)sbw;
        g_apps_bar_r.h = c.h;
    } else {
        g_apps_bar_r = z;
    }
    g_apps_sb.flags = (uint16_t)((g_apps_sb.flags &
                                  (UI_SB_DEFER | UI_SB_DEFERRING)) |
                                 UI_SB_VERTICAL);
    g_apps_sb.content = g_apps_content_h > c.h ? g_apps_content_h : c.h;
    g_apps_sb.viewport = c.h;
    g_apps_sb.step = g_prefs.dock_apps_view ? APPS_LIST_ROW_H : APPS_CELL_H;
    max_pos = (int)g_apps_sb.content - (int)g_apps_sb.viewport;
    if (max_pos < 0)
        max_pos = 0;
    if (g_apps_sb.pos > max_pos)
        g_apps_sb.pos = (int32_t)max_pos;
    if (g_apps_sb.pos < 0)
        g_apps_sb.pos = 0;
    ui_scroll_view_set_geometry(&g_apps_scroll, &g_apps_view_r, &g_apps_bar_r);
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
    g_apps_need_sb = need_sb;
    g_apps_content_h = ch;
    g_hot = -1;
    g_held = -1;
    if (g_sort_hot) {
        g_sort_hot = 0;
        ui_float_label_hide();
    }
    if (g_apps_win > 0) {
        gfx_rect_t geom = { (int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h };
        apps_scroll_reset();
        ui_win_set_geom(g_apps_win, &geom);
        ui_win_set_overflow(g_apps_win, UI_OVERFLOW_CLIP);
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
    if (g_apps_win > 0) {
        gfx_rect_t z = { 0, 0, 0, 0 };
        ui_win_set_overflow(g_apps_win, UI_OVERFLOW_CLIP);
        ui_scroll_view_init(&g_apps_scroll, g_apps_win, APPS_SCROLL_TIMER,
                            &g_apps_sb, &z, &z,
                            apps_paint_content, apps_paint_chrome,
                            apps_redraw, 0);
        apps_scroll_reset();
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

static void apps_paint_content(void *ctx, const gfx_rect_t *clip, int32_t pos)
{
    gfx_rect_t r, isect, sb_btn;
    int i;
    (void)ctx;

    if (!clip || clip->w <= 0 || clip->h <= 0)
        return;
    gfx_push_clip(clip);
    gfx_fill_rect(clip, GFX_PAT_WHITE);

    if (g_nitems <= 0) {
        gfx_draw_text(APPS_PAD + 4, APPS_PAD + 4 - (int)pos,
                      g_dir_mode ? "Empty folder" : "No GUI apps found");
        gfx_pop_clip();
        return;
    }

    for (i = 0; i < g_nitems; i++) {
        const gfx_icon_set_t *ic = item_icon(&g_items[i]);
        cell_rect(i, &r);
        r.y = (int16_t)(r.y - pos);
        if (!gfx_rect_intersect(&isect, &r, clip))
            continue;
        if (g_prefs.dock_apps_view || (g_dir_mode && i == 0)) {
            gfx_draw_icon_size(r.x + 2, r.y + 2, ic, GFX_ICON_SMALL);
            gfx_draw_text(r.x + 22, r.y + 4, g_items[i].title);
        } else {
            int cx = r.x + r.w / 2;
            gfx_draw_icon_size(cx - 16, r.y + 3, ic, GFX_ICON_LARGE);
            gfx_draw_text(cx - g_items[i].label_w / 2, r.y + 37,
                          g_items[i].label);
        }
        if (i == g_hot)
            gfx_invert_rect(&r);
    }
    if (g_dir_mode) {
        int cw = g_prefs.dock_apps_view ? APPS_LIST_W
                 : (APPS_COLS * APPS_CELL_W + APPS_PAD * 2);
        int hy = APPS_PAD + APPS_LIST_ROW_H + 1 - (int)pos;
        sort_btn_rect(cw, &sb_btn);
        sb_btn.y = (int16_t)(sb_btn.y - pos);
        if (gfx_rect_intersect(&isect, &sb_btn, clip))
            ui_draw_button(&sb_btn, g_sort_recent ? "123" : "A-Z", 0);
        if (hy >= clip->y && hy < clip->y + clip->h)
            gfx_hline(APPS_PAD, hy, cw - APPS_PAD * 2);
    }
    gfx_pop_clip();
}

static void apps_paint_chrome(void *ctx, int preview)
{
    (void)ctx;
    (void)preview;
    if (g_apps_need_sb && g_apps_bar_r.w > 0)
        ui_draw_scrollbar(&g_apps_bar_r, &g_apps_sb);
}

static void apps_redraw(void *ctx)
{
    (void)ctx;
    if (g_apps_win > 0)
        ui_win_invalidate(g_apps_win, 0);
}

void apps_popup_draw(void)
{
    gfx_rect_t c;

    if (g_apps_win <= 0)
        return;
    if (ui_win_begin_draw(g_apps_win) != 0)
        return;
    if (ui_win_content(g_apps_win, &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }
    apps_scroll_sync();
    ui_scroll_view_cancel(&g_apps_scroll);
    ui_scroll_view_sync(&g_apps_scroll, g_apps_sb.pos);

    do {
        gfx_fill_rect(&c, GFX_PAT_WHITE);
        apps_paint_content(0, &g_apps_view_r, g_apps_sb.pos);
        apps_paint_chrome(0, 0);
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
        ui_app_launch_arg("/bin/crisp-files", path);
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

    {
        int32_t old_pos = ui_scroll_view_pos(&g_apps_scroll);
        apps_scroll_sync();
        if (ui_scroll_view_event(&g_apps_scroll, ev)) {
            if (ui_scroll_view_pos(&g_apps_scroll) != old_pos) {
                int mx, my, cur;
                if (g_sort_hot) {
                    g_sort_hot = 0;
                    ui_float_label_hide();
                }
                if (ev->type == UI_EV_TIMER) {
                    mouse_state_t ms;
                    mouse_get(&ms);
                    mx = ms.x - (g_popup_x + 1);
                    my = ms.y - (g_popup_y + 1);
                } else {
                    mx = ev->x;
                    my = ev->y;
                }
                hit = hit_cell(mx, my);
                set_hot(hit);
                cur = hit >= 0 ? UI_CURSOR_HAND : UI_CURSOR_ARROW;
                if (cur != g_last_cursor) {
                    g_last_cursor = cur;
                    ui_set_cursor(cur);
                }
            }
            return;
        }
    }

    if (g_dir_mode) {
        gfx_rect_t sb_r;
        int cw = g_prefs.dock_apps_view ? APPS_LIST_W : (APPS_COLS * APPS_CELL_W + APPS_PAD * 2);
        sort_btn_rect(cw, &sb_r);
        sb_r.y = (int16_t)(sb_r.y - ui_scroll_view_pos(&g_apps_scroll));
        if (gfx_rect_contains(&g_apps_view_r, ev->x, ev->y) &&
            gfx_rect_contains(&sb_r, ev->x, ev->y)) {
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
