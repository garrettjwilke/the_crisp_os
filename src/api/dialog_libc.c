/*
 * the crisp OS — standard Alert/Confirm/Open/Save/Progress dialogs
 */
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include "crisp_gui.h"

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

static void dlg_btns(const gfx_rect_t *c, gfx_rect_t *ok, gfx_rect_t *cancel, int two)
{
    gfx_rect_t rem = *c;
    gfx_rect_t row;

    dlg_inset(&rem, 2);
    row = gfx_rect_split_bottom(&rem, 18, 0);
    *ok = gfx_rect_split_right(&row, 64, two ? 6 : 0);
    if (two)
        *cancel = gfx_rect_split_right(&row, 64, 0);
    else {
        cancel->x = cancel->y = 0;
        cancel->w = cancel->h = 0;
    }
}

static void file_layout(const gfx_rect_t *c, gfx_rect_t *list_r, gfx_rect_t *tf_r,
                        gfx_rect_t *ok, gfx_rect_t *cancel)
{
    gfx_rect_t rem = *c;
    gfx_rect_t row;

    dlg_inset(&rem, 2);
    row = gfx_rect_split_bottom(&rem, 18, 6);
    *ok = gfx_rect_split_right(&row, 64, 6);
    *cancel = gfx_rect_split_right(&row, 64, 0);
    *tf_r = gfx_rect_split_bottom(&rem, 18, 6);
    *list_r = rem;
}

static int dlg_run(const char *title, const char *msg, int confirm)
{
    ui_win_desc_t d;
    ui_event_t ev;
    int win;
    int result = 0;
    ui_button_t okb = { "OK", UI_W_DEFAULT, 0, 0 };
    ui_button_t cab = { "Cancel", UI_W_CANCEL, 0, 0 };

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.title = title ? title : "Alert";
    dlg_center(&d, 260, 120);
    win = ui_win_create(&d);
    if (win < 0)
        return 0;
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
                dlg_btns(&c, &ok, &cancel, confirm);
                if (ui_w_button_event(&ok, &okb, &ev) == 2) {
                    result = 1;
                    break;
                }
                if (confirm && ui_w_button_event(&cancel, &cab, &ev) == 2) {
                    result = 0;
                    break;
                }
                ui_win_invalidate(win, 0);
            }
        }
        if (ev.type == UI_EV_REDRAW && ui_win_begin_draw(win) == 0) {
            gfx_rect_t c, ok, cancel;
            if (ui_win_content(win, &c) == 0) {
                do {
                    gfx_rect_t rem = c;
                    dlg_btns(&c, &ok, &cancel, confirm);
                    dlg_inset(&rem, 2);
                    gfx_rect_split_bottom(&rem, 18, 6);
                    gfx_draw_text(rem.x, rem.y + 4, msg ? msg : "");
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
    dlg_run(title, msg, 0);
    return 0;
}

int ui_confirm(const char *title, const char *msg)
{
    return dlg_run(title, msg, 1);
}

static int file_dialog(char *path, int cap, int save)
{
    ui_win_desc_t d;
    ui_event_t ev;
    int win;
    int result = -1;
    char dir[96];
    char names[24][32];
    const char *items[24];
    int n = 0;
    ui_list_t list;
    ui_textfield_t tf;
    ui_button_t okb = { save ? "Save" : "Open", UI_W_DEFAULT, 0, 0 };
    ui_button_t cab = { "Cancel", UI_W_CANCEL, 0, 0 };
    DIR *dp;
    struct dirent *de;
    if (!path || cap < 2)
        return -1;
    if (path[0]) {
        strncpy(dir, path, sizeof(dir) - 1);
        dir[sizeof(dir) - 1] = '\0';
    } else {
        strncpy(dir, "/", sizeof(dir) - 1);
        dir[sizeof(dir) - 1] = '\0';
        path[0] = '\0';
    }

    dp = opendir(dir[0] ? dir : "/");
    if (dp) {
        while (n < 24 && (de = readdir(dp)) != 0) {
            if (de->d_name[0] == '.' && (de->d_name[1] == '\0' ||
                (de->d_name[1] == '.' && de->d_name[2] == '\0')))
                continue;
            strncpy(names[n], de->d_name, 31);
            names[n][31] = '\0';
            items[n] = names[n];
            n++;
        }
        closedir(dp);
    }

    memset(&list, 0, sizeof(list));
    list.items = items;
    list.count = (int16_t)n;
    list.selected = 0;
    list.row_h = 14;
    list.sb.step = 1;
    list.sb.viewport = 6;
    list.sb.content = n;

    memset(&tf, 0, sizeof(tf));
    tf.buf = path;
    tf.cap = (uint16_t)cap;
    tf.len = (uint16_t)strlen(path);
    tf.cursor = tf.len;
    tf.sel = tf.cursor;
    tf.flags = UI_W_FOCUSED;
    tf.caret_on = 1;
    tf.placeholder = save ? "Save as..." : "Open file...";

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.title = save ? "Save File" : "Open File";
    dlg_center(&d, 300, 220);
    win = ui_win_create(&d);
    if (win < 0)
        return -1;

    for (;;) {
        gfx_rect_t c, list_r, tf_r, ok, cancel;
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win)
            break;
        if (ui_win_content(win, &c) != 0)
            continue;
        file_layout(&c, &list_r, &tf_r, &ok, &cancel);

        if (ev.type == UI_EV_KEY && ev.win == (uint16_t)win) {
            if (ev.key == UI_KEY_ESC)
                break;
            if (ev.key == UI_KEY_ENTER) {
                result = path[0] ? 0 : -1;
                break;
            }
        }
        if (ev.win == (uint16_t)win &&
            (ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_MOVE ||
             ev.type == UI_EV_MOUSE_UP || ev.type == UI_EV_KEY)) {
            if (ui_w_list_event(&list_r, &list, &ev) && list.selected >= 0 &&
                list.selected < n) {
                strncpy(path, names[list.selected], (size_t)cap - 1);
                path[cap - 1] = '\0';
                tf.len = (uint16_t)strlen(path);
                tf.cursor = tf.len;
                tf.sel = tf.cursor;
                ui_win_invalidate(win, 0);
            } else if (ui_w_textfield_event(&tf_r, &tf, &ev)) {
                ui_win_invalidate(win, &tf_r);
            } else if (ui_w_button_event(&ok, &okb, &ev) == 2) {
                result = path[0] ? 0 : -1;
                break;
            } else if (ui_w_button_event(&cancel, &cab, &ev) == 2) {
                break;
            }
        }
        if (ev.type == UI_EV_REDRAW && ui_win_begin_draw(win) == 0) {
            if (ui_win_content(win, &c) == 0) {
                do {
                    file_layout(&c, &list_r, &tf_r, &ok, &cancel);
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
        gfx_rect_t c, list_r, tf_r, ok, cancel;
        int try_save = 0;

        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win)
            break;
        if (ui_win_content(win, &c) != 0)
            continue;
        file_layout(&c, &list_r, &tf_r, &ok, &cancel);

        if (ev.type == UI_EV_KEY && ev.win == (uint16_t)win) {
            if (ev.key == UI_KEY_ESC)
                break;
            if (ev.key == UI_KEY_ENTER)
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
                ui_win_invalidate(win, 0);
            } else if (ui_w_textfield_event(&tf_r, &tf, &ev)) {
                ui_win_invalidate(win, &tf_r);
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
                    file_layout(&c, &list_r, &tf_r, &ok, &cancel);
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
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.title = title ? title : "Progress";
    dlg_center(&d, 240, 90);
    return ui_win_create(&d);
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
        dlg_btns(&c, &ok, &cancel, 1);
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
                dlg_btns(&c, &ok, &cancel, 1);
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
