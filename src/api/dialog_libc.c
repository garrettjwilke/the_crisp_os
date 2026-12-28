/*
 * the crisp OS — standard Alert/Confirm/Open/Save/Progress dialogs
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include "crisp_gui.h"
#include "crisp_config.h"
#include "crisp_xdg.h"
#include "crisp_disk.h"

#define DLG_MAX_ENTS 64
#define DLG_SB_W     14
#define DLG_PLACES   16
#define DLG_SIDE_W   88

typedef struct {
    char        names[DLG_MAX_ENTS][256];
    char        labels[DLG_MAX_ENTS][258];
    uint16_t    modes[DLG_MAX_ENTS];
    const char *items[DLG_MAX_ENTS];
} dlg_dir_buf_t;

static int g_show_hidden = -1;
static dlg_dir_buf_t *g_dlg_buf;
static ui_sidebar_item_t g_dlg_places[DLG_PLACES];
static char g_dlg_place_label[DLG_PLACES][32];
static char g_dlg_place_path[DLG_PLACES][512];
static int g_dlg_place_n;
static ui_sidebar_t g_dlg_sb;

#define dlg_names  (g_dlg_buf->names)
#define dlg_labels (g_dlg_buf->labels)
#define dlg_modes  (g_dlg_buf->modes)
#define dlg_items  (g_dlg_buf->items)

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

static void file_layout_places(const gfx_rect_t *c, gfx_rect_t *side_r,
                               gfx_rect_t *list_r, gfx_rect_t *tf_r,
                               gfx_rect_t *hid_r, gfx_rect_t *ok,
                               gfx_rect_t *cancel)
{
    file_layout(c, list_r, tf_r, hid_r, ok, cancel);
    *side_r = *list_r;
    side_r->w = DLG_SIDE_W;
    list_r->x = (int16_t)(list_r->x + DLG_SIDE_W + 2);
    list_r->w = (int16_t)(list_r->w - DLG_SIDE_W - 2);
    if (list_r->w < 0)
        list_r->w = 0;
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
        if (ui_wait_event(&ev) <= 0)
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
    free(g_dlg_buf);
    g_dlg_buf = NULL;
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

static void dlg_sort_ents(int start, int n)
{
    int i, j;

    for (i = start + 1; i < n; i++) {
        char name[256];
        uint16_t mode = dlg_modes[i];
        int dir_i = S_ISDIR(mode) ? 1 : 0;

        strncpy(name, dlg_names[i], sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';
        j = i;
        while (j > start) {
            int dir_j = S_ISDIR(dlg_modes[j - 1]) ? 1 : 0;
            int cmp;
            if (dir_j != dir_i)
                cmp = dir_j ? -1 : 1;
            else
                cmp = strcmp(dlg_names[j - 1], name);
            if (cmp <= 0)
                break;
            strcpy(dlg_names[j], dlg_names[j - 1]);
            dlg_modes[j] = dlg_modes[j - 1];
            j--;
        }
        strcpy(dlg_names[j], name);
        dlg_modes[j] = mode;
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
        dlg_items[n] = dlg_labels[n];
        n++;
        start = 1;
    }
    dp = opendir(dir[0] ? dir : "/");
    if (dp) {
        while (n < DLG_MAX_ENTS && (de = readdir(dp)) != 0) {
            if (dlg_is_dot(de->d_name))
                continue;
            if (!show_hidden && ui_name_is_hidden(de->d_name))
                continue;
            strncpy(dlg_names[n], de->d_name, 255);
            dlg_names[n][255] = '\0';
            dlg_modes[n] = dlg_entry_mode(dir, dlg_names[n], de->d_mode);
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
    if (!save && stat(full, &st) != 0)
        return 0;
    strncpy(path, full, (size_t)cap - 1);
    path[cap - 1] = '\0';
    return 1;
}

static int file_dialog(char *path, int cap, int save)
{
    ui_win_desc_t d;
    ui_event_t ev;
    int win;
    int result = -1;
    char dir[512];
    ui_list_t list;
    ui_textfield_t tf;
    ui_checkbox_t hid;
    ui_button_t okb = { save ? "Save" : "Open", UI_W_DEFAULT, 0, 0 };
    ui_button_t cab = { "Cancel", UI_W_CANCEL, 0, 0 };
    struct stat st;
    if (!path || cap < 2)
        return -1;
    g_dlg_buf = (dlg_dir_buf_t *)malloc(sizeof(dlg_dir_buf_t));
    if (!g_dlg_buf)
        return -1;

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
    }

    memset(&list, 0, sizeof(list));
    list.row_h = 14;
    list.sb.step = 1;
    list.sb.viewport = 6;
    dlg_reset_list(&list, dlg_load_dir(dir));
    memset(&g_dlg_sb, 0, sizeof(g_dlg_sb));
    dlg_sync_sidebar(dir);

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

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.title = save ? "Save File" : "Open File";
    dlg_center(&d, 430, 250);
    win = ui_win_create(&d);
    if (win < 0) {
        free(g_dlg_buf);
        g_dlg_buf = NULL;
        return -1;
    }
    ui_win_set_overflow(win, UI_OVERFLOW_CLIP);

    for (;;) {
        gfx_rect_t c, side_r, list_r, tf_r, hid_r, ok, cancel;
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win)
            break;
        if (ui_win_content(win, &c) != 0)
            continue;
        file_layout_places(&c, &side_r, &list_r, &tf_r, &hid_r, &ok, &cancel);

        if (ev.type == UI_EV_KEY && ev.win == (uint16_t)win) {
            if (ev.key == UI_KEY_ESC)
                break;
            if (dlg_key_enter(ev.key)) {
                if (dlg_accept_or_enter(dir, &list, &tf, path, cap, save)) {
                    result = 0;
                    break;
                }
                dlg_sync_sidebar(dir);
                ui_win_invalidate(win, 0);
                continue;
            }
        }
        if (ev.win == (uint16_t)win &&
            (ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_MOVE ||
             ev.type == UI_EV_MOUSE_UP || ev.type == UI_EV_KEY ||
             ev.type == UI_EV_DOUBLE_CLICK)) {
            int sbev = ui_w_sidebar_event(&side_r, &g_dlg_sb, &ev);
            if (sbev && ev.type == UI_EV_MOUSE_DOWN &&
                ev.x < side_r.x + side_r.w - DLG_SB_W &&
                g_dlg_sb.selected >= 0 && g_dlg_sb.selected < g_dlg_place_n) {
                strncpy(dir, g_dlg_place_path[g_dlg_sb.selected], sizeof(dir) - 1);
                dir[sizeof(dir) - 1] = '\0';
                dlg_reset_list(&list, dlg_load_dir(dir));
                dlg_clear_field(&tf, path);
                dlg_sync_sidebar(dir);
                ui_win_invalidate(win, 0);
                continue;
            }
            if (sbev)
                continue;
            {
            int lr = ui_w_list_event(&list_r, &list, &ev);
            if (lr) {
                int on_sb = (ev.type == UI_EV_MOUSE_DOWN ||
                             ev.type == UI_EV_DOUBLE_CLICK) &&
                            ev.x >= list_r.x + list_r.w - DLG_SB_W;
                int row_ev = !on_sb &&
                             (ev.type == UI_EV_MOUSE_DOWN ||
                              ev.type == UI_EV_DOUBLE_CLICK ||
                              ev.type == UI_EV_KEY);
                int entered = 0;
                if (row_ev && list.selected >= 0 && list.selected < list.count) {
                    if (lr == 2) {
                        if (strcmp(dlg_names[list.selected], "..") == 0 ||
                            S_ISDIR(dlg_modes[list.selected])) {
                            dlg_enter_dir(dir, &list, &tf, path,
                                          dlg_names[list.selected]);
                            entered = 1;
                        } else if (!save) {
                            dlg_join(path, cap, dir, dlg_names[list.selected]);
                            result = 0;
                            break;
                        } else {
                            dlg_fill_field(&tf, path, cap, dlg_names[list.selected]);
                        }
                    } else if (strcmp(dlg_names[list.selected], "..") != 0) {
                        dlg_fill_field(&tf, path, cap, dlg_names[list.selected]);
                    } else {
                        dlg_clear_field(&tf, path);
                    }
                }
                if (entered) {
                    dlg_sync_sidebar(dir);
                    ui_win_invalidate(win, 0);
                } else if (row_ev) {
                    if (ui_win_begin_scroll(win) == 0) {
                        ui_w_textfield_draw(&tf_r, &tf);
                        ui_win_end_draw();
                    } else {
                        ui_win_invalidate(win, &tf_r);
                    }
                }
            } else if (ui_w_checkbox_event(&hid_r, &hid, &ev)) {
                if (ev.type == UI_EV_MOUSE_UP) {
                    ui_set_show_hidden_files(hid.checked);
                    dlg_reset_list(&list, dlg_load_dir(dir));
                    ui_win_invalidate(win, &list_r);
                }
            } else if (ui_w_textfield_event(&tf_r, &tf, &ev) == 2) {
                if (dlg_accept_or_enter(dir, &list, &tf, path, cap, save)) {
                    result = 0;
                    break;
                }
                dlg_sync_sidebar(dir);
                ui_win_invalidate(win, 0);
            } else if (ui_w_button_event(&ok, &okb, &ev) == 2) {
                if (dlg_accept_or_enter(dir, &list, &tf, path, cap, save)) {
                    result = 0;
                    break;
                }
                dlg_sync_sidebar(dir);
                ui_win_invalidate(win, 0);
            } else if (ui_w_button_event(&cancel, &cab, &ev) == 2) {
                break;
            }
            }
        }
        if (ev.type == UI_EV_REDRAW && ui_win_begin_draw(win) == 0) {
            if (ui_win_content(win, &c) == 0) {
                do {
                    file_layout_places(&c, &side_r, &list_r, &tf_r, &hid_r, &ok, &cancel);
                    ui_w_sidebar_draw(&side_r, &g_dlg_sb);
                    ui_w_list_draw(&list_r, &list);
                    ui_w_textfield_draw(&tf_r, &tf);
                    ui_w_checkbox_draw(&hid_r, &hid);
                    ui_w_button_draw(&ok, &okb);
                    ui_w_button_draw(&cancel, &cab);
                } while (ui_win_more_draw(win));
            }
            ui_win_end_draw();
        }
    }
    ui_win_destroy(win);
    free(g_dlg_buf);
    g_dlg_buf = NULL;
    return result;
}

int ui_open_file(char *path, int cap)
{
    return file_dialog(path, cap, 0);
}

int ui_save_file(char *path, int cap)
{
    return file_dialog(path, cap, 1);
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

        if (ui_wait_event(&ev) <= 0)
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
    free(g_dlg_buf);
    g_dlg_buf = NULL;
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
        if (ui_wait_event(&ev) <= 0)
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
    free(g_dlg_buf);
    g_dlg_buf = NULL;
    return result;
}
