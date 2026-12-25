/*
 * Visual font picker modal with live rendered preview for /bin/settings
 */
#include "font_picker.h"
#include "pat_editor.h"
#include <crisp_gui.h>
#include <stdio.h>
#include <string.h>

#define FONT_PICK_MAX 32

typedef struct {
    char         names[FONT_PICK_MAX][24];
    const char  *ptrs[FONT_PICK_MAX];
    int          ids[FONT_PICK_MAX];
    int          heights[FONT_PICK_MAX];
    int          count;
    ui_list_t    list;
} fp_state_t;

static void fp_layout(const gfx_rect_t *c, gfx_rect_t *list_r, gfx_rect_t *prev_r,
                      gfx_rect_t *bcancel, gfx_rect_t *bapply)
{
    list_r->x = (int16_t)(c->x + 8);
    list_r->y = (int16_t)(c->y + 6);
    list_r->w = (int16_t)(c->w - 16);
    list_r->h = 104;

    prev_r->x = (int16_t)(c->x + 8);
    prev_r->y = (int16_t)(list_r->y + list_r->h + 16);
    prev_r->w = (int16_t)(c->w - 16);
    prev_r->h = 48;

    bapply->w = 64;
    bapply->h = 18;
    bapply->x = (int16_t)(c->x + c->w - 8 - bapply->w);
    bapply->y = (int16_t)(c->y + c->h - 4 - bapply->h);

    bcancel->w = 64;
    bcancel->h = 18;
    bcancel->x = (int16_t)(bapply->x - 6 - bcancel->w);
    bcancel->y = bapply->y;
}

static void fp_draw(int win, fp_state_t *fp)
{
    gfx_rect_t c, list_r, prev_r, bcancel, bapply, inner;
    char hdr[48];
    int sel = fp->list.selected;

    if (ui_win_begin_draw(win) != 0)
        return;
    if (ui_win_content(win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        fp_layout(&c, &list_r, &prev_r, &bcancel, &bapply);
        gfx_fill_rect(&c, GFX_PAT_WHITE);

        ui_w_list_draw(&list_r, &fp->list);

        if (sel >= 0 && sel < fp->count) {
            snprintf(hdr, sizeof(hdr), "Preview: %s (%dpx)",
                     fp->names[sel], fp->heights[sel]);
        } else {
            strcpy(hdr, "Preview:");
        }
        gfx_draw_text(prev_r.x, prev_r.y - 13, hdr);

        gfx_fill_rect(&prev_r, GFX_PAT_WHITE);
        gfx_frame_rect(&prev_r);
        if (sel >= 0 && sel < fp->count) {
            int fid = fp->ids[sel];
            int fh = fp->heights[sel];
            int y1, y2;
            if (fh <= 0)
                fh = 12;
            inner = gfx_rect_inset(&prev_r, 3, 2);
            gfx_push_clip(&inner);
            y1 = inner.y + 2;
            y2 = y1 + fh + 2;
            gfx_draw_text_ex(inner.x + 2, y1, "AaBbCcDdEe 0123456789", -1,
                             fid, GFX_TEXT_NORMAL);
            if (y2 + fh <= inner.y + inner.h + 4) {
                gfx_draw_text_ex(inner.x + 2, y2, "The quick brown fox jumps!", -1,
                                 fid, GFX_TEXT_NORMAL);
            }
            gfx_pop_clip();
        }

        gfx_hline(c.x + 8, bapply.y - 6, c.w - 16);
        ui_draw_button(&bcancel, "Cancel", 0);
        ui_draw_button(&bapply, "Apply", UI_BUTTON_DEFAULT);
    } while (ui_win_more_draw(win));
    ui_win_end_draw();
}

int settings_font_picker_run(const char *title, char *cur_font, size_t cap,
                             int fallback_id)
{
    fp_state_t fp;
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa, c, list_r, prev_r, bcancel, bapply;
    int win;
    int total = gfx_font_count();
    int i, cur_id;
    int applied = 0;

    memset(&fp, 0, sizeof(fp));
    if (total > FONT_PICK_MAX)
        total = FONT_PICK_MAX;

    cur_id = (cur_font && cur_font[0]) ? gfx_font_find(cur_font) : fallback_id;
    if (cur_id < 0 || cur_id >= total)
        cur_id = fallback_id;

    fp.list.selected = 0;
    for (i = 0; i < total; i++) {
        gfx_font_info_t fi;
        if (gfx_font_info(i, &fi) != 0 || !fi.name[0])
            continue;
        strncpy(fp.names[fp.count], fi.name, sizeof(fp.names[0]) - 1);
        fp.names[fp.count][sizeof(fp.names[0]) - 1] = '\0';
        fp.ptrs[fp.count] = fp.names[fp.count];
        fp.ids[fp.count] = i;
        fp.heights[fp.count] = (int)fi.height;
        if (i == cur_id)
            fp.list.selected = (int16_t)fp.count;
        fp.count++;
    }
    if (fp.count <= 0)
        return 0;

    fp.list.items = fp.ptrs;
    fp.list.count = (int16_t)fp.count;
    fp.list.row_h = 14;
    fp.list.sb.step = 1;
    fp.list.sb.viewport = 7;
    fp.list.sb.content = fp.count;
    if (fp.list.selected >= 7)
        fp.list.sb.pos = fp.list.selected - 3;

    ui_get_work_area(&wa);
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.w = 304;
    d.h = 234;
    d.x = (int16_t)(wa.x + (wa.w - d.w) / 2);
    d.y = (int16_t)(wa.y + (wa.h - d.h) / 3);
    d.title = title ? title : "Choose Font";
    win = ui_win_create(&d);
    if (win < 0)
        return 0;

    for (;;) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win)
            break;
        if (ev.type == UI_EV_REDRAW) {
            settings_redraw_parent();
            fp_draw(win, &fp);
            continue;
        }
        if (ev.win != (uint16_t)win)
            continue;
        if (ui_win_content(win, &c) != 0)
            continue;
        fp_layout(&c, &list_r, &prev_r, &bcancel, &bapply);

        if (ev.type == UI_EV_KEY) {
            if (ev.key == UI_KEY_ESC)
                break;
            if (ev.key == UI_KEY_ENTER) {
                applied = 1;
                break;
            }
            if (ev.key == UI_KEY_UP && fp.list.selected > 0) {
                fp.list.selected--;
                if (fp.list.selected < fp.list.sb.pos)
                    fp.list.sb.pos = fp.list.selected;
                ui_win_invalidate(win, 0);
            } else if (ev.key == UI_KEY_DOWN && fp.list.selected + 1 < fp.count) {
                fp.list.selected++;
                if (fp.list.selected >= fp.list.sb.pos + 7)
                    fp.list.sb.pos = fp.list.selected - 6;
                ui_win_invalidate(win, 0);
            }
            continue;
        }
        if (ev.type == UI_EV_DOUBLE_CLICK && gfx_rect_contains(&list_r, ev.x, ev.y)) {
            applied = 1;
            break;
        }
        if (ui_w_list_event(&list_r, &fp.list, &ev)) {
            ui_win_invalidate(win, 0);
            continue;
        }
        if (ev.type == UI_EV_MOUSE_UP) {
            if (gfx_rect_contains(&bcancel, ev.x, ev.y))
                break;
            if (gfx_rect_contains(&bapply, ev.x, ev.y)) {
                applied = 1;
                break;
            }
        }
    }

    ui_win_destroy(win);
    if (applied && fp.list.selected >= 0 && fp.list.selected < fp.count &&
        cur_font && cap > 0) {
        strncpy(cur_font, fp.names[fp.list.selected], cap - 1);
        cur_font[cap - 1] = '\0';
        return 1;
    }
    return 0;
}
