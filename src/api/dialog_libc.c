/*
 * the crisp OS — standard Alert/Confirm/Open/Save/Progress dialogs
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>
#include "crisp_gui.h"
#include "crisp_config.h"
#include "crisp_xdg.h"
#include "crisp_disk.h"
#include <crisp_user.h>

#define DLG_MAX_ENTS 64
#define DLG_SB_W     14
#define DLG_PLACES   16
#define DLG_SIDE_W   88

typedef struct {
    char        names[DLG_MAX_ENTS][256];
    char        labels[DLG_MAX_ENTS][258];
    uint16_t    modes[DLG_MAX_ENTS];
    uint32_t    sizes[DLG_MAX_ENTS];
    uint32_t    mtimes[DLG_MAX_ENTS];
    const char *items[DLG_MAX_ENTS];
    char        tbl_name[DLG_MAX_ENTS][64];
    char        tbl_type[DLG_MAX_ENTS][16];
    char        tbl_size[DLG_MAX_ENTS][16];
    char        tbl_date[DLG_MAX_ENTS][16];
    const char *tbl_cells[DLG_MAX_ENTS * UI_TABLE_COLS_MAX];
    const char *tbl_headers[UI_TABLE_COLS_MAX];
    uint8_t     tbl_col_ids[UI_TABLE_COLS_MAX];
    const char *bc_parts[UI_CRUMB_MAX];
    char        bc_store[UI_CRUMB_MAX][64];
    char        bc_paths[UI_CRUMB_MAX][512];
    ui_sidebar_item_t places[DLG_PLACES];
    char        place_label[DLG_PLACES][32];
    char        place_path[DLG_PLACES][512];
    int         place_n;
} dlg_dir_buf_t;

static int g_show_hidden = -1;
static dlg_dir_buf_t *g_dlg_buf;
static char g_fb_app[32];
static const ui_file_type_t *g_dlg_types;
static int g_dlg_ntypes;
static int g_dlg_type_sel;
static ui_file_browser_prefs_t g_dlg_prefs;
static ui_sidebar_t g_dlg_sb;

#define dlg_names  (g_dlg_buf->names)
#define dlg_labels (g_dlg_buf->labels)
#define dlg_modes  (g_dlg_buf->modes)
#define dlg_sizes  (g_dlg_buf->sizes)
#define dlg_mtimes (g_dlg_buf->mtimes)
#define dlg_items  (g_dlg_buf->items)
#define g_dlg_places     (g_dlg_buf->places)
#define g_dlg_place_label (g_dlg_buf->place_label)
#define g_dlg_place_path (g_dlg_buf->place_path)
#define g_dlg_place_n    (g_dlg_buf->place_n)

int ui_name_is_hidden(const char *name)
{
    return name && name[0] == '.' && name[1] != '\0' &&
           !(name[1] == '.' && name[2] == '\0');
}

/* GUI Return is delivered as '\n'; UI_KEY_ENTER is the CR form. */
static int dlg_key_enter(uint16_t key)
{
    return key == UI_KEY_ENTER || key == '\n' || key == '\r';
}

static void hidden_load(void)
{
    char path[512];
    char val[8];

    if (g_show_hidden >= 0)
        return;
    g_show_hidden = 0;
    if (crisp_config_path("ui", path, sizeof(path)) == 0 &&
        crisp_config_get(path, "show_hidden", val, sizeof(val)) == 0)
        g_show_hidden = (val[0] == '1') ? 1 : 0;
}

int ui_show_hidden_files(void)
{
    hidden_load();
    return g_show_hidden;
}

void ui_set_show_hidden_files(int show)
{
    char path[512];

    hidden_load();
    g_show_hidden = show ? 1 : 0;
    if (crisp_config_path("ui", path, sizeof(path)) == 0)
        crisp_config_set(path, "show_hidden", g_show_hidden ? "1" : "0");
}

#define DLG_COL_NAME 0
#define DLG_COL_TYPE 1
#define DLG_COL_SIZE 2
#define DLG_COL_DATE 3
#define DLG_COL_BIT_NAME 1U
#define DLG_COL_BIT_TYPE 2U
#define DLG_COL_BIT_SIZE 4U
#define DLG_COL_BIT_DATE 8U
#define DLG_COL_MASK_ALL 15U

static void fb_defaults(ui_file_browser_prefs_t *prefs)
{
    memset(prefs, 0, sizeof(*prefs));
    prefs->icon_view = 0;
    prefs->sort_col = DLG_COL_NAME;
    prefs->col_mask = DLG_COL_MASK_ALL;
    prefs->col_w[0] = 140;
    prefs->col_w[1] = 64;
    prefs->col_w[2] = 52;
    prefs->col_w[3] = 68;
}

void ui_file_browser_set_app(const char *app)
{
    g_fb_app[0] = '\0';
    if (app && app[0]) {
        strncpy(g_fb_app, app, sizeof(g_fb_app) - 1);
        g_fb_app[sizeof(g_fb_app) - 1] = '\0';
    }
}

static void fb_resolve_app(const char *app, char *out, int cap)
{
    sys_procinfo_t procs[16];
    int n, i;
    pid_t me;

    if (app && app[0]) {
        strncpy(out, app, (size_t)cap - 1);
        out[cap - 1] = '\0';
        return;
    }
    if (g_fb_app[0]) {
        strncpy(out, g_fb_app, (size_t)cap - 1);
        out[cap - 1] = '\0';
        return;
    }
    me = getpid();
    n = crisp_proc_list(procs, 16);
    for (i = 0; i < n; i++) {
        if (procs[i].pid == (uint16_t)me && procs[i].name[0]) {
            strncpy(out, procs[i].name, (size_t)cap - 1);
            out[cap - 1] = '\0';
            return;
        }
    }
    strncpy(out, "app", (size_t)cap - 1);
    out[cap - 1] = '\0';
}

int ui_file_browser_prefs_load(const char *app, ui_file_browser_prefs_t *prefs)
{
    char id[32], path[160], val[512], buf[1024];

    if (!prefs)
        return -1;
    fb_defaults(prefs);
    fb_resolve_app(app, id, (int)sizeof(id));
    if (crisp_config_app_path(id, "filebrowser", path, sizeof(path)) != 0)
        return 0;
    if (crisp_config_read_file(path, buf, sizeof(buf)) < 0)
        return 0;
    if (crisp_config_buf_get(buf, "view", val, sizeof(val)) == 0 && val[0])
        prefs->icon_view = atoi(val) ? 1 : 0;
    if (crisp_config_buf_get(buf, "sort_col", val, sizeof(val)) == 0 && val[0])
        prefs->sort_col = atoi(val);
    if (crisp_config_buf_get(buf, "sort_desc", val, sizeof(val)) == 0 && val[0])
        prefs->sort_desc = atoi(val) ? 1 : 0;
    if (crisp_config_buf_get(buf, "cols", val, sizeof(val)) == 0 && val[0])
        prefs->col_mask = (uint8_t)((atoi(val) & DLG_COL_MASK_ALL) | DLG_COL_BIT_NAME);
    if (crisp_config_buf_get(buf, "colw_name", val, sizeof(val)) == 0 && val[0])
        prefs->col_w[0] = (int16_t)atoi(val);
    if (crisp_config_buf_get(buf, "colw_type", val, sizeof(val)) == 0 && val[0])
        prefs->col_w[1] = (int16_t)atoi(val);
    if (crisp_config_buf_get(buf, "colw_size", val, sizeof(val)) == 0 && val[0])
        prefs->col_w[2] = (int16_t)atoi(val);
    if (crisp_config_buf_get(buf, "colw_date", val, sizeof(val)) == 0 && val[0])
        prefs->col_w[3] = (int16_t)atoi(val);
    if (crisp_config_buf_get(buf, "last_open_dir", val, sizeof(val)) == 0)
        strncpy(prefs->last_open_dir, val, sizeof(prefs->last_open_dir) - 1);
    if (crisp_config_buf_get(buf, "last_save_dir", val, sizeof(val)) == 0)
        strncpy(prefs->last_save_dir, val, sizeof(prefs->last_save_dir) - 1);
    if (prefs->sort_col < 0 || prefs->sort_col > DLG_COL_DATE)
        prefs->sort_col = DLG_COL_NAME;
    if (!(prefs->col_mask & (uint8_t)(1U << prefs->sort_col))) {
        prefs->sort_col = DLG_COL_NAME;
        prefs->sort_desc = 0;
    }
    return 0;
}

int ui_file_browser_prefs_save(const char *app, const ui_file_browser_prefs_t *prefs)
{
    char id[32], path[160], body[1400];

    if (!prefs)
        return -1;
    fb_resolve_app(app, id, (int)sizeof(id));
    if (crisp_config_app_path(id, "filebrowser", path, sizeof(path)) != 0)
        return -1;
    snprintf(body, sizeof(body),
             "view=%d\n"
             "sort_col=%d\n"
             "sort_desc=%d\n"
             "cols=%u\n"
             "colw_name=%d\n"
             "colw_type=%d\n"
             "colw_size=%d\n"
             "colw_date=%d\n"
             "last_open_dir=%s\n"
             "last_save_dir=%s\n",
             prefs->icon_view ? 1 : 0, prefs->sort_col, prefs->sort_desc ? 1 : 0,
             (unsigned)(prefs->col_mask | DLG_COL_BIT_NAME),
             (int)prefs->col_w[0], (int)prefs->col_w[1],
             (int)prefs->col_w[2], (int)prefs->col_w[3],
             prefs->last_open_dir, prefs->last_save_dir);
    return crisp_config_write(path, body);
}

int ui_file_browser_last_dir(const char *app, int save, char *dir, int cap)
{
    ui_file_browser_prefs_t prefs;
    const char *src;

    if (!dir || cap < 2)
        return -1;
    ui_file_browser_prefs_load(app, &prefs);
    src = save ? prefs.last_save_dir : prefs.last_open_dir;
    if (!src[0])
        return -1;
    strncpy(dir, src, (size_t)cap - 1);
    dir[cap - 1] = '\0';
    return 0;
}

int ui_file_browser_set_last_dir(const char *app, int save, const char *dir)
{
    ui_file_browser_prefs_t prefs;

    if (!dir)
        return -1;
    ui_file_browser_prefs_load(app, &prefs);
    if (save) {
        strncpy(prefs.last_save_dir, dir, sizeof(prefs.last_save_dir) - 1);
        prefs.last_save_dir[sizeof(prefs.last_save_dir) - 1] = '\0';
    } else {
        strncpy(prefs.last_open_dir, dir, sizeof(prefs.last_open_dir) - 1);
        prefs.last_open_dir[sizeof(prefs.last_open_dir) - 1] = '\0';
    }
    return ui_file_browser_prefs_save(app, &prefs);
}

static void dlg_center(ui_win_desc_t *d, int w, int h)
{
    gfx_rect_t wa;
    ui_get_work_area(&wa);
    d->w = (int16_t)w;
    d->h = (int16_t)h;
    d->x = (int16_t)(wa.x + (wa.w - w) / 2);
    d->y = (int16_t)(wa.y + (wa.h - h) / 3);
}

static void dlg_inset(gfx_rect_t *r, int pad)
{
    r->x = (int16_t)(r->x + pad);
    r->y = (int16_t)(r->y + pad);
    r->w = (int16_t)(r->w - 2 * pad);
    r->h = (int16_t)(r->h - 2 * pad);
    if (r->w < 0) r->w = 0;
    if (r->h < 0) r->h = 0;
}

static int dlg_btn_w(const char *label)
{
    int w = label ? gfx_measure_text(label) + 18 : 64;
    if (w < 64)
        w = 64;
    if (w > 120)
        w = 120;
    return w;
}

static void dlg_btns(const gfx_rect_t *c, gfx_rect_t *ok, gfx_rect_t *cancel,
                     int two, const char *ok_label, const char *cancel_label)
{
    gfx_rect_t rem = *c;
    gfx_rect_t row;

    dlg_inset(&rem, 2);
    row = gfx_rect_split_bottom(&rem, 18, 0);
    *ok = gfx_rect_split_right(&row, dlg_btn_w(ok_label), two ? 6 : 0);
    if (two)
        *cancel = gfx_rect_split_right(&row, dlg_btn_w(cancel_label), 0);
    else {
        cancel->x = cancel->y = 0;
        cancel->w = cancel->h = 0;
    }
}

static void file_layout(const gfx_rect_t *c, gfx_rect_t *list_r, gfx_rect_t *tf_r,
                        gfx_rect_t *hid_r, gfx_rect_t *ok, gfx_rect_t *cancel)
{
    gfx_rect_t rem = *c;
    gfx_rect_t row;

    dlg_inset(&rem, 2);
    row = gfx_rect_split_bottom(&rem, 18, 6);
    *ok = gfx_rect_split_right(&row, 64, 6);
    *cancel = gfx_rect_split_right(&row, 64, 8);
    *hid_r = row;
    *tf_r = gfx_rect_split_bottom(&rem, 18, 6);
    *list_r = rem;
}

static void dlg_rebuild_places(void)
{
    vol_info_t vols[16];
    char home[512];
    int n, i, p = 0;

    disk_automount();
    crisp_xdg_home(home, sizeof(home));
    strcpy(g_dlg_place_label[p], "Home");
    strcpy(g_dlg_place_path[p], home);
    g_dlg_places[p].label = g_dlg_place_label[p];
    g_dlg_places[p].header = 0;
    g_dlg_places[p].flags = 0;
    p++;
    strcpy(g_dlg_place_label[p], "Root");
    strcpy(g_dlg_place_path[p], "/");
    g_dlg_places[p].label = g_dlg_place_label[p];
    g_dlg_places[p].header = 0;
    g_dlg_places[p].flags = 0;
    p++;
    n = vol_list(vols, 16);
    for (i = 0; i < n && p < DLG_PLACES; i++) {
        if (!vols[i].ejectable)
            continue;
        strncpy(g_dlg_place_label[p], vols[i].label[0] ? vols[i].label : vols[i].dev,
                sizeof(g_dlg_place_label[p]) - 1);
        g_dlg_place_label[p][sizeof(g_dlg_place_label[p]) - 1] = '\0';
        strncpy(g_dlg_place_path[p], vols[i].path, sizeof(g_dlg_place_path[p]) - 1);
        g_dlg_place_path[p][sizeof(g_dlg_place_path[p]) - 1] = '\0';
        g_dlg_places[p].label = g_dlg_place_label[p];
        g_dlg_places[p].header = 0;
        g_dlg_places[p].flags = 0;
        p++;
    }
    g_dlg_place_n = p;
    g_dlg_sb.items = g_dlg_places;
    g_dlg_sb.count = (int16_t)g_dlg_place_n;
}

static void dlg_sync_sidebar(const char *dir)
{
    int i;

    dlg_rebuild_places();
    g_dlg_sb.selected = -1;
    if (!dir)
        return;
    for (i = 0; i < g_dlg_place_n; i++) {
        if (!strcmp(dir, g_dlg_place_path[i])) {
            g_dlg_sb.selected = (int16_t)i;
            break;
        }
    }
}

static int dlg_line_end(const char *s, int max_w)
{
    char tmp[160];
    int n = 0;
    int last_space = -1;

    if (!s || !s[0] || max_w < 8)
        return s && s[0] ? 1 : 0;
    while (s[n] && s[n] != '\n' && n < (int)sizeof(tmp) - 1) {
        if (s[n] == ' ')
            last_space = n;
        n++;
        memcpy(tmp, s, (size_t)n);
        tmp[n] = '\0';
        if (gfx_measure_text(tmp) > max_w) {
            if (last_space > 0)
                return last_space;
            return n > 1 ? n - 1 : 1;
        }
    }
    return n > 0 ? n : 1;
}

static int dlg_msg_lines(const char *msg, int max_w)
{
    const char *p = msg ? msg : "";
    int lines = 0;

    if (!p[0])
        return 1;
    while (*p) {
        int n = dlg_line_end(p, max_w);
        lines++;
        p += n;
        if (*p == '\n' || *p == ' ')
            p++;
    }
    return lines > 0 ? lines : 1;
}

static void dlg_draw_msg(const gfx_rect_t *r, const char *msg)
{
    const char *p = msg ? msg : "";
    int y = r->y + 4;
    int fh = gfx_font_height();
    char line[160];

    if (fh < 8)
        fh = 9;
    if (!p[0])
        return;
    while (*p && y + fh <= r->y + r->h) {
        int n = dlg_line_end(p, r->w);
        if (n >= (int)sizeof(line))
            n = (int)sizeof(line) - 1;
        memcpy(line, p, (size_t)n);
        line[n] = '\0';
        gfx_draw_text(r->x, y, line);
        y += fh + 1;
        p += n;
        if (*p == '\n' || *p == ' ')
            p++;
    }
}

static int dlg_run(const char *title, const char *msg, int confirm,
                   int sys_critical,
                   const char *ok_label, const char *cancel_label)
{
    ui_win_desc_t d;
    ui_event_t ev;
    int win;
    int result = 0;
    int dw, dh, inner, lines, fh;
    gfx_rect_t wa;
    ui_button_t okb;
    ui_button_t cab;

    memset(&okb, 0, sizeof(okb));
    okb.label = (ok_label && ok_label[0]) ? ok_label : "OK";
    okb.flags = UI_W_DEFAULT;
    memset(&cab, 0, sizeof(cab));
    cab.label = (cancel_label && cancel_label[0]) ? cancel_label : "Cancel";
    cab.flags = UI_W_CANCEL;

    memset(&d, 0, sizeof(d));
    d.type = sys_critical ? UI_WIN_SYS_MODAL : UI_WIN_MODAL;
    d.title = title ? title : "Alert";
    ui_get_work_area(&wa);
    dw = 340;
    if (wa.w > 0 && dw > wa.w - 16)
        dw = wa.w - 16;
    if (dw < 220)
        dw = 220;
    fh = gfx_font_height();
    if (fh < 8)
        fh = 9;
    inner = dw - 28;
    if (inner < 120)
        inner = 120;
    lines = dlg_msg_lines(msg, inner);
    dh = 64 + lines * (fh + 1);
    if (dh < 110)
        dh = 110;
    if (wa.h > 0 && dh > wa.h - 16)
        dh = wa.h - 16;
    dlg_center(&d, dw, dh);
    win = ui_win_create(&d);
    if (win < 0)
        return 0;
    ui_win_set_overflow(win, UI_OVERFLOW_CLIP);
    if (!sys_critical)
        crisp_beep();

    for (;;) {
        if (ui_wait_event_for(win, &ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win)
            break;
        if (ev.type == UI_EV_KEY && ev.win == (uint16_t)win) {
            if (ev.key == UI_KEY_ENTER) {
                result = 1;
                break;
            }
            if (ev.key == UI_KEY_ESC) {
                result = 0;
                break;
            }
        }
        if ((ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_UP) &&
            ev.win == (uint16_t)win) {
            gfx_rect_t c, ok, cancel;
            if (ui_win_content(win, &c) == 0) {
                dlg_btns(&c, &ok, &cancel, confirm, okb.label, cab.label);
                if (ui_w_button_event(&ok, &okb, &ev) == 2) {
                    result = 1;
                    break;
                }
                if (confirm && ui_w_button_event(&cancel, &cab, &ev) == 2) {
                    result = 0;
                    break;
                }
            }
        }
        if (ev.type == UI_EV_REDRAW && ui_win_begin_draw(win) == 0) {
            gfx_rect_t c, ok, cancel;
            if (ui_win_content(win, &c) == 0) {
                do {
                    gfx_rect_t rem = c;
                    dlg_btns(&c, &ok, &cancel, confirm, okb.label, cab.label);
                    dlg_inset(&rem, 2);
                    gfx_rect_split_bottom(&rem, 18, 6);
                    dlg_draw_msg(&rem, msg);
                    ui_w_button_draw(&ok, &okb);
                    if (confirm)
                        ui_w_button_draw(&cancel, &cab);
                } while (ui_win_more_draw(win));
            }
            ui_win_end_draw();
        }
    }
    ui_win_destroy(win);
    return result;
}

int ui_alert(const char *title, const char *msg)
{
    dlg_run(title, msg, 0, 0, "OK", "Cancel");
    return 0;
}

int ui_confirm(const char *title, const char *msg)
{
    return dlg_run(title, msg, 1, 0, "OK", "Cancel");
}

int ui_confirm_ex(const char *title, const char *msg,
                  const char *ok_label, const char *cancel_label)
{
    return dlg_run(title, msg, 1, 0, ok_label, cancel_label);
}

int ui_sys_confirm(const char *title, const char *msg,
                   const char *ok_label, const char *cancel_label)
{
    return dlg_run(title, msg, 1, 1, ok_label, cancel_label);
}

static void dlg_btns3(const gfx_rect_t *c, gfx_rect_t *discard,
                      gfx_rect_t *cancel, gfx_rect_t *save,
                      const char *discard_label, const char *cancel_label,
                      const char *save_label)
{
    gfx_rect_t rem = *c;
    gfx_rect_t row;

    dlg_inset(&rem, 2);
    row = gfx_rect_split_bottom(&rem, 18, 0);
    *save = gfx_rect_split_right(&row, dlg_btn_w(save_label), 6);
    *cancel = gfx_rect_split_right(&row, dlg_btn_w(cancel_label), 8);
    *discard = gfx_rect_split_left(&row, dlg_btn_w(discard_label), 0);
}

int ui_confirm3(const char *title, const char *msg, const char *ok_label,
                const char *alt_label, const char *cancel_label)
{
    ui_win_desc_t d;
    ui_event_t ev;
    int win;
    int result = UI_SAVE_CANCEL;
    int dw, dh, inner, lines, fh;
    gfx_rect_t wa;
    ui_button_t saveb;
    ui_button_t cab;
    ui_button_t discb;

    memset(&saveb, 0, sizeof(saveb));
    saveb.label = ok_label;
    saveb.flags = UI_W_DEFAULT;
    memset(&cab, 0, sizeof(cab));
    cab.label = cancel_label;
    cab.flags = UI_W_CANCEL;
    memset(&discb, 0, sizeof(discb));
    discb.label = alt_label;

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.title = title;
    ui_get_work_area(&wa);
    dw = 340;
    if (wa.w > 0 && dw > wa.w - 16)
        dw = wa.w - 16;
    if (dw < 260)
        dw = 260;
    fh = gfx_font_height();
    if (fh < 8)
        fh = 9;
    inner = dw - 28;
    if (inner < 120)
        inner = 120;
    lines = dlg_msg_lines(msg, inner);
    dh = 64 + lines * (fh + 1);
    if (dh < 110)
        dh = 110;
    if (wa.h > 0 && dh > wa.h - 16)
        dh = wa.h - 16;
    dlg_center(&d, dw, dh);
    win = ui_win_create(&d);
    if (win < 0)
        return UI_SAVE_CANCEL;
    ui_win_set_overflow(win, UI_OVERFLOW_CLIP);
    crisp_beep();

    for (;;) {
        if (ui_wait_event_for(win, &ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win) {
            result = UI_SAVE_CANCEL;
            break;
        }
        if (ev.type == UI_EV_KEY && ev.win == (uint16_t)win) {
            if (dlg_key_enter(ev.key)) {
                result = UI_SAVE_YES;
                break;
            }
            if (ev.key == UI_KEY_ESC) {
                result = UI_SAVE_CANCEL;
                break;
            }
            if ((ev.mods & UI_MOD_CMD) && (ev.key == 'd' || ev.key == 'D')) {
                result = UI_SAVE_DISCARD;
                break;
            }
        }
        if ((ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_UP) &&
            ev.win == (uint16_t)win) {
            gfx_rect_t c, disc, cancel, save;
            if (ui_win_content(win, &c) == 0) {
                dlg_btns3(&c, &disc, &cancel, &save,
                          discb.label, cab.label, saveb.label);
                if (ui_w_button_event(&save, &saveb, &ev) == 2) {
                    result = UI_SAVE_YES;
                    break;
                }
                if (ui_w_button_event(&cancel, &cab, &ev) == 2) {
                    result = UI_SAVE_CANCEL;
                    break;
                }
                if (ui_w_button_event(&disc, &discb, &ev) == 2) {
                    result = UI_SAVE_DISCARD;
                    break;
                }
            }
        }
        if (ev.type == UI_EV_REDRAW && ui_win_begin_draw(win) == 0) {
            gfx_rect_t c, disc, cancel, save;
            if (ui_win_content(win, &c) == 0) {
                do {
                    gfx_rect_t rem = c;
                    dlg_btns3(&c, &disc, &cancel, &save,
                              discb.label, cab.label, saveb.label);
                    dlg_inset(&rem, 2);
                    gfx_rect_split_bottom(&rem, 18, 6);
                    dlg_draw_msg(&rem, msg);
                    ui_w_button_draw(&disc, &discb);
                    ui_w_button_draw(&cancel, &cab);
                    ui_w_button_draw(&save, &saveb);
                } while (ui_win_more_draw(win));
            }
            ui_win_end_draw();
        }
    }
    ui_win_destroy(win);
    return result;
}

int ui_confirm_save(const char *doc_name, const char *action)
{
    char msg[192];
    const char *nm = (doc_name && doc_name[0]) ? doc_name : "Untitled";
    const char *act = (action && action[0]) ? action : "closing";

    snprintf(msg, sizeof(msg), "Save changes to \"%s\" before %s?", nm, act);
    return ui_confirm3("Unsaved Changes", msg, "Save", "Don't Save", "Cancel");
}

const char *ui_doc_name(const ui_doc_t *doc)
{
    const char *slash;

    if (!doc)
        return "Untitled";
    if (doc->path[0]) {
        slash = strrchr(doc->path, '/');
        return slash ? slash + 1 : doc->path;
    }
    return doc->untitled[0] ? doc->untitled : "Untitled";
}

void ui_doc_sync_title(ui_doc_t *doc)
{
    const char *nm;

    if (!doc)
        return;
    nm = ui_doc_name(doc);
    snprintf(doc->title, sizeof(doc->title), "%s%s", doc->dirty ? "*" : "", nm);
    if (doc->win > 0) {
        ui_win_set_title(doc->win, doc->title);
        ui_win_set_unsaved(doc->win, doc->dirty ? 1 : 0);
    }
}

void ui_doc_init(ui_doc_t *doc, int win, const char *untitled,
                 ui_doc_save_fn save_fn, void *save_ctx)
{
    if (!doc)
        return;
    memset(doc, 0, sizeof(*doc));
    doc->win = win;
    strncpy(doc->untitled, (untitled && untitled[0]) ? untitled : "Untitled",
            sizeof(doc->untitled) - 1);
    doc->untitled[sizeof(doc->untitled) - 1] = '\0';
    doc->save_fn = save_fn;
    doc->save_ctx = save_ctx;
    ui_doc_sync_title(doc);
}

void ui_doc_set_win(ui_doc_t *doc, int win)
{
    if (!doc)
        return;
    doc->win = win;
    ui_doc_sync_title(doc);
}

void ui_doc_set_path(ui_doc_t *doc, const char *path)
{
    if (!doc)
        return;
    if (path && path[0]) {
        strncpy(doc->path, path, sizeof(doc->path) - 1);
        doc->path[sizeof(doc->path) - 1] = '\0';
    } else {
        doc->path[0] = '\0';
    }
    ui_doc_sync_title(doc);
}

void ui_doc_set_dirty(ui_doc_t *doc, int dirty)
{
    int nd = dirty ? 1 : 0;

    if (!doc)
        return;
    if (doc->dirty != nd) {
        doc->dirty = nd;
        ui_doc_sync_title(doc);
    }
}

int ui_doc_can_discard(ui_doc_t *doc, const char *action)
{
    int rc;

    if (!doc || !doc->dirty)
        return 1;
    rc = ui_confirm_save(ui_doc_name(doc), action);
    if (rc == UI_SAVE_DISCARD)
        return 1;
    if (rc == UI_SAVE_YES && doc->save_fn)
        return doc->save_fn(doc->save_ctx) == 0 ? 1 : 0;
    return 0;
}

int ui_doc_handle_power(ui_doc_t *doc, uint16_t power_action)
{
    const char *act;
    int rc;

    if (!doc || !doc->dirty)
        return 1;
    if (power_action == UI_POWER_REBOOT)
        act = "rebooting";
    else if (power_action == UI_POWER_QUIT)
        act = "quitting the desktop";
    else
        act = "shutting down";
    rc = ui_confirm_save(ui_doc_name(doc), act);
    if (rc == UI_SAVE_DISCARD)
        return 1;
    if (rc == UI_SAVE_YES && doc->save_fn)
        return doc->save_fn(doc->save_ctx) == 0 ? 1 : 0;
    return 0;
}

static void dlg_join(char *out, int cap, const char *dir, const char *name)
{
    if (!dir || !dir[0] || strcmp(dir, "/") == 0)
        snprintf(out, (size_t)cap, "/%s", name);
    else
        snprintf(out, (size_t)cap, "%s/%s", dir, name);
}

static void dlg_parent(char *dir)
{
    char *slash;
    if (!dir || !dir[0] || strcmp(dir, "/") == 0)
        return;
    slash = strrchr(dir, '/');
    if (!slash || slash == dir) {
        strcpy(dir, "/");
        return;
    }
    *slash = '\0';
}

static void dlg_home_dir(char *dir, int cap)
{
    struct stat st;

    crisp_xdg_home(dir, (size_t)cap);
    if (!dir[0] || stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        strncpy(dir, "/", (size_t)cap - 1);
        dir[cap - 1] = '\0';
    }
}

static int dlg_is_dot(const char *name)
{
    return name && name[0] == '.' &&
           (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'));
}

static uint16_t dlg_entry_mode(const char *dir, const char *name, uint16_t mode)
{
    char full[512];
    struct stat st;

    if ((mode & S_IFMT) != 0)
        return mode;
    dlg_join(full, (int)sizeof(full), dir, name);
    if (stat(full, &st) == 0)
        return st.st_mode;
    return mode;
}

static const char *dlg_ext_of(const char *name)
{
    const char *dot = 0;
    const char *p;
    if (!name)
        return "";
    for (p = name; *p; p++) {
        if (*p == '/')
            dot = 0;
        else if (*p == '.')
            dot = p;
    }
    return dot ? dot : "";
}

static int dlg_type_matches(const char *name, uint16_t mode)
{
    const ui_file_type_t *t;
    char mime[40];
    const char *ext;

    if (S_ISDIR(mode))
        return 1;
    if (!g_dlg_types || g_dlg_ntypes <= 0 || g_dlg_type_sel >= g_dlg_ntypes)
        return 1;
    t = &g_dlg_types[g_dlg_type_sel];
    ext = dlg_ext_of(name);
    if (t->ext && t->ext[0] && strcasecmp(ext, t->ext) == 0)
        return 1;
    if (t->mime && t->mime[0]) {
        mime_type_for_path(name, mime, sizeof(mime));
        if (strcasecmp(mime, t->mime) == 0)
            return 1;
    }
    return 0;
}

static const char *dlg_type_label(const char *name, uint16_t mode)
{
    const char *ext;
    if (S_ISDIR(mode))
        return "Folder";
    ext = dlg_ext_of(name);
    if (strcasecmp(ext, ".txt") == 0 || strcasecmp(ext, ".md") == 0 ||
        strcasecmp(ext, ".log") == 0 || strcasecmp(ext, ".cfg") == 0 ||
        strcasecmp(ext, ".ini") == 0 || strcasecmp(ext, ".conf") == 0)
        return "Text";
    if (strcasecmp(ext, ".sh") == 0)
        return "Script";
    if (strcasecmp(ext, ".epub") == 0)
        return "Book";
    if (strcasecmp(ext, ".png") == 0 || strcasecmp(ext, ".bmp") == 0 ||
        strcasecmp(ext, ".pntg") == 0)
        return "Image";
    if (strcasecmp(ext, ".html") == 0 || strcasecmp(ext, ".htm") == 0)
        return "Page";
    if (strcasecmp(ext, ".thm") == 0)
        return "Theme";
    if (strcasecmp(ext, ".pat") == 0)
        return "Pattern";
    return "File";
}

static void dlg_format_size(uint16_t mode, uint32_t size, char *out, size_t cap)
{
    if (S_ISDIR(mode))
        snprintf(out, cap, "--");
    else if (size < 1024U)
        snprintf(out, cap, "%u B", (unsigned)size);
    else if (size < 1024U * 1024U)
        snprintf(out, cap, "%u KB", (unsigned)((size + 512U) / 1024U));
    else
        snprintf(out, cap, "%u MB", (unsigned)((size + 524288U) / (1024U * 1024U)));
}

static void dlg_format_date(uint32_t mtime, char *out, size_t cap)
{
    time_t t;
    struct tm *tm;
    if (mtime == 0) {
        snprintf(out, cap, "--");
        return;
    }
    t = (time_t)mtime;
    tm = localtime(&t);
    if (!tm) {
        snprintf(out, cap, "--");
        return;
    }
    snprintf(out, cap, "%02d/%02d/%02d",
             tm->tm_mon + 1, tm->tm_mday, (tm->tm_year + 1900) % 100);
}

static int dlg_ent_cmp(int a, int b)
{
    int da = S_ISDIR(dlg_modes[a]) ? 1 : 0;
    int db = S_ISDIR(dlg_modes[b]) ? 1 : 0;
    int d = 0;

    if (da != db)
        return db - da;
    if (g_dlg_prefs.sort_col == DLG_COL_TYPE)
        d = strcmp(dlg_type_label(dlg_names[a], dlg_modes[a]),
                   dlg_type_label(dlg_names[b], dlg_modes[b]));
    else if (g_dlg_prefs.sort_col == DLG_COL_SIZE) {
        uint32_t sa = da ? 0U : dlg_sizes[a];
        uint32_t sb = db ? 0U : dlg_sizes[b];
        if (sa < sb) d = -1;
        else if (sa > sb) d = 1;
    } else if (g_dlg_prefs.sort_col == DLG_COL_DATE) {
        if (dlg_mtimes[a] < dlg_mtimes[b]) d = -1;
        else if (dlg_mtimes[a] > dlg_mtimes[b]) d = 1;
    }
    if (d == 0)
        d = strcasecmp(dlg_names[a], dlg_names[b]);
    return g_dlg_prefs.sort_desc ? -d : d;
}

static void dlg_swap_ents(int a, int b)
{
    char name[256];
    uint16_t mode;
    uint32_t size, mtime;

    if (a == b)
        return;
    strcpy(name, dlg_names[a]);
    mode = dlg_modes[a];
    size = dlg_sizes[a];
    mtime = dlg_mtimes[a];
    strcpy(dlg_names[a], dlg_names[b]);
    dlg_modes[a] = dlg_modes[b];
    dlg_sizes[a] = dlg_sizes[b];
    dlg_mtimes[a] = dlg_mtimes[b];
    strcpy(dlg_names[b], name);
    dlg_modes[b] = mode;
    dlg_sizes[b] = size;
    dlg_mtimes[b] = mtime;
}

static void dlg_sort_ents(int start, int n)
{
    int i, j;
    for (i = start + 1; i < n; i++) {
        j = i;
        while (j > start && dlg_ent_cmp(j - 1, j) > 0) {
            dlg_swap_ents(j - 1, j);
            j--;
        }
    }
}

static int dlg_load_dir(const char *dir)
{
    DIR *dp;
    struct dirent *de;
    int n = 0;
    int start = 0;
    int show_hidden = ui_show_hidden_files();

    if (strcmp(dir, "/") != 0) {
        strcpy(dlg_names[n], "..");
        strcpy(dlg_labels[n], "..");
        dlg_modes[n] = S_IFDIR;
        dlg_sizes[n] = 0;
        dlg_mtimes[n] = 0;
        dlg_items[n] = dlg_labels[n];
        n++;
        start = 1;
    }
    dp = opendir(dir[0] ? dir : "/");
    if (dp) {
        while (n < DLG_MAX_ENTS && (de = readdir(dp)) != 0) {
            char full[512];
            struct stat st;
            if (dlg_is_dot(de->d_name))
                continue;
            if (!show_hidden && ui_name_is_hidden(de->d_name))
                continue;
            strncpy(dlg_names[n], de->d_name, 255);
            dlg_names[n][255] = '\0';
            dlg_modes[n] = dlg_entry_mode(dir, dlg_names[n], de->d_mode);
            if (!dlg_type_matches(dlg_names[n], dlg_modes[n]))
                continue;
            dlg_sizes[n] = de->d_size;
            dlg_mtimes[n] = de->d_mtime;
            dlg_join(full, (int)sizeof(full), dir, dlg_names[n]);
            if (stat(full, &st) == 0) {
                dlg_modes[n] = st.st_mode;
                dlg_sizes[n] = (uint32_t)st.st_size;
                dlg_mtimes[n] = (uint32_t)st.st_mtime;
            }
            n++;
        }
        closedir(dp);
    }
    dlg_sort_ents(start, n);
    for (int i = start; i < n; i++) {
        if (S_ISDIR(dlg_modes[i]))
            snprintf(dlg_labels[i], sizeof(dlg_labels[i]), "%s/", dlg_names[i]);
        else {
            strncpy(dlg_labels[i], dlg_names[i], sizeof(dlg_labels[i]) - 1);
            dlg_labels[i][sizeof(dlg_labels[i]) - 1] = '\0';
        }
        dlg_items[i] = dlg_labels[i];
    }
    return n;
}

static void dlg_reset_list(ui_list_t *list, int n)
{
    list->items = dlg_items;
    list->count = (int16_t)n;
    list->selected = n > 0 ? 0 : -1;
    list->sb.content = n;
    list->sb.pos = 0;
}

static void dlg_clear_field(ui_textfield_t *tf, char *path)
{
    path[0] = '\0';
    tf->len = 0;
    tf->cursor = 0;
    tf->sel = 0;
}

static void dlg_fill_field(ui_textfield_t *tf, char *path, int cap, const char *name)
{
    strncpy(path, name, (size_t)cap - 1);
    path[cap - 1] = '\0';
    tf->len = (uint16_t)strlen(path);
    tf->cursor = tf->len;
    tf->sel = tf->cursor;
}

static void dlg_enter_dir(char *dir, ui_list_t *list, ui_textfield_t *tf,
                          char *path, const char *name)
{
    if (strcmp(name, "..") == 0)
        dlg_parent(dir);
    else
        dlg_join(dir, 512, dir, name);
    dlg_reset_list(list, dlg_load_dir(dir));
    dlg_clear_field(tf, path);
}

static int dlg_full_path(char *full, int cap, const char *dir, const char *path)
{
    size_t n;

    if (!path || !path[0])
        return -1;
    if (path[0] == '/')
        snprintf(full, (size_t)cap, "%s", path);
    else
        dlg_join(full, cap, dir, path);
    n = strlen(full);
    while (n > 1 && full[n - 1] == '/') {
        full[n - 1] = '\0';
        n--;
    }
    return 0;
}

static int dlg_name_ends_ext(const char *name, const char *ext)
{
    size_t n, e;
    if (!name || !ext || !ext[0])
        return 0;
    n = strlen(name);
    e = strlen(ext);
    if (n < e)
        return 0;
    return strcasecmp(name + n - e, ext) == 0;
}

static int dlg_name_has_ext(const char *name)
{
    const char *ext = dlg_ext_of(name);
    return ext && ext[0] == '.' && ext[1] != '\0';
}

static int dlg_apply_save_type(char *full, int cap)
{
    const ui_file_type_t *t;
    char *slash, *name;
    size_t n, e;

    if (!g_dlg_types || g_dlg_ntypes <= 0 || g_dlg_type_sel >= g_dlg_ntypes)
        return 1;
    t = &g_dlg_types[g_dlg_type_sel];
    if (!t->ext || !t->ext[0])
        return 1;
    slash = strrchr(full, '/');
    name = slash ? slash + 1 : full;
    if (dlg_name_ends_ext(name, t->ext))
        return 1;
    if (dlg_name_has_ext(name)) {
        if (!ui_confirm_ex("File Type",
                           "The extension does not match the selected type.",
                           "Save Anyway", "Cancel"))
            return 0;
    }
    n = strlen(full);
    e = strlen(t->ext);
    if ((int)(n + e) >= cap)
        return 0;
    memcpy(full + n, t->ext, e + 1);
    return 1;
}

static int dlg_accept_or_enter(char *dir, ui_list_t *list, ui_textfield_t *tf,
                               char *path, int cap, int save)
{
    char full[512];
    struct stat st;
    const char *use = path;

    if ((!use || !use[0]) && list->selected >= 0 && list->selected < list->count)
        use = dlg_names[list->selected];
    if (!use || !use[0])
        return 0;
    if (dlg_full_path(full, (int)sizeof(full), dir, use) != 0)
        return 0;
    if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) {
        strncpy(dir, full, 511);
        dir[511] = '\0';
        dlg_reset_list(list, dlg_load_dir(dir));
        dlg_clear_field(tf, path);
        return 0;
    }
    if (save && !dlg_apply_save_type(full, (int)sizeof(full)))
        return 0;
    if (!save && stat(full, &st) != 0)
        return 0;
    strncpy(path, full, (size_t)cap - 1);
    path[cap - 1] = '\0';
    return 1;
}

static void dlg_parent_of(const char *path, char *dir, int cap)
{
    const char *slash;
    if (!path || !path[0]) {
        dir[0] = '\0';
        return;
    }
    strncpy(dir, path, (size_t)cap - 1);
    dir[cap - 1] = '\0';
    slash = strrchr(dir, '/');
    if (!slash || slash == dir) {
        strcpy(dir, "/");
        return;
    }
    dir[slash - dir] = '\0';
}

static int dlg_dir_ok(const char *dir)
{
    struct stat st;
    return dir && dir[0] && stat(dir, &st) == 0 && S_ISDIR(st.st_mode);
}

static void dlg_fill_breadcrumb(ui_breadcrumb_t *bc, const char *dir)
{
    char tmp[512];
    char *p;
    int n = 0;

    if (!bc || !g_dlg_buf)
        return;
    strncpy(tmp, (dir && dir[0]) ? dir : "/", sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    strncpy(g_dlg_buf->bc_store[0], "/", sizeof(g_dlg_buf->bc_store[0]) - 1);
    g_dlg_buf->bc_store[0][sizeof(g_dlg_buf->bc_store[0]) - 1] = '\0';
    strcpy(g_dlg_buf->bc_paths[0], "/");
    g_dlg_buf->bc_parts[0] = g_dlg_buf->bc_store[0];
    n = 1;
    p = tmp;
    if (*p == '/')
        p++;
    while (*p && n < UI_CRUMB_MAX) {
        char *slash = strchr(p, '/');
        size_t len;
        if (slash)
            *slash = '\0';
        len = strlen(p);
        if (len >= sizeof(g_dlg_buf->bc_store[0]))
            len = sizeof(g_dlg_buf->bc_store[0]) - 1;
        memcpy(g_dlg_buf->bc_store[n], p, len);
        g_dlg_buf->bc_store[n][len] = '\0';
        if (n == 1)
            snprintf(g_dlg_buf->bc_paths[n], sizeof(g_dlg_buf->bc_paths[n]), "/%s", p);
        else
            snprintf(g_dlg_buf->bc_paths[n], sizeof(g_dlg_buf->bc_paths[n]), "%s/%s",
                     g_dlg_buf->bc_paths[n - 1], p);
        g_dlg_buf->bc_parts[n] = g_dlg_buf->bc_store[n];
        n++;
        if (!slash)
            break;
        p = slash + 1;
    }
    bc->parts = g_dlg_buf->bc_parts;
    bc->count = (int16_t)n;
    bc->selected = (int16_t)(n - 1);
}

static void file_layout_browser(const gfx_rect_t *c, gfx_rect_t *bc_r,
                                gfx_rect_t *side_r,
                                gfx_rect_t *list_r, gfx_rect_t *tf_r,
                                gfx_rect_t *type_r, gfx_rect_t *view_r,
                                gfx_rect_t *hid_r, gfx_rect_t *ok,
                                gfx_rect_t *cancel)
{
    gfx_rect_t rem = *c;
    gfx_rect_t row;

    dlg_inset(&rem, 2);
    *bc_r = gfx_rect_split_top(&rem, 16, 4);
    row = gfx_rect_split_bottom(&rem, 18, 6);
    *ok = gfx_rect_split_right(&row, 64, 6);
    *cancel = gfx_rect_split_right(&row, 64, 6);
    *view_r = gfx_rect_split_right(&row, 52, 8);
    *hid_r = row;
    row = gfx_rect_split_bottom(&rem, 18, 6);
    *type_r = gfx_rect_split_right(&row, 146, 6);
    *tf_r = row;
    *list_r = rem;
    *side_r = *list_r;
    side_r->w = DLG_SIDE_W;
    list_r->x = (int16_t)(list_r->x + DLG_SIDE_W + 2);
    list_r->w = (int16_t)(list_r->w - DLG_SIDE_W - 2);
    if (list_r->w < 0)
        list_r->w = 0;
}

static void dlg_rebuild_table(ui_table_t *table, int n, int table_w)
{
    int ncols = 0, c, i, used = 0, name_w;
    uint8_t desc_mask = 0;

    g_dlg_prefs.col_mask |= DLG_COL_BIT_NAME;
    if (g_dlg_prefs.col_mask & DLG_COL_BIT_NAME) {
        g_dlg_buf->tbl_col_ids[ncols] = DLG_COL_NAME;
        g_dlg_buf->tbl_headers[ncols] = "Name";
        ncols++;
    }
    if (g_dlg_prefs.col_mask & DLG_COL_BIT_TYPE) {
        g_dlg_buf->tbl_col_ids[ncols] = DLG_COL_TYPE;
        g_dlg_buf->tbl_headers[ncols] = "Type";
        ncols++;
    }
    if (g_dlg_prefs.col_mask & DLG_COL_BIT_SIZE) {
        g_dlg_buf->tbl_col_ids[ncols] = DLG_COL_SIZE;
        g_dlg_buf->tbl_headers[ncols] = "Size";
        desc_mask |= (uint8_t)(1U << ncols);
        ncols++;
    }
    if (g_dlg_prefs.col_mask & DLG_COL_BIT_DATE) {
        g_dlg_buf->tbl_col_ids[ncols] = DLG_COL_DATE;
        g_dlg_buf->tbl_headers[ncols] = "Date";
        desc_mask |= (uint8_t)(1U << ncols);
        ncols++;
    }
    for (c = 0; c < ncols; c++) {
        int w = g_dlg_prefs.col_w[g_dlg_buf->tbl_col_ids[c]];
        if (w < 32)
            w = 32;
        table->col_w[c] = (int16_t)w;
        if (c > 0)
            used += w;
    }
    name_w = (table_w - DLG_SB_W - 4) - used;
    if (name_w < 32)
        name_w = 32;
    if (ncols > 0)
        table->col_w[0] = (int16_t)name_w;
    for (i = 0; i < n; i++) {
        strncpy(g_dlg_buf->tbl_name[i], dlg_labels[i], sizeof(g_dlg_buf->tbl_name[0]) - 1);
        g_dlg_buf->tbl_name[i][sizeof(g_dlg_buf->tbl_name[0]) - 1] = '\0';
        strncpy(g_dlg_buf->tbl_type[i], dlg_type_label(dlg_names[i], dlg_modes[i]),
                sizeof(g_dlg_buf->tbl_type[0]) - 1);
        dlg_format_size(dlg_modes[i], dlg_sizes[i], g_dlg_buf->tbl_size[i],
                        sizeof(g_dlg_buf->tbl_size[0]));
        dlg_format_date(dlg_mtimes[i], g_dlg_buf->tbl_date[i],
                        sizeof(g_dlg_buf->tbl_date[0]));
        for (c = 0; c < ncols; c++) {
            uint8_t cid = g_dlg_buf->tbl_col_ids[c];
            const char *s = g_dlg_buf->tbl_name[i];
            if (cid == DLG_COL_TYPE) s = g_dlg_buf->tbl_type[i];
            else if (cid == DLG_COL_SIZE) s = g_dlg_buf->tbl_size[i];
            else if (cid == DLG_COL_DATE) s = g_dlg_buf->tbl_date[i];
            g_dlg_buf->tbl_cells[i * ncols + c] = s;
        }
    }
    table->headers = g_dlg_buf->tbl_headers;
    table->cells = g_dlg_buf->tbl_cells;
    table->cols = (int16_t)ncols;
    table->rows = (int16_t)n;
    table->row_h = 16;
    table->flags = UI_W_SORTABLE | UI_W_FOCUSED;
    table->sort_desc_mask = desc_mask;
    table->sort_desc = g_dlg_prefs.sort_desc ? 1 : 0;
    table->sort_col = 0;
    for (c = 0; c < ncols; c++) {
        if (g_dlg_buf->tbl_col_ids[c] == (uint8_t)g_dlg_prefs.sort_col) {
            table->sort_col = (int8_t)c;
            break;
        }
    }
}

static void dlg_fast_table(int win, const gfx_rect_t *r, ui_table_t *table)
{
    if (ui_win_begin_scroll(win) == 0) {
        ui_w_table_draw(r, table);
        ui_win_end_draw();
    } else {
        ui_win_invalidate(win, r);
    }
}

static int file_dialog(char *path, int cap, int save,
                       const ui_file_type_t *types, int ntypes)
{
    ui_win_desc_t d;
    ui_event_t ev;
    int win;
    int result = -1;
    int nents = 0;
    int sel = -1;
    char dir[512];
    char app[32];
    ui_list_t list;
    ui_table_t table;
    ui_breadcrumb_t bc;
    ui_textfield_t tf;
    ui_checkbox_t hid;
    ui_dropdown_t type_dd;
    ui_button_t okb = { save ? "Save" : "Open", UI_W_DEFAULT, 0, 0 };
    ui_button_t cab = { "Cancel", UI_W_CANCEL, 0, 0 };
    ui_button_t viewb = { "Icons", 0, 0, 0 };
    const char *type_items[9];
    ui_menu_item_t col_menu[4];
    struct stat st;
    int i;

    if (!path || cap < 2)
        return -1;
    g_dlg_buf = (dlg_dir_buf_t *)malloc(sizeof(dlg_dir_buf_t));
    if (!g_dlg_buf)
        return -1;

    g_dlg_types = types;
    g_dlg_ntypes = (types && ntypes > 0) ? ntypes : 0;
    if (g_dlg_ntypes > 8)
        g_dlg_ntypes = 8;
    g_dlg_type_sel = g_dlg_ntypes > 0 ? 0 : g_dlg_ntypes;
    fb_resolve_app(0, app, (int)sizeof(app));
    ui_file_browser_prefs_load(app, &g_dlg_prefs);

    dlg_home_dir(dir, (int)sizeof(dir));
    if (path[0] == '/') {
        strncpy(dir, path, sizeof(dir) - 1);
        dir[sizeof(dir) - 1] = '\0';
        if (stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) {
            path[0] = '\0';
        } else {
            char *slash = strrchr(dir, '/');
            if (slash && slash != dir) {
                *slash = '\0';
                memmove(path, slash + 1, strlen(slash + 1) + 1);
            } else if (slash == dir) {
                memmove(path, dir + 1, strlen(dir + 1) + 1);
                strcpy(dir, "/");
            }
        }
    } else {
        const char *last = save ? g_dlg_prefs.last_save_dir : g_dlg_prefs.last_open_dir;
        if (dlg_dir_ok(last)) {
            strncpy(dir, last, sizeof(dir) - 1);
            dir[sizeof(dir) - 1] = '\0';
        }
    }

    memset(&list, 0, sizeof(list));
    list.row_h = 14;
    list.sb.step = 1;
    nents = dlg_load_dir(dir);
    dlg_reset_list(&list, nents);
    memset(&table, 0, sizeof(table));
    dlg_rebuild_table(&table, nents, 280);
    memset(&g_dlg_sb, 0, sizeof(g_dlg_sb));
    dlg_sync_sidebar(dir);
    memset(&bc, 0, sizeof(bc));
    dlg_fill_breadcrumb(&bc, dir);

    memset(&tf, 0, sizeof(tf));
    tf.buf = path;
    tf.cap = (uint16_t)cap;
    tf.len = (uint16_t)strlen(path);
    tf.cursor = tf.len;
    tf.sel = tf.cursor;
    tf.flags = UI_W_FOCUSED;
    tf.caret_on = 1;
    tf.placeholder = save ? "Save as..." : "Open file...";

    memset(&hid, 0, sizeof(hid));
    hid.label = "Show hidden files";
    hid.checked = ui_show_hidden_files() ? 1 : 0;

    for (i = 0; i < g_dlg_ntypes; i++)
        type_items[i] = types[i].label ? types[i].label : "Files";
    type_items[g_dlg_ntypes] = "All Files";
    memset(&type_dd, 0, sizeof(type_dd));
    type_dd.items = type_items;
    type_dd.count = (int16_t)(g_dlg_ntypes + 1);
    type_dd.selected = (int16_t)g_dlg_type_sel;
    type_dd.flags = UI_W_POPUP_UP;
    viewb.label = g_dlg_prefs.icon_view ? "List" : "Icons";

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.title = save ? "Save File" : "Open File";
    dlg_center(&d, 470, 292);
    win = ui_win_create(&d);
    if (win < 0) {
        free(g_dlg_buf);
        g_dlg_buf = NULL;
        return -1;
    }
    ui_win_set_overflow(win, UI_OVERFLOW_CLIP);

    for (;;) {
        gfx_rect_t c, bc_r, side_r, list_r, tf_r, type_r, view_r, hid_r, ok, cancel;
        if (ui_wait_event_for(win, &ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win)
            break;
        if (ui_win_content(win, &c) != 0)
            continue;
        file_layout_browser(&c, &bc_r, &side_r, &list_r, &tf_r, &type_r, &view_r,
                            &hid_r, &ok, &cancel);

        if (ev.type == UI_EV_CONTEXT && ev.win == (uint16_t)win &&
            !g_dlg_prefs.icon_view && ev.x >= list_r.x &&
            ev.x < list_r.x + list_r.w - DLG_SB_W && ev.y >= list_r.y &&
            ev.y < list_r.y + 16) {
            col_menu[0] = (ui_menu_item_t){ 1, UI_MI_CHECKED | UI_MI_DISABLED, "Name", 0, 0, 0, 0 };
            col_menu[1] = (ui_menu_item_t){ 2, (g_dlg_prefs.col_mask & DLG_COL_BIT_TYPE) ? UI_MI_CHECKED : 0, "Type", 0, 0, 0, 0 };
            col_menu[2] = (ui_menu_item_t){ 3, (g_dlg_prefs.col_mask & DLG_COL_BIT_SIZE) ? UI_MI_CHECKED : 0, "Size", 0, 0, 0, 0 };
            col_menu[3] = (ui_menu_item_t){ 4, (g_dlg_prefs.col_mask & DLG_COL_BIT_DATE) ? UI_MI_CHECKED : 0, "Date", 0, 0, 0, 0 };
            ui_win_set_context_menu(win, col_menu, 4);
            ui_win_popup_context(win, ev.x, ev.y);
            continue;
        }
        if (ev.type == UI_EV_MENU && ev.win == (uint16_t)win) {
            if (ev.key == 2)
                g_dlg_prefs.col_mask ^= DLG_COL_BIT_TYPE;
            else if (ev.key == 3)
                g_dlg_prefs.col_mask ^= DLG_COL_BIT_SIZE;
            else if (ev.key == 4)
                g_dlg_prefs.col_mask ^= DLG_COL_BIT_DATE;
            g_dlg_prefs.col_mask |= DLG_COL_BIT_NAME;
            if (!(g_dlg_prefs.col_mask & (uint8_t)(1U << g_dlg_prefs.sort_col))) {
                g_dlg_prefs.sort_col = DLG_COL_NAME;
                g_dlg_prefs.sort_desc = 0;
            }
            nents = dlg_load_dir(dir);
            dlg_reset_list(&list, nents);
            dlg_rebuild_table(&table, nents, list_r.w);
            ui_file_browser_prefs_save(app, &g_dlg_prefs);
            dlg_fast_table(win, &list_r, &table);
            continue;
        }

        if (ev.type == UI_EV_KEY && ev.win == (uint16_t)win) {
            if (ev.key == UI_KEY_ESC)
                break;
            if (dlg_key_enter(ev.key) && !type_dd.open) {
                list.selected = (int16_t)sel;
                if (dlg_accept_or_enter(dir, &list, &tf, path, cap, save)) {
                    result = 0;
                    break;
                }
                nents = list.count;
                table.selected = -1;
                table.sb.pos = 0;
                dlg_rebuild_table(&table, nents, list_r.w);
                dlg_sync_sidebar(dir);
                dlg_fill_breadcrumb(&bc, dir);
                ui_win_invalidate(win, 0);
                continue;
            }
        }
        if (ev.win == (uint16_t)win &&
            (ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_MOVE ||
             ev.type == UI_EV_MOUSE_UP || ev.type == UI_EV_KEY ||
             ev.type == UI_EV_DOUBLE_CLICK || ev.type == UI_EV_MOUSE_WHEEL)) {
            int sbev;
            if (ui_w_dropdown_event(&type_r, &type_dd, &ev) || type_dd.open) {
                if (!type_dd.open && type_dd.selected != g_dlg_type_sel) {
                    g_dlg_type_sel = type_dd.selected;
                    nents = dlg_load_dir(dir);
                    dlg_reset_list(&list, nents);
                    table.selected = -1;
                    table.sb.pos = 0;
                    dlg_rebuild_table(&table, nents, list_r.w);
                    sel = -1;
                    ui_win_invalidate(win, 0);
                }
                continue;
            }
            if (ui_w_breadcrumb_event(&bc_r, &bc, &ev)) {
                if (bc.selected >= 0 && bc.selected < bc.count) {
                    strncpy(dir, g_dlg_buf->bc_paths[bc.selected], sizeof(dir) - 1);
                    dir[sizeof(dir) - 1] = '\0';
                    nents = dlg_load_dir(dir);
                    dlg_reset_list(&list, nents);
                    table.selected = -1;
                    table.sb.pos = 0;
                    dlg_rebuild_table(&table, nents, list_r.w);
                    if (!save)
                        dlg_clear_field(&tf, path);
                    sel = -1;
                    dlg_sync_sidebar(dir);
                    dlg_fill_breadcrumb(&bc, dir);
                    ui_win_invalidate(win, 0);
                }
                continue;
            }
            sbev = ui_w_sidebar_event(&side_r, &g_dlg_sb, &ev);
            if (sbev && ev.type == UI_EV_MOUSE_DOWN &&
                ev.x < side_r.x + side_r.w - DLG_SB_W &&
                g_dlg_sb.selected >= 0 && g_dlg_sb.selected < g_dlg_place_n) {
                strncpy(dir, g_dlg_place_path[g_dlg_sb.selected], sizeof(dir) - 1);
                dir[sizeof(dir) - 1] = '\0';
                nents = dlg_load_dir(dir);
                dlg_reset_list(&list, nents);
                table.selected = -1;
                table.sb.pos = 0;
                dlg_rebuild_table(&table, nents, list_r.w);
                if (!save)
                    dlg_clear_field(&tf, path);
                sel = -1;
                dlg_sync_sidebar(dir);
                dlg_fill_breadcrumb(&bc, dir);
                ui_win_invalidate(win, 0);
                continue;
            }
            if (sbev)
                continue;
            if (ui_w_button_event(&view_r, &viewb, &ev) == 2) {
                g_dlg_prefs.icon_view = g_dlg_prefs.icon_view ? 0 : 1;
                viewb.label = g_dlg_prefs.icon_view ? "List" : "Icons";
                ui_file_browser_prefs_save(app, &g_dlg_prefs);
                ui_win_invalidate(win, 0);
                continue;
            }
            if (g_dlg_prefs.icon_view) {
                if ((ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_DOUBLE_CLICK) &&
                    ev.x >= list_r.x && ev.x < list_r.x + list_r.w &&
                    ev.y >= list_r.y && ev.y < list_r.y + list_r.h) {
                    int cols = list_r.w / 56;
                    int col, row, idx;
                    if (cols < 1) cols = 1;
                    col = (ev.x - list_r.x) / 56;
                    row = (ev.y - list_r.y) / 48;
                    idx = row * cols + col;
                    if (idx >= 0 && idx < nents) {
                        sel = idx;
                        list.selected = (int16_t)idx;
                        if (strcmp(dlg_names[idx], "..") != 0)
                            dlg_fill_field(&tf, path, cap, dlg_names[idx]);
                        if (ev.type == UI_EV_DOUBLE_CLICK) {
                            if (strcmp(dlg_names[idx], "..") == 0 ||
                                S_ISDIR(dlg_modes[idx])) {
                                dlg_enter_dir(dir, &list, &tf, path, dlg_names[idx]);
                                nents = list.count;
                                table.selected = -1;
                                table.sb.pos = 0;
                                dlg_rebuild_table(&table, nents, list_r.w);
                                sel = -1;
                                dlg_sync_sidebar(dir);
                                dlg_fill_breadcrumb(&bc, dir);
                            } else if (!save) {
                                dlg_join(path, cap, dir, dlg_names[idx]);
                                result = 0;
                                break;
                            }
                        }
                        ui_win_invalidate(win, 0);
                    }
                    continue;
                }
            } else {
                int tr = ui_w_table_event(&list_r, &table, &ev);
                if (tr == UI_TABLE_EV_RESIZING || tr == UI_TABLE_EV_HEADER)
                    continue;
                if (tr == UI_TABLE_EV_RESIZE) {
                    for (i = 0; i < table.cols; i++)
                        g_dlg_prefs.col_w[g_dlg_buf->tbl_col_ids[i]] = table.col_w[i];
                    ui_file_browser_prefs_save(app, &g_dlg_prefs);
                    dlg_rebuild_table(&table, nents, list_r.w);
                    dlg_fast_table(win, &list_r, &table);
                    continue;
                }
                if (tr == UI_TABLE_EV_SORT) {
                    if (table.sort_col >= 0 && table.sort_col < table.cols)
                        g_dlg_prefs.sort_col = g_dlg_buf->tbl_col_ids[table.sort_col];
                    g_dlg_prefs.sort_desc = table.sort_desc ? 1 : 0;
                    nents = dlg_load_dir(dir);
                    dlg_reset_list(&list, nents);
                    dlg_rebuild_table(&table, nents, list_r.w);
                    ui_file_browser_prefs_save(app, &g_dlg_prefs);
                    dlg_fast_table(win, &list_r, &table);
                    continue;
                }
                if (tr == 1 || tr == 2) {
                    sel = table.selected;
                    list.selected = table.selected;
                    if (sel >= 0 && sel < nents && strcmp(dlg_names[sel], "..") != 0)
                        dlg_fill_field(&tf, path, cap, dlg_names[sel]);
                    if (tr == 2 && sel >= 0 && sel < nents) {
                        if (strcmp(dlg_names[sel], "..") == 0 ||
                            S_ISDIR(dlg_modes[sel])) {
                            dlg_enter_dir(dir, &list, &tf, path, dlg_names[sel]);
                            nents = list.count;
                            table.selected = -1;
                            table.sb.pos = 0;
                            dlg_rebuild_table(&table, nents, list_r.w);
                            sel = -1;
                            dlg_sync_sidebar(dir);
                            dlg_fill_breadcrumb(&bc, dir);
                            ui_win_invalidate(win, 0);
                        } else if (!save) {
                            dlg_join(path, cap, dir, dlg_names[sel]);
                            result = 0;
                            break;
                        }
                    } else if (ui_win_begin_scroll(win) == 0) {
                        ui_w_textfield_draw(&tf_r, &tf);
                        ui_win_end_draw();
                    }
                    continue;
                }
            }
            if (ui_w_checkbox_event(&hid_r, &hid, &ev)) {
                if (ev.type == UI_EV_MOUSE_UP) {
                    ui_set_show_hidden_files(hid.checked);
                    nents = dlg_load_dir(dir);
                    dlg_reset_list(&list, nents);
                    table.selected = -1;
                    table.sb.pos = 0;
                    dlg_rebuild_table(&table, nents, list_r.w);
                    ui_win_invalidate(win, &list_r);
                }
            } else if (ui_w_textfield_event(&tf_r, &tf, &ev) == 2) {
                list.selected = (int16_t)sel;
                if (dlg_accept_or_enter(dir, &list, &tf, path, cap, save)) {
                    result = 0;
                    break;
                }
                nents = list.count;
                table.selected = -1;
                table.sb.pos = 0;
                dlg_rebuild_table(&table, nents, list_r.w);
                dlg_sync_sidebar(dir);
                dlg_fill_breadcrumb(&bc, dir);
                ui_win_invalidate(win, 0);
            } else if (ui_w_button_event(&ok, &okb, &ev) == 2) {
                list.selected = (int16_t)sel;
                if (dlg_accept_or_enter(dir, &list, &tf, path, cap, save)) {
                    result = 0;
                    break;
                }
                nents = list.count;
                table.selected = -1;
                table.sb.pos = 0;
                dlg_rebuild_table(&table, nents, list_r.w);
                dlg_sync_sidebar(dir);
                dlg_fill_breadcrumb(&bc, dir);
                ui_win_invalidate(win, 0);
            } else if (ui_w_button_event(&cancel, &cab, &ev) == 2) {
                break;
            }
        }
        if (ev.type == UI_EV_REDRAW && ui_win_begin_draw(win) == 0) {
            if (ui_win_content(win, &c) == 0) {
                do {
                    file_layout_browser(&c, &bc_r, &side_r, &list_r, &tf_r, &type_r,
                                        &view_r, &hid_r, &ok, &cancel);
                    ui_w_breadcrumb_draw(&bc_r, &bc);
                    ui_w_sidebar_draw(&side_r, &g_dlg_sb);
                    if (g_dlg_prefs.icon_view) {
                        gfx_rect_t clip = list_r;
                        int cols = list_r.w / 56;
                        int vis, k;
                        if (cols < 1) cols = 1;
                        gfx_fill_rect(&list_r, GFX_PAT_WHITE);
                        gfx_frame_rect(&list_r);
                        dlg_inset(&clip, 2);
                        if (gfx_push_clip(&clip) == 0) {
                            vis = cols * ((list_r.h - 4) / 48);
                            for (k = 0; k < vis && k < nents; k++) {
                                int col = k % cols;
                                int row = k / cols;
                                int cx = list_r.x + 4 + col * 56 + 28;
                                int iy = list_r.y + 4 + row * 48;
                                gfx_draw_icon_size(cx - 8, iy, ui_file_icon(dlg_names[k], dlg_modes[k]),
                                                   GFX_ICON_SMALL);
                                gfx_draw_icon_label(cx, iy + 18, dlg_names[k], sel == k);
                            }
                            gfx_pop_clip();
                        }
                    } else {
                        dlg_rebuild_table(&table, nents, list_r.w);
                        ui_w_table_draw(&list_r, &table);
                    }
                    ui_w_textfield_draw(&tf_r, &tf);
                    ui_w_dropdown_draw(&type_r, &type_dd);
                    ui_w_button_draw(&view_r, &viewb);
                    ui_w_checkbox_draw(&hid_r, &hid);
                    ui_w_button_draw(&ok, &okb);
                    ui_w_button_draw(&cancel, &cab);
                    if (type_dd.open)
                        ui_w_dropdown_draw_popup(&type_r, &type_dd);
                } while (ui_win_more_draw(win));
            }
            ui_win_end_draw();
        }
    }
    if (result == 0) {
        char folder[512];
        dlg_parent_of(path, folder, (int)sizeof(folder));
        if (save) {
            strncpy(g_dlg_prefs.last_save_dir, folder, sizeof(g_dlg_prefs.last_save_dir) - 1);
            g_dlg_prefs.last_save_dir[sizeof(g_dlg_prefs.last_save_dir) - 1] = '\0';
        } else {
            strncpy(g_dlg_prefs.last_open_dir, folder, sizeof(g_dlg_prefs.last_open_dir) - 1);
            g_dlg_prefs.last_open_dir[sizeof(g_dlg_prefs.last_open_dir) - 1] = '\0';
        }
        ui_file_browser_prefs_save(app, &g_dlg_prefs);
    } else {
        ui_file_browser_prefs_save(app, &g_dlg_prefs);
    }
    ui_win_destroy(win);
    free(g_dlg_buf);
    g_dlg_buf = NULL;
    g_dlg_types = 0;
    g_dlg_ntypes = 0;
    return result;
}

int ui_open_file(char *path, int cap)
{
    return file_dialog(path, cap, 0, 0, 0);
}

int ui_save_file(char *path, int cap)
{
    return file_dialog(path, cap, 1, 0, 0);
}

int ui_open_file_types(char *path, int cap, const ui_file_type_t *types, int ntypes)
{
    return file_dialog(path, cap, 0, types, ntypes);
}

int ui_save_file_types(char *path, int cap, const ui_file_type_t *types, int ntypes)
{
    return file_dialog(path, cap, 1, types, ntypes);
}

static int valid_scoped_name(const char *s)
{
    if (!s || !s[0])
        return 0;
    if (strcmp(s, ".") == 0 || strcmp(s, "..") == 0)
        return 0;
    while (*s) {
        if (*s == '/' || *s == '\\')
            return 0;
        s++;
    }
    return 1;
}

int ui_save_file_in_dir(const char *title, const char *dir,
                        const char *ext, char *name_buf, int cap)
{
    ui_win_desc_t d;
    ui_event_t ev;
    int win;
    int result = -1;
    char names[32][32];
    const char *items[32];
    int n = 0;
    size_t ext_len = ext ? strlen(ext) : 0;
    ui_list_t list;
    ui_textfield_t tf;
    ui_button_t okb = { "Save", UI_W_DEFAULT, 0, 0 };
    ui_button_t cab = { "Cancel", UI_W_CANCEL, 0, 0 };
    DIR *dp;
    struct dirent *de;

    if (!dir || !dir[0] || !name_buf || cap < 2)
        return -1;

    dp = opendir(dir);
    if (dp) {
        while (n < 32 && (de = readdir(dp)) != 0) {
            size_t len;
            if (de->d_name[0] == '.')
                continue;
            len = strlen(de->d_name);
            if (ext_len > 0) {
                if (len <= ext_len || strcmp(de->d_name + len - ext_len, ext) != 0)
                    continue;
                len -= ext_len;
            }
            if (len >= sizeof(names[0]))
                len = sizeof(names[0]) - 1;
            memcpy(names[n], de->d_name, len);
            names[n][len] = '\0';
            items[n] = names[n];
            n++;
        }
        closedir(dp);
    }

    memset(&list, 0, sizeof(list));
    list.items = items;
    list.count = (int16_t)n;
    list.selected = -1;
    list.row_h = 14;
    list.sb.step = 1;
    list.sb.viewport = 6;
    list.sb.content = n;

    memset(&tf, 0, sizeof(tf));
    tf.buf = name_buf;
    tf.cap = (uint16_t)cap;
    tf.len = (uint16_t)strlen(name_buf);
    tf.cursor = tf.len;
    tf.sel = tf.cursor;
    tf.flags = UI_W_FOCUSED;
    tf.caret_on = 1;
    tf.placeholder = "Name...";

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.title = title ? title : "Save";
    dlg_center(&d, 260, 200);
    win = ui_win_create(&d);
    if (win < 0)
        return -1;

    for (;;) {
        gfx_rect_t c, list_r, tf_r, hid_r, ok, cancel;
        int try_save = 0;

        if (ui_wait_event_for(win, &ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win)
            break;
        if (ui_win_content(win, &c) != 0)
            continue;
        file_layout(&c, &list_r, &tf_r, &hid_r, &ok, &cancel);

        if (ev.type == UI_EV_KEY && ev.win == (uint16_t)win) {
            if (ev.key == UI_KEY_ESC)
                break;
            if (dlg_key_enter(ev.key))
                try_save = 1;
        }
        if (!try_save && ev.win == (uint16_t)win &&
            (ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_MOVE ||
             ev.type == UI_EV_MOUSE_UP || ev.type == UI_EV_KEY)) {
            if (ui_w_list_event(&list_r, &list, &ev) && list.selected >= 0 &&
                list.selected < n) {
                strncpy(name_buf, names[list.selected], (size_t)cap - 1);
                name_buf[cap - 1] = '\0';
                tf.len = (uint16_t)strlen(name_buf);
                tf.cursor = tf.len;
                tf.sel = tf.cursor;
                if (ui_win_begin_scroll(win) == 0) {
                    ui_w_textfield_draw(&tf_r, &tf);
                    ui_win_end_draw();
                } else {
                    ui_win_invalidate(win, &tf_r);
                }
            } else if (ui_w_textfield_event(&tf_r, &tf, &ev) == 2) {
                try_save = 1;
            } else if (ui_w_button_event(&ok, &okb, &ev) == 2) {
                try_save = 1;
            } else if (ui_w_button_event(&cancel, &cab, &ev) == 2) {
                break;
            }
        }
        if (try_save) {
            if (valid_scoped_name(name_buf)) {
                int exists = 0;
                int i;
                for (i = 0; i < n; i++) {
                    if (strcmp(names[i], name_buf) == 0) {
                        exists = 1;
                        break;
                    }
                }
                if (!exists || ui_confirm("Overwrite", "Replace existing file?")) {
                    result = 0;
                    break;
                }
                ui_win_invalidate(win, 0);
            }
        }
        if (ev.type == UI_EV_REDRAW && ui_win_begin_draw(win) == 0) {
            if (ui_win_content(win, &c) == 0) {
                do {
                    file_layout(&c, &list_r, &tf_r, &hid_r, &ok, &cancel);
                    ui_w_list_draw(&list_r, &list);
                    ui_w_textfield_draw(&tf_r, &tf);
                    ui_w_button_draw(&ok, &okb);
                    ui_w_button_draw(&cancel, &cab);
                } while (ui_win_more_draw(win));
            }
            ui_win_end_draw();
        }
    }
    ui_win_destroy(win);
    return result;
}

int ui_progress_dialog(const char *title)
{
    ui_win_desc_t d;
    int win;
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.title = title ? title : "Progress";
    dlg_center(&d, 240, 90);
    win = ui_win_create(&d);
    if (win > 0)
        ui_win_set_overflow(win, UI_OVERFLOW_CLIP);
    return win;
}

int ui_progress_set(int win, int32_t value, int32_t max)
{
    gfx_rect_t c, bar;
    ui_progress_t pb;
    if (win <= 0 || ui_win_begin_draw(win) != 0)
        return -1;
    if (ui_win_content(win, &c) == 0) {
        do {
            bar = c;
            dlg_inset(&bar, 8);
            if (bar.h > 16) {
                bar.y = (int16_t)(bar.y + (bar.h - 16) / 2);
                bar.h = 16;
            }
            pb.value = value;
            pb.max = max > 0 ? max : 1;
            pb.label = 0;
            pb.flags = 0;
            pb.pad = 0;
            ui_w_progress_draw(&bar, &pb);
        } while (ui_win_more_draw(win));
    }
    ui_win_end_draw();
    return 0;
}

void ui_progress_close(int win)
{
    if (win > 0)
        ui_win_destroy(win);
}

static void sys_prog_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    if (!dst || cap <= 0)
        return;
    if (!src)
        src = "";
    while (src[i] && i < cap - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void sys_prog_layout(const gfx_rect_t *c, gfx_rect_t *note, gfx_rect_t *stage,
                            gfx_rect_t *bar, gfx_rect_t *cancel)
{
    gfx_rect_t rem = *c;
    gfx_rect_t row;

    dlg_inset(&rem, 8);
    row = gfx_rect_split_bottom(&rem, 18, 8);
    *cancel = gfx_rect_split_right(&row, 64, 0);
    *note = gfx_rect_split_top(&rem, 12, 4);
    *stage = gfx_rect_split_top(&rem, 12, 8);
    *bar = rem;
    if (bar->h > 16)
        bar->h = 16;
}

static void sys_prog_draw(ui_sys_progress_t *p)
{
    gfx_rect_t c, note, stage, bar, cancel;
    ui_progress_t pb;

    if (!p || p->win <= 0)
        return;
    ui_win_invalidate(p->win, 0);
    if (ui_win_begin_draw(p->win) != 0)
        return;
    if (ui_win_content(p->win, &c) == 0) {
        do {
            sys_prog_layout(&c, &note, &stage, &bar, &cancel);
            gfx_draw_text(note.x, note.y, p->note);
            gfx_draw_text(stage.x, stage.y, p->stage);
            pb.value = p->value;
            pb.max = p->max > 0 ? p->max : 1;
            pb.label = 0;
            pb.flags = 0;
            pb.pad = 0;
            ui_w_progress_draw(&bar, &pb);
            ui_w_button_draw(&cancel, &p->cancel_btn);
        } while (ui_win_more_draw(p->win));
    }
    ui_win_end_draw();
}

int ui_sys_progress_poll(ui_sys_progress_t *p);

static void sys_prog_restore(ui_sys_progress_t *p)
{
    int i;
    if (!p)
        return;
    for (i = p->hidden_n - 1; i >= 0; i--) {
        if (p->hidden[i] > 0)
            ui_win_minimize(p->hidden[i], 0);
    }
    p->hidden_n = 0;
}

static void sys_prog_pump(ui_sys_progress_t *p)
{
    ui_event_t ev;
    int i;

    for (i = 0; i < 6; i++) {
        if (p && p->win > 0)
            ui_sys_progress_poll(p);
        else {
            while (ui_poll_event(&ev) > 0) {
            }
        }
        ui_wait_event_timeout(&ev, 20);
        if (p && p->win > 0)
            ui_sys_progress_poll(p);
        else {
            while (ui_poll_event(&ev) > 0) {
            }
        }
    }
}

int ui_sys_progress_begin(ui_sys_progress_t *p, const char *title, const char *note)
{
    ui_win_desc_t d;
    int ids[UI_SYS_PROGRESS_HIDDEN_MAX];
    int n, i;

    if (!p)
        return -1;
    memset(p, 0, sizeof(*p));
    sys_prog_copy(p->title, (int)sizeof(p->title), title ? title : "Working");
    sys_prog_copy(p->note, (int)sizeof(p->note),
                  note ? note : "This may take several minutes.");
    sys_prog_copy(p->stage, (int)sizeof(p->stage), "Starting...");
    p->max = 1;
    p->cancel_btn.label = "Cancel";
    p->cancel_btn.flags = UI_W_CANCEL;

    n = ui_win_order(ids, UI_SYS_PROGRESS_HIDDEN_MAX);
    if (n < 0)
        n = 0;
    for (i = 0; i < n; i++) {
        if (ui_win_minimize(ids[i], 1) == 0)
            p->hidden[p->hidden_n++] = ids[i];
    }
    sys_prog_pump(p);

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_SYS_MODAL;
    d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_BORDER | UI_WF_DOUBLE_BORDER |
              UI_WF_SHADOW | UI_WF_MODAL | UI_WF_SYS_CRITICAL | UI_WF_CONFINED;
    d.title = p->title;
    dlg_center(&d, 360, 128);
    p->win = ui_win_create(&d);
    if (p->win < 0) {
        sys_prog_restore(p);
        return -1;
    }
    ui_win_set_overflow(p->win, UI_OVERFLOW_CLIP);
    sys_prog_draw(p);
    sys_prog_pump(p);
    sys_prog_draw(p);
    return 0;
}

int ui_sys_progress_set(ui_sys_progress_t *p, const char *stage, int32_t value, int32_t max)
{
    if (!p || p->win <= 0)
        return -1;
    if (stage)
        sys_prog_copy(p->stage, (int)sizeof(p->stage), stage);
    p->value = value;
    p->max = max > 0 ? max : 1;
    sys_prog_draw(p);
    return ui_sys_progress_poll(p);
}

int ui_sys_progress_poll(ui_sys_progress_t *p)
{
    ui_event_t ev;
    gfx_rect_t c, note, stage, bar, cancel;

    if (!p || p->win <= 0)
        return 1;
    if (p->cancelled)
        return 1;

    while (ui_poll_event(&ev) > 0) {
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)p->win)
            p->cancelled = 1;
        if (ev.type == UI_EV_KEY && (ev.key == UI_KEY_ESC))
            p->cancelled = 1;
        if ((ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_UP) &&
            ev.win == (uint16_t)p->win && ui_win_content(p->win, &c) == 0) {
            sys_prog_layout(&c, &note, &stage, &bar, &cancel);
            if (ui_w_button_event(&cancel, &p->cancel_btn, &ev) == 2)
                p->cancelled = 1;
            else
                sys_prog_draw(p);
        }
        if (ev.type == UI_EV_REDRAW && ev.win == (uint16_t)p->win)
            sys_prog_draw(p);
        if (p->cancelled) {
            sys_prog_copy(p->stage, (int)sizeof(p->stage), "Cancelling...");
            sys_prog_draw(p);
            return 1;
        }
    }
    return 0;
}

void ui_sys_progress_end(ui_sys_progress_t *p)
{
    if (!p)
        return;
    if (p->win > 0) {
        ui_win_destroy(p->win);
        p->win = 0;
    }
    sys_prog_restore(p);
}

int ui_prompt(const char *title, const char *label, char *buf, int cap)
{
    ui_win_desc_t d;
    ui_event_t ev;
    ui_textfield_t tf;
    ui_button_t okb = { "OK", UI_W_DEFAULT, 0, 0 };
    ui_button_t cab = { "Cancel", UI_W_CANCEL, 0, 0 };
    gfx_rect_t c, ok, cancel, field, lab;
    int win;
    int result = -1;

    if (!buf || cap < 2)
        return -1;
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.title = title ? title : "Prompt";
    dlg_center(&d, 260, 110);
    win = ui_win_create(&d);
    if (win < 0)
        return -1;
    ui_win_set_overflow(win, UI_OVERFLOW_CLIP);

    memset(&tf, 0, sizeof(tf));
    tf.buf = buf;
    tf.cap = (uint16_t)cap;
    tf.len = (uint16_t)strlen(buf);
    tf.cursor = tf.len;
    tf.sel = 0;
    tf.flags = UI_W_FOCUSED;
    tf.caret_on = 1;

    for (;;) {
        if (ui_wait_event_for(win, &ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win)
            break;
        if (ui_win_content(win, &c) != 0)
            continue;
        dlg_btns(&c, &ok, &cancel, 1, okb.label, cab.label);
        field = c;
        dlg_inset(&field, 8);
        lab = gfx_rect_split_top(&field, 14, 4);
        field.h = 18;
        if (ui_w_textfield_event(&field, &tf, &ev) == 2) {
            result = 0;
            break;
        }
        if (ev.type == UI_EV_KEY && ev.key == UI_KEY_ESC)
            break;
        if (ev.type == UI_EV_KEY && ev.key == UI_KEY_ENTER) {
            result = 0;
            break;
        }
        if ((ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_UP) &&
            ev.win == (uint16_t)win) {
            if (ui_w_button_event(&ok, &okb, &ev) == 2) {
                result = 0;
                break;
            }
            if (ui_w_button_event(&cancel, &cab, &ev) == 2)
                break;
        }
        if (ev.type == UI_EV_REDRAW && ui_win_begin_draw(win) == 0) {
            do {
                dlg_btns(&c, &ok, &cancel, 1, okb.label, cab.label);
                field = c;
                dlg_inset(&field, 8);
                lab = gfx_rect_split_top(&field, 14, 4);
                field.h = 18;
                gfx_draw_text(lab.x, lab.y, label ? label : "");
                ui_w_textfield_draw(&field, &tf);
                ui_w_button_draw(&ok, &okb);
                ui_w_button_draw(&cancel, &cab);
            } while (ui_win_more_draw(win));
            ui_win_end_draw();
        } else if (ev.win == (uint16_t)win) {
            ui_win_invalidate(win, 0);
        }
    }
    ui_win_destroy(win);
    return result;
}
