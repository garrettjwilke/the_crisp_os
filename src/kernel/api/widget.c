/*
 * the crisp kernel — resident shared widget toolkit (Phase 5A: ui_w_*)
 *
 * Retained-lite app-owned structs with zero hidden kernel heap allocations.
 * Uses semantic Geneva 9 / Geneva 9 Bold typography and 1-bit classic Mac chrome.
 */
#include "gui.h"
#include "crisp.h"
#include "ui_theme.h"
#include "kstring.h"
#include "widget_scroll.h"

static void widget_fast_redraw_checkbox(uint16_t win, const gfx_rect_t *r,
                                        const ui_checkbox_t *cb);
static void widget_fast_redraw_radio(uint16_t win, const gfx_rect_t *r,
                                     const ui_radio_t *rb, int16_t group_val);
static void widget_fast_redraw_button(uint16_t win, const gfx_rect_t *r,
                                      const ui_button_t *bt);

/* OS-wide multi-click tracker for text fields and text views */
static const void *g_txt_click_obj;
static uint32_t    g_txt_click_tick;
static int16_t     g_txt_click_x;
static int16_t     g_txt_click_y;
static uint8_t     g_txt_click_count;

static int txt_next_click_count(const void *obj, int16_t x, int16_t y)
{
    uint32_t now = via_get_ticks();
    int dx = (int)x - (int)g_txt_click_x;
    int dy = (int)y - (int)g_txt_click_y;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    if (g_txt_click_obj == obj &&
        (now - g_txt_click_tick) <= 30U &&
        dx <= 6 && dy <= 6) {
        g_txt_click_count = (g_txt_click_count >= 3) ? 1 : (uint8_t)(g_txt_click_count + 1);
    } else {
        g_txt_click_count = 1;
    }
    g_txt_click_obj = obj;
    g_txt_click_tick = now;
    g_txt_click_x = x;
    g_txt_click_y = y;
    return (int)g_txt_click_count;
}

static int txt_char_class(char c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_')
        return 1; /* word */
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
        return 0; /* whitespace */
    return 2;     /* punctuation / symbol */
}

static void txt_select_word(const char *buf, uint16_t len, uint16_t pos,
                            uint16_t *sel_out, uint16_t *cur_out)
{
    uint16_t a, b;
    int cls;

    if (!buf || len == 0) {
        *sel_out = 0;
        *cur_out = 0;
        return;
    }
    if (pos >= len)
        pos = (uint16_t)(len - 1);
    cls = txt_char_class(buf[pos]);
    a = pos;
    while (a > 0 && txt_char_class(buf[a - 1]) == cls)
        a--;
    b = (uint16_t)(pos + 1);
    while (b < len && txt_char_class(buf[b]) == cls)
        b++;
    *sel_out = a;
    *cur_out = b;
}
#include "font.h"

static int pt_in(const gfx_rect_t *r, int x, int y)
{
    return r && x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h;
}

/* ---- Shared deferred-scroll filter for retained-lite widgets ----------- */

#define WS_RAPID_TICKS  11U   /* ~180 ms at 60 Hz */
#define WS_SETTLE_MS    180U
#define WS_REPEAT_MS    50U
#define WS_HOLD_MS      260U

static void ws_clamp(ui_scrollbar_t *sb)
{
    int32_t max_pos = sb->content - sb->viewport;
    if (max_pos < 0) max_pos = 0;
    if (sb->pos < 0) sb->pos = 0;
    if (sb->pos > max_pos) sb->pos = max_pos;
}

static void ws_attach(ui_w_scroll_t *sc, ui_scrollbar_t *sb)
{
    static uint16_t next_id = 0x7A00u;
    if (sc->timer_id)
        return;
    sc->timer_id = next_id++;
    if (next_id > 0x7AFFu)
        next_id = 0x7A00u;
    sc->rendered_pos = sb->pos;
    sb->flags |= UI_SB_DEFER;
}

static void ws_set_pending(ui_w_scroll_t *sc, ui_scrollbar_t *sb, int on)
{
    sc->pending = on ? 1 : 0;
    if (on)
        sb->flags |= UI_SB_DEFERRING;
    else
        sb->flags &= (uint16_t)~UI_SB_DEFERRING;
}

static void ws_preview(uint16_t win, const gfx_rect_t *sb_r, ui_scrollbar_t *sb)
{
    if (win && ui_win_begin_scroll((int)win) == 0) {
        ui_draw_scrollbar(sb_r, sb);
        ui_win_end_draw();
    }
}

static void ws_render(ui_w_scroll_t *sc, ui_scrollbar_t *sb, uint16_t win,
                      const gfx_rect_t *r, void *obj, int16_t old_sel,
                      ui_w_scroll_redraw_fn redraw_fn)
{
    ws_set_pending(sc, sb, 0);
    sc->holding = 0;
    if (redraw_fn)
        redraw_fn(win, r, obj, sc->rendered_pos, old_sel);
    sc->rendered_pos = sb->pos;
}

static void ws_cancel_to_rendered(ui_w_scroll_t *sc, ui_scrollbar_t *sb,
                                  uint16_t win)
{
    if (sc->pending || sc->holding)
        ui_timer_cancel((int)win, sc->timer_id);
    ws_set_pending(sc, sb, 0);
    sc->holding = 0;
    sb->drag_part = 0;
    sb->pos = sc->rendered_pos;
}

void ui_w_scroll_draw_sync(ui_w_scroll_t *sc, ui_scrollbar_t *sb)
{
    if (!sc || !sb || !sc->timer_id)
        return;
    sc->pending = 0;
    sc->holding = 0;
    sc->rendered_pos = sb->pos;
    sb->flags &= (uint16_t)~UI_SB_DEFERRING;
}

static int ws_suppressed(int rc, uint16_t mask)
{
    return rc > 0 && rc < 16 && (mask & (1U << rc)) != 0;
}

int ui_w_scroll_filter(ui_w_scroll_t *sc, ui_scrollbar_t *sb,
                       const gfx_rect_t *r, const gfx_rect_t *sb_r,
                       const ui_event_t *ev, void *obj, int16_t old_sel,
                       uint16_t no_redraw_mask,
                       ui_w_scroll_event_fn event_fn,
                       ui_w_scroll_redraw_fn redraw_fn)
{
    uint32_t now;
    int rc;
    uint8_t was_drag;

    if (!sc || !sb || !r || !sb_r || !ev || !event_fn)
        return 0;
    ws_attach(sc, sb);
    if (!sc->pending)
        sc->rendered_pos = sb->pos;

    if (ev->type == UI_EV_TIMER && ev->key == sc->timer_id) {
        if (sb->drag_part == 1 || sb->drag_part == 2) {
            int32_t step = sb->step > 0 ? sb->step : 1;
            int32_t old_pos = sb->pos;
            sb->pos += (sb->drag_part == 1) ? -step : step;
            ws_clamp(sb);
            sc->holding = 1;
            sc->last_tick = via_get_ticks();
            if (sb->pos != old_pos) {
                ws_set_pending(sc, sb, 1);
                ui_timer_set((int)ev->win, sc->timer_id, WS_REPEAT_MS);
                ws_preview(ev->win, sb_r, sb);
            }
            return 1;
        }
        sc->holding = 0;
        if (sc->pending) {
            ws_set_pending(sc, sb, 0);
            if (sb->pos != sc->rendered_pos)
                ws_render(sc, sb, ev->win, r, obj, old_sel, redraw_fn);
            else
                ws_preview(ev->win, sb_r, sb);
        }
        return 1;
    }

    if (ev->type == UI_EV_MOUSE_MOVE && sb->drag_part == 3) {
        sc->last_tick = via_get_ticks();
        if (event_fn(r, obj, ev)) {
            ws_set_pending(sc, sb, 1);
            ws_preview(ev->win, sb_r, sb);
        }
        return 1;
    }

    if (ev->type == UI_EV_MOUSE_UP) {
        was_drag = sb->drag_part;
        if (!was_drag) {
            rc = event_fn(r, obj, ev);
            if (rc && !ws_suppressed(rc, no_redraw_mask)) {
                ws_set_pending(sc, sb, 0);
                ws_render(sc, sb, ev->win, r, obj, old_sel, redraw_fn);
            }
            return rc;
        }
        event_fn(r, obj, ev);
        sc->holding = 0;
        ui_timer_cancel((int)ev->win, sc->timer_id);
        if (sc->pending || sb->pos != sc->rendered_pos)
            ws_render(sc, sb, ev->win, r, obj, old_sel, redraw_fn);
        else
            ws_preview(ev->win, sb_r, sb);
        return 1;
    }

    if (ev->type == UI_EV_MOUSE_DOWN) {
        if (sc->pending && !pt_in(sb_r, ev->x, ev->y)) {
            ws_cancel_to_rendered(sc, sb, ev->win);
            ws_preview(ev->win, sb_r, sb);
        }
        rc = event_fn(r, obj, ev);
        if (!rc)
            return 0;
        if (ws_suppressed(rc, no_redraw_mask))
            return rc;
        now = via_get_ticks();
        if (sb->drag_part == 3) {
            sc->last_tick = now;
            ws_set_pending(sc, sb, 1);
            ws_preview(ev->win, sb_r, sb);
            return 1;
        }
        if (sb->drag_part == 1 || sb->drag_part == 2) {
            int rapid = sc->pending ||
                        (sc->last_tick != 0 &&
                         (now - sc->last_tick) <= WS_RAPID_TICKS);
            sc->holding = 1;
            sc->last_tick = now;
            ui_timer_set((int)ev->win, sc->timer_id, WS_HOLD_MS);
            if (rapid) {
                ws_set_pending(sc, sb, 1);
                ws_preview(ev->win, sb_r, sb);
            } else {
                ws_render(sc, sb, ev->win, r, obj, old_sel, redraw_fn);
            }
            return 1;
        }
        if (sb->pos != sc->rendered_pos) {
            int rapid = sc->pending ||
                        (sc->last_tick != 0 &&
                         (now - sc->last_tick) <= WS_RAPID_TICKS);
            sc->last_tick = now;
            if (rapid) {
                ws_set_pending(sc, sb, 1);
                ui_timer_set((int)ev->win, sc->timer_id, WS_SETTLE_MS);
                ws_preview(ev->win, sb_r, sb);
            } else {
                ws_render(sc, sb, ev->win, r, obj, old_sel, redraw_fn);
            }
            return 1;
        }
        ws_render(sc, sb, ev->win, r, obj, old_sel, redraw_fn);
        return 1;
    }

    if (ev->type == UI_EV_MOUSE_WHEEL) {
        rc = event_fn(r, obj, ev);
        if (!rc)
            return 0;
        now = via_get_ticks();
        if (sc->pending ||
            (sc->last_tick != 0 &&
             (now - sc->last_tick) <= WS_RAPID_TICKS)) {
            sc->last_tick = now;
            ws_set_pending(sc, sb, 1);
            ui_timer_set((int)ev->win, sc->timer_id, WS_SETTLE_MS);
            ws_preview(ev->win, sb_r, sb);
        } else {
            sc->last_tick = now;
            ws_render(sc, sb, ev->win, r, obj, old_sel, redraw_fn);
        }
        return 1;
    }

    /* Any deliberate non-scroll action acts on visible content, not on a
     * deferred preview target. */
    if (sc->pending && ev->type == UI_EV_KEY) {
        ws_cancel_to_rendered(sc, sb, ev->win);
        ws_preview(ev->win, sb_r, sb);
    }
    rc = event_fn(r, obj, ev);
    if (rc && !ws_suppressed(rc, no_redraw_mask)) {
        ws_set_pending(sc, sb, 0);
        ws_render(sc, sb, ev->win, r, obj, old_sel, redraw_fn);
    }
    return rc;
}

static int body_font_h(void)
{
    gfx_font_info_t fi;
    if (gfx_font_info(ui_theme_font_body(), &fi) == 0 && fi.height > 0)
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
    req.font_id = (int16_t)ui_theme_font_body();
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
    req.font_id = (int16_t)ui_theme_font_body();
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

static int checkbox_event_impl(const gfx_rect_t *r, ui_checkbox_t *cb, const ui_event_t *ev)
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

int ui_w_checkbox_event(const gfx_rect_t *r, ui_checkbox_t *cb, const ui_event_t *ev)
{
    int rc = checkbox_event_impl(r, cb, ev);

    if (rc && ev)
        widget_fast_redraw_checkbox(ev->win, r, cb);
    return rc;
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

static int radio_event_impl(const gfx_rect_t *r, ui_radio_t *rb, int16_t *group_val, const ui_event_t *ev)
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

int ui_w_radio_event(const gfx_rect_t *r, ui_radio_t *rb, int16_t *group_val, const ui_event_t *ev)
{
    int rc = radio_event_impl(r, rb, group_val, ev);

    if (rc && ev && group_val)
        widget_fast_redraw_radio(ev->win, r, rb, *group_val);
    return rc;
}

/* ---- Single-Line Text Field ---- */

static void tf_ensure_visible(const gfx_rect_t *r, ui_textfield_t *tf)
{
    int inner_w = r->w - 8;
    int cx;

    if (r->w <= 0 || inner_w < 8 || !tf->buf)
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
        int cur_w = -1;
        if (tf->buf && tf->len > 0) {
            uint16_t a = tf->sel;
            uint16_t b = tf->cursor;
            draw_body(inner.x - (int)tf->scroll_x, ty, tf->buf, (int)tf->len,
                      disabled ? GFX_TEXT_DIM : GFX_TEXT_NORMAL);
            if (!disabled && a != b) {
                int x0, x1;
                uint16_t lo = a < b ? a : b;
                uint16_t hi = a < b ? b : a;
                int lo_w, hi_w;
                if (hi > tf->len) hi = tf->len;
                lo_w = measure_body(tf->buf, (int)lo, GFX_TEXT_NORMAL);
                hi_w = lo_w + measure_body(tf->buf + lo, (int)(hi - lo), GFX_TEXT_NORMAL);
                cur_w = (tf->cursor == lo) ? lo_w : hi_w;
                x0 = inner.x - (int)tf->scroll_x + lo_w;
                x1 = inner.x - (int)tf->scroll_x + hi_w;
                if (x1 > x0)
                    gfx_invert_rect(x0, inner.y, x1 - x0, inner.h);
            }
        } else if (tf->placeholder && !(tf->flags & UI_W_FOCUSED)) {
            draw_body(inner.x, ty, tf->placeholder, -1, GFX_TEXT_DIM);
        }

        if ((tf->flags & UI_W_FOCUSED) && !disabled && tf->caret_on) {
            int cx;
            if (cur_w < 0)
                cur_w = tf->buf ? measure_body(tf->buf, (int)tf->cursor, GFX_TEXT_NORMAL) : 0;
            cx = inner.x - (int)tf->scroll_x + cur_w;
            if (cx >= inner.x && cx < inner.x + inner.w)
                gfx_vline(cx, inner.y, inner.h);
        }
        gfx_pop_clip();
    }

    if ((tf->flags & UI_W_FOCUSED) && !disabled)
        ui_w_focus_ring(r);
}

static void widget_fast_redraw_field(uint16_t win, const gfx_rect_t *r,
                                    const ui_textfield_t *tf)
{
    if (!win || !r || !tf || r->w < 12 || r->h < 14)
        return;
    if (ui_win_begin_scroll((int)win) == 0) {
        ui_w_textfield_draw(r, tf);
        ui_win_end_draw();
        ui_note_widget_fast();
    } else {
        ui_win_invalidate((int)win, r);
        ui_note_widget_fast();
    }
}

static void widget_fast_redraw_view(uint16_t win, const gfx_rect_t *r, ui_textview_t *tv)
{
    if (!win || !r || !tv)
        return;
    if (ui_win_begin_scroll((int)win) == 0) {
        ui_w_textview_draw(r, tv);
        ui_win_end_draw();
        ui_note_widget_fast();
    } else {
        ui_win_invalidate((int)win, r);
        ui_note_widget_fast();
    }
}

/* Begin a preserve-draw, or invalidate r when the fast path is unavailable.
 * Returns 0 when the caller should paint and call ui_win_end_draw(). */
static int widget_fast_begin(uint16_t win, const gfx_rect_t *r)
{
    if (!win || !r)
        return -1;
    if (ui_win_begin_scroll((int)win) == 0) {
        ui_note_widget_fast();
        return 0;
    }
    ui_win_invalidate((int)win, r);
    ui_note_widget_fast();
    return -1;
}

static void widget_fast_redraw_checkbox(uint16_t win, const gfx_rect_t *r,
                                        const ui_checkbox_t *cb)
{
    if (!cb || widget_fast_begin(win, r) != 0)
        return;
    ui_w_checkbox_draw(r, cb);
    ui_win_end_draw();
}

static void widget_fast_redraw_radio(uint16_t win, const gfx_rect_t *r,
                                     const ui_radio_t *rb, int16_t group_val)
{
    if (!rb || widget_fast_begin(win, r) != 0)
        return;
    ui_w_radio_draw(r, rb, group_val);
    ui_win_end_draw();
}

static void widget_fast_redraw_button(uint16_t win, const gfx_rect_t *r,
                                      const ui_button_t *bt)
{
    if (!bt || widget_fast_begin(win, r) != 0)
        return;
    ui_w_button_draw(r, bt);
    ui_win_end_draw();
}

static int textfield_event_impl(const gfx_rect_t *r, ui_textfield_t *tf, const ui_event_t *ev)
{
    uint16_t i;

    if (!r || !tf || !tf->buf || tf->cap < 2 || !ev || (tf->flags & UI_W_DISABLED))
        return 0;

    if (ev->type == UI_EV_MOUSE_MOVE && pt_in(r, ev->x, ev->y))
        ui_set_cursor(UI_CURSOR_IBEAM);

    if (ev->type == UI_EV_MOUSE_DOWN && pt_in(r, ev->x, ev->y)) {
        int rel_x = (int)ev->x - (r->x + 4) + (int)tf->scroll_x;
        int acc = 0;
        uint16_t pos = tf->len;
        int clicks = txt_next_click_count(tf, ev->x, ev->y);
        for (i = 0; i < tf->len; i++) {
            int cw = measure_body(tf->buf + i, 1, GFX_TEXT_NORMAL);
            if (rel_x < acc + (cw >> 1)) {
                pos = i;
                break;
            }
            acc += cw;
        }
        if (clicks == 1) {
            tf->cursor = pos;
            tf->sel = pos;
        } else if (clicks == 2) {
            txt_select_word(tf->buf, tf->len, pos, &tf->sel, &tf->cursor);
        } else {
            tf->sel = 0;
            tf->cursor = tf->len;
        }
        tf->flags |= UI_W_FOCUSED;
        tf->caret_on = 1;
        tf_ensure_visible(r, tf);
        return 1;
    }
    if (ev->type == UI_EV_MOUSE_MOVE && (ev->buttons & 1) && pt_in(r, ev->x, ev->y)) {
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

    if ((ev->mods & UI_MOD_CMD) && (ev->key == 'c' || ev->key == 'C' ||
                                    ev->key == 'x' || ev->key == 'X')) {
        uint16_t a = tf->sel, b = tf->cursor;
        ui_clip_req_t req;
        if (a > b) { uint16_t t = a; a = b; b = t; }
        if (b > a) {
            req.mime = UI_CLIP_TEXT;
            req.len = (uint16_t)(b - a);
            req.data = tf->buf + a;
            req.out = 0;
            req.cap = 0;
            req.pad = 0;
            ui_clip_set(&req);
            if (ev->key == 'x' || ev->key == 'X') {
                for (i = a; i + (b - a) <= tf->len; i++)
                    tf->buf[i] = tf->buf[i + (b - a)];
                tf->len = (uint16_t)(tf->len - (b - a));
                tf->cursor = a;
                tf->sel = a;
            }
            return 1;
        }
        return 0;
    }
    if ((ev->mods & UI_MOD_CMD) && (ev->key == 'v' || ev->key == 'V')) {
        char tmp[512];
        ui_clip_req_t req;
        uint16_t a = tf->sel, b = tf->cursor;
        int n;
        req.mime = UI_CLIP_TEXT;
        req.out = tmp;
        req.cap = (uint16_t)(sizeof(tmp) - 1);
        req.len = 0;
        req.data = 0;
        req.pad = 0;
        n = ui_clip_get(&req);
        if (n <= 0)
            return 0;
        tmp[n] = '\0';
        if (a > b) { uint16_t t = a; a = b; b = t; }
        if (b > a) {
            for (i = a; i + (b - a) <= tf->len; i++)
                tf->buf[i] = tf->buf[i + (b - a)];
            tf->len = (uint16_t)(tf->len - (b - a));
            tf->cursor = a;
        }
        for (i = 0; i < (uint16_t)n && tf->len + 1 < tf->cap; i++) {
            uint16_t j;
            if (tmp[i] < 0x20 && tmp[i] != '\n' && tmp[i] != '\t')
                continue;
            for (j = tf->len + 1; j > tf->cursor; j--)
                tf->buf[j] = tf->buf[j - 1];
            tf->buf[tf->cursor] = tmp[i];
            tf->cursor++;
            tf->len++;
        }
        tf->sel = tf->cursor;
        tf->caret_on = 1;
        tf_ensure_visible(r, tf);
        return 1;
    }
    if ((ev->mods & UI_MOD_CMD) && (ev->key == 'a' || ev->key == 'A')) {
        tf->sel = 0;
        tf->cursor = tf->len;
        return 1;
    }

    if (ev->key == UI_KEY_LEFT) {
        if (ev->mods & UI_MOD_SHIFT) {
            if (tf->cursor > 0) tf->cursor--;
        } else if (tf->sel != tf->cursor) {
            tf->cursor = tf->sel < tf->cursor ? tf->sel : tf->cursor;
            tf->sel = tf->cursor;
        } else if (tf->cursor > 0) {
            tf->cursor--;
            tf->sel = tf->cursor;
        } else {
            return 0;
        }
        tf->caret_on = 1;
        tf_ensure_visible(r, tf);
        return 1;
    }
    if (ev->key == UI_KEY_RIGHT) {
        if (ev->mods & UI_MOD_SHIFT) {
            if (tf->cursor < tf->len) tf->cursor++;
        } else if (tf->sel != tf->cursor) {
            tf->cursor = tf->sel > tf->cursor ? tf->sel : tf->cursor;
            tf->sel = tf->cursor;
        } else if (tf->cursor < tf->len) {
            tf->cursor++;
            tf->sel = tf->cursor;
        } else {
            return 0;
        }
        tf->caret_on = 1;
        tf_ensure_visible(r, tf);
        return 1;
    }
    if (ev->key == UI_KEY_HOME || (ev->key == 1 && !(ev->mods & UI_MOD_CMD))) {
        tf->cursor = 0;
        if (!(ev->mods & UI_MOD_SHIFT))
            tf->sel = 0;
        tf->caret_on = 1;
        tf_ensure_visible(r, tf);
        return 1;
    }
    if (ev->key == UI_KEY_END || ev->key == 5 /* Ctrl-E */) {
        tf->cursor = tf->len;
        if (!(ev->mods & UI_MOD_SHIFT))
            tf->sel = tf->cursor;
        tf->caret_on = 1;
        tf_ensure_visible(r, tf);
        return 1;
    }
    if (ev->key == 21 /* Ctrl-U */) {
        if (tf->len > 0) {
            tf->len = 0;
            tf->cursor = 0;
            tf->sel = 0;
            tf->scroll_x = 0;
            tf->buf[0] = '\0';
            tf->caret_on = 1;
            return 1;
        }
        return 0;
    }
    if (ev->key == UI_KEY_BACK || ev->key == 127 || ev->key == UI_KEY_DEL) {
        uint16_t a = tf->sel, b = tf->cursor;
        if (a > b) { uint16_t t = a; a = b; b = t; }
        if (b > a) {
            kmemmove(tf->buf + a, tf->buf + b, (size_t)(tf->len - b + 1));
            tf->len = (uint16_t)(tf->len - (b - a));
            tf->cursor = a;
            tf->sel = a;
            tf->caret_on = 1;
            tf_ensure_visible(r, tf);
            return 1;
        }
        if (ev->key == UI_KEY_DEL) {
            if (tf->cursor < tf->len) {
                kmemmove(tf->buf + tf->cursor, tf->buf + tf->cursor + 1,
                         (size_t)(tf->len - tf->cursor));
                tf->len--;
                tf->sel = tf->cursor;
                tf->caret_on = 1;
                tf_ensure_visible(r, tf);
                return 1;
            }
            return 0;
        }
        if (tf->cursor > 0) {
            kmemmove(tf->buf + tf->cursor - 1, tf->buf + tf->cursor,
                     (size_t)(tf->len - tf->cursor + 1));
            tf->cursor--;
            tf->len--;
            tf->sel = tf->cursor;
            tf->caret_on = 1;
            tf_ensure_visible(r, tf);
            return 1;
        }
        return 0;
    }

    if (ev->key >= 0x20 && ev->key <= 0x7E && !(ev->mods & (UI_MOD_CTRL | UI_MOD_CMD))) {
        uint16_t a = tf->sel, b = tf->cursor;
        if (a > b) { uint16_t t = a; a = b; b = t; }
        if (b > a) {
            kmemmove(tf->buf + a, tf->buf + b, (size_t)(tf->len - b + 1));
            tf->len = (uint16_t)(tf->len - (b - a));
            tf->cursor = a;
        }
        if (tf->len + 1 < tf->cap) {
            kmemmove(tf->buf + tf->cursor + 1, tf->buf + tf->cursor,
                     (size_t)(tf->len - tf->cursor + 1));
            tf->buf[tf->cursor] = (char)ev->key;
            tf->cursor++;
            tf->len++;
            tf->sel = tf->cursor;
            tf->caret_on = 1;
            tf_ensure_visible(r, tf);
            return 1;
        }
    }
    return 0;
}

int ui_w_textfield_event(const gfx_rect_t *r, ui_textfield_t *tf, const ui_event_t *ev)
{
    int rc = textfield_event_impl(r, tf, ev);

    if (rc && ev)
        widget_fast_redraw_field(ev->win, r, tf);
    return rc;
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

static void list_draw_rows(const gfx_rect_t *inner, ui_list_t *list, int rh, int y0, int y1)
{
    int fh = body_font_h();
    int i, y;

    if (!inner || !list || inner->w <= 0 || inner->h <= 0)
        return;
    if (gfx_push_clip(inner) != 0)
        return;
    y = inner->y;
    for (i = (int)list->sb.pos;
         i < (int)list->count && y < inner->y + inner->h;
         i++, y += rh) {
        int sel = (i == (int)list->selected);
        uint32_t st = sel ? GFX_TEXT_INVERT :
                      ((list->flags & UI_W_DISABLED) ? GFX_TEXT_DIM : GFX_TEXT_NORMAL);
        if (y + rh <= y0 || y >= y1)
            continue;
        if (sel)
            gfx_fill_rect(inner->x, y, inner->w, rh, GFX_PAT_BLACK);
        else
            gfx_fill_rect(inner->x, y, inner->w, rh, GFX_PAT_WHITE);
        if (list->items && list->items[i])
            draw_body(inner->x + 4, y + (rh - fh) / 2, list->items[i], -1, st);
    }
    gfx_pop_clip();
}

void ui_w_list_draw(const gfx_rect_t *r, ui_list_t *list)
{
    gfx_rect_t box_r, sb_r, inner;
    int rh;

    if (!r || !list || r->w < UI_SCROLLBAR_W + 8 || r->h < 18)
        return;
    list_geom(r, list, &box_r, &sb_r, &rh);
    ui_w_scroll_draw_sync(&list->wscroll, &list->sb);

    gfx_box(box_r.x, box_r.y, box_r.w, box_r.h, GFX_BOX_FRAME, GFX_PAT_WHITE);
    inner.x = (int16_t)(box_r.x + 2);
    inner.y = (int16_t)(box_r.y + 2);
    inner.w = (int16_t)(box_r.w - 4);
    inner.h = (int16_t)(box_r.h - 4);

    list_draw_rows(&inner, list, rh, inner.y, inner.y + inner.h);

    ui_draw_scrollbar(&sb_r, &list->sb);
    if ((list->flags & UI_W_FOCUSED) && !(list->flags & UI_W_DISABLED))
        ui_w_focus_ring(r);
}

static int list_event_impl(const gfx_rect_t *r, ui_list_t *list, const ui_event_t *ev)
{
    gfx_rect_t box_r, sb_r;
    int rh;

    if (!r || !list || !ev || (list->flags & UI_W_DISABLED))
        return 0;
    list_geom(r, list, &box_r, &sb_r, &rh);

    if (ui_scrollbar_event(&sb_r, &list->sb, ev))
        return 1;
    if (ev->type == UI_EV_MOUSE_WHEEL && pt_in(r, ev->x, ev->y)) {
        int16_t delta = (int16_t)ev->key;
        int32_t step = list->sb.step > 0 ? list->sb.step : 1;
        if (delta > 0)
            list->sb.pos -= step * (int32_t)delta;
        else
            list->sb.pos += step * (int32_t)(-delta);
        if (list->sb.pos < 0)
            list->sb.pos = 0;
        if (list->sb.content > list->sb.viewport &&
            list->sb.pos > list->sb.content - list->sb.viewport)
            list->sb.pos = list->sb.content - list->sb.viewport;
        return 1;
    }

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

static void widget_fast_redraw_list(uint16_t win, const gfx_rect_t *r, ui_list_t *list,
                                    int32_t old_pos, int16_t old_sel)
{
    gfx_rect_t box_r, sb_r, inner, strip;
    int rh, drows, dy, ady;
    int y0, y1;

    if (!r || !list || r->w < UI_SCROLLBAR_W + 8 || r->h < 18)
        return;
    if (widget_fast_begin(win, r) != 0)
        return;

    list_geom(r, list, &box_r, &sb_r, &rh);
    inner.x = (int16_t)(box_r.x + 2);
    inner.y = (int16_t)(box_r.y + 2);
    inner.w = (int16_t)(box_r.w - 4);
    inner.h = (int16_t)(box_r.h - 4);
    drows = (int)(list->sb.pos - old_pos);
    ady = drows < 0 ? -drows : drows;
    dy = ady * rh;

    if (drows != 0 && old_sel == list->selected && inner.w > 0 && inner.h > 0 &&
        dy > 0 && dy < inner.h) {
        gfx_scroll_rect(&inner, 0, -drows * rh);
        strip = inner;
        if (drows > 0) {
            strip.y = (int16_t)(inner.y + inner.h - dy);
            strip.h = (int16_t)dy;
        } else {
            strip.h = (int16_t)dy;
        }
        gfx_fill_rect(strip.x, strip.y, strip.w, strip.h, GFX_PAT_WHITE);
        y0 = strip.y;
        y1 = strip.y + strip.h;
        if (y0 < inner.y)
            y0 = inner.y;
        if (y1 > inner.y + inner.h)
            y1 = inner.y + inner.h;
        list_draw_rows(&inner, list, rh, y0, y1);
        /* Partial last row can shift even when it is outside the exposed strip. */
        if (inner.h > rh)
            list_draw_rows(&inner, list, rh, inner.y + inner.h - rh, inner.y + inner.h);
        ui_draw_scrollbar(&sb_r, &list->sb);
        if ((list->flags & UI_W_FOCUSED) && !(list->flags & UI_W_DISABLED))
            ui_w_focus_ring(r);
    } else {
        ui_w_list_draw(r, list);
    }
    ui_win_end_draw();
}

static int list_event_ad(const gfx_rect_t *r, void *obj, const ui_event_t *ev)
{
    return list_event_impl(r, (ui_list_t *)obj, ev);
}

static void list_redraw_ad(uint16_t win, const gfx_rect_t *r, void *obj,
                           int32_t old_pos, int16_t old_sel)
{
    widget_fast_redraw_list(win, r, (ui_list_t *)obj, old_pos, old_sel);
}

int ui_w_list_event(const gfx_rect_t *r, ui_list_t *list, const ui_event_t *ev)
{
    gfx_rect_t box_r, sb_r;
    int rh;
    if (!r || !list || !ev)
        return 0;
    list_geom(r, list, &box_r, &sb_r, &rh);
    return ui_w_scroll_filter(&list->wscroll, &list->sb, r, &sb_r, ev,
                              list, list->selected, 0,
                              list_event_ad, list_redraw_ad);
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
    out->w = r->w;
    out->h = (int16_t)(n * 14 + 4);
    if ((dd->flags & UI_W_POPUP_UP) && r->y >= out->h)
        out->y = (int16_t)(r->y - out->h + 1);
    else
        out->y = (int16_t)(r->y + r->h - 1);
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

    if ((dd->pressed & 1U) || dd->open)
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

static int dropdown_event_impl(const gfx_rect_t *r, ui_dropdown_t *dd, const ui_event_t *ev)
{
    gfx_rect_t pop;

    if (!r || !dd || !ev || (dd->flags & UI_W_DISABLED))
        return 0;

    if (dd->open) {
        dd_popup_rect(r, dd, &pop);
        if (ev->type == UI_EV_MOUSE_DOWN || ev->type == UI_EV_DOUBLE_CLICK) {
            if (pt_in(&pop, ev->x, ev->y)) {
                int idx = ((int)ev->y - (pop.y + 2)) / 14;
                if (idx >= 0 && idx < (int)dd->count && idx < 8)
                    dd->selected = (int16_t)idx;
                dd->open = 0;
                dd->pressed |= 2U; /* swallow matching MOUSE_UP */
                return 1;
            }
            dd->open = 0;
            dd->pressed |= 2U; /* swallow matching MOUSE_UP */
            return 1;
        }
        if (ev->type == UI_EV_MOUSE_UP) {
            dd->pressed &= (uint8_t)~2U;
            return 1;
        }
        if (ev->type == UI_EV_MOUSE_WHEEL)
            return 1;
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

    if (dd->pressed & 2U) {
        if (ev->type == UI_EV_MOUSE_UP) {
            dd->pressed &= (uint8_t)~2U;
            return 1;
        }
        if (ev->type == UI_EV_DOUBLE_CLICK)
            return 1;
        if (ev->type == UI_EV_MOUSE_DOWN)
            dd->pressed &= (uint8_t)~2U;
    }

    if (ev->type == UI_EV_MOUSE_DOWN && pt_in(r, ev->x, ev->y)) {
        dd->open = 1;
        dd->pressed |= 2U;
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

static void widget_fast_redraw_dropdown(uint16_t win, const gfx_rect_t *r,
                                        ui_dropdown_t *dd, int was_open)
{
    gfx_rect_t pop, dirty;

    if (!r || !dd)
        return;
    dd_popup_rect(r, dd, &pop);
    {
        int x0 = pop.x < r->x ? pop.x : r->x;
        int y0 = pop.y < r->y ? pop.y : r->y;
        int x1 = (pop.x + pop.w + 2) > (r->x + r->w) ? (pop.x + pop.w + 2) : (r->x + r->w);
        int y1 = (pop.y + pop.h + 2) > (r->y + r->h) ? (pop.y + pop.h + 2) : (r->y + r->h);
        dirty.x = (int16_t)x0;
        dirty.y = (int16_t)y0;
        dirty.w = (int16_t)(x1 - x0);
        dirty.h = (int16_t)(y1 - y0);
    }

    if (was_open && !dd->open) {
        /* Closing uncovers whatever sat under the popup. */
        ui_win_invalidate((int)win, &dirty);
        ui_note_widget_fast();
        return;
    }
    if (widget_fast_begin(win, &dirty) != 0)
        return;
    ui_w_dropdown_draw(r, dd);
    if (dd->open)
        ui_w_dropdown_draw_popup(r, dd);
    ui_win_end_draw();
}

int ui_w_dropdown_event(const gfx_rect_t *r, ui_dropdown_t *dd, const ui_event_t *ev)
{
    int was_open = dd ? dd->open : 0;
    int old_sel = dd ? (int)dd->selected : -1;
    int rc = dropdown_event_impl(r, dd, ev);

    if (rc && ev && dd && (was_open != (int)dd->open || old_sel != (int)dd->selected))
        widget_fast_redraw_dropdown(ev->win, r, dd, was_open);
    return rc;
}

/* ---- Retained Button ---- */

void ui_w_button_draw(const gfx_rect_t *r, const ui_button_t *bt)
{
    uint32_t fl = 0;
    if (!r || !bt)
        return;
    if (bt->pressed || (bt->flags & UI_W_PRESSED))
        fl |= UI_BUTTON_PRESSED;
    if (bt->flags & UI_W_DEFAULT)
        fl |= UI_BUTTON_DEFAULT;
    if ((bt->flags & UI_W_TOGGLE) && bt->on)
        fl |= UI_BUTTON_PRESSED;
    ui_draw_button(r, bt->label, fl);
    if (bt->flags & UI_W_DISABLED)
        gfx_dim_rect(r->x, r->y, r->w, r->h);
    if ((bt->flags & UI_W_FOCUSED) && !(bt->flags & UI_W_DISABLED))
        ui_w_focus_ring(r);
}

static int button_event_impl(const gfx_rect_t *r, ui_button_t *bt, const ui_event_t *ev)
{
    if (!r || !bt || !ev || (bt->flags & UI_W_DISABLED))
        return 0;
    if (ev->type == UI_EV_MOUSE_DOWN && pt_in(r, ev->x, ev->y)) {
        bt->pressed = 1;
        return 1;
    }
    if (ev->type == UI_EV_MOUSE_UP && bt->pressed) {
        bt->pressed = 0;
        if (pt_in(r, ev->x, ev->y)) {
            if (bt->flags & UI_W_TOGGLE)
                bt->on = bt->on ? 0 : 1;
            return 2;
        }
        return 1;
    }
    if (ev->type == UI_EV_KEY && (bt->flags & UI_W_FOCUSED)) {
        if (ev->key == ' ' || ev->key == UI_KEY_ENTER || ev->key == '\n') {
            if (bt->flags & UI_W_TOGGLE)
                bt->on = bt->on ? 0 : 1;
            return 2;
        }
    }
    return 0;
}

int ui_w_button_event(const gfx_rect_t *r, ui_button_t *bt, const ui_event_t *ev)
{
    int rc = button_event_impl(r, bt, ev);

    if (rc && ev)
        widget_fast_redraw_button(ev->win, r, bt);
    return rc;
}

/* ---- Multiline Text View ---- */

static inline int tv_char_w(const crisp_font_t *f, unsigned char uc)
{
    int fc, gc, idx;
    if (!f->advance)
        return (int)f->max_width;
    fc = (int)f->first_char;
    gc = (int)f->glyph_count;
    if ((int)uc < fc || (int)uc >= fc + gc)
        idx = ('?' >= fc && '?' < fc + gc) ? ('?' - fc) : 0;
    else
        idx = (int)uc - fc;
    return (int)f->advance[idx];
}

static int tv_measure_f(const crisp_font_t *f, const char *s, int len)
{
    int i, w = 0;
    if (!s || len <= 0)
        return 0;
    if (!f->advance)
        return len * (int)f->max_width;
    for (i = 0; i < len; i++)
        w += tv_char_w(f, (unsigned char)s[i]);
    return w;
}

static int tv_line_h(void)
{
    const crisp_font_t *f = font_acquire(UI_FONT_BODY, UI_FONT_BODY);
    int h = f ? (int)f->height : UI_FONT_H;
    return h > 0 ? h + 1 : 13;
}

static int tv_cols_fit_f(const crisp_font_t *f, const char *s, int len, int width)
{
    int i, acc = 0, last_sp = -1;
    if (width < 8)
        width = 8;
    for (i = 0; i < len; i++) {
        int cw;
        if (s[i] == '\n')
            return i + 1;
        cw = tv_char_w(f, (unsigned char)s[i]);
        if (acc + cw > width && i > 0)
            return last_sp >= 0 ? last_sp + 1 : i;
        acc += cw;
        if (s[i] == ' ')
            last_sp = i;
    }
    return len;
}

static int tv_index_at(const ui_textview_t *tv, int width, int x, int y, int inner_x, int inner_y)
{
    const crisp_font_t *f = font_acquire(UI_FONT_BODY, UI_FONT_BODY);
    int i = 0, line = 0;
    int lh = tv_line_h();
    int target = (y - inner_y + (int)tv->scroll_y) / lh;
    if (target < 0)
        target = 0;
    if (!tv->buf)
        return 0;
    while (i < (int)tv->len) {
        int n = tv_cols_fit_f(f, tv->buf + i, (int)tv->len - i, width);
        int j, acc = 0;
        if (n <= 0)
            n = 1;
        if (line == target) {
            for (j = 0; j < n; j++) {
                int cw = (tv->buf[i + j] == '\n') ? 0 : tv_char_w(f, (unsigned char)tv->buf[i + j]);
                if (x < inner_x + acc + (cw >> 1))
                    return i + j;
                acc += cw;
            }
            return i + n - ((n > 0 && tv->buf[i + n - 1] == '\n') ? 1 : 0);
        }
        i += n;
        line++;
    }
    return (int)tv->len;
}

static int tv_caret_line(const ui_textview_t *tv, int width)
{
    const crisp_font_t *f = font_acquire(UI_FONT_BODY, UI_FONT_BODY);
    int i = 0, line = 0;
    if (!tv->buf || tv->len == 0)
        return 0;
    while (i < (int)tv->len) {
        int n = tv_cols_fit_f(f, tv->buf + i, (int)tv->len - i, width);
        if (n <= 0)
            n = 1;
        if ((int)tv->cursor < i + n)
            return line;
        if ((int)tv->cursor == i + n && i + n == (int)tv->len && tv->buf[i + n - 1] != '\n')
            return line;
        i += n;
        line++;
    }
    return line;
}

static void tv_ensure_caret(ui_textview_t *tv, int width, int inner_h)
{
    int lh = tv_line_h();
    int view = inner_h / lh;
    int line;

    if (view < 1)
        view = 1;
    line = tv_caret_line(tv, width);
    if (line < tv->sb.pos)
        tv->sb.pos = (int16_t)line;
    if (line >= tv->sb.pos + view)
        tv->sb.pos = (int16_t)(line - view + 1);
    if (tv->sb.pos < 0)
        tv->sb.pos = 0;
    tv->scroll_y = tv->sb.pos * lh;
}

typedef struct {
    const ui_textview_t *tv;
    int16_t  w;
    int16_t  h;
    uint16_t len;
    uint16_t cursor;
    uint16_t sel;
    uint16_t flags;
    int32_t  scroll_y;
    int32_t  sb_content;
    int32_t  sb_pos;
    int16_t  caret_line;
    uint8_t  caret_on;
    uint8_t  valid;
} tv_draw_cache_t;

static tv_draw_cache_t g_tv_cache;

void ui_w_textview_draw(const gfx_rect_t *r, ui_textview_t *tv)
{
    const crisp_font_t *f;
    gfx_rect_t box, sb, inner;
    int lh, i, y, line, total_lines;
    int cur_caret_line = 0;
    int preserve, can_inc = 0;
    int dirty_l0 = 0, dirty_l1 = 0x7FFF;
    int clear_below = 1;
    int draw_sb = 1;
    uint16_t a, b;

    if (!r || !tv || r->w < UI_SCROLLBAR_W + 12 || r->h < 20)
        return;

    f = font_acquire(UI_FONT_BODY, UI_FONT_BODY);
    lh = (f && f->height > 0) ? (int)f->height + 1 : 13;

    sb.x = (int16_t)(r->x + r->w - UI_SCROLLBAR_W);
    sb.y = r->y;
    sb.w = UI_SCROLLBAR_W;
    sb.h = r->h;
    box.x = r->x;
    box.y = r->y;
    box.w = (int16_t)(r->w - UI_SCROLLBAR_W + 1);
    box.h = r->h;
    inner.x = (int16_t)(box.x + 3);
    inner.y = (int16_t)(box.y + 2);
    inner.w = (int16_t)(box.w - 6);
    inner.h = (int16_t)(box.h - 4);

    tv->sb.viewport = inner.h / lh;
    if (tv->sb.viewport < 1) tv->sb.viewport = 1;
    if (tv->sb.step <= 0) tv->sb.step = 1;
    ui_w_scroll_draw_sync(&tv->wscroll, &tv->sb);
    tv->scroll_y = tv->sb.pos * lh;

    a = tv->sel;
    b = tv->cursor;
    if (a > b) { uint16_t t = a; a = b; b = t; }

    preserve = ui_in_preserve_draw();
    if (preserve && g_tv_cache.valid && g_tv_cache.tv == tv &&
        g_tv_cache.w == r->w && g_tv_cache.h == r->h &&
        g_tv_cache.flags == tv->flags) {
        can_inc = 1;
    }

    if (!can_inc) {
        gfx_fill_rect(box.x, box.y, box.w, box.h, GFX_PAT_WHITE);
        gfx_frame_rect(box.x, box.y, box.w, box.h);
    } else if (a == b && g_tv_cache.sel == g_tv_cache.cursor) {
        int32_t dy = g_tv_cache.scroll_y - tv->scroll_y;
        if (dy != 0 && tv->len == g_tv_cache.len &&
            (dy > 0 ? dy : -dy) < inner.h) {
            /* Fast hardware-speed scroll: shift pixels and only redraw exposed strip. */
            gfx_scroll_rect(&inner, 0, (int)dy);
            if (dy > 0) {
                /* Scrolled up: top strip exposed. */
                dirty_l0 = (int)(tv->scroll_y / lh);
                dirty_l1 = dirty_l0 + (int)((dy + lh - 1) / lh);
            } else {
                /* Scrolled down: bottom strip exposed. */
                int vis = (inner.h + lh - 1) / lh;
                dirty_l1 = (int)(tv->scroll_y / lh) + vis;
                dirty_l0 = dirty_l1 - (int)((-dy + lh - 1) / lh) - 1;
                if (dirty_l0 < 0) dirty_l0 = 0;
            }
            clear_below = 0;
        } else if (dy == 0) {
            /* Compute new total lines & caret line in one tight pass (no drawing). */
            int ti = 0, tl = 0, ccl = 0, found_c = 0;
            while (tv->buf && ti <= (int)tv->len) {
                int tn = (ti < (int)tv->len) ? tv_cols_fit_f(f, tv->buf + ti, (int)tv->len - ti, inner.w) : 0;
                if (tn <= 0 && ti < (int)tv->len) tn = 1;
                if (!found_c) {
                    if (ti >= (int)tv->len) {
                        if ((int)tv->cursor == (int)tv->len) { ccl = tl; found_c = 1; }
                    } else if ((int)tv->cursor >= ti && (int)tv->cursor < ti + tn) {
                        ccl = tl; found_c = 1;
                    } else if ((int)tv->cursor == ti + tn && ti + tn == (int)tv->len &&
                               tv->buf[ti + tn - 1] != '\n') {
                        ccl = tl; found_c = 1;
                    }
                }
                if (ti >= (int)tv->len) {
                    tl++;
                    break;
                }
                if (ti + tn >= (int)tv->len && tv->buf[ti + tn - 1] != '\n') {
                    tl++;
                    break;
                }
                ti += tn;
                tl++;
            }
            if (tl < 1) tl = 1;
            {
                int lmin = g_tv_cache.caret_line < ccl ? g_tv_cache.caret_line : ccl;
                int lmax = g_tv_cache.caret_line > ccl ? g_tv_cache.caret_line : ccl;
                if (tv->len == g_tv_cache.len) {
                    dirty_l0 = lmin;
                    dirty_l1 = lmax;
                    clear_below = 0;
                } else if (tl == g_tv_cache.sb_content) {
                    /* Same line count: at most previous line (word-wrap pullback) through lmax. */
                    dirty_l0 = lmin > 0 ? lmin - 1 : 0;
                    dirty_l1 = lmax;
                    clear_below = 0;
                } else {
                    /* Line count changed (Enter / wrap / delete line): redraw from lmin-1 to bottom. */
                    dirty_l0 = lmin > 0 ? lmin - 1 : 0;
                    dirty_l1 = 0x7FFF;
                    clear_below = 1;
                }
                draw_sb = (tl != g_tv_cache.sb_content || tv->sb.pos != g_tv_cache.sb_pos);
            }
        } else {
            gfx_fill_rect(inner.x, inner.y, inner.w, inner.h, GFX_PAT_WHITE);
        }
    } else {
        gfx_fill_rect(inner.x, inner.y, inner.w, inner.h, GFX_PAT_WHITE);
    }

    total_lines = 0;
    if (inner.w > 0 && inner.h > 0 && gfx_push_clip(&inner) == 0) {
        i = 0;
        line = 0;
        y = inner.y - (int)tv->scroll_y;
        while (tv->buf && i <= (int)tv->len) {
            int n = (i < (int)tv->len) ? tv_cols_fit_f(f, tv->buf + i, (int)tv->len - i, inner.w) : 0;
            int draw_n = n;
            int caret_here = 0;
            int ends_nl = 0;
            if (n <= 0 && i < (int)tv->len)
                n = 1;
            if (draw_n > 0 && tv->buf[i + draw_n - 1] == '\n') {
                draw_n--;
                ends_nl = 1;
            }
            if (i >= (int)tv->len)
                caret_here = ((int)tv->cursor == (int)tv->len);
            else if ((int)tv->cursor >= i && (int)tv->cursor < i + n)
                caret_here = 1;
            else if ((int)tv->cursor == i + n && i + n >= (int)tv->len && !ends_nl)
                caret_here = 1;
            if (caret_here)
                cur_caret_line = line;

            if (y + lh >= inner.y && y < inner.y + inner.h &&
                line >= dirty_l0 && line <= dirty_l1) {
                if (can_inc)
                    gfx_fill_rect(inner.x, y, inner.w, lh, GFX_PAT_WHITE);
                if (draw_n > 0)
                    draw_body(inner.x, y, tv->buf + i, draw_n,
                              (tv->flags & UI_W_DISABLED) ? GFX_TEXT_DIM : GFX_TEXT_NORMAL);
                if (a != b) {
                    int s0 = (int)a > i ? (int)a : i;
                    int s1 = (int)b < i + draw_n ? (int)b : i + draw_n;
                    if (s1 > s0) {
                        int x0 = inner.x + tv_measure_f(f, tv->buf + i, s0 - i);
                        int x1 = inner.x + tv_measure_f(f, tv->buf + i, s1 - i);
                        gfx_invert_rect(x0, y, x1 - x0, lh);
                    }
                }
                if ((tv->flags & UI_W_FOCUSED) && tv->caret_on && caret_here) {
                    int coff = (int)tv->cursor - i;
                    int cx;
                    if (coff > draw_n) coff = draw_n;
                    if (coff < 0) coff = 0;
                    cx = inner.x + tv_measure_f(f, tv->buf + i, coff);
                    gfx_vline(cx, y, lh);
                }
            }
            total_lines = line + 1;
            if (i >= (int)tv->len)
                break;
            if (i + n >= (int)tv->len && !ends_nl)
                break;
            i += n;
            line++;
            y += lh;
        }
        /* Clear vacated rows below the last line when total lines shrank. */
        if (can_inc && clear_below) {
            int rem_y = y + lh;
            if (rem_y < inner.y)
                rem_y = inner.y;
            if (rem_y < inner.y + inner.h)
                gfx_fill_rect(inner.x, rem_y, inner.w, inner.y + inner.h - rem_y, GFX_PAT_WHITE);
        }
        gfx_pop_clip();
    }

    if (total_lines < 1)
        total_lines = 1;
    tv->sb.content = total_lines;
    if (draw_sb)
        ui_draw_scrollbar(&sb, &tv->sb);

    g_tv_cache.tv = tv;
    g_tv_cache.w = r->w;
    g_tv_cache.h = r->h;
    g_tv_cache.len = tv->len;
    g_tv_cache.cursor = tv->cursor;
    g_tv_cache.sel = tv->sel;
    g_tv_cache.flags = tv->flags;
    g_tv_cache.scroll_y = tv->scroll_y;
    g_tv_cache.sb_content = tv->sb.content;
    g_tv_cache.sb_pos = tv->sb.pos;
    g_tv_cache.caret_line = (int16_t)cur_caret_line;
    g_tv_cache.caret_on = tv->caret_on;
    g_tv_cache.valid = 1;
}

static int textview_event_impl(const gfx_rect_t *r, ui_textview_t *tv, const ui_event_t *ev)
{
    gfx_rect_t box, sb, inner;
    int lh = tv_line_h();

    if (!r || !tv || !tv->buf || tv->cap < 2 || !ev || (tv->flags & UI_W_DISABLED))
        return 0;

    sb.x = (int16_t)(r->x + r->w - UI_SCROLLBAR_W);
    sb.y = r->y;
    sb.w = UI_SCROLLBAR_W;
    sb.h = r->h;
    box = *r;
    box.w = (int16_t)(r->w - UI_SCROLLBAR_W + 1);
    inner.x = (int16_t)(box.x + 3);
    inner.y = (int16_t)(box.y + 2);
    inner.w = (int16_t)(box.w - 6);
    inner.h = (int16_t)(box.h - 4);

    if (ui_scrollbar_event(&sb, &tv->sb, ev)) {
        tv->scroll_y = tv->sb.pos * lh;
        return 1;
    }
    if (ev->type == UI_EV_MOUSE_WHEEL && pt_in(r, ev->x, ev->y)) {
        int16_t delta = (int16_t)ev->key;
        int32_t step = tv->sb.step > 0 ? tv->sb.step : 1;
        if (delta > 0)
            tv->sb.pos -= step * (int32_t)delta;
        else
            tv->sb.pos += step * (int32_t)(-delta);
        if (tv->sb.pos < 0)
            tv->sb.pos = 0;
        if (tv->sb.content > tv->sb.viewport &&
            tv->sb.pos > tv->sb.content - tv->sb.viewport)
            tv->sb.pos = tv->sb.content - tv->sb.viewport;
        tv->scroll_y = tv->sb.pos * lh;
        return 1;
    }

    if (ev->type == UI_EV_MOUSE_MOVE && pt_in(&box, ev->x, ev->y))
        ui_set_cursor(UI_CURSOR_IBEAM);

    if (ev->type == UI_EV_MOUSE_DOWN && pt_in(&box, ev->x, ev->y)) {
        int idx = tv_index_at(tv, inner.w, ev->x, ev->y, inner.x, inner.y);
        int clicks = txt_next_click_count(tv, ev->x, ev->y);
        if (clicks == 1) {
            tv->cursor = (uint16_t)idx;
            tv->sel = tv->cursor;
            tv->dragging = 1;
        } else if (clicks == 2) {
            txt_select_word(tv->buf, tv->len, (uint16_t)idx, &tv->sel, &tv->cursor);
            tv->dragging = 0;
        } else {
            tv->sel = 0;
            tv->cursor = tv->len;
            tv->dragging = 0;
        }
        tv->flags |= UI_W_FOCUSED;
        tv->caret_on = 1;
        tv_ensure_caret(tv, inner.w, inner.h);
        return 1;
    }
    if (ev->type == UI_EV_MOUSE_MOVE && tv->dragging) {
        tv->cursor = (uint16_t)tv_index_at(tv, inner.w, ev->x, ev->y, inner.x, inner.y);
        tv->caret_on = 1;
        return 1;
    }
    if (ev->type == UI_EV_MOUSE_UP && tv->dragging) {
        tv->dragging = 0;
        return 1;
    }

    if (ev->type != UI_EV_KEY || !(tv->flags & UI_W_FOCUSED))
        return 0;

    /* Reuse single-line editing semantics on the shared buffer fields. */
    {
        ui_textfield_t tf;
        gfx_rect_t fake;
        int rc;
        tf.buf = tv->buf;
        tf.cap = tv->cap;
        tf.len = tv->len;
        tf.cursor = tv->cursor;
        tf.scroll_x = 0;
        tf.placeholder = 0;
        tf.flags = tv->flags;
        tf.caret_on = tv->caret_on;
        tf.pad = 0;
        tf.sel = tv->sel;
        fake.x = inner.x;
        fake.y = inner.y;
        fake.w = 0;
        fake.h = lh;
        if (ev->key == UI_KEY_ENTER || ev->key == '\n') {
            uint16_t a = tf.sel, b = tf.cursor;
            rc = 0;
            if (a > b) { uint16_t t = a; a = b; b = t; }
            if (b > a) {
                kmemmove(tf.buf + a, tf.buf + b, (size_t)(tf.len - b + 1));
                tf.len = (uint16_t)(tf.len - (b - a));
                tf.cursor = a;
            }
            if (tf.len + 1 < tf.cap) {
                kmemmove(tf.buf + tf.cursor + 1, tf.buf + tf.cursor,
                         (size_t)(tf.len - tf.cursor + 1));
                tf.buf[tf.cursor] = '\n';
                tf.cursor++;
                tf.len++;
                tf.sel = tf.cursor;
                rc = 1;
            }
        } else if (ev->key == UI_KEY_UP || ev->key == UI_KEY_DOWN) {
            const crisp_font_t *f = font_acquire(UI_FONT_BODY, UI_FONT_BODY);
            int width = inner.w;
            int i = 0, line = 0, col = 0, target;
            while (i < (int)tf.cursor && i < (int)tf.len) {
                int n = tv_cols_fit_f(f, tf.buf + i, (int)tf.len - i, width);
                if (n <= 0) n = 1;
                if (i + n > (int)tf.cursor) {
                    col = (int)tf.cursor - i;
                    break;
                }
                i += n;
                line++;
            }
            target = line + (ev->key == UI_KEY_DOWN ? 1 : -1);
            if (target < 0) target = 0;
            i = 0;
            line = 0;
            while (i < (int)tf.len) {
                int n = tv_cols_fit_f(f, tf.buf + i, (int)tf.len - i, width);
                if (n <= 0) n = 1;
                if (line == target) {
                    int dest = i + col;
                    if (dest > i + n) dest = i + n;
                    if (dest > 0 && tf.buf[dest - 1] == '\n' && dest > i)
                        dest--;
                    tf.cursor = (uint16_t)dest;
                    break;
                }
                i += n;
                line++;
            }
            if (line < target)
                tf.cursor = tf.len;
            if (!(ev->mods & UI_MOD_SHIFT))
                tf.sel = tf.cursor;
            rc = 1;
        } else {
            rc = textfield_event_impl(&fake, &tf, ev);
        }
        tv->len = tf.len;
        tv->cursor = tf.cursor;
        tv->sel = tf.sel;
        tv->caret_on = tf.caret_on;
        if (rc)
            tv_ensure_caret(tv, inner.w, inner.h);
        return rc;
    }
}

static int textview_event_ad(const gfx_rect_t *r, void *obj,
                             const ui_event_t *ev)
{
    return textview_event_impl(r, (ui_textview_t *)obj, ev);
}

static void textview_redraw_ad(uint16_t win, const gfx_rect_t *r, void *obj,
                               int32_t old_pos, int16_t old_sel)
{
    (void)old_pos;
    (void)old_sel;
    widget_fast_redraw_view(win, r, (ui_textview_t *)obj);
}

int ui_w_textview_event(const gfx_rect_t *r, ui_textview_t *tv, const ui_event_t *ev)
{
    gfx_rect_t sb_r;
    if (!r || !tv || !ev)
        return 0;
    sb_r.x = (int16_t)(r->x + r->w - UI_SCROLLBAR_W);
    sb_r.y = r->y;
    sb_r.w = UI_SCROLLBAR_W;
    sb_r.h = r->h;
    return ui_w_scroll_filter(&tv->wscroll, &tv->sb, r, &sb_r, ev,
                              tv, (int16_t)tv->cursor, 0,
                              textview_event_ad, textview_redraw_ad);
}

/* ---- Table ---- */

static void table_geom(const gfx_rect_t *r, ui_table_t *tb,
                       gfx_rect_t *box_r, gfx_rect_t *sb_r, int *row_h_out, int *head_h_out)
{
    int rh = tb->row_h > 0 ? (int)tb->row_h : 14;
    int hh = tb->headers ? 16 : 0;
    sb_r->x = (int16_t)(r->x + r->w - UI_SCROLLBAR_W);
    sb_r->y = r->y;
    sb_r->w = UI_SCROLLBAR_W;
    sb_r->h = r->h;
    box_r->x = r->x;
    box_r->y = r->y;
    box_r->w = (int16_t)(r->w - UI_SCROLLBAR_W + 1);
    box_r->h = r->h;
    tb->sb.content = tb->rows;
    tb->sb.viewport = (r->h - 4 - hh) / rh;
    if (tb->sb.viewport < 1) tb->sb.viewport = 1;
    if (tb->sb.step <= 0) tb->sb.step = 1;
    if (row_h_out) *row_h_out = rh;
    if (head_h_out) *head_h_out = hh;
}

static void table_draw_sort_arrow(int x, int y, int desc)
{
    /* Crisp 5x3 monochrome triangle indicator */
    if (desc) {
        gfx_hline(x, y, 5);
        gfx_hline(x + 1, y + 1, 3);
        gfx_hline(x + 2, y + 2, 1);
    } else {
        gfx_hline(x + 2, y, 1);
        gfx_hline(x + 1, y + 1, 3);
        gfx_hline(x, y + 2, 5);
    }
}

#define TABLE_COL_MIN 32
#define TABLE_DIV_GRAB 3

static int table_has_widths(const ui_table_t *tb, int cols)
{
    int c;
    if (!tb)
        return 0;
    for (c = 0; c < cols; c++) {
        if (tb->col_w[c] > 0)
            return 1;
    }
    return 0;
}

static void table_col_widths(const gfx_rect_t *box, ui_table_t *tb, int cols, int *ws)
{
    int inner = box->w - 4;
    int c, sum = 0, cw;

    if (inner < cols)
        inner = cols;
    if (!table_has_widths(tb, cols)) {
        cw = inner / cols;
        if (cw < 1)
            cw = 1;
        for (c = 0; c < cols; c++)
            ws[c] = (c == cols - 1) ? (inner - cw * (cols - 1)) : cw;
        return;
    }
    for (c = 1; c < cols; c++) {
        ws[c] = tb->col_w[c] > 0 ? (int)tb->col_w[c] : TABLE_COL_MIN;
        if (ws[c] < TABLE_COL_MIN)
            ws[c] = TABLE_COL_MIN;
        sum += ws[c];
    }
    if (cols == 1) {
        ws[0] = inner;
        return;
    }
    ws[0] = inner - sum;
    if (ws[0] < TABLE_COL_MIN) {
        int need = TABLE_COL_MIN - ws[0];
        ws[0] = TABLE_COL_MIN;
        for (c = cols - 1; c >= 1 && need > 0; c--) {
            int spare = ws[c] - TABLE_COL_MIN;
            if (spare > need)
                spare = need;
            ws[c] -= spare;
            need -= spare;
        }
    }
}

static int table_col_at(const gfx_rect_t *box, const int *ws, int cols, int x)
{
    int c, cx = box->x + 2;
    for (c = 0; c < cols; c++) {
        if (x < cx + ws[c] || c == cols - 1)
            return c;
        cx += ws[c];
    }
    return cols - 1;
}

static int table_div_at(const gfx_rect_t *box, const int *ws, int cols, int x)
{
    int c, cx = box->x + 2;
    if (cols < 2)
        return -1;
    for (c = 0; c < cols - 1; c++) {
        int dx;
        cx += ws[c];
        dx = x - cx;
        if (dx < 0)
            dx = -dx;
        if (dx <= TABLE_DIV_GRAB)
            return c;
    }
    return -1;
}

static int table_div_x(const gfx_rect_t *box, const int *ws, int div)
{
    int c, cx = box->x + 2;
    for (c = 0; c <= div; c++)
        cx += ws[c];
    return cx;
}

static void table_show_resize_line(uint16_t win, const gfx_rect_t *box, int x)
{
    gfx_rect_t line;
    line.x = (int16_t)x;
    line.y = box->y;
    line.w = 1;
    line.h = box->h;
    ui_outline_show((int)win, &line);
}

static void table_apply_resize(ui_table_t *tb, const gfx_rect_t *box, int cols, int preview_x)
{
    int ws[UI_TABLE_COLS_MAX];
    int div = tb->resize_div;
    int left, pair_w, new_w, i;

    table_col_widths(box, tb, cols, ws);
    if (div < 0 || div >= cols - 1)
        return;
    left = box->x + 2;
    for (i = 0; i < div; i++)
        left += ws[i];
    pair_w = ws[div] + ws[div + 1];
    new_w = preview_x - left;
    if (new_w < TABLE_COL_MIN)
        new_w = TABLE_COL_MIN;
    if (new_w > pair_w - TABLE_COL_MIN)
        new_w = pair_w - TABLE_COL_MIN;
    if (new_w < TABLE_COL_MIN)
        new_w = TABLE_COL_MIN;
    ws[div] = new_w;
    ws[div + 1] = pair_w - new_w;
    if (ws[div + 1] < TABLE_COL_MIN)
        ws[div + 1] = TABLE_COL_MIN;
    for (i = 0; i < cols; i++)
        tb->col_w[i] = (int16_t)ws[i];
}

static void table_draw_rows(const gfx_rect_t *inner, ui_table_t *tb, int rh,
                            int cols, const int *ws, int y0, int y1)
{
    int fh = body_font_h();
    int i, c, y;

    if (!inner || !tb || !ws || inner->w <= 0 || inner->h <= 0)
        return;
    if (gfx_push_clip(inner) != 0)
        return;
    y = inner->y;
    for (i = (int)tb->sb.pos; i < (int)tb->rows && y < inner->y + inner->h; i++, y += rh) {
        int sel = (i == (int)tb->selected);
        int cx = inner->x;
        if (y + rh <= y0 || y >= y1)
            continue;
        if (sel)
            gfx_fill_rect(inner->x, y, inner->w, rh, GFX_PAT_BLACK);
        else
            gfx_fill_rect(inner->x, y, inner->w, rh, GFX_PAT_WHITE);
        for (c = 0; c < cols; c++) {
            const char *cell = 0;
            gfx_rect_t clip;
            if (tb->cells)
                cell = tb->cells[i * tb->cols + c];
            clip.x = (int16_t)cx;
            clip.y = (int16_t)y;
            clip.w = (int16_t)(ws[c] - 2);
            clip.h = (int16_t)rh;
            if (cell && clip.w > 0 && gfx_push_clip(&clip) == 0) {
                draw_body(cx + 2, y + (rh - fh) / 2, cell, -1,
                          sel ? GFX_TEXT_INVERT : GFX_TEXT_NORMAL);
                gfx_pop_clip();
            }
            cx += ws[c];
        }
    }
    gfx_pop_clip();
}

void ui_w_table_draw(const gfx_rect_t *r, ui_table_t *tb)
{
    gfx_rect_t box, sb, inner;
    int rh, hh, c, cols, cx;
    int ws[UI_TABLE_COLS_MAX];
    int fh = body_font_h();
    int sortable;

    if (!r || !tb || r->w < UI_SCROLLBAR_W + 16 || r->h < 24)
        return;
    table_geom(r, tb, &box, &sb, &rh, &hh);
    cols = tb->cols;
    if (cols < 1) cols = 1;
    if (cols > UI_TABLE_COLS_MAX) cols = UI_TABLE_COLS_MAX;
    table_col_widths(&box, tb, cols, ws);
    ui_w_scroll_draw_sync(&tb->wscroll, &tb->sb);
    sortable = (tb->flags & UI_W_SORTABLE) != 0;

    gfx_box(box.x, box.y, box.w, box.h, GFX_BOX_FRAME, GFX_PAT_WHITE);
    if (hh) {
        gfx_fill_rect(box.x + 1, box.y + 1, box.w - 2, hh - 1, GFX_PAT_WHITE);
        gfx_hline(box.x, box.y + hh, box.w);
        cx = box.x + 2;
        for (c = 0; c < cols; c++) {
            int col_w = ws[c];
            int is_sort = (sortable && tb->sort_col == (int8_t)c);
            gfx_rect_t hclip;
            if (c > 0)
                gfx_vline(cx - 1, box.y + 2, hh - 3);
            hclip.x = (int16_t)cx;
            hclip.y = (int16_t)(box.y + 1);
            hclip.w = (int16_t)(col_w - 2);
            hclip.h = (int16_t)(hh - 1);
            if (hclip.w > 0 && gfx_push_clip(&hclip) == 0) {
                if (tb->headers && tb->headers[c]) {
                    int tw = measure_body(tb->headers[c], -1, GFX_TEXT_BOLD);
                    draw_body(cx + 2, box.y + (hh - fh) / 2, tb->headers[c], -1, GFX_TEXT_BOLD);
                    if (is_sort) {
                        int ax = cx + 2 + tw + 4;
                        if (ax + 5 <= cx + col_w - 2)
                            table_draw_sort_arrow(ax, box.y + (hh - 3) / 2, tb->sort_desc ? 1 : 0);
                    }
                }
                gfx_pop_clip();
            }
            if (is_sort)
                gfx_hline(cx - (c > 0 ? 0 : 1), box.y + hh - 1, col_w + (c > 0 ? 0 : 1));
            cx += col_w;
        }
    }

    inner.x = (int16_t)(box.x + 2);
    inner.y = (int16_t)(box.y + 2 + hh);
    inner.w = (int16_t)(box.w - 4);
    inner.h = (int16_t)(box.h - 4 - hh);
    table_draw_rows(&inner, tb, rh, cols, ws, inner.y, inner.y + inner.h);
    ui_draw_scrollbar(&sb, &tb->sb);
    if ((tb->flags & UI_W_FOCUSED) && !(tb->flags & UI_W_DISABLED))
        ui_w_focus_ring(r);
}

static int table_event_impl(const gfx_rect_t *r, ui_table_t *tb, const ui_event_t *ev)
{
    gfx_rect_t box, sb;
    int rh, hh, cols;
    int ws[UI_TABLE_COLS_MAX];
    int custom;

    if (!r || !tb || !ev || (tb->flags & UI_W_DISABLED))
        return 0;
    table_geom(r, tb, &box, &sb, &rh, &hh);
    cols = tb->cols;
    if (cols < 1) cols = 1;
    if (cols > UI_TABLE_COLS_MAX) cols = UI_TABLE_COLS_MAX;
    table_col_widths(&box, tb, cols, ws);
    custom = table_has_widths(tb, cols);

    if (tb->resize_on) {
        if (ev->type == UI_EV_MOUSE_MOVE || ev->type == UI_EV_MOUSE_DOWN) {
            int div = tb->resize_div;
            int left = box.x + 2;
            int i, pair_w, min_x, max_x, x;
            for (i = 0; i < div; i++)
                left += ws[i];
            pair_w = (div >= 0 && div < cols - 1) ? (ws[div] + ws[div + 1]) : (TABLE_COL_MIN * 2);
            min_x = left + TABLE_COL_MIN;
            max_x = left + pair_w - TABLE_COL_MIN;
            if (max_x < min_x)
                max_x = min_x;
            x = ev->x;
            if (x < min_x) x = min_x;
            if (x > max_x) x = max_x;
            tb->resize_x = (int16_t)x;
            table_show_resize_line(ev->win, &box, x);
            ui_set_cursor(UI_CURSOR_RESIZE_H);
            return UI_TABLE_EV_RESIZING;
        }
        if (ev->type == UI_EV_MOUSE_UP) {
            ui_outline_hide();
            table_apply_resize(tb, &box, cols, tb->resize_x);
            tb->resize_on = 0;
            tb->resize_div = -1;
            ui_capture_release();
            return UI_TABLE_EV_RESIZE;
        }
        return UI_TABLE_EV_RESIZING;
    }

    if (ui_scrollbar_event(&sb, &tb->sb, ev))
        return 1;
    if (ev->type == UI_EV_MOUSE_WHEEL && pt_in(r, ev->x, ev->y)) {
        int16_t delta = (int16_t)ev->key;
        int32_t step = tb->sb.step > 0 ? tb->sb.step : 1;
        if (delta > 0)
            tb->sb.pos -= step * (int32_t)delta;
        else
            tb->sb.pos += step * (int32_t)(-delta);
        if (tb->sb.pos < 0)
            tb->sb.pos = 0;
        if (tb->sb.content > tb->sb.viewport &&
            tb->sb.pos > tb->sb.content - tb->sb.viewport)
            tb->sb.pos = tb->sb.content - tb->sb.viewport;
        return 1;
    }
    if (hh && pt_in(&box, ev->x, ev->y) && ev->y < box.y + hh) {
        int div = custom ? table_div_at(&box, ws, cols, ev->x) : -1;
        if (ev->type == UI_EV_CONTEXT)
            return UI_TABLE_EV_HEADER;
        if (ev->type == UI_EV_MOUSE_MOVE) {
            if (div >= 0)
                ui_set_cursor(UI_CURSOR_RESIZE_H);
            else if (tb->flags & UI_W_SORTABLE)
                ui_set_cursor(UI_CURSOR_HAND);
            return 0;
        }
        if (ev->type == UI_EV_MOUSE_DOWN && div >= 0) {
            tb->resize_on = 1;
            tb->resize_div = (int8_t)div;
            tb->resize_x = (int16_t)table_div_x(&box, ws, div);
            ui_capture_set((int)ev->win);
            table_show_resize_line(ev->win, &box, tb->resize_x);
            ui_set_cursor(UI_CURSOR_RESIZE_H);
            return UI_TABLE_EV_RESIZING;
        }
        if (ev->type == UI_EV_MOUSE_DOWN && (tb->flags & UI_W_SORTABLE)) {
            int col = table_col_at(&box, ws, cols, ev->x);
            if (tb->sort_col == (int8_t)col) {
                tb->sort_desc = tb->sort_desc ? 0 : 1;
            } else {
                tb->sort_col = (int8_t)col;
                tb->sort_desc = (tb->sort_desc_mask & (uint8_t)(1U << col)) ? 1 : 0;
            }
            return UI_TABLE_EV_SORT;
        }
    }

    if ((ev->type == UI_EV_MOUSE_DOWN || ev->type == UI_EV_DOUBLE_CLICK) &&
        pt_in(&box, ev->x, ev->y) && ev->y >= box.y + hh) {
        int row = ((int)ev->y - (box.y + 2 + hh)) / rh;
        int idx = (int)tb->sb.pos + row;
        if (idx >= 0 && idx < (int)tb->rows) {
            tb->selected = (int16_t)idx;
            return (ev->type == UI_EV_DOUBLE_CLICK) ? 2 : 1;
        }
    }
    if (ev->type == UI_EV_KEY && (tb->flags & UI_W_FOCUSED) && tb->rows > 0) {
        if (ev->key == UI_KEY_UP && tb->selected > 0) {
            tb->selected--;
            return 1;
        }
        if (ev->key == UI_KEY_DOWN && tb->selected + 1 < tb->rows) {
            tb->selected++;
            return 1;
        }
        if (ev->key == UI_KEY_ENTER || ev->key == '\n')
            return 2;
    }
    return 0;
}

static void widget_fast_redraw_table(uint16_t win, const gfx_rect_t *r, ui_table_t *tb,
                                     int32_t old_pos, int16_t old_sel)
{
    gfx_rect_t box, sb, inner, strip;
    int rh, hh, cols, drows, dy, ady;
    int ws[UI_TABLE_COLS_MAX];
    int y0, y1;

    if (!r || !tb || r->w < UI_SCROLLBAR_W + 16 || r->h < 24)
        return;
    if (widget_fast_begin(win, r) != 0)
        return;

    table_geom(r, tb, &box, &sb, &rh, &hh);
    cols = tb->cols;
    if (cols < 1) cols = 1;
    if (cols > UI_TABLE_COLS_MAX) cols = UI_TABLE_COLS_MAX;
    table_col_widths(&box, tb, cols, ws);
    inner.x = (int16_t)(box.x + 2);
    inner.y = (int16_t)(box.y + 2 + hh);
    inner.w = (int16_t)(box.w - 4);
    inner.h = (int16_t)(box.h - 4 - hh);
    drows = (int)(tb->sb.pos - old_pos);
    ady = drows < 0 ? -drows : drows;
    dy = ady * rh;

    if (drows != 0 && old_sel == tb->selected && inner.w > 0 && inner.h > 0 &&
        dy > 0 && dy < inner.h) {
        gfx_scroll_rect(&inner, 0, -drows * rh);
        strip = inner;
        if (drows > 0) {
            strip.y = (int16_t)(inner.y + inner.h - dy);
            strip.h = (int16_t)dy;
        } else {
            strip.h = (int16_t)dy;
        }
        gfx_fill_rect(strip.x, strip.y, strip.w, strip.h, GFX_PAT_WHITE);
        y0 = strip.y;
        y1 = strip.y + strip.h;
        if (y0 < inner.y)
            y0 = inner.y;
        if (y1 > inner.y + inner.h)
            y1 = inner.y + inner.h;
        table_draw_rows(&inner, tb, rh, cols, ws, y0, y1);
        if (inner.h > rh)
            table_draw_rows(&inner, tb, rh, cols, ws, inner.y + inner.h - rh,
                            inner.y + inner.h);
        ui_draw_scrollbar(&sb, &tb->sb);
        if ((tb->flags & UI_W_FOCUSED) && !(tb->flags & UI_W_DISABLED))
            ui_w_focus_ring(r);
    } else {
        ui_w_table_draw(r, tb);
    }
    ui_win_end_draw();
}

static int table_event_ad(const gfx_rect_t *r, void *obj, const ui_event_t *ev)
{
    return table_event_impl(r, (ui_table_t *)obj, ev);
}

static void table_redraw_ad(uint16_t win, const gfx_rect_t *r, void *obj,
                            int32_t old_pos, int16_t old_sel)
{
    widget_fast_redraw_table(win, r, (ui_table_t *)obj, old_pos, old_sel);
}

int ui_w_table_event(const gfx_rect_t *r, ui_table_t *tb, const ui_event_t *ev)
{
    gfx_rect_t box_r, sb_r;
    int rh, hh;
    if (!r || !tb || !ev)
        return 0;
    table_geom(r, tb, &box_r, &sb_r, &rh, &hh);
    return ui_w_scroll_filter(&tb->wscroll, &tb->sb, r, &sb_r, ev,
                              tb, tb->selected,
                              (uint16_t)((1U << UI_TABLE_EV_RESIZING) |
                                         (1U << UI_TABLE_EV_HEADER)),
                              table_event_ad, table_redraw_ad);
}

/* ---- Terminal (VT100 cell grid, Terminus 8x14) ---- */

#define TERM_FONT   GFX_FONT_TERMINUS_14
#define TERM_CW     8
#define TERM_CH     14

int ui_w_term_fit(const gfx_rect_t *r, int *cols, int *rows)
{
    int c, rw;
    if (!r)
        return -1;
    c = r->w / TERM_CW;
    rw = r->h / TERM_CH;
    if (c < 8) c = 8;
    if (rw < 4) rw = 4;
    if (c > UI_TERM_MAX_COLS) c = UI_TERM_MAX_COLS;
    if (rw > UI_TERM_MAX_ROWS) rw = UI_TERM_MAX_ROWS;
    if (cols) *cols = c;
    if (rows) *rows = rw;
    return 0;
}

void ui_w_term_reset(ui_term_t *t, int cols, int rows)
{
    int r, c;
    if (!t)
        return;
    if (cols < 8) cols = 8;
    if (rows < 4) rows = 4;
    if (cols > UI_TERM_MAX_COLS) cols = UI_TERM_MAX_COLS;
    if (rows > UI_TERM_MAX_ROWS) rows = UI_TERM_MAX_ROWS;
    t->cols = (int16_t)cols;
    t->rows = (int16_t)rows;
    t->cx = 0;
    t->cy = 0;
    t->reverse = 0;
    t->cursor_on = 1;
    t->esc = 0;
    t->esc_n = 0;
    t->scroll_lines = 0;
    t->drawn_cursor_on = 0;
    t->drawn = 0;
    t->full_dirty = 1;
    t->dirty_r0 = 0;
    t->dirty_r1 = (uint8_t)(rows - 1);
    t->drawn_cx = 0;
    t->drawn_cy = 0;
    for (r = 0; r < UI_TERM_MAX_ROWS; r++) {
        for (c = 0; c < UI_TERM_MAX_COLS; c++) {
            t->cells[r][c] = ' ';
            t->rev[r][c] = 0;
        }
    }
}

static void term_mark_row(ui_term_t *t, int row)
{
    if (!t || t->full_dirty)
        return;
    if (row < 0)
        row = 0;
    if (row >= t->rows)
        row = t->rows - 1;
    if (t->dirty_r1 < t->dirty_r0) {
        t->dirty_r0 = (uint8_t)row;
        t->dirty_r1 = (uint8_t)row;
        return;
    }
    if (row < t->dirty_r0)
        t->dirty_r0 = (uint8_t)row;
    if (row > t->dirty_r1)
        t->dirty_r1 = (uint8_t)row;
}

static void term_scroll(ui_term_t *t)
{
    int r;
    for (r = 1; r < t->rows; r++) {
        kmemcpy(t->cells[r - 1], t->cells[r], (size_t)t->cols);
        kmemcpy(t->rev[r - 1], t->rev[r], (size_t)t->cols);
    }
    kmemset(t->cells[t->rows - 1], ' ', (size_t)t->cols);
    kmemset(t->rev[t->rows - 1], 0, (size_t)t->cols);

    if (t->drawn && !t->full_dirty) {
        if (t->scroll_lines + 1 < t->rows) {
            t->scroll_lines++;
            if (t->drawn_cy >= 0)
                t->drawn_cy--;
            if (t->dirty_r0 <= t->dirty_r1) {
                if (t->dirty_r0 > 0)
                    t->dirty_r0--;
                if (t->dirty_r1 > 0)
                    t->dirty_r1--;
            }
            term_mark_row(t, t->rows - 1);
            return;
        }
    }
    t->scroll_lines = 0;
    t->full_dirty = 1;
}

static void term_putc(ui_term_t *t, uint8_t ch)
{
    if (t->cx >= t->cols) {
        t->cx = 0;
        t->cy++;
    }
    if (t->cy >= t->rows) {
        term_scroll(t);
        t->cy = (int16_t)(t->rows - 1);
    }
    t->cells[t->cy][t->cx] = ch;
    t->rev[t->cy][t->cx] = t->reverse;
    term_mark_row(t, t->cy);
    t->cx++;
}

static void term_csi(ui_term_t *t, uint8_t cmd)
{
    int n = t->esc_n > 0 ? t->esc_p[0] : 0;
    int m = t->esc_n > 1 ? t->esc_p[1] : 0;
    int r, c;
    if (cmd == 'H' || cmd == 'f') {
        int row = (n > 0 ? n : 1) - 1;
        int col = (m > 0 ? m : 1) - 1;
        if (row < 0) row = 0;
        if (col < 0) col = 0;
        if (row >= t->rows) row = t->rows - 1;
        if (col >= t->cols) col = t->cols - 1;
        t->cy = (int16_t)row;
        t->cx = (int16_t)col;
        term_mark_row(t, t->cy);
    } else if (cmd == 'A') {
        term_mark_row(t, t->cy);
        t->cy = (int16_t)(t->cy - (n > 0 ? n : 1));
        if (t->cy < 0) t->cy = 0;
        term_mark_row(t, t->cy);
    } else if (cmd == 'B') {
        term_mark_row(t, t->cy);
        t->cy = (int16_t)(t->cy + (n > 0 ? n : 1));
        if (t->cy >= t->rows) t->cy = (int16_t)(t->rows - 1);
        term_mark_row(t, t->cy);
    } else if (cmd == 'C') {
        t->cx = (int16_t)(t->cx + (n > 0 ? n : 1));
        if (t->cx >= t->cols) t->cx = (int16_t)(t->cols - 1);
        term_mark_row(t, t->cy);
    } else if (cmd == 'D') {
        t->cx = (int16_t)(t->cx - (n > 0 ? n : 1));
        if (t->cx < 0) t->cx = 0;
        term_mark_row(t, t->cy);
    } else if (cmd == 'J') {
        for (r = 0; r < t->rows; r++)
            for (c = 0; c < t->cols; c++) {
                t->cells[r][c] = ' ';
                t->rev[r][c] = 0;
            }
        t->cx = 0;
        t->cy = 0;
        t->full_dirty = 1;
    } else if (cmd == 'K') {
        for (c = t->cx; c < t->cols; c++) {
            t->cells[t->cy][c] = ' ';
            t->rev[t->cy][c] = 0;
        }
        term_mark_row(t, t->cy);
    } else if (cmd == 'm') {
        if (n == 7)
            t->reverse = 1;
        else
            t->reverse = 0;
    } else if (cmd == 'l' && n == 25) {
        t->cursor_on = 0;
        term_mark_row(t, t->cy);
    } else if (cmd == 'h' && n == 25) {
        t->cursor_on = 1;
        term_mark_row(t, t->cy);
    } else if (cmd == 'q') {
        /* DECSCUSR: 3/4 = underline cursor, 0/1/2 = block cursor */
        if (n == 3 || n == 4)
            t->flags |= 0x0001U;
        else
            t->flags &= (uint16_t)~0x0001U;
        term_mark_row(t, t->cy);
    }
}

void ui_w_term_feed(ui_term_t *t, const char *buf, int len)
{
    int i;
    if (!t || !buf || len <= 0)
        return;
    for (i = 0; i < len; i++) {
        uint8_t ch = (uint8_t)buf[i];
        if (t->esc == 1) {
            if (ch == '[') {
                t->esc = 2;
                t->esc_n = 0;
                t->esc_p[0] = t->esc_p[1] = t->esc_p[2] = t->esc_p[3] = 0;
            } else {
                t->esc = 0;
            }
            continue;
        }
        if (t->esc == 2) {
            if (ch == '?' || ch == ' ')
                continue;
            if (ch >= '0' && ch <= '9') {
                if (t->esc_n == 0)
                    t->esc_n = 1;
                if (t->esc_n <= 4)
                    t->esc_p[t->esc_n - 1] = (int16_t)(t->esc_p[t->esc_n - 1] * 10 + (ch - '0'));
                continue;
            }
            if (ch == ';') {
                if (t->esc_n < 4)
                    t->esc_n++;
                continue;
            }
            term_csi(t, ch);
            t->esc = 0;
            continue;
        }
        if (ch == 0x1b) {
            t->esc = 1;
            continue;
        }
        if (ch == '\r') {
            term_mark_row(t, t->cy);
            t->cx = 0;
            continue;
        }
        if (ch == '\n') {
            /* Match the console: LF returns to column 0 and advances a row. */
            term_mark_row(t, t->cy);
            t->cx = 0;
            t->cy++;
            if (t->cy >= t->rows) {
                term_scroll(t);
                t->cy = (int16_t)(t->rows - 1);
            }
            term_mark_row(t, t->cy);
            continue;
        }
        if (ch == '\b' || ch == 0x7f) {
            if (t->cx > 0) {
                t->cx--;
                t->cells[t->cy][t->cx] = ' ';
                t->rev[t->cy][t->cx] = 0;
            }
            term_mark_row(t, t->cy);
            continue;
        }
        if (ch == '\t') {
            t->cx = (int16_t)((t->cx + 8) & ~7);
            if (t->cx >= t->cols)
                t->cx = (int16_t)(t->cols - 1);
            term_mark_row(t, t->cy);
            continue;
        }
        if (ch < 0x20)
            continue;
        if (ch > 0x7e)
            ch = '?';
        term_putc(t, ch);
    }
}

static void term_draw_row(const gfx_rect_t *r, ui_term_t *t, int row)
{
    int col = 0;
    int last_col = -1;
    int ry = r->y + row * TERM_CH;
    int c;

    /* Find the rightmost non-blank/styled/cursor cell so empty tails use one
     * fast ASM fill instead of blitting dozens of space glyphs. */
    for (c = t->cols - 1; c >= 0; c--) {
        if (t->cells[row][c] != ' ' || t->rev[row][c] ||
            (t->cursor_on && row == t->cy && c == t->cx)) {
            last_col = c;
            break;
        }
    }

    while (col <= last_col) {
        char s[UI_TERM_MAX_COLS + 1];
        gfx_text_req_t req;
        int start = col;
        int n = 0;
        int rev = t->rev[row][col] ? 1 : 0;
        int cur = (t->cursor_on && row == t->cy && col == t->cx) ? 1 : 0;
        uint32_t style;

        /* Draw same-attribute runs opaquely in a single pass. */
        while (col <= last_col && n < UI_TERM_MAX_COLS) {
            int cell_rev = t->rev[row][col] ? 1 : 0;
            int cell_cur = (t->cursor_on && row == t->cy && col == t->cx) ? 1 : 0;
            uint8_t ch;
            if (cell_rev != rev || cell_cur != cur)
                break;
            ch = t->cells[row][col];
            s[n++] = (ch >= 32 && ch < 127) ? (char)ch : ' ';
            col++;
            if (cur)
                break;
        }
        s[n] = '\0';
        {
            int cur_underline = (cur && (t->flags & 0x0001U)) ? 1 : 0;
            int inv = cur_underline ? rev : (rev ^ cur);
            style = inv ? (GFX_TEXT_INVERT | GFX_TEXT_OPAQUE) : GFX_TEXT_OPAQUE;
            req.x = (int16_t)(r->x + start * TERM_CW);
            req.y = (int16_t)ry;
            req.font_id = TERM_FONT;
            req.len = (int16_t)n;
            req.style = style;
            req.text = s;
            gfx_draw_text_ex(&req);
            if (cur_underline) {
                gfx_fill_rect(req.x, ry + TERM_CH - 2, TERM_CW, 2,
                              rev ? GFX_PAT_WHITE : GFX_PAT_BLACK);
            }
        }
    }

    {
        int fill_x = r->x + (last_col + 1) * TERM_CW;
        int fill_w = (r->x + r->w) - fill_x;
        if (fill_w > 0)
            gfx_fill_rect(fill_x, ry, fill_w, TERM_CH, GFX_PAT_WHITE);
    }
}

void ui_w_term_draw(const gfx_rect_t *r, ui_term_t *t)
{
    int row, r0, r1;
    int preserve;
    if (!r || !t || t->cols <= 0 || t->rows <= 0)
        return;

    preserve = ui_in_preserve_draw();
    if (!preserve || !t->drawn || t->full_dirty) {
        r0 = 0;
        r1 = t->rows - 1;
        for (row = r0; row <= r1; row++)
            term_draw_row(r, t, row);
        if (r->h > t->rows * TERM_CH)
            gfx_fill_rect(r->x, r->y + t->rows * TERM_CH,
                          r->w, r->h - t->rows * TERM_CH, GFX_PAT_WHITE);
    } else {
        if (t->scroll_lines > 0) {
            gfx_rect_t grid;
            grid.x = r->x;
            grid.y = r->y;
            grid.w = r->w;
            grid.h = (int16_t)(t->rows * TERM_CH);
            if (t->drawn_cy >= 0 && t->drawn_cy < t->rows)
                term_mark_row(t, t->drawn_cy);
            gfx_scroll_rect(&grid, 0, -(int)t->scroll_lines * TERM_CH);
            term_mark_row(t, t->rows - (int)t->scroll_lines);
            term_mark_row(t, t->rows - 1);
        }
        if (t->drawn_cx != t->cx || t->drawn_cy != t->cy ||
            t->drawn_cursor_on != t->cursor_on) {
            if (t->drawn_cy >= 0 && t->drawn_cy < t->rows)
                term_mark_row(t, t->drawn_cy);
            term_mark_row(t, t->cy);
        }
        if (t->dirty_r0 <= t->dirty_r1) {
            r0 = t->dirty_r0;
            r1 = t->dirty_r1;
            if (r0 < 0) r0 = 0;
            if (r1 >= t->rows) r1 = t->rows - 1;
            for (row = r0; row <= r1; row++)
                term_draw_row(r, t, row);
        }
    }

    t->drawn = 1;
    t->full_dirty = 0;
    t->scroll_lines = 0;
    t->dirty_r0 = 1;
    t->dirty_r1 = 0;
    t->drawn_cx = t->cx;
    t->drawn_cy = t->cy;
    t->drawn_cursor_on = t->cursor_on;
}

int ui_w_term_key(ui_term_t *t, uint16_t key, uint16_t mods, char *out, int cap)
{
    (void)t;
    if (!out || cap < 1)
        return 0;
    if (key == UI_KEY_ENTER || key == '\n' || key == '\r') {
        out[0] = '\r';
        return 1;
    }
    if (key == UI_KEY_BACK || key == 127) {
        out[0] = 0x7f;
        return 1;
    }
    if (key == UI_KEY_TAB) {
        out[0] = '\t';
        return 1;
    }
    if (key == UI_KEY_ESC) {
        out[0] = 0x1b;
        return 1;
    }
    if (cap >= 3 && key == UI_KEY_UP) {
        out[0] = 0x1b; out[1] = '['; out[2] = 'A';
        return 3;
    }
    if (cap >= 3 && key == UI_KEY_DOWN) {
        out[0] = 0x1b; out[1] = '['; out[2] = 'B';
        return 3;
    }
    if (cap >= 3 && key == UI_KEY_RIGHT) {
        out[0] = 0x1b; out[1] = '['; out[2] = 'C';
        return 3;
    }
    if (cap >= 3 && key == UI_KEY_LEFT) {
        out[0] = 0x1b; out[1] = '['; out[2] = 'D';
        return 3;
    }
    if (cap >= 3 && key == UI_KEY_HOME) {
        out[0] = 0x1b; out[1] = '['; out[2] = 'H';
        return 3;
    }
    if (cap >= 3 && key == UI_KEY_END) {
        out[0] = 0x1b; out[1] = '['; out[2] = 'F';
        return 3;
    }
    if (cap >= 4 && key == UI_KEY_DEL) {
        out[0] = 0x1b; out[1] = '['; out[2] = '3'; out[3] = '~';
        return 4;
    }
    if (cap >= 4 && key == UI_KEY_PGUP) {
        out[0] = 0x1b; out[1] = '['; out[2] = '5'; out[3] = '~';
        return 4;
    }
    if (cap >= 4 && key == UI_KEY_PGDN) {
        out[0] = 0x1b; out[1] = '['; out[2] = '6'; out[3] = '~';
        return 4;
    }
    if ((mods & UI_MOD_CTRL) && key >= 'a' && key <= 'z') {
        out[0] = (char)(key - 'a' + 1);
        return 1;
    }
    if ((mods & UI_MOD_CTRL) && key >= 'A' && key <= 'Z') {
        out[0] = (char)(key - 'A' + 1);
        return 1;
    }
    /* emit_gui_key() already folds Ctrl+A..Z into 0x01..0x1A */
    if (key >= 0x01 && key <= 0x1a) {
        out[0] = (char)key;
        return 1;
    }
    if (key >= 0x20 && key < 0x7f) {
        out[0] = (char)key;
        return 1;
    }
    return 0;
}
