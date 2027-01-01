/*
 * the crisp browser — fast rich-text renderer & Crisp TRAP #1 chrome layout
 *
 * Uses kernel-resident gfx_draw_text_ex (bold/italic/underline/strike/header/mono),
 * ui_win_begin_scroll + gfx_scroll_rect (ASM strip-only scroll), gfx_bitblt for
 * Atkinson-dithered 1bpp images, and native ui_w_* widgets for chrome & HTML forms.
 */
#include "browser.h"
#include "crisp_ui_icons.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* O(log N) binary search for links on line `li` (links are emitted sorted by line) */
static void find_line_links(int li, int *first_out, int *end_out)
{
    int lo = 0, hi = g_br.page->nlinks;
    int first, end;

    while (lo < hi) {
        int mid = lo + ((hi - lo) >> 1);
        if (g_br.page->links[mid].line < li)
            lo = mid + 1;
        else
            hi = mid;
    }
    first = lo;
    end = first;
    while (end < g_br.page->nlinks && g_br.page->links[end].line == li)
        end++;
    *first_out = first;
    *end_out = end;
}

static int is_link_col_in(int first, int end, int col, int *link_idx_out)
{
    int i;
    for (i = first; i < end; i++) {
        const struct html_link *L = &g_br.page->links[i];
        if (col >= L->x0 && col < L->x1) {
            if (link_idx_out)
                *link_idx_out = i;
            return 1;
        }
    }
    if (link_idx_out)
        *link_idx_out = -1;
    return 0;
}

static int is_link_col(int line, int col, int *link_idx_out)
{
    int first, end;
    find_line_links(line, &first, &end);
    return is_link_col_in(first, end, col, link_idx_out);
}

void render_init_metrics(void)
{
    gfx_font_info_t fi;

    g_br.fw = gfx_measure_text_ex("M", 1, UI_FONT_MONO, GFX_TEXT_NORMAL);
    if (g_br.fw < 5)
        g_br.fw = 6;

    if (gfx_font_info(UI_FONT_MONO, &fi) == 0 && fi.height > 0)
        g_br.fh = (int)fi.height + 3;
    else
        g_br.fh = 12;
    if (g_br.fh < 12)
        g_br.fh = 12;

    if (gfx_font_info(UI_FONT_BODY, &fi) == 0 && fi.height > 0)
        g_br.body_fh = (int)fi.height;
    else
        g_br.body_fh = 10;

    if (gfx_font_info(UI_FONT_HEADER, &fi) == 0 && fi.height > 0)
        g_br.hdr_fh = (int)fi.height;
    else
        g_br.hdr_fh = 13;
}

void render_compute_layout(void)
{
    ui_metrics_t m;
    gfx_rect_t rem;
    int sbw = 14;
    int tb_w = TB_COUNT * TB_BTN_W + (TB_COUNT - 1) * TB_BTN_GAP + 8;

    if (ui_get_metrics(&m) == 0 && m.scrollbar_w > 0)
        sbw = (int)m.scrollbar_w;

    if (ui_win_content(g_br.win, &g_br.lay.content) != 0)
        return;

    /* Window drawing coordinates are content-local (0, 0, w, h) */
    rem.x = 0;
    rem.y = 0;
    rem.w = g_br.lay.content.w;
    rem.h = g_br.lay.content.h;

    {
        gfx_rect_t tab_strip = gfx_rect_split_top(&rem, TAB_H, 0);
        g_br.lay.crisp_proxy_btn_r = gfx_rect_split_left(&tab_strip, 24, 0);
        g_br.lay.tab_r = tab_strip;
    }
    g_br.lay.toolbar_r = gfx_rect_split_top(&rem, TOOLBAR_H, 0);
    g_br.lay.status_r = gfx_rect_split_bottom(&rem, STATUS_H, 0);
    g_br.lay.body_r = rem;

    /* Split toolbar into left buttons + right address bar */
    {
        gfx_rect_t tb = g_br.lay.toolbar_r;
        if (tb_w > tb.w - 80)
            tb_w = tb.w - 80;
        if (tb_w < 80)
            tb_w = 80;
        g_br.lay.tb_btns_r = gfx_rect_split_left(&tb, tb_w, 4);
        g_br.lay.addr_r = gfx_rect_inset(&tb, 2, 3);
    }

    /* Split body into optional left sidebar + split divider + viewport + vscroll */
    memset(&g_br.lay.sb_r, 0, sizeof(g_br.lay.sb_r));
    memset(&g_br.lay.sb_tabs_r, 0, sizeof(g_br.lay.sb_tabs_r));
    memset(&g_br.lay.sb_label_r, 0, sizeof(g_br.lay.sb_label_r));
    memset(&g_br.lay.sb_action_r, 0, sizeof(g_br.lay.sb_action_r));
    memset(&g_br.lay.sb_search_r, 0, sizeof(g_br.lay.sb_search_r));
    memset(&g_br.lay.sb_list_r, 0, sizeof(g_br.lay.sb_list_r));
    memset(&g_br.lay.split_r, 0, sizeof(g_br.lay.split_r));

    if (g_br.prefs.bm_open && rem.w > BM_SIDEBAR_W_MIN + 100) {
        int sw = g_br.prefs.bm_w;

        if (sw < BM_SIDEBAR_W_MIN) sw = BM_SIDEBAR_W_MIN;
        if (sw > BM_SIDEBAR_W_MAX) sw = BM_SIDEBAR_W_MAX;
        if (sw > rem.w - 100) sw = rem.w - 100;
        g_br.prefs.bm_w = sw;
        g_br.split.pos = (int16_t)sw;
        g_br.split.min_a = BM_SIDEBAR_W_MIN;
        g_br.split.min_b = 100;

        g_br.lay.sb_r = gfx_rect_split_left(&rem, sw, 0);
        g_br.lay.split_r = gfx_rect_split_left(&rem, 4, 0);

        {
            static const gfx_icon_t *const mode_icons[3] = {
                &crisp_icon_bookmark, &crisp_icon_files, &crisp_icon_database
            };
            static const char *const mode_titles[3] = {
                "Bookmarks", "Sessions", "Saved Sites"
            };
            g_br.tabsb.icons = mode_icons;
            g_br.tabsb.labels = mode_titles;
            g_br.tabsb.count = 3;
            g_br.tabsb.selected = (int16_t)g_br.prefs.sb_mode;
            g_br.tabsb.list = &g_br.sb_list;
            if (g_br.prefs.sb_mode == SB_SESSIONS)
                g_br.tabsb.extra_h = SB_SESS_BAR_H;
            else if (g_br.prefs.sb_mode == SB_SAVED)
                g_br.tabsb.extra_h = SB_SEARCH_H;
            else
                g_br.tabsb.extra_h = 0;
            ui_w_tabsidebar_layout(&g_br.lay.sb_r, &g_br.tabsb);
            g_br.lay.sb_tabs_r = g_br.tabsb.tabs_r;
            g_br.lay.sb_label_r = g_br.tabsb.label_r;
            g_br.lay.sb_list_r = g_br.tabsb.list_r;
            if (g_br.prefs.sb_mode == SB_SESSIONS)
                g_br.lay.sb_action_r = g_br.tabsb.extra_r;
            else if (g_br.prefs.sb_mode == SB_SAVED)
                g_br.lay.sb_search_r = g_br.tabsb.extra_r;
        }
    }

    g_br.lay.vscroll_r = gfx_rect_split_right(&rem, sbw, 0);
    g_br.lay.view_r = rem;
    ui_scroll_view_set_geometry(&g_br.vscroll_view, &g_br.lay.view_r,
                                &g_br.lay.vscroll_r);
}

int render_vis_rows(void)
{
    int r = g_br.lay.view_r.h / g_br.fh;
    return r > 0 ? r : 1;
}

int render_page_cols(void)
{
    int c = (g_br.lay.view_r.w - 10) / g_br.fw;
    if (c < 20) c = 20;
    if (c > HTML_LINE_MAX - 2) c = HTML_LINE_MAX - 2;
    return c;
}

void render_sync_scrollbar(void)
{
    int vis = render_vis_rows();
    int max_top = g_br.page->nlines - vis;
    if (max_top < 0)
        max_top = 0;
    if (g_br.top_line < 0)
        g_br.top_line = 0;
    if (g_br.top_line > max_top)
        g_br.top_line = max_top;

    if (!g_br.vscroll_view.pending)
        g_br.vscroll.pos = g_br.top_line;
    g_br.vscroll.content = g_br.page->nlines > 0 ? g_br.page->nlines : 1;
    g_br.vscroll.viewport = vis;
    g_br.vscroll.step = g_br.prefs.scroll_lines;
    g_br.vscroll.flags = (uint16_t)((g_br.vscroll.flags & (UI_SB_DEFER | UI_SB_DEFERRING)) | UI_SB_VERTICAL);
}

/* ---- Control & image geometry helpers ---- */

int render_ctrl_rect(int ci, gfx_rect_t *out)
{
    const struct html_ctrl *C;
    int row, x0, x1, y0;

    if (ci < 0 || ci >= g_br.page->nctrls)
        return 0;
    C = &g_br.page->ctrls[ci];
    if (C->type == CTRL_HIDDEN || C->line < 0)
        return 0;
    row = C->line - g_br.top_line;
    if (row < 0 || row >= render_vis_rows())
        return 0;

    x0 = g_br.lay.view_r.x + 4 + C->x0 * g_br.fw;
    x1 = g_br.lay.view_r.x + 4 + C->x1 * g_br.fw;
    if (x1 > g_br.lay.view_r.x + g_br.lay.view_r.w - 4)
        x1 = g_br.lay.view_r.x + g_br.lay.view_r.w - 4;
    if (x1 <= x0 + 8)
        x1 = x0 + 16;

    y0 = g_br.lay.view_r.y + row * g_br.fh;
    out->x = (int16_t)x0;
    out->y = (int16_t)y0;
    out->w = (int16_t)(x1 - x0);
    out->h = (int16_t)(g_br.fh + 2);
    if (C->type == CTRL_CHECKBOX || C->type == CTRL_RADIO)
        out->w = 16;
    return 1;
}

static void draw_form_ctrl(int ci)
{
    struct html_ctrl *C = &g_br.page->ctrls[ci];
    gfx_rect_t r;

    if (!render_ctrl_rect(ci, &r))
        return;

    switch (C->type) {
    case CTRL_TEXT:
    case CTRL_PASSWORD:
    case CTRL_TEXTAREA: {
        ui_textfield_t tf = C->nf.tf;
        char stars[128];
        if (C->type == CTRL_PASSWORD) {
            int n = (int)tf.len;
            if (n > 127) n = 127;
            memset(stars, '*', (size_t)n);
            stars[n] = '\0';
            tf.buf = stars;
        }
        tf.flags = (g_br.focus_ctrl == ci) ? UI_W_FOCUSED : 0;
        tf.caret_on = (g_br.focus_ctrl == ci) ? 1 : 0;
        ui_w_textfield_draw(&r, &tf);
        break;
    }
    case CTRL_CHECKBOX: {
        ui_checkbox_t cb;
        memset(&cb, 0, sizeof(cb));
        cb.checked = C->checked ? 1 : 0;
        ui_w_checkbox_draw(&r, &cb);
        break;
    }
    case CTRL_RADIO: {
        ui_radio_t rb;
        memset(&rb, 0, sizeof(rb));
        rb.value = 1;
        ui_w_radio_draw(&r, &rb, C->checked ? 1 : 0);
        break;
    }
    case CTRL_SUBMIT:
    case CTRL_RESET: {
        ui_button_t bt;
        memset(&bt, 0, sizeof(bt));
        bt.label = C->val[0] ? C->val : (C->type == CTRL_SUBMIT ? "Submit" : "Reset");
        bt.flags = (C->type == CTRL_SUBMIT) ? UI_W_DEFAULT : 0;
        ui_w_button_draw(&r, &bt);
        break;
    }
    case CTRL_SELECT: {
        ui_dropdown_t dd;
        const char *labels[HTML_MAX_OPTS];
        int i, n = C->nopts;
        if (n > HTML_MAX_OPTS) n = HTML_MAX_OPTS;
        for (i = 0; i < n; i++)
            labels[i] = C->opts[i].label[0] ? C->opts[i].label : C->opts[i].value;
        memset(&dd, 0, sizeof(dd));
        dd.items = labels;
        dd.count = (int16_t)n;
        dd.selected = (int16_t)C->sel_idx;
        dd.open = (g_br.open_dropdown == ci) ? 1 : 0;
        ui_w_dropdown_draw(&r, &dd);
        break;
    }
    default:
        break;
    }
}

static void draw_inline_images(int r0, int r1)
{
    int i;
    int vx = g_br.lay.view_r.x;
    int vy = g_br.lay.view_r.y;
    int vw = g_br.lay.view_r.w;
    int band_y0 = vy + r0 * g_br.fh;
    int band_y1 = vy + r1 * g_br.fh;

    for (i = 0; i < g_br.page->nimgs; i++) {
        const struct html_img *I = &g_br.page->imgs[i];
        int img_y0 = vy + (I->line - g_br.top_line) * g_br.fh;
        int img_h = I->nlines * g_br.fh;
        int img_y1 = img_y0 + img_h;
        int clip_y0, clip_y1;

        if (img_y1 <= band_y0 || img_y0 >= band_y1)
            continue;
        clip_y0 = img_y0 > band_y0 ? img_y0 : band_y0;
        clip_y1 = img_y1 < band_y1 ? img_y1 : band_y1;
        if (clip_y1 <= clip_y0)
            continue;

        if (I->state == IMG_LOADED && I->pic.bits && I->pic.w > 0 && I->pic.h > 0) {
            int dw = I->pic.w;
            int max_w = vw - 8;
            int sy = clip_y0 - img_y0;
            int dh = clip_y1 - clip_y0;
            gfx_bitblt_req_t req;

            if (dw > max_w) dw = max_w;
            if (sy >= I->pic.h)
                continue;
            if (sy + dh > I->pic.h)
                dh = I->pic.h - sy;
            if (dw <= 0 || dh <= 0)
                continue;

            req.src = I->pic.bits;
            req.src_stride = (uint16_t)(((I->pic.w + 15) / 16) * 2);
            req.sx = 0;
            req.sy = (int16_t)sy;
            req.dx = (int16_t)(vx + 4);
            req.dy = (int16_t)clip_y0;
            req.w = (int16_t)dw;
            req.h = (int16_t)dh;
            req.mode = GFX_BLIT_COPY;
            gfx_bitblt(&req);

            /* Subtle border if image is a clickable link */
            if (I->href[0] && g_br.hover_img == i) {
                gfx_rect_t fr = {
                    (int16_t)(vx + 3), (int16_t)img_y0,
                    (int16_t)(dw + 2), (int16_t)(I->pic.h + 2)
                };
                gfx_frame_rect(&fr);
            }
        } else if (g_br.prefs.img_placeholders) {
            int bw = I->box_w > 0 ? I->box_w : 120;
            int bh = I->box_h > 0 ? I->box_h : (img_h - 4);
            gfx_rect_t box;
            char lab[64];

            if (bw > vw - 10) bw = vw - 10;
            if (bh < 14) bh = 14;
            box.x = (int16_t)(vx + 4);
            box.y = (int16_t)(img_y0 + 1);
            box.w = (int16_t)bw;
            box.h = (int16_t)bh;
            gfx_frame_rect(&box);

            snprintf(lab, sizeof(lab), "[%s]", I->alt[0] ? I->alt :
                     (I->state == IMG_FAILED ? "image unavailable" : "image"));
            if (box.y + 3 >= band_y0 && box.y + 3 + g_br.body_fh <= band_y1) {
                gfx_draw_text_ex(box.x + 6, box.y + (box.h - g_br.body_fh) / 2,
                                 lab, -1, UI_FONT_BODY, GFX_TEXT_NORMAL);
            }
        }
    }
}

/* ---- Rich-text row painter ---- */

static void draw_rich_line(int li, int y)
{
    const char *s = g_br.page->lines[li];
    const unsigned char *fmt = g_br.page->lfmt ? g_br.page->lfmt[li] : NULL;
    unsigned char lst = g_br.page->lstyle ? g_br.page->lstyle[li] : HTML_LSTYLE_NORMAL;
    int style_kind = lst & HTML_LSTYLE_MASK;
    int centered = (lst & HTML_LFLAG_CENTER) != 0;
    int cont_row = (lst & HTML_LFLAG_CONT) != 0;
    int vx = g_br.lay.view_r.x;
    int vw = g_br.lay.view_r.w;
    int tx = vx + 4;
    int len;

    if (cont_row)
        return;

    if (style_kind == HTML_LSTYLE_HR) {
        gfx_hline(vx + 6, y + g_br.fh / 2, vw - 12);
        return;
    }

    if (!s || !s[0])
        return;
    len = (int)strlen(s);

    /* Fast simple-render mode: single mono draw per line */
    if (g_br.prefs.simple_render) {
        gfx_draw_text_ex(tx, y + 1, s, len, UI_FONT_MONO, GFX_TEXT_NORMAL);
        if (g_br.prefs.underline_links) {
            int i, l0, l1;
            find_line_links(li, &l0, &l1);
            for (i = l0; i < l1; i++) {
                const struct html_link *L = &g_br.page->links[i];
                int lx0 = tx + L->x0 * g_br.fw;
                int lw = (L->x1 - L->x0) * g_br.fw;
                gfx_hline(lx0, y + g_br.fh - 2, lw);
            }
        }
        return;
    }

    /* Headings: use Crisp's proportional header/body fonts for crisp typography */
    if (style_kind == HTML_LSTYLE_H1 || style_kind == HTML_LSTYLE_H2 ||
        style_kind == HTML_LSTYLE_H3 || style_kind == HTML_LSTYLE_H4) {
        int fid = (style_kind <= HTML_LSTYLE_H2) ? UI_FONT_HEADER :
                  (style_kind == HTML_LSTYLE_H3 ? UI_FONT_BODY : UI_FONT_MONO);
        uint32_t ts = GFX_TEXT_BOLD;
        int tw = gfx_measure_text_ex(s, len, fid, ts);
        int dy = (style_kind == HTML_LSTYLE_H1) ? (y + 3) : (y + 1);
        int link_idx = -1;

        if (is_link_col(li, 0, &link_idx)) {
            if (g_br.prefs.underline_links)
                ts |= GFX_TEXT_UNDERLINE;
            if (link_idx == g_br.hover_link)
                ts |= GFX_TEXT_INVERT;
        }
        if (centered && tw < vw - 8)
            tx = vx + (vw - tw) / 2;

        gfx_draw_text_ex(tx, dy, s, len, fid, ts);
        if (style_kind == HTML_LSTYLE_H1) {
            gfx_hline(vx + 4, y + g_br.fh * 2 - 3, vw - 8);
        } else if (style_kind == HTML_LSTYLE_H2) {
            gfx_hline(tx, y + g_br.fh - 1, tw);
        }
        return;
    }

    /* Blockquote left accent bar */
    if (style_kind == HTML_LSTYLE_QUOTE) {
        gfx_rect_t bar = { (int16_t)(vx + 6), (int16_t)y, 2, (int16_t)g_br.fh };
        gfx_fill_rect(&bar, GFX_PAT_BLACK);
        tx = vx + 12;
    } else if (style_kind == HTML_LSTYLE_PRE) {
        gfx_vline(vx + 4, y, g_br.fh);
        tx = vx + 8;
    }

    if (centered) {
        int tw = len * g_br.fw;
        if (tw < vw - 8)
            tx = vx + (vw - tw) / 2;
    }

    /* Coalesce contiguous inline rich-text runs using O(log N) link range + 68k ASM scan */
    {
        int l0, l1;
        find_line_links(li, &l0, &l1);

        /* Fast path: plain line with zero links and zero inline formatting -> 1 draw call */
        if (l0 == l1 && (!fmt || crisp_find_fmt_run(fmt, len, 0) == len)) {
            gfx_draw_text_ex(tx, y + 1, s, len, UI_FONT_MONO, GFX_TEXT_NORMAL);
            return;
        }

        {
            int col = 0;
            int cur_px = tx;
            while (col < len) {
                unsigned char cf = fmt ? fmt[col] : 0;
                int lidx = -1;
                int is_lk = is_link_col_in(l0, l1, col, &lidx);
                int start = col;
                int end_col, rlen, i;
                int px = tx + start * g_br.fw;
                int fid, mw;
                uint32_t ts = GFX_TEXT_NORMAL;

                if (px < cur_px)
                    px = cur_px;

                /* Find end of uniform formatting run in 68k ASM */
                if (fmt)
                    end_col = start + crisp_find_fmt_run(fmt + start, len - start, cf);
                else
                    end_col = len;

                /* Clamp end_col to current link end or next link start on this line */
                if (is_lk) {
                    int lx1 = g_br.page->links[lidx].x1;
                    if (lx1 < end_col)
                        end_col = lx1;
                } else {
                    for (i = l0; i < l1; i++) {
                        int lx0 = g_br.page->links[i].x0;
                        if (lx0 > start && lx0 < end_col)
                            end_col = lx0;
                    }
                }
                if (end_col <= start)
                    end_col = start + 1;
                col = end_col;
                rlen = col - start;

                if (style_kind == HTML_LSTYLE_PRE || (cf & HTML_FMT_CODE))
                    fid = UI_FONT_MONO;
                else if (cf & HTML_FMT_BIG)
                    fid = UI_FONT_HEADER;
                else
                    fid = UI_FONT_MONO; /* keep cell alignment with html.c link/ctrl columns */

                if (cf & HTML_FMT_BOLD)   ts |= GFX_TEXT_BOLD;
                if (cf & HTML_FMT_ITALIC) ts |= GFX_TEXT_ITALIC;
                if (cf & HTML_FMT_UNDER)  ts |= GFX_TEXT_UNDERLINE;
                if (cf & HTML_FMT_STRIKE) ts |= GFX_TEXT_STRIKE;
                if (is_lk) {
                    if (g_br.prefs.underline_links)
                        ts |= GFX_TEXT_UNDERLINE;
                    if (lidx == g_br.hover_link)
                        ts |= GFX_TEXT_INVERT;
                }

                if (fid != UI_FONT_MONO || (ts & (GFX_TEXT_BOLD | GFX_TEXT_ITALIC))) {
                    mw = gfx_measure_text_ex(s + start, rlen, fid, ts);
                    if (mw < rlen * g_br.fw)
                        mw = rlen * g_br.fw;
                } else {
                    mw = rlen * g_br.fw;
                }

                if (cf & HTML_FMT_CODE) {
                    gfx_rect_t bg = { (int16_t)(px - 1), (int16_t)y,
                                      (int16_t)(mw + 2), (int16_t)g_br.fh };
                    gfx_fill_rect(&bg, GFX_PAT_WHITE);
                    gfx_hline(bg.x, bg.y, bg.w);
                    gfx_hline(bg.x, bg.y + bg.h - 1, bg.w);
                }

                gfx_draw_text_ex(px, y + 1, s + start, rlen, fid, ts);
                cur_px = px + mw;
            }
        }
    }
}

void render_draw_rows(int r0, int r1)
{
    int vis = render_vis_rows();
    int r, ci;
    gfx_rect_t band;

    if (r0 < 0) r0 = 0;
    if (r1 > vis) r1 = vis;
    if (r1 <= r0)
        return;

    band.x = g_br.lay.view_r.x;
    band.y = (int16_t)(g_br.lay.view_r.y + r0 * g_br.fh);
    band.w = g_br.lay.view_r.w;
    band.h = (int16_t)((r1 - r0) * g_br.fh);
    if (r1 == vis) {
        int extra = (g_br.lay.view_r.y + g_br.lay.view_r.h) - (band.y + band.h);
        if (extra > 0)
            band.h = (int16_t)(band.h + extra);
    }

    gfx_push_clip(&g_br.lay.view_r);
    gfx_fill_rect(&band, GFX_PAT_WHITE);

    for (r = r0; r < r1; r++) {
        int li = g_br.top_line + r;
        if (li >= 0 && li < g_br.page->nlines)
            draw_rich_line(li, g_br.lay.view_r.y + r * g_br.fh);
    }

    draw_inline_images(r0, r1);

    for (ci = 0; ci < g_br.page->nctrls; ci++) {
        const struct html_ctrl *C = &g_br.page->ctrls[ci];
        int row = C->line - g_br.top_line;
        if (C->type != CTRL_HIDDEN && row >= r0 && row < r1)
            draw_form_ctrl(ci);
    }

    /* Draw open dropdown popup on top if any */
    if (g_br.open_dropdown >= 0 && g_br.open_dropdown < g_br.page->nctrls) {
        const struct html_ctrl *C = &g_br.page->ctrls[g_br.open_dropdown];
        gfx_rect_t dr;
        if (C->type == CTRL_SELECT && render_ctrl_rect(g_br.open_dropdown, &dr)) {
            ui_dropdown_t dd;
            const char *labels[HTML_MAX_OPTS];
            int i, n = C->nopts;
            if (n > HTML_MAX_OPTS) n = HTML_MAX_OPTS;
            for (i = 0; i < n; i++)
                labels[i] = C->opts[i].label[0] ? C->opts[i].label : C->opts[i].value;
            memset(&dd, 0, sizeof(dd));
            dd.items = labels;
            dd.count = (int16_t)n;
            dd.selected = (int16_t)C->sel_idx;
            dd.open = 1;
            ui_w_dropdown_draw_popup(&dr, &dd);
        }
    }

    gfx_pop_clip();
}

/* ---- Chrome drawing ---- */

static void tb_btn_rect(int idx, gfx_rect_t *out)
{
    out->x = (int16_t)(g_br.lay.tb_btns_r.x + 4 + idx * (TB_BTN_W + TB_BTN_GAP));
    out->y = (int16_t)(g_br.lay.tb_btns_r.y + 3);
    out->w = TB_BTN_W;
    out->h = (int16_t)(g_br.lay.tb_btns_r.h - 6);
}

int render_tb_enabled(int idx)
{
    const struct browser_tab *T = &g_br.tabs[g_br.cur_tab];
    if (idx == TB_BACK)
        return (T->hist_i > 0);
    if (idx == TB_FWD)
        return (T->hist_i >= 0 && T->hist_i + 1 < T->hist_n);
    if (idx == TB_RELOAD)
        return (!g_br.loading && g_br.cur_url[0] != '\0');
    if (idx == TB_STOP)
        return (g_br.loading != 0);
    if (idx == TB_SAVE_SITE)
        return (g_br.raw_doc && g_br.raw_doc_len > 0 && g_br.cur_url[0] != '\0');
    return 1;
}

int render_tb_hit(int mx, int my)
{
    int i;
    gfx_rect_t br;
    for (i = 0; i < TB_COUNT; i++) {
        tb_btn_rect(i, &br);
        if (gfx_rect_contains(&br, mx, my))
            return i;
    }
    return -1;
}

static void draw_toolbar_inner(void)
{
    int i;
    gfx_fill_rect(&g_br.lay.toolbar_r, GFX_PAT_WHITE);
    gfx_hline(g_br.lay.toolbar_r.x,
              g_br.lay.toolbar_r.y + g_br.lay.toolbar_r.h - 1,
              g_br.lay.toolbar_r.w);

    for (i = 0; i < TB_COUNT; i++) {
        gfx_rect_t br;
        const gfx_icon_t *ic = NULL;
        uint32_t flags = 0;
        int en = render_tb_enabled(i);

        tb_btn_rect(i, &br);
        if (!en)
            flags |= UI_BUTTON_DISABLED;
        if (g_br.tb_held == i && en)
            flags |= UI_BUTTON_PRESSED;

        if (i == TB_SIDEBAR) {
            ic = &crisp_icon_layout_glyph;
            if (g_br.prefs.bm_open)
                flags |= UI_BUTTON_TOGGLE | UI_BUTTON_ON;
        } else if (i == TB_BACK) {
            ic = &crisp_icon_arrow_left;
        } else if (i == TB_FWD) {
            ic = &crisp_icon_arrow_right;
        } else if (i == TB_RELOAD) {
            ic = &crisp_icon_reload;
        } else if (i == TB_STOP) {
            ic = &crisp_icon_close;
        } else if (i == TB_HOME) {
            ic = &crisp_icon_home;
        } else if (i == TB_SAVE_SITE) {
            ic = &crisp_icon_save;
            if (en && cache_find_url(g_br.cache, g_br.cur_url) >= 0)
                flags |= UI_BUTTON_TOGGLE | UI_BUTTON_ON;
        }

        ui_draw_icon_button(&br, ic, flags);
    }

    g_br.addr_tf.flags = g_br.focus_addr ? UI_W_FOCUSED : 0;
    g_br.addr_tf.caret_on = g_br.focus_addr ? 1 : 0;
    ui_w_textfield_draw(&g_br.lay.addr_r, &g_br.addr_tf);
}

static void draw_sidebar_inner(void)
{
    if (!g_br.prefs.bm_open || gfx_rect_empty(&g_br.lay.sb_r))
        return;

    g_br.tabsb.selected = (int16_t)g_br.prefs.sb_mode;
    g_br.tabsb.list = &g_br.sb_list;
    ui_w_tabsidebar_draw(&g_br.lay.sb_r, &g_br.tabsb);

    if (g_br.prefs.sb_mode == SB_SESSIONS && !gfx_rect_empty(&g_br.lay.sb_action_r)) {
        gfx_rect_t br = gfx_rect_inset(&g_br.lay.sb_action_r, 3, 2);
        ui_draw_icon_label_button(&br, &crisp_icon_save, "Save Session...", 0);
    } else if (g_br.prefs.sb_mode == SB_SAVED && !gfx_rect_empty(&g_br.lay.sb_search_r)) {
        gfx_rect_t sr = gfx_rect_inset(&g_br.lay.sb_search_r, 3, 2);
        int iw = (int)crisp_icon_search.w + 4;
        ui_draw_glyph(sr.x, sr.y + (sr.h - (int)crisp_icon_search.h) / 2, &crisp_icon_search, 0);
        if (sr.w > iw + 24) {
            sr.x = (int16_t)(sr.x + iw);
            sr.w = (int16_t)(sr.w - iw);
        }
        g_br.sb_search_tf.flags = g_br.focus_search ? UI_W_FOCUSED : 0;
        g_br.sb_search_tf.caret_on = g_br.focus_search ? 1 : 0;
        ui_w_textfield_draw(&sr, &g_br.sb_search_tf);
    }

    ui_w_split_draw(&g_br.lay.body_r, &g_br.split);
}

static void draw_crisp_proxy_btn_inner(void)
{
    gfx_rect_t br;
    const gfx_icon_t *ic = &crisp_icon_cloud_server;
    uint32_t flags = UI_BUTTON_TOGGLE;

    gfx_fill_rect(&g_br.lay.crisp_proxy_btn_r, GFX_PAT_WHITE);
    gfx_hline(g_br.lay.crisp_proxy_btn_r.x,
              g_br.lay.crisp_proxy_btn_r.y + g_br.lay.crisp_proxy_btn_r.h - 1,
              g_br.lay.crisp_proxy_btn_r.w);

    br.x = (int16_t)(g_br.lay.crisp_proxy_btn_r.x + 2);
    br.y = (int16_t)(g_br.lay.crisp_proxy_btn_r.y + 1);
    br.w = (int16_t)(g_br.lay.crisp_proxy_btn_r.w - 4);
    br.h = (int16_t)(g_br.lay.crisp_proxy_btn_r.h - 3);

    if (g_br.proxy_mode == PROXY_CRISP)
        flags |= UI_BUTTON_ON;
    if (g_br.crisp_proxy_btn_held)
        flags |= UI_BUTTON_PRESSED;

    ui_draw_icon_button(&br, ic, flags);
}

static void draw_all_inner(void)
{
    /* Tabs bar (left Crisp Proxy button + tabs) */
    draw_crisp_proxy_btn_inner();
    ui_w_tabs_draw(&g_br.lay.tab_r, &g_br.ui_tabs);

    /* Toolbar buttons + address bar */
    draw_toolbar_inner();

    /* Sidebar */
    draw_sidebar_inner();

    /* Page viewport & scrollbar */
    render_scroll_view_cancel();
    render_sync_scrollbar();
    render_scroll_view_sync();
    render_draw_rows(0, render_vis_rows());
    ui_draw_scrollbar(&g_br.lay.vscroll_r, &g_br.vscroll);

    /* Status bar */
    ui_w_statusbar_draw(&g_br.lay.status_r, &g_br.ui_status);
}

void render_draw_all(void)
{
    render_compute_layout();
    if (ui_win_begin_draw(g_br.win) == 0) {
        do {
            draw_all_inner();
        } while (ui_win_more_draw(g_br.win) > 0);
        ui_win_end_draw();
    } else {
        /* If redraw_live was stuck with dirty_on==0, mark dirty so the next
         * UI_EV_REDRAW paints everything cleanly without wiping chrome. */
        ui_win_invalidate(g_br.win, NULL);
    }
}

void render_draw_viewport(void)
{
    render_sync_scrollbar();
    if (ui_win_begin_scroll(g_br.win) == 0) {
        render_draw_rows(0, render_vis_rows());
        ui_draw_scrollbar(&g_br.lay.vscroll_r, &g_br.vscroll);
        ui_win_end_draw();
    } else {
        render_draw_all();
    }
}

void render_draw_line_range(int l0, int l1)
{
    int vis = render_vis_rows();
    int r0 = l0 - g_br.top_line;
    int r1 = l1 - g_br.top_line;

    if (r0 < 0) r0 = 0;
    if (r1 > vis) r1 = vis;
    if (r1 <= r0)
        return;

    if (ui_win_begin_scroll(g_br.win) == 0) {
        render_draw_rows(r0, r1);
        ui_win_end_draw();
    } else {
        render_draw_all();
    }
}

void render_draw_toolbar(void)
{
    if (ui_win_begin_scroll(g_br.win) == 0) {
        draw_toolbar_inner();
        ui_win_end_draw();
    } else {
        render_draw_all();
    }
}

void render_draw_crisp_proxy_btn(void)
{
    if (ui_win_begin_scroll(g_br.win) == 0) {
        draw_crisp_proxy_btn_inner();
        ui_win_end_draw();
    } else {
        render_draw_all();
    }
}

void render_draw_tabs(void)
{
    if (ui_win_begin_scroll(g_br.win) == 0) {
        draw_crisp_proxy_btn_inner();
        ui_w_tabs_draw(&g_br.lay.tab_r, &g_br.ui_tabs);
        ui_win_end_draw();
    } else {
        render_draw_all();
    }
}

void render_draw_status(void)
{
    if (ui_win_begin_scroll(g_br.win) == 0) {
        ui_w_statusbar_draw(&g_br.lay.status_r, &g_br.ui_status);
        ui_win_end_draw();
    } else {
        render_draw_all();
    }
}

void render_draw_addr(void)
{
    if (ui_win_begin_scroll(g_br.win) == 0) {
        g_br.addr_tf.flags = g_br.focus_addr ? UI_W_FOCUSED : 0;
        g_br.addr_tf.caret_on = g_br.focus_addr ? 1 : 0;
        ui_w_textfield_draw(&g_br.lay.addr_r, &g_br.addr_tf);
        ui_win_end_draw();
    } else {
        render_draw_all();
    }
}

/* Fast single-control redraw (used when typing in an HTML form input) */
void render_draw_ctrl(int ci)
{
    if (ci < 0 || ci >= g_br.page->nctrls)
        return;
    if (ui_win_begin_scroll(g_br.win) == 0) {
        gfx_push_clip(&g_br.lay.view_r);
        draw_form_ctrl(ci);
        gfx_pop_clip();
        ui_win_end_draw();
    } else {
        render_draw_viewport();
    }
}

/* Shared scroll view callbacks. The controller supplies the clip and offset. */
static void render_scroll_content(void *ctx, const gfx_rect_t *clip, int32_t pos)
{
    int r0, r1;
    (void)ctx;

    g_br.top_line = (int)pos;
    render_sync_scrollbar();
    r0 = ((int)clip->y - (int)g_br.lay.view_r.y) / g_br.fh;
    r1 = ((int)clip->y + (int)clip->h - (int)g_br.lay.view_r.y +
          g_br.fh - 1) / g_br.fh;
    if (r0 < 0) r0 = 0;
    if (r1 > render_vis_rows()) r1 = render_vis_rows();
    if (r1 <= r0)
        return;
    gfx_push_clip(clip);
    render_draw_rows(r0, r1);
    gfx_pop_clip();
}

static void render_scroll_chrome(void *ctx, int preview)
{
    (void)ctx;
    (void)preview;
    ui_draw_scrollbar(&g_br.lay.vscroll_r, &g_br.vscroll);
}

static void render_scroll_redraw(void *ctx)
{
    (void)ctx;
    g_br.top_line = (int)g_br.vscroll.pos;
    render_draw_all();
}

void render_scroll_view_init(void)
{
    gfx_rect_t z = { 0, 0, 0, 0 };
    ui_scroll_view_init(&g_br.vscroll_view, g_br.win, 0x7F02,
                        &g_br.vscroll, &z, &z,
                        render_scroll_content, render_scroll_chrome,
                        render_scroll_redraw, 0);
    ui_scroll_view_set_unit(&g_br.vscroll_view, g_br.fh);
}

void render_scroll_view_cancel(void)
{
    ui_scroll_view_cancel(&g_br.vscroll_view);
}

void render_scroll_view_sync(void)
{
    ui_scroll_view_sync(&g_br.vscroll_view, g_br.top_line);
}

/* Scrollbar-only redraw during deferred rapid scrolling */
void render_draw_vscroll_only(void)
{
    if (ui_win_begin_scroll(g_br.win) == 0) {
        ui_draw_scrollbar(&g_br.lay.vscroll_r, &g_br.vscroll);
        ui_win_end_draw();
    }
}

void render_draw_sidebar(void)
{
    if (!g_br.prefs.bm_open)
        return;
    if (ui_win_begin_scroll(g_br.win) == 0) {
        draw_sidebar_inner();
        ui_win_end_draw();
    } else {
        render_draw_all();
    }
}

/* All scrolling uses the shared controller's single/rapid policy. */
void render_scroll_to(int new_top)
{
    int vis = render_vis_rows();
    int max_top = g_br.page->nlines - vis;

    if (max_top < 0) max_top = 0;
    if (new_top < 0) new_top = 0;
    if (new_top > max_top) new_top = max_top;
    g_br.open_dropdown = -1;
    ui_scroll_view_scroll(&g_br.vscroll_view, new_top);
}

/* ---- Hit testing & cursor ---- */

int render_hit_link(int mx, int my)
{
    int row, li, l0, l1, len;
    const char *s;
    const unsigned char *fmt;
    unsigned char lst;
    int style_kind, centered;
    int vx = g_br.lay.view_r.x;
    int vw = g_br.lay.view_r.w;
    int tx = vx + 4;

    if (!gfx_rect_contains(&g_br.lay.view_r, mx, my))
        return -1;
    row = (my - g_br.lay.view_r.y) / g_br.fh;
    li = g_br.top_line + row;
    if (li < 0 || li >= g_br.page->nlines)
        return -1;

    /* Map 2nd row of a 2-row H1 heading back to the H1 line itself */
    if (li > 0 && g_br.page->lstyle && (g_br.page->lstyle[li] & HTML_LFLAG_CONT))
        li--;

    find_line_links(li, &l0, &l1);
    if (l0 == l1)
        return -1;

    s = g_br.page->lines[li];
    if (!s || !s[0])
        return -1;
    len = (int)strlen(s);

    /* Fast simple-render mode: left-aligned mono */
    if (g_br.prefs.simple_render) {
        int col, idx = -1;
        if (mx < tx)
            return -1;
        col = (mx - tx) / g_br.fw;
        return is_link_col_in(l0, l1, col, &idx) ? idx : -1;
    }

    fmt = g_br.page->lfmt ? g_br.page->lfmt[li] : NULL;
    lst = g_br.page->lstyle ? g_br.page->lstyle[li] : HTML_LSTYLE_NORMAL;
    style_kind = lst & HTML_LSTYLE_MASK;
    centered = (lst & HTML_LFLAG_CENTER) != 0;

    /* Headings: match draw_rich_line proportional font + centering */
    if (style_kind == HTML_LSTYLE_H1 || style_kind == HTML_LSTYLE_H2 ||
        style_kind == HTML_LSTYLE_H3 || style_kind == HTML_LSTYLE_H4) {
        int fid = (style_kind <= HTML_LSTYLE_H2) ? UI_FONT_HEADER :
                  (style_kind == HTML_LSTYLE_H3 ? UI_FONT_BODY : UI_FONT_MONO);
        uint32_t ts = GFX_TEXT_BOLD;
        int tw = gfx_measure_text_ex(s, len, fid, ts);
        int i;

        if (centered && tw < vw - 8)
            tx = vx + (vw - tw) / 2;

        for (i = l0; i < l1; i++) {
            const struct html_link *L = &g_br.page->links[i];
            int x0 = L->x0 < 0 ? 0 : (L->x0 > len ? len : L->x0);
            int x1 = L->x1 < x0 ? x0 : (L->x1 > len ? len : L->x1);
            int lx0 = tx + (x0 > 0 ? gfx_measure_text_ex(s, x0, fid, ts) : 0);
            int lx1 = tx + gfx_measure_text_ex(s, x1, fid, ts);
            if (mx >= lx0 && mx < lx1)
                return i;
        }
        return -1;
    }

    /* Blockquote / preformatted left inset */
    if (style_kind == HTML_LSTYLE_QUOTE)
        tx = vx + 12;
    else if (style_kind == HTML_LSTYLE_PRE)
        tx = vx + 8;

    if (centered) {
        int tw = len * g_br.fw;
        if (tw < vw - 8)
            tx = vx + (vw - tw) / 2;
    }

    /* Plain mono line with no inline formatting: direct cell lookup */
    if (!fmt) {
        int col, idx = -1;
        if (mx < tx)
            return -1;
        col = (mx - tx) / g_br.fw;
        return is_link_col_in(l0, l1, col, &idx) ? idx : -1;
    }

    /* Inline rich-text line: mirror draw_rich_line's exact run advancement */
    {
        int col = 0;
        int cur_px = tx;
        while (col < len) {
            unsigned char cf = fmt[col];
            int lidx = -1;
            int is_lk = is_link_col_in(l0, l1, col, &lidx);
            int start = col;
            int end_col, rlen, i;
            int px = tx + start * g_br.fw;
            int fid, mw;
            uint32_t ts = GFX_TEXT_NORMAL;

            if (px < cur_px)
                px = cur_px;

            end_col = start + crisp_find_fmt_run(fmt + start, len - start, cf);

            if (is_lk) {
                int lx1 = g_br.page->links[lidx].x1;
                if (lx1 < end_col)
                    end_col = lx1;
            } else {
                for (i = l0; i < l1; i++) {
                    int lx0 = g_br.page->links[i].x0;
                    if (lx0 > start && lx0 < end_col)
                        end_col = lx0;
                }
            }
            if (end_col <= start)
                end_col = start + 1;
            col = end_col;
            rlen = col - start;

            if (style_kind == HTML_LSTYLE_PRE || (cf & HTML_FMT_CODE))
                fid = UI_FONT_MONO;
            else if (cf & HTML_FMT_BIG)
                fid = UI_FONT_HEADER;
            else
                fid = UI_FONT_MONO;

            if (cf & HTML_FMT_BOLD)   ts |= GFX_TEXT_BOLD;
            if (cf & HTML_FMT_ITALIC) ts |= GFX_TEXT_ITALIC;
            if (cf & HTML_FMT_UNDER)  ts |= GFX_TEXT_UNDERLINE;
            if (cf & HTML_FMT_STRIKE) ts |= GFX_TEXT_STRIKE;

            if (fid != UI_FONT_MONO || (ts & (GFX_TEXT_BOLD | GFX_TEXT_ITALIC))) {
                mw = gfx_measure_text_ex(s + start, rlen, fid, ts);
                if (mw < rlen * g_br.fw)
                    mw = rlen * g_br.fw;
            } else {
                mw = rlen * g_br.fw;
            }

            if (is_lk && mx >= px && mx < px + mw)
                return lidx;
            cur_px = px + mw;
        }
    }

    return -1;
}

int render_hit_img(int mx, int my)
{
    int row, li, i;

    if (!gfx_rect_contains(&g_br.lay.view_r, mx, my))
        return -1;
    row = (my - g_br.lay.view_r.y) / g_br.fh;
    li = g_br.top_line + row;
    for (i = 0; i < g_br.page->nimgs; i++) {
        const struct html_img *I = &g_br.page->imgs[i];
        if (li >= I->line && li < I->line + I->nlines)
            return i;
    }
    return -1;
}

int render_hit_ctrl(int mx, int my)
{
    int ci;
    gfx_rect_t r;

    if (!gfx_rect_contains(&g_br.lay.view_r, mx, my))
        return -1;
    for (ci = 0; ci < g_br.page->nctrls; ci++) {
        if (render_ctrl_rect(ci, &r) && gfx_rect_contains(&r, mx, my))
            return ci;
    }
    return -1;
}

static void update_page_alt_tooltip(int mx, int my, int lk, int im)
{
    int id = 0;
    const char *text = NULL;
    gfx_rect_t anchor = { 0, 0, 0, 0 };

    if (!g_br.show_alt_text)
        return;

    if (im >= 0 && im < g_br.page->nimgs && g_br.page->imgs[im].alt[0]) {
        id = 1000 + im;
        text = g_br.page->imgs[im].alt;
    } else if (lk >= 0 && lk < g_br.page->nlinks &&
               g_br.page->links[lk].url && g_br.page->links[lk].url[0]) {
        id = 2000 + lk;
        text = g_br.page->links[lk].url;
    }

    if (id != 0 && text) {
        anchor.x = (int16_t)(mx - 4);
        anchor.y = (int16_t)(my - 4);
        anchor.w = 12;
        anchor.h = 16;
        ui_tooltip_hover(&g_br.tip, id, text, &anchor);
    } else {
        ui_tooltip_hover(&g_br.tip, 0, NULL, NULL);
    }
}

void render_update_cursor(int mx, int my)
{
    int want = UI_CURSOR_ARROW;
    int old_lk = g_br.hover_link;
    int old_im = g_br.hover_img;
    int lk = -1, im = -1;

    if (gfx_rect_contains(&g_br.lay.addr_r, mx, my) ||
        (g_br.prefs.bm_open && g_br.prefs.sb_mode == SB_SAVED &&
         gfx_rect_contains(&g_br.lay.sb_search_r, mx, my))) {
        want = UI_CURSOR_IBEAM;
    } else if (gfx_rect_contains(&g_br.lay.view_r, mx, my)) {
        int ci = render_hit_ctrl(mx, my);
        if (ci >= 0) {
            int ct = g_br.page->ctrls[ci].type;
            if (ct == CTRL_TEXT || ct == CTRL_PASSWORD || ct == CTRL_TEXTAREA)
                want = UI_CURSOR_IBEAM;
            else
                want = UI_CURSOR_HAND;
        } else {
            lk = render_hit_link(mx, my);
            if (lk >= 0) {
                want = UI_CURSOR_HAND;
            } else {
                im = render_hit_img(mx, my);
                if (im >= 0 && g_br.page->imgs[im].href[0])
                    want = UI_CURSOR_HAND;
            }
        }
    }

    if (lk != old_lk || im != old_im) {
        int old_line = (old_lk >= 0 && old_lk < g_br.page->nlinks) ? g_br.page->links[old_lk].line : -1;
        int new_line = (lk >= 0 && lk < g_br.page->nlinks) ? g_br.page->links[lk].line : -1;

        g_br.hover_link = lk;
        g_br.hover_img = im;
        if (lk >= 0)
            browser_set_status(g_br.page->links[lk].url ? g_br.page->links[lk].url : "");
        else if (im >= 0 && g_br.page->imgs[im].href[0])
            browser_set_status(g_br.page->imgs[im].href);
        else if (!g_br.loading)
            browser_set_status(g_br.cur_url);

        /* Redraw ONLY the 1-2 lines whose link hover changed */
        if (old_line >= 0) {
            int span = (g_br.page->lstyle &&
                        (g_br.page->lstyle[old_line] & HTML_LSTYLE_MASK) == HTML_LSTYLE_H1) ? 2 : 1;
            render_draw_line_range(old_line, old_line + span);
        }
        if (new_line >= 0 && new_line != old_line) {
            int span = (g_br.page->lstyle &&
                        (g_br.page->lstyle[new_line] & HTML_LSTYLE_MASK) == HTML_LSTYLE_H1) ? 2 : 1;
            render_draw_line_range(new_line, new_line + span);
        }
    }

    /* Crisp clears per-app cursor override on every UI_EV_MOUSE_MOVE
     * (cursor_move_delivered), so always assert the desired shape here. */
    g_br.cur_cursor = want;
    ui_set_cursor(want);

    if (g_br.show_alt_text)
        update_page_alt_tooltip(mx, my, lk, im);
}
