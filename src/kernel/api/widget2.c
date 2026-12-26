/*
 * the crisp kernel — navigation containers (sidebar, tabs, split, chrome bars)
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
    if (gfx_font_info(ui_theme_font_body(), &fi) == 0 && fi.height > 0)
        return (int)fi.height;
    return UI_FONT_H;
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

static int measure_body(const char *s)
{
    gfx_text_req_t req;
    if (!s)
        return 0;
    req.x = 0;
    req.y = 0;
    req.font_id = (int16_t)ui_theme_font_body();
    req.len = -1;
    req.style = GFX_TEXT_NORMAL;
    req.text = s;
    return gfx_measure_text_ex(&req);
}

/* ---- Sidebar ---- */

#define SB_HDR_H 16

static void sb_toggle_rect(const gfx_rect_t *r, const ui_sidebar_t *sb, gfx_rect_t *out)
{
    if (sb->flags & UI_W_COLLAPSED) {
        out->x = (int16_t)(r->x + 1);
        out->y = (int16_t)(r->y + 1);
        out->w = (int16_t)(r->w - 2);
        out->h = SB_HDR_H - 2;
    } else {
        out->x = (int16_t)(r->x + r->w - 16);
        out->y = (int16_t)(r->y + 1);
        out->w = 15;
        out->h = SB_HDR_H - 2;
    }
}

void ui_w_sidebar_draw(const gfx_rect_t *r, ui_sidebar_t *sb)
{
    gfx_rect_t inner, sbr, tbtn;
    int rh = 16;
    int fh = body_font_h();
    int collapsible;
    int top_y;
    int i, y;

    if (!r || !sb || r->h < 18)
        return;
    collapsible = (sb->flags & UI_W_COLLAPSIBLE) != 0;

    if (sb->flags & UI_W_COLLAPSED) {
        if (!collapsible || r->w < 10)
            return;
        gfx_fill_rect(r->x, r->y, r->w, r->h, GFX_PAT_WHITE);
        gfx_frame_rect(r->x, r->y, r->w, r->h);
        sb_toggle_rect(r, sb, &tbtn);
        draw_body(tbtn.x + (tbtn.w - measure_body(">")) / 2,
                  tbtn.y + (tbtn.h - fh) / 2, ">", -1, GFX_TEXT_BOLD);
        gfx_hline(r->x, r->y + SB_HDR_H, r->w);
        return;
    }

    if (r->w < 24)
        return;

    gfx_fill_rect(r->x, r->y, r->w, r->h, GFX_PAT_WHITE);
    gfx_frame_rect(r->x, r->y, r->w, r->h);

    top_y = r->y;
    if (collapsible) {
        sb_toggle_rect(r, sb, &tbtn);
        draw_body(tbtn.x + (tbtn.w - measure_body("<")) / 2,
                  tbtn.y + (tbtn.h - fh) / 2, "<", -1, GFX_TEXT_BOLD);
        gfx_hline(r->x, r->y + SB_HDR_H, r->w);
        top_y = r->y + SB_HDR_H + 1;
    }

    sbr.x = (int16_t)(r->x + r->w - UI_SCROLLBAR_W);
    sbr.y = (int16_t)top_y;
    sbr.w = UI_SCROLLBAR_W;
    sbr.h = (int16_t)(r->y + r->h - top_y);
    inner.x = (int16_t)(r->x + 2);
    inner.y = (int16_t)(top_y + 2);
    inner.w = (int16_t)(r->w - UI_SCROLLBAR_W - 2);
    inner.h = (int16_t)(r->y + r->h - top_y - 4);

    sb->sb.content = sb->count;
    sb->sb.viewport = inner.h / rh;
    if (sb->sb.viewport < 1) sb->sb.viewport = 1;
    if (sb->sb.step <= 0) sb->sb.step = 1;

    if (inner.w > 0 && inner.h > 0 && gfx_push_clip(&inner) == 0) {
        y = inner.y;
        for (i = (int)sb->sb.pos; i < (int)sb->count && y < inner.y + inner.h; i++, y += rh) {
            const ui_sidebar_item_t *it = sb->items ? &sb->items[i] : 0;
            int sel = (!it || it->header) ? 0 : (i == (int)sb->selected);
            if (sel)
                gfx_fill_rect(inner.x, y, inner.w, rh, GFX_PAT_BLACK);
            if (it && it->label) {
                uint32_t st = sel ? GFX_TEXT_INVERT :
                              (it->header ? GFX_TEXT_BOLD : GFX_TEXT_NORMAL);
                draw_body(inner.x + (it->header ? 3 : 8), y + (rh - fh) / 2, it->label, -1, st);
            }
        }
        gfx_pop_clip();
    }
    if (sbr.h > 16)
        ui_draw_scrollbar(&sbr, &sb->sb);
    if ((sb->flags & UI_W_FOCUSED) && !(sb->flags & UI_W_DISABLED))
        ui_w_focus_ring(r);
}

int ui_w_sidebar_event(const gfx_rect_t *r, ui_sidebar_t *sb, const ui_event_t *ev)
{
    gfx_rect_t sbr, tbtn;
    int rh = 16;
    int collapsible;
    int top_y;

    if (!r || !sb || !ev || (sb->flags & UI_W_DISABLED))
        return 0;
    collapsible = (sb->flags & UI_W_COLLAPSIBLE) != 0;

    if (sb->flags & UI_W_COLLAPSED) {
        if (!collapsible)
            return 0;
        if (ev->type == UI_EV_MOUSE_DOWN && pt_in(r, ev->x, ev->y)) {
            sb->flags &= (uint16_t)~UI_W_COLLAPSED;
            return UI_SIDEBAR_EV_TOGGLE;
        }
        return 0;
    }

    top_y = r->y;
    if (collapsible) {
        sb_toggle_rect(r, sb, &tbtn);
        if (ev->type == UI_EV_MOUSE_DOWN && pt_in(&tbtn, ev->x, ev->y)) {
            sb->flags |= UI_W_COLLAPSED;
            return UI_SIDEBAR_EV_TOGGLE;
        }
        top_y = r->y + SB_HDR_H + 1;
    }

    sbr.x = (int16_t)(r->x + r->w - UI_SCROLLBAR_W);
    sbr.y = (int16_t)top_y;
    sbr.w = UI_SCROLLBAR_W;
    sbr.h = (int16_t)(r->y + r->h - top_y);
    if (ui_scrollbar_event(&sbr, &sb->sb, ev))
        return 1;
    if (ev->type == UI_EV_MOUSE_DOWN && pt_in(r, ev->x, ev->y) &&
        ev->x < sbr.x && ev->y >= top_y + 2) {
        int idx = (int)sb->sb.pos + ((int)ev->y - (top_y + 2)) / rh;
        if (idx >= 0 && idx < (int)sb->count && sb->items && !sb->items[idx].header) {
            sb->selected = (int16_t)idx;
            return 1;
        }
    }
    if (ev->type == UI_EV_KEY && (sb->flags & UI_W_FOCUSED) && sb->count > 0) {
        int sel = sb->selected;
        if (ev->key == UI_KEY_UP) {
            do { sel--; } while (sel >= 0 && sb->items && sb->items[sel].header);
            if (sel >= 0) sb->selected = (int16_t)sel;
            return 1;
        }
        if (ev->key == UI_KEY_DOWN) {
            do { sel++; } while (sel < sb->count && sb->items && sb->items[sel].header);
            if (sel < sb->count) sb->selected = (int16_t)sel;
            return 1;
        }
    }
    return 0;
}

/* ---- Tabs ---- */

static int tab_width(const ui_tabs_t *tb, int i, int avail)
{
    gfx_text_req_t req;
    int w;
    const char *lab = (tb->labels && tb->labels[i]) ? tb->labels[i] : "";
    req.x = 0;
    req.y = 0;
    req.font_id = (int16_t)ui_theme_font_body();
    req.len = -1;
    req.style = GFX_TEXT_BOLD;
    req.text = lab;
    w = gfx_measure_text_ex(&req) + 14;
    if (tb->flags & UI_W_CLOSABLE)
        w += 14;
    if (w < 36) w = 36;
    if (avail > 0 && w > avail) w = avail;
    return w;
}

void ui_w_tabs_draw(const gfx_rect_t *r, ui_tabs_t *tb)
{
    int i, x, n;
    int fh = body_font_h();
    if (!r || !tb || r->w < 20 || r->h < 14)
        return;
    n = tb->count;
    if (n > UI_TAB_MAX) n = UI_TAB_MAX;
    gfx_fill_rect(r->x, r->y, r->w, r->h, GFX_PAT_LTGRAY);
    gfx_hline(r->x, r->y + r->h - 1, r->w);
    x = r->x + 2;
    if (tb->first < 0) tb->first = 0;
    {
        int has_add = (tb->flags & UI_W_ADD_TAB) != 0;
        int max_x = r->x + r->w - 2 - (has_add ? 20 : 0);
        for (i = tb->first; i < n; i++) {
            int tw = tab_width(tb, i, r->w - 8);
            int sel = (i == (int)tb->selected);
            int ty = r->y + (sel ? 0 : 2);
            int th = r->h - (sel ? 0 : 2);
            int text_y = ty + (th - fh) / 2;
            if (x + tw > max_x)
                break;
            gfx_fill_rect(x, ty, tw, th, GFX_PAT_WHITE);
            gfx_frame_rect(x, ty, tw, th);
            if (sel) {
                /* Active tab: 2px top accent and open bottom into the page below. */
                gfx_hline(x, ty + 1, tw);
                gfx_fill_rect(x + 1, r->y + r->h - 1, tw - 2, 1, GFX_PAT_WHITE);
            }
            if (tb->labels && tb->labels[i]) {
                gfx_rect_t tc = {
                    (int16_t)(x + 5), (int16_t)ty,
                    (int16_t)(tw - ((tb->flags & UI_W_CLOSABLE) ? 20 : 10)),
                    (int16_t)th
                };
                if (tc.w > 0) {
                    gfx_push_clip(&tc);
                    draw_body(x + 6, text_y, tb->labels[i], -1,
                              sel ? GFX_TEXT_BOLD : GFX_TEXT_NORMAL);
                    gfx_pop_clip();
                }
            }
            if (tb->flags & UI_W_CLOSABLE) {
                int cx = x + tw - 8;
                int cy = ty + th / 2;
                int d;
                for (d = -2; d <= 2; d++) {
                    gfx_hline(cx + d - 1, cy + d, 2);
                    gfx_hline(cx - d - 1, cy + d, 2);
                }
            }
            x += tw + 2;
        }
        if (has_add && x + 18 <= r->x + r->w - 2) {
            int ty = r->y + 2;
            int th = r->h - 2;
            int cx = x + 9;
            int cy = ty + th / 2;
            gfx_fill_rect(x, ty, 18, th, GFX_PAT_WHITE);
            gfx_frame_rect(x, ty, 18, th);
            gfx_hline(cx - 3, cy, 7);
            gfx_vline(cx, cy - 3, 7);
        }
    }
}

int ui_w_tabs_event(const gfx_rect_t *r, ui_tabs_t *tb, const ui_event_t *ev)
{
    int i, x, n;
    if (!r || !tb || !ev || (tb->flags & UI_W_DISABLED))
        return 0;
    n = tb->count;
    if (n > UI_TAB_MAX) n = UI_TAB_MAX;

    if (ev->type == UI_EV_KEY && (ev->mods & UI_MOD_CTRL) && ev->key == UI_KEY_TAB && n > 0) {
        if (ev->mods & UI_MOD_SHIFT)
            tb->selected = (int16_t)((tb->selected <= 0) ? n - 1 : tb->selected - 1);
        else
            tb->selected = (int16_t)((tb->selected + 1) % n);
        if (tb->selected < tb->first)
            tb->first = tb->selected;
        return 1;
    }

    if (ev->type != UI_EV_MOUSE_DOWN || !pt_in(r, ev->x, ev->y))
        return 0;
    {
        int has_add = (tb->flags & UI_W_ADD_TAB) != 0;
        int max_x = r->x + r->w - 2 - (has_add ? 20 : 0);
        x = r->x + 2;
        for (i = tb->first; i < n; i++) {
            int tw = tab_width(tb, i, r->w - 8);
            if (x + tw > max_x)
                break;
            if (ev->x >= x && ev->x < x + tw) {
                tb->selected = (int16_t)i;
                if ((tb->flags & UI_W_CLOSABLE) && ev->x >= x + tw - 14)
                    return 3; /* close request; selected is set to clicked tab */
                return 1;
            }
            x += tw + 2;
        }
        if (has_add && x + 18 <= r->x + r->w - 2 &&
            ev->x >= x && ev->x < x + 18)
            return UI_TABS_EV_ADD;
    }
    return 0;
}

/* ---- Split ---- */

void ui_w_split_draw(const gfx_rect_t *r, const ui_split_t *sp)
{
    int p;
    if (!r || !sp)
        return;
    if (sp->flags & UI_W_VERTICAL) {
        p = r->y + sp->pos;
        gfx_fill_rect(r->x, p, r->w, 4, GFX_PAT_GRAY);
        gfx_hline(r->x, p + 1, r->w);
    } else {
        p = r->x + sp->pos;
        gfx_fill_rect(p, r->y, 4, r->h, GFX_PAT_GRAY);
        gfx_vline(p + 1, r->y, r->h);
    }
}

int ui_w_split_event(const gfx_rect_t *r, ui_split_t *sp, const ui_event_t *ev)
{
    int p, hit;
    if (!r || !sp || !ev)
        return 0;
    if (sp->flags & UI_W_VERTICAL) {
        p = r->y + sp->pos;
        hit = ev->y >= p - 2 && ev->y < p + 6 && ev->x >= r->x && ev->x < r->x + r->w;
    } else {
        p = r->x + sp->pos;
        hit = ev->x >= p - 2 && ev->x < p + 6 && ev->y >= r->y && ev->y < r->y + r->h;
    }
    if (ev->type == UI_EV_MOUSE_DOWN && hit) {
        sp->dragging = 1;
        ui_set_cursor((sp->flags & UI_W_VERTICAL) ? UI_CURSOR_RESIZE_V : UI_CURSOR_RESIZE_H);
        return 1;
    }
    if (sp->dragging && (ev->type == UI_EV_MOUSE_MOVE || ev->type == UI_EV_MOUSE_UP)) {
        int pos, maxv, minv;
        if (sp->flags & UI_W_VERTICAL) {
            pos = ev->y - r->y;
            maxv = r->h - (sp->min_b > 0 ? sp->min_b : 24);
            minv = sp->min_a > 0 ? sp->min_a : 24;
        } else {
            pos = ev->x - r->x;
            maxv = r->w - (sp->min_b > 0 ? sp->min_b : 24);
            minv = sp->min_a > 0 ? sp->min_a : 24;
        }
        if (pos < minv) pos = minv;
        if (pos > maxv) pos = maxv;
        sp->pos = (int16_t)pos;
        if (ev->type == UI_EV_MOUSE_MOVE)
            ui_set_cursor((sp->flags & UI_W_VERTICAL) ? UI_CURSOR_RESIZE_V : UI_CURSOR_RESIZE_H);
        if (ev->type == UI_EV_MOUSE_UP) {
            sp->dragging = 0;
            ui_set_cursor(UI_CURSOR_ARROW);
        }
        return 1;
    }
    return 0;
}

/* ---- Toolbar / status / breadcrumb / disclosure ---- */

void ui_w_toolbar_draw(const gfx_rect_t *r, const ui_toolbar_t *tb)
{
    int i, x, n;
    if (!r || !tb)
        return;
    gfx_fill_rect(r->x, r->y, r->w, r->h, GFX_PAT_LTGRAY);
    gfx_hline(r->x, r->y + r->h - 1, r->w);
    n = tb->count;
    if (n > UI_TOOLBAR_MAX) n = UI_TOOLBAR_MAX;
    x = r->x + 4;
    for (i = 0; i < n; i++) {
        gfx_rect_t br;
        int tw = measure_body(tb->labels && tb->labels[i] ? tb->labels[i] : "") + 12;
        if (tw < 28) tw = 28;
        br.x = (int16_t)x;
        br.y = (int16_t)(r->y + 2);
        br.w = (int16_t)tw;
        br.h = (int16_t)(r->h - 5);
        ui_draw_button(&br, tb->labels ? tb->labels[i] : "",
                       (tb->pressed == i) ? UI_BUTTON_PRESSED : 0);
        x += tw + 4;
    }
}

int ui_w_toolbar_event(const gfx_rect_t *r, ui_toolbar_t *tb, const ui_event_t *ev)
{
    int i, x, n;
    if (!r || !tb || !ev)
        return 0;
    n = tb->count;
    if (n > UI_TOOLBAR_MAX) n = UI_TOOLBAR_MAX;
    x = r->x + 4;
    if (ev->type == UI_EV_MOUSE_DOWN && pt_in(r, ev->x, ev->y)) {
        for (i = 0; i < n; i++) {
            int tw = measure_body(tb->labels && tb->labels[i] ? tb->labels[i] : "") + 12;
            if (tw < 28) tw = 28;
            if (ev->x >= x && ev->x < x + tw) {
                tb->pressed = (int16_t)i;
                return 1;
            }
            x += tw + 4;
        }
    }
    if (ev->type == UI_EV_MOUSE_UP && tb->pressed >= 0) {
        int hit = tb->pressed;
        tb->pressed = -1;
        return hit + 2; /* 2.. = button index + 2 so 0/1 stay unused */
    }
    return 0;
}

void ui_w_statusbar_draw(const gfx_rect_t *r, const ui_statusbar_t *st)
{
    int fh = body_font_h();
    if (!r || !st)
        return;
    gfx_fill_rect(r->x, r->y, r->w, r->h, GFX_PAT_WHITE);
    gfx_hline(r->x, r->y, r->w);
    if (st->text)
        draw_body(r->x + 6, r->y + (r->h - fh) / 2, st->text, -1, GFX_TEXT_NORMAL);
}

void ui_w_breadcrumb_draw(const gfx_rect_t *r, const ui_breadcrumb_t *bc)
{
    int i, x, n, fh = body_font_h();
    int sp_w = measure_body(" ");
    int sl_w = measure_body("/");
    if (!r || !bc)
        return;
    n = bc->count;
    if (n > UI_CRUMB_MAX) n = UI_CRUMB_MAX;
    x = r->x + 2;
    for (i = 0; i < n; i++) {
        const char *lab = (bc->parts && bc->parts[i]) ? bc->parts[i] : "";
        int tw = measure_body(lab);
        uint32_t st = (i == bc->selected) ? GFX_TEXT_BOLD : GFX_TEXT_NORMAL;
        draw_body(x, r->y + (r->h - fh) / 2, lab, -1, st);
        x += tw;
        if (i + 1 < n) {
            if (lab[0] == '/' && lab[1] == '\0') {
                x += sp_w;
            } else {
                x += sp_w;
                draw_body(x, r->y + (r->h - fh) / 2, "/", -1, GFX_TEXT_NORMAL);
                x += sl_w + sp_w;
            }
        }
    }
}

int ui_w_breadcrumb_event(const gfx_rect_t *r, ui_breadcrumb_t *bc, const ui_event_t *ev)
{
    int i, x, n;
    int sp_w = measure_body(" ");
    int sl_w = measure_body("/");
    if (!r || !bc || !ev || ev->type != UI_EV_MOUSE_DOWN || !pt_in(r, ev->x, ev->y))
        return 0;
    n = bc->count;
    if (n > UI_CRUMB_MAX) n = UI_CRUMB_MAX;
    x = r->x + 2;
    for (i = 0; i < n; i++) {
        const char *lab = (bc->parts && bc->parts[i]) ? bc->parts[i] : "";
        int tw = measure_body(lab);
        int hit_w = tw < 8 ? 8 : tw;
        if (ev->x >= x && ev->x < x + hit_w) {
            bc->selected = (int16_t)i;
            return 1;
        }
        x += tw;
        if (i + 1 < n) {
            if (lab[0] == '/' && lab[1] == '\0')
                x += sp_w;
            else
                x += sp_w + sl_w + sp_w;
        }
    }
    return 0;
}

void ui_w_disclose_draw(const gfx_rect_t *r, const ui_disclose_t *ds)
{
    int fh = body_font_h();
    int cy;
    if (!r || !ds)
        return;
    cy = r->y + r->h / 2;
    if (ds->open) {
        gfx_hline(r->x + 2, cy - 1, 7);
        gfx_hline(r->x + 3, cy, 5);
        gfx_hline(r->x + 4, cy + 1, 3);
        gfx_hline(r->x + 5, cy + 2, 1);
    } else {
        gfx_vline(r->x + 3, cy - 3, 7);
        gfx_vline(r->x + 4, cy - 2, 5);
        gfx_vline(r->x + 5, cy - 1, 3);
        gfx_vline(r->x + 6, cy, 1);
    }
    if (ds->label)
        draw_body(r->x + 14, r->y + (r->h - fh) / 2, ds->label, -1,
                  (ds->flags & UI_W_DISABLED) ? GFX_TEXT_DIM : GFX_TEXT_BOLD);
}

int ui_w_disclose_event(const gfx_rect_t *r, ui_disclose_t *ds, const ui_event_t *ev)
{
    if (!r || !ds || !ev || (ds->flags & UI_W_DISABLED))
        return 0;
    if (ev->type == UI_EV_MOUSE_DOWN && pt_in(r, ev->x, ev->y)) {
        ds->open = ds->open ? 0 : 1;
        return 1;
    }
    if (ev->type == UI_EV_KEY && (ds->flags & UI_W_FOCUSED) &&
        (ev->key == ' ' || ev->key == UI_KEY_ENTER)) {
        ds->open = ds->open ? 0 : 1;
        return 1;
    }
    return 0;
}

int ui_w_pages_set(ui_pages_t *p, int idx)
{
    if (!p || p->count <= 0)
        return -1;
    if (idx < 0)
        idx = 0;
    if (idx >= p->count)
        idx = p->count - 1;
    p->selected = (int16_t)idx;
    return p->selected;
}
