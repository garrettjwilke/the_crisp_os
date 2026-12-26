/*
 * icon_libc.c — Crisp OS 1-bit UI glyph & icon button helpers (libcrisp.a)
 *
 * Apps include the generated "crisp_ui_icons.h" and pass &crisp_icon_<name>
 * here. Because crisp_ui_icons.h declares every icon `static const` and apps
 * link with --gc-sections, only the glyphs an app actually uses are linked.
 */
#include <stddef.h>
#include <string.h>
#include "crisp_gui.h"

/* 16x16 50% checkerboard mask used to dim disabled icons (classic Mac style) */
static const uint8_t g_dim_bits[32] = {
    0xaa, 0xaa, 0x55, 0x55, 0xaa, 0xaa, 0x55, 0x55,
    0xaa, 0xaa, 0x55, 0x55, 0xaa, 0xaa, 0x55, 0x55,
    0xaa, 0xaa, 0x55, 0x55, 0xaa, 0xaa, 0x55, 0x55,
    0xaa, 0xaa, 0x55, 0x55, 0xaa, 0xaa, 0x55, 0x55
};

static void dim_rect(int x, int y, int w, int h)
{
    int cy, cx;
    gfx_bitblt_req_t req;

    req.src = g_dim_bits;
    req.src_stride = 2;
    req.sx = 0;
    req.sy = 0;
    req.mode = GFX_BLIT_BIC;

    for (cy = y; cy < y + h; cy += 16) {
        int bh = y + h - cy;
        if (bh > 16) bh = 16;
        for (cx = x; cx < x + w; cx += 16) {
            int bw = x + w - cx;
            if (bw > 16) bw = 16;
            req.dx = (int16_t)cx;
            req.dy = (int16_t)cy;
            req.w = (int16_t)bw;
            req.h = (int16_t)bh;
            gfx_bitblt(&req);
        }
    }
}

void ui_draw_glyph(int x, int y, const gfx_icon_t *ic, int inverted)
{
    gfx_bitblt_req_t req;

    if (!ic || !ic->bits || ic->w == 0 || ic->h == 0 || ic->stride == 0)
        return;

    req.src = ic->bits;
    req.src_stride = ic->stride;
    req.sx = 0;
    req.sy = 0;
    req.dx = (int16_t)x;
    req.dy = (int16_t)y;
    req.w = (int16_t)ic->w;
    req.h = (int16_t)ic->h;
    req.mode = inverted ? GFX_BLIT_BIC : GFX_BLIT_OR;
    gfx_bitblt(&req);
}

void ui_draw_icon_button(const gfx_rect_t *r, const gfx_icon_t *ic, uint32_t flags)
{
    int disabled, inv;

    if (!r || r->w <= 0 || r->h <= 0)
        return;

    disabled = (flags & UI_BUTTON_DISABLED) != 0;
    inv = !disabled &&
          ((flags & UI_BUTTON_PRESSED) ||
           ((flags & UI_BUTTON_TOGGLE) && (flags & UI_BUTTON_ON)));

    gfx_fill_rect(r, inv ? GFX_PAT_BLACK : GFX_PAT_WHITE);
    gfx_frame_rect(r);

    if (ic && ic->bits && ic->w > 0 && ic->h > 0) {
        int ix = r->x + ((int)r->w - (int)ic->w) / 2;
        int iy = r->y + ((int)r->h - (int)ic->h) / 2;
        ui_draw_glyph(ix, iy, ic, inv);
    }

    if (disabled && r->w > 4 && r->h > 4)
        dim_rect(r->x + 2, r->y + 2, r->w - 4, r->h - 4);
}

void ui_draw_icon_label_button(const gfx_rect_t *r, const gfx_icon_t *ic,
                               const char *label, uint32_t flags)
{
    int disabled, inv;
    int tx;

    if (!r || r->w <= 0 || r->h <= 0)
        return;

    disabled = (flags & UI_BUTTON_DISABLED) != 0;
    inv = !disabled &&
          ((flags & UI_BUTTON_PRESSED) ||
           ((flags & UI_BUTTON_TOGGLE) && (flags & UI_BUTTON_ON)));

    gfx_fill_rect(r, inv ? GFX_PAT_BLACK : GFX_PAT_WHITE);
    gfx_frame_rect(r);

    tx = r->x + 5;
    if (ic && ic->bits && ic->w > 0 && ic->h > 0) {
        int iy = r->y + ((int)r->h - (int)ic->h) / 2;
        ui_draw_glyph(tx, iy, ic, inv);
        tx += (int)ic->w + 4;
    }

    if (label && label[0]) {
        gfx_font_info_t fi;
        int fh = (gfx_font_info(UI_FONT_BODY, &fi) == 0 && fi.height > 0) ? (int)fi.height : 10;
        int ty = r->y + ((int)r->h - fh) / 2;
        gfx_draw_text_ex(tx, ty, label, (int)strlen(label), UI_FONT_BODY,
                         inv ? GFX_TEXT_INVERT : GFX_TEXT_NORMAL);
    }

    if (disabled && r->w > 4 && r->h > 4)
        dim_rect(r->x + 2, r->y + 2, r->w - 4, r->h - 4);
}

/* ---- Delayed hover tooltip controller ---- */

static void tooltip_draw(ui_tooltip_t *tt)
{
    gfx_rect_t c;
    gfx_font_info_t fi;
    int fh, ty;

    if (!tt || tt->tip_win <= 0 || !tt->text[0])
        return;
    if (ui_win_begin_draw(tt->tip_win) != 0)
        return;
    if (ui_win_content(tt->tip_win, &c) == 0 && c.w > 0 && c.h > 0) {
        fh = (gfx_font_info(UI_FONT_BODY, &fi) == 0 && fi.height > 0) ? (int)fi.height : 10;
        ty = (c.h - fh) / 2;
        if (ty < 1) ty = 1;
        do {
            gfx_draw_text_ex(4, ty, tt->text, (int)strlen(tt->text),
                             UI_FONT_BODY, GFX_TEXT_NORMAL);
        } while (ui_win_more_draw(tt->tip_win) > 0);
    }
    ui_win_end_draw();
}

void ui_tooltip_init(ui_tooltip_t *tt, int owner_win)
{
    if (!tt)
        return;
    memset(tt, 0, sizeof(*tt));
    tt->owner_win = owner_win;
    tt->timer_id = UI_TOOLTIP_TIMER_ID;
    tt->delay_ms = UI_TOOLTIP_DELAY_MS;
}

void ui_tooltip_hide(ui_tooltip_t *tt)
{
    if (!tt)
        return;
    if (tt->pending_id != 0 && tt->owner_win > 0)
        ui_timer_cancel(tt->owner_win, tt->timer_id);
    tt->pending_id = 0;
    if (tt->tip_win > 0) {
        ui_win_destroy(tt->tip_win);
        tt->tip_win = 0;
    }
    tt->shown_id = 0;
    tt->text[0] = '\0';
}

void ui_tooltip_hover(ui_tooltip_t *tt, int target_id,
                      const char *text, const gfx_rect_t *anchor)
{
    size_t n;

    if (!tt || tt->owner_win <= 0)
        return;
    if (target_id == 0 || !text || !text[0] || !anchor) {
        if (tt->tip_win > 0 || tt->pending_id != 0)
            ui_tooltip_hide(tt);
        return;
    }
    /* Already visible for this target — no work needed */
    if (target_id == tt->shown_id && tt->tip_win > 0)
        return;
    /* Already waiting on the hover timer for this exact target */
    if (target_id == tt->pending_id && tt->tip_win == 0)
        return;

    /* Moving to a new target: dismiss any open tooltip and arm hover delay */
    if (tt->tip_win > 0) {
        ui_win_destroy(tt->tip_win);
        tt->tip_win = 0;
        tt->shown_id = 0;
    }
    tt->pending_id = target_id;
    tt->anchor = *anchor;
    n = strlen(text);
    if (n >= sizeof(tt->text))
        n = sizeof(tt->text) - 1;
    memcpy(tt->text, text, n);
    tt->text[n] = '\0';
    ui_timer_set(tt->owner_win, tt->timer_id,
                 tt->delay_ms ? (uint32_t)tt->delay_ms : (uint32_t)UI_TOOLTIP_DELAY_MS);
}

static void tooltip_show_pending(ui_tooltip_t *tt)
{
    ui_win_desc_t wd, td;
    ui_metrics_t met;
    gfx_rect_t wa;
    mouse_state_t ms;
    int title_h = 18;
    int ox, oy, tw, th = 18, sx, sy;

    if (!tt || tt->owner_win <= 0 || tt->pending_id == 0 || !tt->text[0])
        return;
    if (ui_win_get(tt->owner_win, &wd) != 0) {
        tt->pending_id = 0;
        return;
    }
    if (ui_get_metrics(&met) == 0 && met.title_h > 0)
        title_h = (int)met.title_h;

    ox = (int)wd.x + 1;
    oy = (int)wd.y + title_h;

    /* Verify cursor is still hovering the anchor and no mouse button is held */
    if (mouse_get(&ms) == 0) {
        int ax0 = ox + (int)tt->anchor.x;
        int ay0 = oy + (int)tt->anchor.y;
        int ax1 = ax0 + (int)tt->anchor.w;
        int ay1 = ay0 + (int)tt->anchor.h;
        if ((ms.buttons & 1) ||
            ms.x < ax0 || ms.x >= ax1 || ms.y < ay0 || ms.y >= ay1) {
            tt->pending_id = 0;
            return;
        }
    }

    tw = gfx_measure_text_ex(tt->text, (int)strlen(tt->text),
                             UI_FONT_BODY, GFX_TEXT_NORMAL) + 12;
    if (tw < 40) tw = 40;

    sx = ox + (int)tt->anchor.x;
    sy = oy + (int)tt->anchor.y + (int)tt->anchor.h + 2;
    if (ui_get_work_area(&wa) == 0) {
        if (sx + tw > (int)wa.x + (int)wa.w - 2)
            sx = (int)wa.x + (int)wa.w - tw - 2;
        if (sx < (int)wa.x + 2)
            sx = (int)wa.x + 2;
        if (sy + th > (int)wa.y + (int)wa.h - 2)
            sy = oy + (int)tt->anchor.y - th - 2;
        if (sy < (int)wa.y + 2)
            sy = (int)wa.y + 2;
    }

    if (tt->tip_win > 0) {
        ui_win_destroy(tt->tip_win);
        tt->tip_win = 0;
    }

    memset(&td, 0, sizeof(td));
    td.type = UI_WIN_TOOLTIP;
    td.x = (int16_t)sx;
    td.y = (int16_t)sy;
    td.w = (int16_t)tw;
    td.h = (int16_t)th;
    tt->tip_win = ui_win_create(&td);
    if (tt->tip_win > 0) {
        tt->shown_id = tt->pending_id;
        tt->pending_id = 0;
        tooltip_draw(tt);
    } else {
        tt->pending_id = 0;
    }
}

int ui_tooltip_handle_event(ui_tooltip_t *tt, const ui_event_t *ev)
{
    if (!tt || !ev)
        return 0;

    if (tt->tip_win > 0 && ev->win == (uint16_t)tt->tip_win) {
        if (ev->type == UI_EV_REDRAW)
            tooltip_draw(tt);
        else if (ev->type == UI_EV_CLOSE) {
            tt->tip_win = 0;
            tt->shown_id = 0;
        }
        return 1;
    }

    if (ev->type == UI_EV_TIMER &&
        ev->win == (uint16_t)tt->owner_win &&
        ev->key == tt->timer_id) {
        tooltip_show_pending(tt);
        return 1;
    }

    if (ev->win == (uint16_t)tt->owner_win &&
        (ev->type == UI_EV_MOUSE_DOWN || ev->type == UI_EV_KEY ||
         ev->type == UI_EV_CLOSE || ev->type == UI_EV_RESIZE ||
         ev->type == UI_EV_MINIMIZE || ev->type == UI_EV_FOCUS)) {
        if (tt->tip_win > 0 || tt->pending_id != 0)
            ui_tooltip_hide(tt);
    }

    return 0;
}
