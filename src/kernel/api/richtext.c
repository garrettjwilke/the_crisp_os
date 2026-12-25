/*
 * the crisp kernel — shared flat-span Rich Text layout & renderer (rt_*)
 *
 * Zero per-span heap allocations: apps own the block/span/line arrays.
 * Supports mixed fonts per line with baseline alignment, word wrapping,
 * ASM strip-only scrolling (rt_scroll), clickable links, and selection.
 */
#include "gui.h"
#include "font.h"
#include "kstring.h"

static int rt_default_font(uint8_t kind)
{
    int id;
    switch (kind) {
    case RT_BLK_H1:
        id = font_find("Helvetica 18");
        return id >= 0 ? id : GFX_FONT_CHICAGO_12;
    case RT_BLK_H2:
        id = font_find("Helvetica 14");
        return id >= 0 ? id : GFX_FONT_CHICAGO_12;
    case RT_BLK_H3:
        return GFX_FONT_CHICAGO_12;
    case RT_BLK_CODE:
        return GFX_FONT_TERMINUS_14;
    default:
        return GFX_FONT_GENEVA_12;
    }
}

static int rt_span_font(const rt_block_t *blk, const rt_span_t *sp)
{
    if (sp->font_id != 0xFF)
        return (int)sp->font_id;
    return rt_default_font(blk->kind);
}

static uint32_t rt_span_style(const rt_block_t *blk, const rt_span_t *sp, uint16_t hover_link)
{
    uint32_t st = (uint32_t)sp->style;
    if (blk->kind == RT_BLK_H1 && sp->font_id == 0xFF &&
        rt_default_font(RT_BLK_H1) == GFX_FONT_CHICAGO_12)
        st |= GFX_TEXT_BOLD;
    if (sp->link_id != 0) {
        st |= GFX_TEXT_UNDERLINE;
        if (hover_link != 0 && sp->link_id == hover_link)
            st |= GFX_TEXT_INVERT;
    }
    if (sp->flags & RT_SPAN_BADGE)
        st |= GFX_TEXT_INVERT;
    return st;
}

static int rt_block_left_pad(const rt_block_t *blk)
{
    int pad = (int)blk->indent;
    if (blk->kind == RT_BLK_CODE)
        pad += 8;
    else if (blk->kind == RT_BLK_QUOTE)
        pad += 12;
    else if (blk->kind == RT_BLK_LIST)
        pad += 14;
    return pad;
}

static int rt_block_right_pad(const rt_block_t *blk)
{
    if (blk->kind == RT_BLK_CODE)
        return 8;
    return 2;
}

static int rt_char_width(const crisp_font_t *f, unsigned char uc, uint32_t style)
{
    int fc = (int)f->first_char;
    int gc = (int)f->glyph_count;
    int idx;
    int w;

    if ((int)uc < fc || (int)uc >= fc + gc)
        idx = ('?' >= fc && '?' < fc + gc) ? ('?' - fc) : 0;
    else
        idx = (int)uc - fc;
    w = f->advance ? (int)f->advance[idx] : (int)f->max_width;
    if (style & GFX_TEXT_BOLD)
        w++;
    return w;
}

static int rt_measure_run(int font_id, uint32_t style, const char *s, int len)
{
    gfx_text_req_t req;
    if (len <= 0 || !s)
        return 0;
    req.x = 0;
    req.y = 0;
    req.font_id = (int16_t)font_id;
    req.len = (int16_t)len;
    req.style = style;
    req.text = s;
    return gfx_measure_text_ex(&req);
}

int rt_layout(rt_doc_t *doc, int width)
{
    int b;
    int32_t y = 0;
    int32_t char_cursor = 0;
    uint16_t nlines = 0;

    if (!doc || !doc->blocks || !doc->lines || doc->line_cap == 0)
        return -1;
    if (width < 24)
        width = 24;
    if (doc->layout_w == (uint16_t)width && doc->line_count > 0)
        return (int)doc->line_count;

    for (b = 0; b < (int)doc->block_count && nlines < doc->line_cap; b++) {
        const rt_block_t *blk = &doc->blocks[b];
        int lpad = rt_block_left_pad(blk);
        int rpad = rt_block_right_pad(blk);
        int avail = width - lpad - rpad;
        uint16_t sp_end = (uint16_t)(blk->first_span + blk->span_count);
        uint16_t s_idx;
        uint16_t off;
        int32_t blk_char_start = char_cursor;

        if (avail < 16)
            avail = 16;
        if (sp_end > doc->span_count)
            sp_end = doc->span_count;

        y += (int32_t)blk->margin_top;
        if (blk->kind == RT_BLK_CODE)
            y += 4;

        if (blk->kind == RT_BLK_HR) {
            rt_line_t *ln = &doc->lines[nlines++];
            ln->block_idx = (uint16_t)b;
            ln->start_span = blk->first_span;
            ln->start_off = 0;
            ln->end_span = blk->first_span;
            ln->end_off = 0;
            ln->y = y;
            ln->h = 10;
            ln->ascent = 5;
            ln->char_start = char_cursor;
            y += 10;
            continue;
        }

        if (blk->span_count == 0) {
            y += 8;
            continue;
        }

        s_idx = blk->first_span;
        off = 0;

        while (s_idx < sp_end && nlines < doc->line_cap) {
            rt_line_t *ln = &doc->lines[nlines];
            uint16_t cur_s = s_idx;
            uint16_t cur_o = off;
            uint16_t best_s = s_idx;
            uint16_t best_o = off;
            int has_break = 0;
            int line_w = 0;
            int max_h = 0;
            int max_asc = 0;
            int32_t line_chars = 0;
            int32_t best_chars = 0;
            int hit_nl = 0;

            ln->block_idx = (uint16_t)b;
            ln->start_span = s_idx;
            ln->start_off = off;
            ln->char_start = char_cursor;

            while (cur_s < sp_end) {
                const rt_span_t *sp = &doc->spans[cur_s];
                int fid = rt_span_font(blk, sp);
                uint32_t st = rt_span_style(blk, sp, 0);
                const crisp_font_t *f = font_acquire(fid, gfx_get_font());
                int fh = (int)f->height + (int)f->leading;
                int fasc = (int)f->ascent;

                if (fh > max_h) max_h = fh;
                if (fasc > max_asc) max_asc = fasc;

                if (cur_o >= sp->len) {
                    cur_s++;
                    cur_o = 0;
                    continue;
                }

                while (cur_o < sp->len) {
                    unsigned char ch = (unsigned char)sp->text[cur_o];
                    int cw;

                    if (ch == '\n') {
                        cur_o++;
                        line_chars++;
                        best_s = cur_s;
                        best_o = cur_o;
                        best_chars = line_chars;
                        hit_nl = 1;
                        break;
                    }

                    cw = rt_char_width(f, ch, st);
                    if (line_w + cw > avail && line_chars > 0) {
                        if (has_break) {
                            cur_s = best_s;
                            cur_o = best_o;
                            line_chars = best_chars;
                        }
                        goto line_done;
                    }

                    line_w += cw;
                    cur_o++;
                    line_chars++;

                    if (ch == ' ' || ch == '\t' || ch == '-') {
                        best_s = cur_s;
                        best_o = cur_o;
                        best_chars = line_chars;
                        has_break = 1;
                    }
                }

                if (hit_nl)
                    break;
                if (cur_o >= sp->len) {
                    cur_s++;
                    cur_o = 0;
                }
            }

        line_done:
            if (max_h < 10) max_h = 12;
            if (max_asc < 6) max_asc = max_h - 3;

            ln->end_span = cur_s;
            ln->end_off = cur_o;
            ln->y = y;
            ln->h = (uint16_t)max_h;
            ln->ascent = (uint16_t)max_asc;
            nlines++;

            y += max_h;
            char_cursor += line_chars;

            /* Advance past empty trailing span boundary */
            while (cur_s < sp_end && cur_o >= doc->spans[cur_s].len) {
                cur_s++;
                cur_o = 0;
            }
            /* Prevent infinite loop on narrow width */
            if (cur_s == s_idx && cur_o == off) {
                cur_o++;
                char_cursor++;
                while (cur_s < sp_end && cur_o >= doc->spans[cur_s].len) {
                    cur_s++;
                    cur_o = 0;
                }
            }
            s_idx = cur_s;
            off = cur_o;
        }

        if (blk->kind == RT_BLK_CODE)
            y += 5;
        else if (blk->kind == RT_BLK_H1 || blk->kind == RT_BLK_H2)
            y += 4;
        else
            y += 3;

        (void)blk_char_start;
    }

    doc->line_count = nlines;
    doc->layout_w = (uint16_t)width;
    doc->total_h = y;
    return (int)nlines;
}

static int find_first_visible_line(const rt_doc_t *doc, int32_t scroll_y)
{
    int lo = 0;
    int hi = (int)doc->line_count;
    while (lo < hi) {
        int mid = lo + ((hi - lo) >> 1);
        const rt_line_t *ln = &doc->lines[mid];
        if (ln->y + (int32_t)ln->h <= scroll_y)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static void draw_span_segment(int x, int y, int font_id, uint32_t style,
                              const char *text, int len,
                              int32_t seg_char_start,
                              int32_t sel_lo, int32_t sel_hi)
{
    gfx_text_req_t req;
    int32_t seg_end = seg_char_start + len;

    if (len <= 0)
        return;

    /* No selection overlap: single draw */
    if (sel_lo < 0 || sel_hi <= sel_lo || seg_end <= sel_lo || seg_char_start >= sel_hi) {
        req.x = (int16_t)x;
        req.y = (int16_t)y;
        req.font_id = (int16_t)font_id;
        req.len = (int16_t)len;
        req.style = style;
        req.text = text;
        gfx_draw_text_ex(&req);
        return;
    }

    /* Split into up to 3 runs: before, selected (inverted), after */
    {
        int32_t a = sel_lo > seg_char_start ? sel_lo - seg_char_start : 0;
        int32_t b = sel_hi < seg_end ? sel_hi - seg_char_start : len;
        int cx = x;

        if (a > 0) {
            req.x = (int16_t)cx;
            req.y = (int16_t)y;
            req.font_id = (int16_t)font_id;
            req.len = (int16_t)a;
            req.style = style;
            req.text = text;
            gfx_draw_text_ex(&req);
            cx += rt_measure_run(font_id, style, text, (int)a);
        }
        if (b > a) {
            uint32_t sel_st = style ^ GFX_TEXT_INVERT;
            req.x = (int16_t)cx;
            req.y = (int16_t)y;
            req.font_id = (int16_t)font_id;
            req.len = (int16_t)(b - a);
            req.style = sel_st;
            req.text = text + a;
            gfx_draw_text_ex(&req);
            cx += rt_measure_run(font_id, sel_st, text + a, (int)(b - a));
        }
        if (b < len) {
            req.x = (int16_t)cx;
            req.y = (int16_t)y;
            req.font_id = (int16_t)font_id;
            req.len = (int16_t)(len - b);
            req.style = style;
            req.text = text + b;
            gfx_draw_text_ex(&req);
        }
    }
}

void rt_draw(const rt_doc_t *doc, const gfx_rect_t *view, int32_t scroll_y)
{
    int i;
    int first;
    int32_t view_bot;
    int32_t sel_lo = -1;
    int32_t sel_hi = -1;

    if (!doc || !view || view->w <= 0 || view->h <= 0 || doc->line_count == 0)
        return;

    if (doc->sel_start >= 0 && doc->sel_end >= 0 && doc->sel_start != doc->sel_end) {
        if (doc->sel_start < doc->sel_end) {
            sel_lo = doc->sel_start;
            sel_hi = doc->sel_end;
        } else {
            sel_lo = doc->sel_end;
            sel_hi = doc->sel_start;
        }
    }

    if (gfx_push_clip(view) != 0)
        return;

    view_bot = scroll_y + (int32_t)view->h;
    first = find_first_visible_line(doc, scroll_y);

    for (i = first; i < (int)doc->line_count; i++) {
        const rt_line_t *ln = &doc->lines[i];
        const rt_block_t *blk;
        int sy;
        int x;
        uint16_t s;
        int32_t cpos;
        int is_first_in_blk;
        int is_last_in_blk;

        if (ln->y >= view_bot)
            break;

        blk = &doc->blocks[ln->block_idx];
        sy = (int)view->y + (int)(ln->y - scroll_y);
        is_first_in_blk = (i == 0 || doc->lines[i - 1].block_idx != ln->block_idx);
        is_last_in_blk = (i + 1 >= (int)doc->line_count ||
                          doc->lines[i + 1].block_idx != ln->block_idx);

        /* Block chrome */
        if (blk->kind == RT_BLK_HR) {
            gfx_separator(view->x + 2, sy + 4, view->w - 4, GFX_SEP_GRAY);
            continue;
        }
        if (blk->kind == RT_BLK_CODE) {
            int bx = view->x + 2 + (int)blk->indent;
            int bw = view->w - 4 - (int)blk->indent;
            int by = is_first_in_blk ? (sy - 3) : sy;
            int bh = (int)ln->h + (is_first_in_blk ? 3 : 0) + (is_last_in_blk ? 3 : 0);
            if (bw > 4) {
                gfx_fill_rect(bx, by, bw, bh, GFX_PAT_WHITE);
                gfx_vline(bx, by, bh);
                gfx_vline(bx + bw - 1, by, bh);
                if (is_first_in_blk)
                    gfx_hline(bx, by, bw);
                if (is_last_in_blk)
                    gfx_hline(bx, by + bh - 1, bw);
            }
        } else if (blk->kind == RT_BLK_QUOTE) {
            int qx = view->x + 4 + (int)blk->indent;
            gfx_fill_rect(qx, sy, 2, (int)ln->h, GFX_PAT_BLACK);
        } else if (blk->kind == RT_BLK_LIST && is_first_in_blk) {
            int bx = view->x + 5 + (int)blk->indent;
            int by = sy + (int)ln->ascent - 5;
            gfx_fill_rect(bx, by, 3, 3, GFX_PAT_BLACK);
        }

        x = (int)view->x + rt_block_left_pad(blk);
        cpos = ln->char_start;

        for (s = ln->start_span; s <= ln->end_span && s < doc->span_count; s++) {
            const rt_span_t *sp = &doc->spans[s];
            uint16_t a = (s == ln->start_span) ? ln->start_off : 0;
            uint16_t b_end = (s == ln->end_span) ? ln->end_off : sp->len;
            int seg_len;
            int draw_len;
            int fid;
            uint32_t st;
            const crisp_font_t *f;
            int gy;

            if (b_end > sp->len)
                b_end = sp->len;
            if (b_end <= a)
                continue;
            seg_len = (int)(b_end - a);
            draw_len = seg_len;
            if (draw_len > 0 && sp->text[a + draw_len - 1] == '\n')
                draw_len--;

            fid = rt_span_font(blk, sp);
            st = rt_span_style(blk, sp, doc->hover_link);
            f = font_acquire(fid, gfx_get_font());
            gy = sy + (int)ln->ascent - (int)f->ascent;

            if (draw_len > 0) {
                draw_span_segment(x, gy, fid, st, sp->text + a, draw_len,
                                  cpos, sel_lo, sel_hi);
                x += rt_measure_run(fid, st, sp->text + a, draw_len);
            }
            cpos += seg_len;
        }
    }

    gfx_pop_clip();
}

void rt_scroll(const rt_doc_t *doc, const gfx_rect_t *view, int32_t old_y, int32_t new_y)
{
    int32_t dy = new_y - old_y;
    gfx_rect_t strip;

    if (!doc || !view || view->w <= 0 || view->h <= 0 || dy == 0)
        return;

    if (dy >= (int32_t)view->h || dy <= -(int32_t)view->h) {
        gfx_fill_rect(view->x, view->y, view->w, view->h, GFX_PAT_WHITE);
        rt_draw(doc, view, new_y);
        return;
    }

    /* Shift existing pixels in 68k ASM, then redraw only the exposed strip */
    gfx_scroll_rect(view, 0, (int)(-dy));

    strip.x = view->x;
    strip.w = view->w;
    if (dy > 0) {
        strip.y = (int16_t)(view->y + view->h - dy);
        strip.h = (int16_t)dy;
    } else {
        strip.y = view->y;
        strip.h = (int16_t)(-dy);
    }

    if (gfx_push_clip(&strip) == 0) {
        gfx_fill_rect(strip.x, strip.y, strip.w, strip.h, GFX_PAT_WHITE);
        rt_draw(doc, view, new_y);
        gfx_pop_clip();
    }
}

int rt_hit_test(const rt_hit_req_t *req)
{
    const rt_doc_t *doc;
    const gfx_rect_t *view;
    int32_t doc_y;
    int line_idx;
    const rt_line_t *ln;
    const rt_block_t *blk;
    int x;
    uint16_t s;
    int32_t cpos;

    if (!req || !req->doc || !req->view || !req->out || req->doc->line_count == 0)
        return -1;
    doc = req->doc;
    view = req->view;
    kmemset(req->out, 0, sizeof(*req->out));

    doc_y = req->scroll_y + (int32_t)(req->y - view->y);
    if (doc_y < 0)
        doc_y = 0;

    line_idx = find_first_visible_line(doc, doc_y);
    if (line_idx >= (int)doc->line_count)
        line_idx = (int)doc->line_count - 1;

    ln = &doc->lines[line_idx];
    blk = &doc->blocks[ln->block_idx];
    req->out->block_idx = ln->block_idx;
    req->out->span_idx = ln->start_span;
    req->out->char_off = ln->start_off;
    req->out->char_index = ln->char_start;

    if (blk->kind == RT_BLK_HR)
        return 0;

    x = (int)view->x + rt_block_left_pad(blk);
    cpos = ln->char_start;

    for (s = ln->start_span; s <= ln->end_span && s < doc->span_count; s++) {
        const rt_span_t *sp = &doc->spans[s];
        uint16_t a = (s == ln->start_span) ? ln->start_off : 0;
        uint16_t b_end = (s == ln->end_span) ? ln->end_off : sp->len;
        int fid = rt_span_font(blk, sp);
        uint32_t st = rt_span_style(blk, sp, 0);
        const crisp_font_t *f = font_acquire(fid, gfx_get_font());
        uint16_t j;

        if (b_end > sp->len)
            b_end = sp->len;
        for (j = a; j < b_end; j++) {
            unsigned char ch = (unsigned char)sp->text[j];
            int cw = (ch == '\n') ? 0 : rt_char_width(f, ch, st);
            if ((int)req->x < x + (cw >> 1)) {
                req->out->span_idx = s;
                req->out->char_off = j;
                req->out->char_index = cpos;
                if ((int)req->x >= x - 2 && ch != '\n')
                    req->out->link_id = sp->link_id;
                return 0;
            }
            if ((int)req->x < x + cw && ch != '\n') {
                req->out->span_idx = s;
                req->out->char_off = (uint16_t)(j + 1);
                req->out->char_index = cpos + 1;
                req->out->link_id = sp->link_id;
                return 0;
            }
            x += cw;
            cpos++;
        }
    }

    req->out->span_idx = ln->end_span;
    req->out->char_off = ln->end_off;
    req->out->char_index = cpos;
    return 0;
}
