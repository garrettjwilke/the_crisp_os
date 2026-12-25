/*
 * the crisp kernel — resident shared widget toolkit (Phase 5A: ui_w_*)
 *
 * Retained-lite app-owned structs with zero hidden kernel heap allocations.
 * Uses semantic Geneva 9 / Geneva 9 Bold typography and 1-bit classic Mac chrome.
 */
#include "gui.h"
#include "ui_theme.h"
#include "kstring.h"

static int pt_in(const gfx_rect_t *r, int x, int y)
{
    return r && x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h;
}

static int body_font_h(void)
{
    gfx_font_info_t fi;
    if (gfx_font_info(UI_FONT_BODY, &fi) == 0 && fi.height > 0)
        return (int)fi.height;
    return UI_FONT_H;
}

static int measure_body(const char *s, int len, uint32_t style)
{
    gfx_text_req_t req;
    if (!s || len == 0)
        return 0;
    req.x = 0;
    req.y = 0;
    req.font_id = UI_FONT_BODY;
    req.len = (int16_t)len;
    req.style = style;
    req.text = s;
    return gfx_measure_text_ex(&req);
}

static void draw_body(int x, int y, const char *s, int len, uint32_t style)
{
    gfx_text_req_t req;
    if (!s || len == 0)
        return;
    req.x = (int16_t)x;
    req.y = (int16_t)y;
    req.font_id = UI_FONT_BODY;
    req.len = (int16_t)len;
    req.style = style;
    req.text = s;
    gfx_draw_text_ex(&req);
}

/* Dotted 1px focus ring drawn 2px outside the widget rect */
void ui_w_focus_ring(const gfx_rect_t *r)
{
    int x, y, w, h;
    if (!r || r->w <= 0 || r->h <= 0)
        return;
    x = r->x - 2;
    y = r->y - 2;
    w = r->w + 4;
    h = r->h + 4;
    gfx_fill_rect(x, y, w, 1, GFX_PAT_GRAY);
    gfx_fill_rect(x, y + h - 1, w, 1, GFX_PAT_GRAY);
    gfx_fill_rect(x, y, 1, h, GFX_PAT_GRAY);
    gfx_fill_rect(x + w - 1, y, 1, h, GFX_PAT_GRAY);
}

/* ---- Checkbox ---- */

void ui_w_checkbox_draw(const gfx_rect_t *r, const ui_checkbox_t *cb)
{
    int bx, by, bs = 11;
    int fh = body_font_h();
    int ty;
    uint32_t st = GFX_TEXT_NORMAL;

    if (!r || !cb || r->w < bs || r->h < bs)
        return;
    bx = r->x;
    by = r->y + (r->h - bs) / 2;

    gfx_fill_rect(bx, by, bs, bs, GFX_PAT_WHITE);
    gfx_frame_rect(bx, by, bs, bs);
    if (cb->pressed)
        gfx_frame_rect(bx + 1, by + 1, bs - 2, bs - 2);

    if (cb->checked) {
        int i;
        for (i = 2; i <= bs - 3; i++) {
            gfx_fill_rect(bx + i, by + i, 1, 1, GFX_PAT_BLACK);
            gfx_fill_rect(bx + (bs - 1 - i), by + i, 1, 1, GFX_PAT_BLACK);
        }
    }

    if (cb->flags & UI_W_DISABLED) {
        gfx_dim_rect(bx, by, bs, bs);
        st = GFX_TEXT_DIM;
    }

    if (cb->label) {
        ty = r->y + (r->h - fh) / 2;
        draw_body(bx + bs + 6, ty, cb->label, -1, st);
    }

    if ((cb->flags & UI_W_FOCUSED) && !(cb->flags & UI_W_DISABLED))
        ui_w_focus_ring(r);
}

int ui_w_checkbox_event(const gfx_rect_t *r, ui_checkbox_t *cb, const ui_event_t *ev)
{
    if (!r || !cb || !ev || (cb->flags & UI_W_DISABLED))
        return 0;

    if (ev->type == UI_EV_MOUSE_DOWN && pt_in(r, ev->x, ev->y)) {
        cb->pressed = 1;
        return 1;
    }
    if (ev->type == UI_EV_MOUSE_UP && cb->pressed) {
        cb->pressed = 0;
        if (pt_in(r, ev->x, ev->y))
            cb->checked = cb->checked ? 0 : 1;
        return 1;
    }
    if (ev->type == UI_EV_KEY && (cb->flags & UI_W_FOCUSED)) {
        if (ev->key == ' ' || ev->key == UI_KEY_ENTER || ev->key == '\n') {
            cb->checked = cb->checked ? 0 : 1;
            return 1;
        }
    }
    return 0;
}

/* ---- Radio Button ---- */

void ui_w_radio_draw(const gfx_rect_t *r, const ui_radio_t *rb, int16_t group_val)
{
    int bx, by, bs = 11;
    int fh = body_font_h();
    int ty;
    uint32_t st = GFX_TEXT_NORMAL;

    if (!r || !rb || r->w < bs || r->h < bs)
        return;
    bx = r->x;
    by = r->y + (r->h - bs) / 2;

    /* Classic 1-bit octagonal circle (11x11) */
    gfx_fill_rect(bx + 2, by + 1, bs - 4, bs - 2, GFX_PAT_WHITE);
    gfx_fill_rect(bx + 1, by + 2, bs - 2, bs - 4, GFX_PAT_WHITE);
    gfx_hline(bx + 3, by, bs - 6);
    gfx_hline(bx + 3, by + bs - 1, bs - 6);
    gfx_vline(bx, by + 3, bs - 6);
    gfx_vline(bx + bs - 1, by + 3, bs - 6);
    gfx_fill_rect(bx + 2, by + 1, 1, 1, GFX_PAT_BLACK);
    gfx_fill_rect(bx + 1, by + 2, 1, 1, GFX_PAT_BLACK);
    gfx_fill_rect(bx + bs - 3, by + 1, 1, 1, GFX_PAT_BLACK);
    gfx_fill_rect(bx + bs - 2, by + 2, 1, 1, GFX_PAT_BLACK);
    gfx_fill_rect(bx + 2, by + bs - 2, 1, 1, GFX_PAT_BLACK);
    gfx_fill_rect(bx + 1, by + bs - 3, 1, 1, GFX_PAT_BLACK);
    gfx_fill_rect(bx + bs - 3, by + bs - 2, 1, 1, GFX_PAT_BLACK);
    gfx_fill_rect(bx + bs - 2, by + bs - 3, 1, 1, GFX_PAT_BLACK);

    if (rb->pressed) {
        gfx_frame_rect(bx + 2, by + 2, bs - 4, bs - 4);
    } else if (group_val == rb->value) {
        gfx_fill_rect(bx + 4, by + 3, 3, 5, GFX_PAT_BLACK);
        gfx_fill_rect(bx + 3, by + 4, 5, 3, GFX_PAT_BLACK);
    }

    if (rb->flags & UI_W_DISABLED) {
        gfx_dim_rect(bx, by, bs, bs);
        st = GFX_TEXT_DIM;
    }

    if (rb->label) {
        ty = r->y + (r->h - fh) / 2;
        draw_body(bx + bs + 6, ty, rb->label, -1, st);
    }

    if ((rb->flags & UI_W_FOCUSED) && !(rb->flags & UI_W_DISABLED))
        ui_w_focus_ring(r);
}

int ui_w_radio_event(const gfx_rect_t *r, ui_radio_t *rb, int16_t *group_val, const ui_event_t *ev)
{
    if (!r || !rb || !group_val || !ev || (rb->flags & UI_W_DISABLED))
        return 0;

    if (ev->type == UI_EV_MOUSE_DOWN && pt_in(r, ev->x, ev->y)) {
        rb->pressed = 1;
        return 1;
    }
    if (ev->type == UI_EV_MOUSE_UP && rb->pressed) {
        rb->pressed = 0;
        if (pt_in(r, ev->x, ev->y))
            *group_val = rb->value;
        return 1;
    }
    if (ev->type == UI_EV_KEY && (rb->flags & UI_W_FOCUSED)) {
        if (ev->key == ' ' || ev->key == UI_KEY_ENTER || ev->key == '\n') {
            *group_val = rb->value;
            return 1;
        }
    }
    return 0;
}

/* ---- Single-Line Text Field ---- */

static void tf_ensure_visible(const gfx_rect_t *r, ui_textfield_t *tf)
{
    int inner_w = r->w - 8;
    int cx;

    if (inner_w < 8 || !tf->buf)
        return;
    if (tf->cursor > tf->len)
        tf->cursor = tf->len;
    cx = measure_body(tf->buf, (int)tf->cursor, GFX_TEXT_NORMAL);
    if (cx < (int)tf->scroll_x)
        tf->scroll_x = (uint16_t)cx;
    else if (cx > (int)tf->scroll_x + inner_w - 2)
        tf->scroll_x = (uint16_t)(cx - inner_w + 2);
}

void ui_w_textfield_draw(const gfx_rect_t *r, const ui_textfield_t *tf)
{
    gfx_rect_t inner;
    int fh = body_font_h();
    int ty;
    int disabled;

    if (!r || !tf || r->w < 12 || r->h < 14)
        return;
    disabled = (tf->flags & UI_W_DISABLED) != 0;

    gfx_fill_rect(r->x, r->y, r->w, r->h, GFX_PAT_WHITE);
    gfx_frame_rect(r->x, r->y, r->w, r->h);

    inner.x = (int16_t)(r->x + 4);
    inner.y = (int16_t)(r->y + 2);
    inner.w = (int16_t)(r->w - 8);
    inner.h = (int16_t)(r->h - 4);
    ty = r->y + (r->h - fh) / 2;

    if (inner.w > 0 && inner.h > 0 && gfx_push_clip(&inner) == 0) {
        if (tf->buf && tf->len > 0) {
            draw_body(inner.x - (int)tf->scroll_x, ty, tf->buf, (int)tf->len,
                      disabled ? GFX_TEXT_DIM : GFX_TEXT_NORMAL);
        } else if (tf->placeholder && !(tf->flags & UI_W_FOCUSED)) {
            draw_body(inner.x, ty, tf->placeholder, -1, GFX_TEXT_DIM);
        }

        if ((tf->flags & UI_W_FOCUSED) && !disabled && tf->caret_on) {
            int cx = inner.x - (int)tf->scroll_x +
                     (tf->buf ? measure_body(tf->buf, (int)tf->cursor, GFX_TEXT_NORMAL) : 0);
            if (cx >= inner.x && cx < inner.x + inner.w)
                gfx_vline(cx, inner.y, inner.h);
        }
        gfx_pop_clip();
    }

    if ((tf->flags & UI_W_FOCUSED) && !disabled)
        ui_w_focus_ring(r);
}

int ui_w_textfield_event(const gfx_rect_t *r, ui_textfield_t *tf, const ui_event_t *ev)
{
    uint16_t i;

    if (!r || !tf || !tf->buf || tf->cap < 2 || !ev || (tf->flags & UI_W_DISABLED))
        return 0;

    if (ev->type == UI_EV_MOUSE_DOWN && pt_in(r, ev->x, ev->y)) {
        int rel_x = (int)ev->x - (r->x + 4) + (int)tf->scroll_x;
        int acc = 0;
        uint16_t pos = tf->len;
        for (i = 0; i < tf->len; i++) {
            int cw = measure_body(tf->buf + i, 1, GFX_TEXT_NORMAL);
            if (rel_x < acc + (cw >> 1)) {
                pos = i;
                break;
            }
            acc += cw;
        }
        tf->cursor = pos;
        tf->caret_on = 1;
        tf_ensure_visible(r, tf);
        return 1;
    }

    if (ev->type != UI_EV_KEY || !(tf->flags & UI_W_FOCUSED))
        return 0;

    if (ev->key == UI_KEY_ENTER || ev->key == '\n')
        return 2;

    if (ev->key == UI_KEY_LEFT) {
        if (tf->cursor > 0) {
            tf->cursor--;
            tf->caret_on = 1;
            tf_ensure_visible(r, tf);
            return 1;
        }
        return 0;
    }
    if (ev->key == UI_KEY_RIGHT) {
        if (tf->cursor < tf->len) {
            tf->cursor++;
            tf->caret_on = 1;
            tf_ensure_visible(r, tf);
            return 1;
        }
        return 0;
    }
    if (ev->key == UI_KEY_HOME || ev->key == 1 /* Ctrl-A */) {
        if (tf->cursor != 0) {
            tf->cursor = 0;
            tf->caret_on = 1;
            tf_ensure_visible(r, tf);
            return 1;
        }
        return 0;
    }
    if (ev->key == UI_KEY_END || ev->key == 5 /* Ctrl-E */) {
        if (tf->cursor != tf->len) {
            tf->cursor = tf->len;
            tf->caret_on = 1;
            tf_ensure_visible(r, tf);
            return 1;
        }
        return 0;
    }
    if (ev->key == 21 /* Ctrl-U */) {
        if (tf->len > 0) {
            tf->len = 0;
            tf->cursor = 0;
            tf->scroll_x = 0;
            tf->buf[0] = '\0';
            tf->caret_on = 1;
            return 1;
        }
        return 0;
    }
    if (ev->key == UI_KEY_BACK || ev->key == 127) {
        if (tf->cursor > 0) {
            for (i = tf->cursor - 1; i < tf->len; i++)
                tf->buf[i] = tf->buf[i + 1];
            tf->cursor--;
            tf->len--;
            tf->caret_on = 1;
            tf_ensure_visible(r, tf);
            return 1;
        }
        return 0;
    }
    if (ev->key == UI_KEY_DEL) {
        if (tf->cursor < tf->len) {
            for (i = tf->cursor; i < tf->len; i++)
                tf->buf[i] = tf->buf[i + 1];
            tf->len--;
            tf->caret_on = 1;
            tf_ensure_visible(r, tf);
            return 1;
        }
        return 0;
    }

    if (ev->key >= 0x20 && ev->key <= 0x7E && !(ev->mods & (UI_MOD_CTRL | UI_MOD_CMD))) {
        if (tf->len + 1 < tf->cap) {
            for (i = tf->len + 1; i > tf->cursor; i--)
                tf->buf[i] = tf->buf[i - 1];
            tf->buf[tf->cursor] = (char)ev->key;
            tf->cursor++;
            tf->len++;
            tf->caret_on = 1;
            tf_ensure_visible(r, tf);
            return 1;
        }
    }
    return 0;
}

/* ---- Scrollable List ---- */

static void list_geom(const gfx_rect_t *r, ui_list_t *list,
                      gfx_rect_t *box_r, gfx_rect_t *sb_r, int *row_h_out)
{
    int rh = list->row_h > 0 ? (int)list->row_h : 14;
    sb_r->x = (int16_t)(r->x + r->w - UI_SCROLLBAR_W);
    sb_r->y = r->y;
    sb_r->w = UI_SCROLLBAR_W;
    sb_r->h = r->h;

    box_r->x = r->x;
    box_r->y = r->y;
    box_r->w = (int16_t)(r->w - UI_SCROLLBAR_W + 1);
    box_r->h = r->h;
    if (box_r->w < 4) box_r->w = 4;

    list->sb.content = list->count;
    list->sb.viewport = (r->h - 4) / rh;
    if (list->sb.viewport < 1) list->sb.viewport = 1;
    if (list->sb.step <= 0) list->sb.step = 1;
    if (list->sb.pos > list->sb.content - list->sb.viewport) {
        list->sb.pos = list->sb.content - list->sb.viewport;
        if (list->sb.pos < 0) list->sb.pos = 0;
    }
    if (row_h_out) *row_h_out = rh;
}

static void list_scroll_to_sel(ui_list_t *list)
{
    if (list->selected < 0)
        return;
    if (list->selected < (int16_t)list->sb.pos)
        list->sb.pos = list->selected;
    else if (list->selected >= (int16_t)(list->sb.pos + list->sb.viewport))
        list->sb.pos = list->selected - list->sb.viewport + 1;
    if (list->sb.pos < 0)
        list->sb.pos = 0;
}

void ui_w_list_draw(const gfx_rect_t *r, ui_list_t *list)
{
    gfx_rect_t box_r, sb_r, inner;
    int rh, i, y;
    int fh = body_font_h();

    if (!r || !list || r->w < UI_SCROLLBAR_W + 8 || r->h < 18)
        return;
    list_geom(r, list, &box_r, &sb_r, &rh);

    gfx_box(box_r.x, box_r.y, box_r.w, box_r.h, GFX_BOX_FRAME, GFX_PAT_WHITE);
    inner.x = (int16_t)(box_r.x + 2);
    inner.y = (int16_t)(box_r.y + 2);
    inner.w = (int16_t)(box_r.w - 4);
    inner.h = (int16_t)(box_r.h - 4);

    if (inner.w > 0 && inner.h > 0 && gfx_push_clip(&inner) == 0) {
        y = inner.y;
        for (i = (int)list->sb.pos;
             i < (int)list->count && y < inner.y + inner.h;
             i++, y += rh) {
            int sel = (i == (int)list->selected);
            uint32_t st = sel ? GFX_TEXT_INVERT :
                          ((list->flags & UI_W_DISABLED) ? GFX_TEXT_DIM : GFX_TEXT_NORMAL);
            if (sel)
                gfx_fill_rect(inner.x, y, inner.w, rh, GFX_PAT_BLACK);
            if (list->items && list->items[i])
                draw_body(inner.x + 4, y + (rh - fh) / 2, list->items[i], -1, st);
        }
        gfx_pop_clip();
    }

    ui_draw_scrollbar(&sb_r, &list->sb);
    if ((list->flags & UI_W_FOCUSED) && !(list->flags & UI_W_DISABLED))
        ui_w_focus_ring(r);
}

int ui_w_list_event(const gfx_rect_t *r, ui_list_t *list, const ui_event_t *ev)
{
    gfx_rect_t box_r, sb_r;
    int rh;

    if (!r || !list || !ev || (list->flags & UI_W_DISABLED))
        return 0;
    list_geom(r, list, &box_r, &sb_r, &rh);

    if (ui_scrollbar_event(&sb_r, &list->sb, ev))
        return 1;

    if ((ev->type == UI_EV_MOUSE_DOWN || ev->type == UI_EV_DOUBLE_CLICK) &&
        pt_in(&box_r, ev->x, ev->y)) {
        int row = ((int)ev->y - (box_r.y + 2)) / rh;
        int idx = (int)list->sb.pos + row;
        if (idx >= 0 && idx < (int)list->count) {
            list->selected = (int16_t)idx;
            return (ev->type == UI_EV_DOUBLE_CLICK) ? 2 : 1;
        }
        return 0;
    }

    if (ev->type == UI_EV_KEY && (list->flags & UI_W_FOCUSED) && list->count > 0) {
        int16_t prev = list->selected;
        if (ev->key == UI_KEY_UP) {
            if (list->selected > 0) list->selected--;
            else list->selected = 0;
        } else if (ev->key == UI_KEY_DOWN) {
            if (list->selected + 1 < list->count) list->selected++;
        } else if (ev->key == UI_KEY_PGUP) {
            list->selected = (int16_t)(list->selected - list->sb.viewport);
            if (list->selected < 0) list->selected = 0;
        } else if (ev->key == UI_KEY_PGDN) {
            list->selected = (int16_t)(list->selected + list->sb.viewport);
            if (list->selected >= list->count) list->selected = (int16_t)(list->count - 1);
        } else if (ev->key == UI_KEY_HOME) {
            list->selected = 0;
        } else if (ev->key == UI_KEY_END) {
            list->selected = (int16_t)(list->count - 1);
        } else if (ev->key == UI_KEY_ENTER || ev->key == '\n') {
            return 2;
        } else {
            return 0;
        }
        if (list->selected != prev) {
            list_scroll_to_sel(list);
            return 1;
        }
    }
    return 0;
}

/* ---- Progress Bar ---- */

void ui_w_progress_draw(const gfx_rect_t *r, const ui_progress_t *pb)
{
    int inner_w;
    int fill_w = 0;
    int32_t val;

    if (!r || !pb || r->w < 8 || r->h < 6)
        return;

    gfx_fill_rect(r->x, r->y, r->w, r->h, GFX_PAT_WHITE);
    gfx_frame_rect(r->x, r->y, r->w, r->h);

    inner_w = r->w - 4;
    if (inner_w > 0 && pb->max > 0) {
        val = pb->value;
        if (val < 0) val = 0;
        if (val > pb->max) val = pb->max;
        fill_w = (int)((val * (int32_t)inner_w) / pb->max);
        if (fill_w > 0)
            gfx_fill_rect(r->x + 2, r->y + 2, fill_w, r->h - 4, GFX_PAT_DKGRAY);
    }

    if (pb->label && r->h >= body_font_h() + 2) {
        int tw = measure_body(pb->label, -1, GFX_TEXT_BOLD);
        int tx = r->x + (r->w - tw) / 2;
        int ty = r->y + (r->h - body_font_h()) / 2;
        gfx_fill_rect(tx - 3, r->y + 1, tw + 6, r->h - 2, GFX_PAT_WHITE);
        draw_body(tx, ty, pb->label, -1, GFX_TEXT_BOLD);
    }
}

/* ---- Dropdown / Combo Box ---- */

static void dd_popup_rect(const gfx_rect_t *r, const ui_dropdown_t *dd, gfx_rect_t *out)
{
    int n = dd->count > 8 ? 8 : (int)dd->count;
    if (n < 1) n = 1;
    out->x = r->x;
    out->y = (int16_t)(r->y + r->h - 1);
    out->w = r->w;
    out->h = (int16_t)(n * 14 + 4);
}

void ui_w_dropdown_draw(const gfx_rect_t *r, const ui_dropdown_t *dd)
{
    int fh = body_font_h();
    int ax, ay;
    gfx_rect_t text_clip;
    uint32_t st;

    if (!r || !dd || r->w < 24 || r->h < 14)
        return;

    st = (dd->flags & UI_W_DISABLED) ? GFX_TEXT_DIM : GFX_TEXT_NORMAL;
    gfx_fill_rect(r->x, r->y, r->w, r->h, GFX_PAT_WHITE);
    gfx_frame_rect(r->x, r->y, r->w, r->h);

    /* Right-aligned down arrow */
    ax = r->x + r->w - 11;
    ay = r->y + (r->h - 4) / 2;
    gfx_hline(ax,     ay,     7);
    gfx_hline(ax + 1, ay + 1, 5);
    gfx_hline(ax + 2, ay + 2, 3);
    gfx_hline(ax + 3, ay + 3, 1);

    text_clip.x = (int16_t)(r->x + 5);
    text_clip.y = (int16_t)(r->y + 1);
    text_clip.w = (int16_t)(r->w - 18);
    text_clip.h = (int16_t)(r->h - 2);
    if (text_clip.w > 0 && dd->items && dd->selected >= 0 && dd->selected < dd->count &&
        gfx_push_clip(&text_clip) == 0) {
        draw_body(text_clip.x, r->y + (r->h - fh) / 2, dd->items[dd->selected], -1, st);
        gfx_pop_clip();
    }

    if (dd->pressed || dd->open)
        gfx_invert_rect(r->x + 1, r->y + 1, r->w - 2, r->h - 2);

    if ((dd->flags & UI_W_FOCUSED) && !(dd->flags & UI_W_DISABLED) && !dd->open)
        ui_w_focus_ring(r);
}

void ui_w_dropdown_draw_popup(const gfx_rect_t *r, const ui_dropdown_t *dd)
{
    gfx_rect_t pop;
    int fh = body_font_h();
    int i, n;

    if (!r || !dd || !dd->open || dd->count <= 0)
        return;
    dd_popup_rect(r, dd, &pop);

    /* 1px classic Mac drop shadow */
    gfx_fill_rect(pop.x + 2, pop.y + pop.h, pop.w, 2, GFX_PAT_BLACK);
    gfx_fill_rect(pop.x + pop.w, pop.y + 2, 2, pop.h, GFX_PAT_BLACK);

    gfx_fill_rect(pop.x, pop.y, pop.w, pop.h, GFX_PAT_WHITE);
    gfx_frame_rect(pop.x, pop.y, pop.w, pop.h);

    n = dd->count > 8 ? 8 : (int)dd->count;
    for (i = 0; i < n; i++) {
        int ry = pop.y + 2 + i * 14;
        int sel = (i == (int)dd->selected);
        if (sel)
            gfx_fill_rect(pop.x + 2, ry, pop.w - 4, 14, GFX_PAT_BLACK);
        if (dd->items && dd->items[i])
            draw_body(pop.x + 6, ry + (14 - fh) / 2, dd->items[i], -1,
                      sel ? GFX_TEXT_INVERT : GFX_TEXT_NORMAL);
    }
}

int ui_w_dropdown_event(const gfx_rect_t *r, ui_dropdown_t *dd, const ui_event_t *ev)
{
    gfx_rect_t pop;

    if (!r || !dd || !ev || (dd->flags & UI_W_DISABLED))
        return 0;

    if (dd->open) {
        dd_popup_rect(r, dd, &pop);
        if (ev->type == UI_EV_MOUSE_DOWN) {
            if (pt_in(&pop, ev->x, ev->y)) {
                int idx = ((int)ev->y - (pop.y + 2)) / 14;
                if (idx >= 0 && idx < (int)dd->count && idx < 8)
                    dd->selected = (int16_t)idx;
                dd->open = 0;
                return 1;
            }
            dd->open = 0;
            return 1;
        }
        if (ev->type == UI_EV_KEY) {
            if (ev->key == UI_KEY_ESC) {
                dd->open = 0;
                return 1;
            }
            if (ev->key == UI_KEY_UP && dd->selected > 0) {
                dd->selected--;
                return 1;
            }
            if (ev->key == UI_KEY_DOWN && dd->selected + 1 < dd->count) {
                dd->selected++;
                return 1;
            }
            if (ev->key == UI_KEY_ENTER || ev->key == '\n' || ev->key == ' ') {
                dd->open = 0;
                return 1;
            }
        }
        return 0;
    }

    if (ev->type == UI_EV_MOUSE_DOWN && pt_in(r, ev->x, ev->y)) {
        dd->open = 1;
        return 1;
    }
    if (ev->type == UI_EV_KEY && (dd->flags & UI_W_FOCUSED)) {
        if (ev->key == ' ' || ev->key == UI_KEY_ENTER || ev->key == '\n' ||
            ev->key == UI_KEY_DOWN) {
            dd->open = 1;
            return 1;
        }
    }
    return 0;
}
