/*
 * the crisp OS — shared visual font picker & reusable multi-page Settings API
 *
 * Keeps System Settings and every app's Settings window 100% consistent.
 */
#include <crisp_gui.h>
#include <stdio.h>
#include <string.h>

#define FONT_PICK_MAX 32
#define SET_SIDEBAR_MAX UI_SIDEBAR_MAX

/* ---- Shared Visual Font Picker ---- */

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

int ui_font_picker(const char *title, char *cur_font, int cap, int fallback_id,
                   void (*redraw_parent)(void *ctx), void *ctx)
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
        if (ui_wait_event_for(win, &ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win)
            break;
        if (ev.type == UI_EV_REDRAW) {
            if (redraw_parent)
                redraw_parent(ctx);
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
                ui_win_invalidate(win, &list_r);
                ui_win_invalidate(win, &prev_r);
            } else if (ev.key == UI_KEY_DOWN && fp.list.selected + 1 < fp.count) {
                fp.list.selected++;
                if (fp.list.selected >= fp.list.sb.pos + 7)
                    fp.list.sb.pos = fp.list.selected - 6;
                ui_win_invalidate(win, &list_r);
                ui_win_invalidate(win, &prev_r);
            }
            continue;
        }
        if (ev.type == UI_EV_DOUBLE_CLICK && gfx_rect_contains(&list_r, ev.x, ev.y)) {
            applied = 1;
            break;
        }
        {
            int16_t old_sel = fp.list.selected;
            if (ui_w_list_event(&list_r, &fp.list, &ev)) {
                if (fp.list.selected != old_sel)
                    ui_win_invalidate(win, &prev_r);
                continue;
            }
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
        strncpy(cur_font, fp.names[fp.list.selected], (size_t)cap - 1);
        cur_font[cap - 1] = '\0';
        return 1;
    }
    return 0;
}

/* ---- Shared choice picker (popup list, never click-to-cycle) ---- */

#define CHOICE_PICK_MAX     32
#define CHOICE_PICK_VISIBLE 8
#define CHOICE_ROW_H        14

typedef struct {
    ui_list_t list;
} cp_state_t;

static void cp_place(const gfx_rect_t *anchor, int count, int w, int *x, int *y, int *h)
{
    gfx_rect_t wa;
    int vis = count > CHOICE_PICK_VISIBLE ? CHOICE_PICK_VISIBLE : count;

    if (vis < 1)
        vis = 1;
    ui_get_work_area(&wa);
    /* Border (2) + list inset (6) + list frame (4) so every visible row fits. */
    *h = vis * CHOICE_ROW_H + 12;
    if (*h < 28)
        *h = 28;

    if (anchor) {
        *x = anchor->x;
        *y = anchor->y + anchor->h;
        if (*y + *h > wa.y + wa.h)
            *y = anchor->y - *h;
    } else {
        *x = wa.x + (wa.w - w) / 2;
        *y = wa.y + (wa.h - *h) / 3;
    }
    if (*x + w > wa.x + wa.w)
        *x = wa.x + wa.w - w;
    if (*y + *h > wa.y + wa.h)
        *y = wa.y + wa.h - *h;
    if (*x < wa.x)
        *x = wa.x;
    if (*y < wa.y)
        *y = wa.y;
}

static void cp_draw(int win, cp_state_t *cp)
{
    gfx_rect_t c, list_r;

    if (ui_win_begin_draw(win) != 0)
        return;
    if (ui_win_content(win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        gfx_fill_rect(&c, GFX_PAT_WHITE);
        list_r.x = 3;
        list_r.y = 3;
        list_r.w = (int16_t)(c.w - 6);
        list_r.h = (int16_t)(c.h - 6);
        ui_w_list_draw(&list_r, &cp->list);
    } while (ui_win_more_draw(win));
    ui_win_end_draw();
}

int ui_choice_picker(const char *title, const char *const *items, int count,
                     int selected, const gfx_rect_t *anchor)
{
    cp_state_t cp;
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t c, list_r;
    int win, x, y, w, h, i, chosen = -1;
    int vis;

    (void)title;
    if (!items || count <= 0)
        return -1;
    if (count > CHOICE_PICK_MAX)
        count = CHOICE_PICK_MAX;
    if (selected < 0 || selected >= count)
        selected = 0;

    memset(&cp, 0, sizeof(cp));
    cp.list.items = items;
    cp.list.count = (int16_t)count;
    cp.list.selected = (int16_t)selected;
    cp.list.row_h = CHOICE_ROW_H;
    cp.list.flags = UI_W_FOCUSED;
    vis = count > CHOICE_PICK_VISIBLE ? CHOICE_PICK_VISIBLE : count;
    cp.list.sb.step = 1;
    cp.list.sb.viewport = vis;
    cp.list.sb.content = count;
    if (cp.list.selected >= vis)
        cp.list.sb.pos = (int16_t)(cp.list.selected - vis + 1);

    w = 140;
    if (anchor && anchor->w + 8 > w)
        w = anchor->w + 8;
    for (i = 0; i < count; i++) {
        int tw;
        if (!items[i])
            continue;
        tw = gfx_measure_text(items[i]) + 28;
        if (tw > w)
            w = tw;
    }
    if (w > 220)
        w = 220;
    cp_place(anchor, count, w, &x, &y, &h);

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_POPUP;
    /* Activate so arrow keys and Enter work; keep dismiss-on-outside-click. */
    d.flags = UI_WF_CUSTOM | UI_WF_BORDER | UI_WF_SHADOW |
              UI_WF_DISMISS_OUTSIDE | UI_WF_CONFINED | UI_WF_NO_MARGIN;
    d.x = (int16_t)x;
    d.y = (int16_t)y;
    d.w = (int16_t)w;
    d.h = (int16_t)h;
    d.min_w = 64;
    d.min_h = 20;
    win = ui_win_create(&d);
    if (win < 0)
        return -1;
    /* Popup windows default to WM overflow scrollbars, which shrink the
     * content rect and can leave the list undrawn. The list owns scrolling. */
    ui_win_set_overflow(win, UI_OVERFLOW_CLIP);

    for (;;) {
        int lr;
        if (ui_wait_event_for(win, &ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win)
            break;
        if (ev.type == UI_EV_REDRAW) {
            cp_draw(win, &cp);
            continue;
        }
        if (ev.win != (uint16_t)win)
            continue;
        if (ui_win_content(win, &c) != 0)
            continue;
        list_r.x = 3;
        list_r.y = 3;
        list_r.w = (int16_t)(c.w - 6);
        list_r.h = (int16_t)(c.h - 6);

        if (ev.type == UI_EV_KEY && ev.key == UI_KEY_ESC)
            break;
        if (ev.type == UI_EV_KEY &&
            (ev.key == UI_KEY_ENTER || ev.key == '\n' || ev.key == ' ')) {
            chosen = cp.list.selected;
            break;
        }
        lr = ui_w_list_event(&list_r, &cp.list, &ev);
        if (lr) {
            if (ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_DOUBLE_CLICK ||
                (ev.type == UI_EV_KEY &&
                 (ev.key == UI_KEY_ENTER || ev.key == '\n'))) {
                chosen = cp.list.selected;
                break;
            }
            /* List paint is handled by the list API. */
        }
    }

    ui_win_destroy(win);
    if (chosen >= 0 && chosen < count)
        return chosen;
    return -1;
}

/* ---- Reusable Declarative Multi-Page Settings Window ---- */

typedef struct {
    int win;
    const ui_settings_desc_t *desc;
    ui_metrics_t m;
    ui_sidebar_t sb;
    ui_sidebar_item_t sb_items[SET_SIDEBAR_MAX];
    ui_scrollbar_t page_sb;
    int page_h;
    int focus_item;
    ui_textfield_t focus_tf;
} set_win_t;

static void set_unfocus_text(set_win_t *sw)
{
    sw->focus_item = -1;
    memset(&sw->focus_tf, 0, sizeof(sw->focus_tf));
}

static void set_focus_text(set_win_t *sw, int item_idx, const ui_setting_item_t *it)
{
    size_t len;
    if (!it || !it->str_val || it->str_cap <= 1) {
        set_unfocus_text(sw);
        return;
    }
    sw->focus_item = item_idx;
    memset(&sw->focus_tf, 0, sizeof(sw->focus_tf));
    sw->focus_tf.buf = it->str_val;
    sw->focus_tf.cap = (uint16_t)it->str_cap;
    len = strlen(it->str_val);
    if (len >= (size_t)it->str_cap)
        len = (size_t)it->str_cap - 1;
    sw->focus_tf.len = (uint16_t)len;
    sw->focus_tf.cursor = (uint16_t)len;
    sw->focus_tf.sel = (uint16_t)len;
    sw->focus_tf.flags = UI_W_FOCUSED;
    sw->focus_tf.caret_on = 1;
}

static int set_measure_page_h(const ui_metrics_t *m, const ui_setting_page_t *pg)
{
    int i, y = 2;
    if (!pg)
        return 0;
    for (i = 0; i < pg->nitems; i++) {
        const ui_setting_item_t *it = &pg->items[i];
        if (it->kind == UI_SET_HEADER) {
            if (i > 0) y += 6;
            y += m->header_font_h + 5;
        } else if (it->kind == UI_SET_CHECK) {
            y += 18;
        } else if (it->kind == UI_SET_RADIO) {
            if (it->label && it->label[0])
                y += m->font_h + 4;
            y += (int)it->nopts * 16 + 4;
        } else if (it->kind == UI_SET_FONT) {
            y += 22;
        } else if (it->kind == UI_SET_ACTION) {
            y += 22;
        } else if (it->kind == UI_SET_INFO) {
            y += m->font_h + 5;
        } else if (it->kind == UI_SET_TEXT) {
            y += 22;
        }
    }
    return y + 4;
}

static void set_layout(const gfx_rect_t *c, gfx_rect_t *sb_r, gfx_rect_t *page_r,
                       gfx_rect_t *psb_r, gfx_rect_t *done_r, int need_sb, int sb_w)
{
    gfx_rect_t rem = *c;
    gfx_rect_t foot;

    foot = gfx_rect_split_bottom(&rem, 24, 0);
    done_r->w = 64;
    done_r->h = 18;
    done_r->x = (int16_t)(foot.x + foot.w - 8 - done_r->w);
    done_r->y = (int16_t)(foot.y + 3);

    *sb_r = gfx_rect_split_left(&rem, 96, 1);
    if (need_sb && rem.w > sb_w + 32) {
        *psb_r = gfx_rect_split_right(&rem, sb_w, 0);
    } else {
        psb_r->x = psb_r->y = psb_r->w = psb_r->h = 0;
    }
    *page_r = gfx_rect_inset(&rem, 8, 6);
}

static const char *set_font_label(const ui_setting_item_t *it, char *tmp, size_t cap)
{
    gfx_font_info_t fi;
    if (it->str_val && it->str_val[0])
        return it->str_val;
    if (gfx_font_info(it->fallback, &fi) == 0 && fi.name[0]) {
        strncpy(tmp, fi.name, cap - 1);
        tmp[cap - 1] = '\0';
        return tmp;
    }
    return "Default";
}

static void set_draw_page(set_win_t *sw, const gfx_rect_t *page)
{
    const ui_setting_page_t *pg;
    int i, j, y = 2 - (int)sw->page_sb.pos;

    if (sw->sb.selected < 0 || sw->sb.selected >= sw->desc->npages)
        return;
    pg = &sw->desc->pages[sw->sb.selected];
    gfx_push_clip(page);

    for (i = 0; i < pg->nitems; i++) {
        const ui_setting_item_t *it = &pg->items[i];
        gfx_rect_t r;

        if (it->kind == UI_SET_HEADER) {
            if (i > 0)
                y += 6;
            gfx_draw_header(page->x, page->y + y, it->label ? it->label : "");
            y += sw->m.header_font_h + 5;
        } else if (it->kind == UI_SET_CHECK) {
            ui_checkbox_t cb;
            memset(&cb, 0, sizeof(cb));
            cb.label = it->label ? it->label : "";
            cb.checked = (it->int_val && *it->int_val) ? 1 : 0;
            r.x = page->x;
            r.y = (int16_t)(page->y + y);
            r.w = page->w;
            r.h = 15;
            ui_w_checkbox_draw(&r, &cb);
            y += 18;
        } else if (it->kind == UI_SET_RADIO) {
            int cur = it->int_val ? *it->int_val : 0;
            int n = it->nopts;
            if (it->label && it->label[0]) {
                gfx_draw_text(page->x, page->y + y, it->label);
                y += sw->m.font_h + 4;
            }
            for (j = 0; j < n && it->opts; j++) {
                ui_radio_t rb;
                memset(&rb, 0, sizeof(rb));
                rb.label = it->opts[j] ? it->opts[j] : "";
                rb.value = (int16_t)j;
                r.x = (int16_t)(page->x + 8);
                r.y = (int16_t)(page->y + y);
                r.w = (int16_t)(page->w - 8);
                r.h = 15;
                ui_w_radio_draw(&r, &rb, (int16_t)cur);
                y += 16;
            }
            y += 4;
        } else if (it->kind == UI_SET_FONT) {
            char tmp[32], btn_lbl[40];
            const char *fn = set_font_label(it, tmp, sizeof(tmp));
            gfx_draw_text(page->x, page->y + y + 2, it->label ? it->label : "Font:");
            snprintf(btn_lbl, sizeof(btn_lbl), "%s...", fn);
            r.x = (int16_t)(page->x + 86);
            r.y = (int16_t)(page->y + y);
            r.w = (int16_t)(page->w - 88);
            r.h = 17;
            ui_draw_button(&r, btn_lbl, 0);
            y += 22;
        } else if (it->kind == UI_SET_ACTION) {
            r.x = page->x;
            r.y = (int16_t)(page->y + y);
            r.w = 136;
            r.h = 18;
            ui_draw_button(&r, it->label ? it->label : "Action", 0);
            y += 22;
        } else if (it->kind == UI_SET_INFO) {
            char line[80];
            snprintf(line, sizeof(line), "%s %s",
                     it->label ? it->label : "",
                     it->str_val ? it->str_val : "");
            gfx_draw_text(page->x, page->y + y, line);
            y += sw->m.font_h + 5;
        } else if (it->kind == UI_SET_TEXT) {
            gfx_draw_text(page->x, page->y + y + 3, it->label ? it->label : "");
            r.x = (int16_t)(page->x + 68);
            r.y = (int16_t)(page->y + y);
            r.w = (int16_t)(page->w - 70);
            r.h = 18;
            if (sw->focus_item == i && sw->focus_tf.buf == it->str_val) {
                sw->focus_tf.flags = UI_W_FOCUSED;
                sw->focus_tf.caret_on = 1;
                ui_w_textfield_draw(&r, &sw->focus_tf);
            } else {
                ui_textfield_t tf;
                memset(&tf, 0, sizeof(tf));
                tf.buf = it->str_val;
                tf.cap = (uint16_t)(it->str_cap > 0 ? it->str_cap : 1);
                tf.len = (uint16_t)(it->str_val ? strlen(it->str_val) : 0);
                ui_w_textfield_draw(&r, &tf);
            }
            y += 22;
        }
    }
    gfx_pop_clip();
}

static void set_sync_scroll(set_win_t *sw, const gfx_rect_t *c,
                            gfx_rect_t *sb_r, gfx_rect_t *page_r,
                            gfx_rect_t *psb_r, gfx_rect_t *done_r)
{
    int need_sb;
    sw->page_h = (sw->sb.selected >= 0 && sw->sb.selected < sw->desc->npages)
                     ? set_measure_page_h(&sw->m, &sw->desc->pages[sw->sb.selected])
                     : 0;
    set_layout(c, sb_r, page_r, psb_r, done_r, 0, (int)sw->m.scrollbar_w);
    need_sb = (sw->page_h > page_r->h);
    if (need_sb)
        set_layout(c, sb_r, page_r, psb_r, done_r, 1, (int)sw->m.scrollbar_w);
    sw->page_sb.content = sw->page_h > 0 ? sw->page_h : 1;
    sw->page_sb.viewport = page_r->h > 0 ? page_r->h : 1;
    sw->page_sb.step = 18;
    if (!need_sb)
        sw->page_sb.pos = 0;
    else if (sw->page_sb.pos > sw->page_h - page_r->h)
        sw->page_sb.pos = sw->page_h - page_r->h;
    if (sw->page_sb.pos < 0)
        sw->page_sb.pos = 0;
}

static void set_draw(set_win_t *sw)
{
    gfx_rect_t c, sb_r, page_r, psb_r, done_r;

    if (ui_win_begin_draw(sw->win) != 0)
        return;
    if (ui_win_content(sw->win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        set_sync_scroll(sw, &c, &sb_r, &page_r, &psb_r, &done_r);
        gfx_fill_rect(&c, GFX_PAT_WHITE);
        ui_w_sidebar_draw(&sb_r, &sw->sb);
        set_draw_page(sw, &page_r);
        if (psb_r.w > 0)
            ui_draw_scrollbar(&psb_r, &sw->page_sb);
        gfx_hline(c.x, done_r.y - 4, c.w);
        ui_draw_button(&done_r, "Done", UI_BUTTON_DEFAULT);
    } while (ui_win_more_draw(sw->win));
    ui_win_end_draw();
}

static void set_redraw_cb(void *ctx)
{
    set_win_t *sw = (set_win_t *)ctx;
    if (sw->desc->redraw_parent)
        sw->desc->redraw_parent(sw->desc->ctx);
    set_draw(sw);
}

static int set_text_item_rect(const set_win_t *sw, const gfx_rect_t *page,
                              int target_idx, gfx_rect_t *out)
{
    const ui_setting_page_t *pg;
    int i, cur_y = 2 - (int)sw->page_sb.pos;

    if (sw->sb.selected < 0 || sw->sb.selected >= sw->desc->npages)
        return 0;
    pg = &sw->desc->pages[sw->sb.selected];
    if (target_idx < 0 || target_idx >= pg->nitems)
        return 0;

    for (i = 0; i < pg->nitems; i++) {
        const ui_setting_item_t *it = &pg->items[i];
        if (i == target_idx) {
            if (it->kind != UI_SET_TEXT)
                return 0;
            out->x = (int16_t)(page->x + 68);
            out->y = (int16_t)(page->y + cur_y);
            out->w = (int16_t)(page->w - 70);
            out->h = 18;
            return 1;
        }
        if (it->kind == UI_SET_HEADER) {
            if (i > 0) cur_y += 6;
            cur_y += sw->m.header_font_h + 5;
        } else if (it->kind == UI_SET_CHECK) {
            cur_y += 18;
        } else if (it->kind == UI_SET_RADIO) {
            if (it->label && it->label[0])
                cur_y += sw->m.font_h + 4;
            cur_y += (int)it->nopts * 16 + 4;
        } else if (it->kind == UI_SET_FONT || it->kind == UI_SET_ACTION || it->kind == UI_SET_TEXT) {
            cur_y += 22;
        } else if (it->kind == UI_SET_INFO) {
            cur_y += sw->m.font_h + 5;
        }
    }
    return 0;
}

static int set_hit_page(set_win_t *sw, const gfx_rect_t *page, int x, int y)
{
    const ui_setting_page_t *pg;
    int i, j, cur_y = 2 - (int)sw->page_sb.pos;

    if (!gfx_rect_contains(page, x, y))
        return 0;
    if (sw->sb.selected < 0 || sw->sb.selected >= sw->desc->npages)
        return 0;
    pg = &sw->desc->pages[sw->sb.selected];

    for (i = 0; i < pg->nitems; i++) {
        const ui_setting_item_t *it = &pg->items[i];
        gfx_rect_t r;

        if (it->kind == UI_SET_HEADER) {
            if (i > 0)
                cur_y += 6;
            cur_y += sw->m.header_font_h + 5;
        } else if (it->kind == UI_SET_CHECK) {
            r.x = page->x;
            r.y = (int16_t)(page->y + cur_y);
            r.w = page->w;
            r.h = 15;
            if (gfx_rect_contains(&r, x, y) && it->int_val) {
                *it->int_val = !(*it->int_val);
                if (sw->desc->on_change)
                    sw->desc->on_change(sw->desc->ctx);
                return 1;
            }
            cur_y += 18;
        } else if (it->kind == UI_SET_RADIO) {
            int n = it->nopts;
            if (it->label && it->label[0])
                cur_y += sw->m.font_h + 4;
            for (j = 0; j < n && it->opts; j++) {
                r.x = (int16_t)(page->x + 8);
                r.y = (int16_t)(page->y + cur_y);
                r.w = (int16_t)(page->w - 8);
                r.h = 15;
                if (gfx_rect_contains(&r, x, y) && it->int_val) {
                    if (*it->int_val != j) {
                        *it->int_val = j;
                        if (sw->desc->on_change)
                            sw->desc->on_change(sw->desc->ctx);
                        return 1;
                    }
                    return 0;
                }
                cur_y += 16;
            }
            cur_y += 4;
        } else if (it->kind == UI_SET_FONT) {
            r.x = (int16_t)(page->x + 86);
            r.y = (int16_t)(page->y + cur_y);
            r.w = (int16_t)(page->w - 88);
            r.h = 17;
            if (gfx_rect_contains(&r, x, y) && it->str_val && it->str_cap > 0) {
                if (ui_font_picker(it->label ? it->label : "Choose Font",
                                   it->str_val, it->str_cap, it->fallback,
                                   set_redraw_cb, sw)) {
                    if (sw->desc->on_change)
                        sw->desc->on_change(sw->desc->ctx);
                }
                return 1;
            }
            cur_y += 22;
        } else if (it->kind == UI_SET_ACTION) {
            r.x = page->x;
            r.y = (int16_t)(page->y + cur_y);
            r.w = 136;
            r.h = 18;
            if (gfx_rect_contains(&r, x, y)) {
                if (sw->desc->on_action)
                    sw->desc->on_action(it->id, sw->desc->ctx);
                return 1;
            }
            cur_y += 22;
        } else if (it->kind == UI_SET_INFO) {
            cur_y += sw->m.font_h + 5;
        } else if (it->kind == UI_SET_TEXT) {
            r.x = (int16_t)(page->x + 68);
            r.y = (int16_t)(page->y + cur_y);
            r.w = (int16_t)(page->w - 70);
            r.h = 18;
            if (gfx_rect_contains(&r, x, y) && it->str_val && it->str_cap > 1) {
                if (sw->focus_item >= 0 && sw->focus_item != i && sw->desc->on_change)
                    sw->desc->on_change(sw->desc->ctx);
                set_focus_text(sw, i, it);
                return 1;
            }
            cur_y += 22;
        }
    }
    if (sw->focus_item >= 0) {
        set_unfocus_text(sw);
        if (sw->desc->on_change)
            sw->desc->on_change(sw->desc->ctx);
        return 1;
    }
    return 0;
}

int ui_settings_run(const ui_settings_desc_t *desc)
{
    set_win_t sw;
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa, c, sb_r, page_r, psb_r, done_r;
    int i, n, max_ph = 0, want_h;

    if (!desc || !desc->pages || desc->npages <= 0)
        return -1;

    memset(&sw, 0, sizeof(sw));
    sw.desc = desc;
    sw.focus_item = -1;
    ui_get_metrics(&sw.m);

    n = desc->npages > SET_SIDEBAR_MAX ? SET_SIDEBAR_MAX : desc->npages;
    for (i = 0; i < n; i++) {
        int ph = set_measure_page_h(&sw.m, &desc->pages[i]);
        if (ph > max_ph)
            max_ph = ph;
        sw.sb_items[i].label = desc->pages[i].title ? desc->pages[i].title : "Page";
    }
    sw.sb.items = sw.sb_items;
    sw.sb.count = (int16_t)n;
    sw.sb.selected = 0;

    ui_get_work_area(&wa);
    want_h = max_ph + 12 + 24 + (int)sw.m.title_h + (int)sw.m.border * 2 + 4;
    if (want_h < 220)
        want_h = 220;
    if (want_h > wa.h - 12)
        want_h = wa.h - 12;

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_CLOSE_BTN |
              UI_WF_MOVABLE | UI_WF_BORDER | UI_WF_SHADOW |
              UI_WF_MODAL | UI_WF_CONFINED | UI_WF_NO_MARGIN;
    if (desc->parent_win > 0)
        d.parent = (uint16_t)desc->parent_win;
    d.w = 384;
    d.h = (int16_t)want_h;
    d.x = (int16_t)(wa.x + (wa.w - d.w) / 2);
    d.y = (int16_t)(wa.y + (wa.h - d.h) / 2);
    d.title = desc->title ? desc->title : "Settings";
    sw.win = ui_win_create(&d);
    if (sw.win < 0)
        return -1;
    ui_win_set_overflow(sw.win, UI_OVERFLOW_CLIP);

    for (;;) {
        if (ui_wait_event_for(sw.win, &ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)sw.win) {
            if (sw.focus_item >= 0 && desc->on_change)
                desc->on_change(desc->ctx);
            break;
        }
        if (ev.type == UI_EV_REDRAW) {
            if (desc->redraw_parent)
                desc->redraw_parent(desc->ctx);
            set_draw(&sw);
            continue;
        }
        if (ev.win != (uint16_t)sw.win)
            continue;
        if (ui_win_content(sw.win, &c) != 0)
            continue;
        set_sync_scroll(&sw, &c, &sb_r, &page_r, &psb_r, &done_r);

        if (ev.type == UI_EV_KEY) {
            if (sw.focus_item >= 0 && sw.sb.selected >= 0 &&
                sw.sb.selected < sw.desc->npages &&
                sw.focus_item < sw.desc->pages[sw.sb.selected].nitems &&
                sw.desc->pages[sw.sb.selected].items[sw.focus_item].kind == UI_SET_TEXT) {
                if (ev.key == UI_KEY_ESC) {
                    set_unfocus_text(&sw);
                    ui_win_invalidate(sw.win, &page_r);
                    continue;
                }
                if (ev.key == UI_KEY_ENTER) {
                    set_unfocus_text(&sw);
                    if (desc->on_change)
                        desc->on_change(desc->ctx);
                    ui_win_invalidate(sw.win, &page_r);
                    continue;
                }
                if (ev.key == UI_KEY_TAB) {
                    const ui_setting_page_t *pg = &sw.desc->pages[sw.sb.selected];
                    int next = -1, k;
                    if (desc->on_change)
                        desc->on_change(desc->ctx);
                    for (k = 1; k <= pg->nitems; k++) {
                        int idx = (sw.focus_item + k) % pg->nitems;
                        if (pg->items[idx].kind == UI_SET_TEXT) {
                            next = idx;
                            break;
                        }
                    }
                    if (next >= 0)
                        set_focus_text(&sw, next, &pg->items[next]);
                    else
                        set_unfocus_text(&sw);
                    ui_win_invalidate(sw.win, &page_r);
                    continue;
                }
                {
                    gfx_rect_t tf_r;
                    if (set_text_item_rect(&sw, &page_r, sw.focus_item, &tf_r)) {
                        if (ui_win_begin_scroll(sw.win) == 0) {
                            ui_w_textfield_event(&tf_r, &sw.focus_tf, &ev);
                            ui_win_end_draw();
                        } else {
                            ui_w_textfield_event(&tf_r, &sw.focus_tf, &ev);
                            ui_win_invalidate(sw.win, &tf_r);
                        }
                    }
                }
                continue;
            }
            if (ev.key == UI_KEY_ESC || ev.key == UI_KEY_ENTER)
                break;
            if (ev.key == UI_KEY_UP && sw.sb.selected > 0) {
                sw.sb.selected--;
                sw.page_sb.pos = 0;
                set_unfocus_text(&sw);
                ui_win_invalidate(sw.win, 0);
            } else if (ev.key == UI_KEY_DOWN && sw.sb.selected + 1 < sw.sb.count) {
                sw.sb.selected++;
                sw.page_sb.pos = 0;
                set_unfocus_text(&sw);
                ui_win_invalidate(sw.win, 0);
            }
            continue;
        }
        if (psb_r.w > 0 && ui_scrollbar_event(&psb_r, &sw.page_sb, &ev)) {
            if (ui_win_begin_scroll(sw.win) == 0) {
                gfx_fill_rect(&page_r, GFX_PAT_WHITE);
                set_draw_page(&sw, &page_r);
                ui_draw_scrollbar(&psb_r, &sw.page_sb);
                ui_win_end_draw();
            } else {
                ui_win_invalidate(sw.win, &page_r);
                ui_win_invalidate(sw.win, &psb_r);
            }
            continue;
        }
        if (ui_w_sidebar_event(&sb_r, &sw.sb, &ev)) {
            if (sw.focus_item >= 0 && desc->on_change)
                desc->on_change(desc->ctx);
            sw.page_sb.pos = 0;
            set_unfocus_text(&sw);
            ui_win_invalidate(sw.win, 0);
            continue;
        }
        if (ev.type == UI_EV_MOUSE_UP) {
            if (gfx_rect_contains(&done_r, ev.x, ev.y)) {
                if (sw.focus_item >= 0 && desc->on_change)
                    desc->on_change(desc->ctx);
                break;
            }
            if (set_hit_page(&sw, &page_r, ev.x, ev.y)) {
                /* If on_change altered the page item list, unfocus invalid index */
                if (sw.focus_item >= 0 &&
                    (sw.focus_item >= sw.desc->pages[sw.sb.selected].nitems ||
                     sw.desc->pages[sw.sb.selected].items[sw.focus_item].kind != UI_SET_TEXT)) {
                    set_unfocus_text(&sw);
                }
                set_sync_scroll(&sw, &c, &sb_r, &page_r, &psb_r, &done_r);
                if (ui_win_begin_scroll(sw.win) == 0) {
                    gfx_fill_rect(&page_r, GFX_PAT_WHITE);
                    set_draw_page(&sw, &page_r);
                    if (psb_r.w > 0)
                        ui_draw_scrollbar(&psb_r, &sw.page_sb);
                    ui_win_end_draw();
                } else {
                    ui_win_invalidate(sw.win, &page_r);
                }
            }
        }
    }

    ui_win_destroy(sw.win);
    return 0;
}
