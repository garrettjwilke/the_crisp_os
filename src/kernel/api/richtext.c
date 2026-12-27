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
    switch (kind) {
    case RT_BLK_H1:
    case RT_BLK_H2:
        return UI_FONT_HEADER;
    case RT_BLK_H3:
        return UI_FONT_BODY;
    case RT_BLK_CODE:
        return UI_FONT_MONO;
    default:
        return UI_FONT_BODY;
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
    if ((blk->kind == RT_BLK_H1 || blk->kind == RT_BLK_H3) && sp->font_id == 0xFF)
        st |= GFX_TEXT_BOLD;
    if (sp->link_id != 0) {
        st |= GFX_TEXT_UNDERLINE;
        if (hover_link != 0 && sp->link_id == hover_link)
            st |= GFX_TEXT_INVERT;
    }
    if (sp->flags & RT_SPAN_BADGE)
        st |= GFX_TEXT_INVERT;
    if (sp->flags & RT_SPAN_SEARCH)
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

typedef struct {
    int32_t line_w;
    int32_t avail;
    int32_t prior_chars;
    int32_t brk_off;
    int32_t status;
} rt_scan_state_t;

extern int rt_scan_span_asm(const char *text, int len,
                            const uint8_t *wtab, rt_scan_state_t *st);

static void rt_build_wtab(const crisp_font_t *f, int bold, uint8_t *wtab)
{
    int fc = (int)f->first_char;
    int gc = (int)f->glyph_count;
    int add = bold ? 1 : 0;
    int fb_idx = ('?' >= fc && '?' < fc + gc) ? ('?' - fc) : 0;
    int fb_w = (f->advance ? (int)f->advance[fb_idx] : (int)f->max_width) + add;
    int c;

    if (fb_w > 255)
        fb_w = 255;
    for (c = 0; c < 256; c++) {
        int w;
        if (c < fc || c >= fc + gc) {
            w = fb_w;
        } else {
            w = (f->advance ? (int)f->advance[c - fc] : (int)f->max_width) + add;
            if (w > 255)
                w = 255;
        }
        wtab[c] = (uint8_t)w;
    }
}

int rt_layout(rt_doc_t *doc, int width)
{
    int b;
    int32_t y = 0;
    int32_t char_cursor = 0;
    uint16_t nlines = 0;
    int def_font;
    int cached_fid = -1;
    int cached_bold = -1;
    const crisp_font_t *cached_f = 0;
    int cached_fh = 12;
    int cached_asc = 9;
    uint8_t wtab[256];

    if (!doc || !doc->blocks || !doc->lines || doc->line_cap == 0)
        return -1;
    if (width < 24)
        width = 24;
    if (doc->layout_w == (uint16_t)width && doc->line_count > 0)
        return (int)doc->line_count;

    def_font = gfx_get_font();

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
            int32_t line_w = 0;
            int max_h = 0;
            int max_asc = 0;
            int32_t line_chars = 0;
            int32_t best_chars = 0;

            ln->block_idx = (uint16_t)b;
            ln->start_span = s_idx;
            ln->start_off = off;
            ln->char_start = char_cursor;

            while (cur_s < sp_end) {
                const rt_span_t *sp = &doc->spans[cur_s];
                int fid = rt_span_font(blk, sp);
                uint32_t st = rt_span_style(blk, sp, 0);
                int bold = (st & GFX_TEXT_BOLD) ? 1 : 0;
                rt_scan_state_t sst;
                int consumed;

                if (fid != cached_fid || bold != cached_bold) {
                    if (fid != cached_fid) {
                        cached_f = font_acquire(fid, def_font);
                        cached_fh = (int)cached_f->height + (int)cached_f->leading;
                        cached_asc = (int)cached_f->ascent;
                        cached_fid = fid;
                    }
                    rt_build_wtab(cached_f, bold, wtab);
                    cached_bold = bold;
                }

                if (cached_fh > max_h) max_h = cached_fh;
                if (cached_asc > max_asc) max_asc = cached_asc;

                if (cur_o >= sp->len) {
                    cur_s++;
                    cur_o = 0;
                    continue;
                }

                sst.line_w = line_w;
                sst.avail = avail;
                sst.prior_chars = line_chars;
                consumed = rt_scan_span_asm(sp->text + cur_o,
                                            (int)(sp->len - cur_o),
                                            wtab, &sst);
                line_w = sst.line_w;

                if (sst.brk_off >= 0) {
                    best_s = cur_s;
                    best_o = (uint16_t)(cur_o + sst.brk_off);
                    best_chars = line_chars + sst.brk_off;
                    has_break = 1;
                }

                cur_o = (uint16_t)(cur_o + consumed);
                line_chars += consumed;

                if (sst.status == 1) {
                    /* Newline */
                    break;
                }
                if (sst.status == 2) {
                    /* Overflow: backtrack to last break opportunity if any */
                    if (has_break) {
                        cur_s = best_s;
                        cur_o = best_o;
                        line_chars = best_chars;
                    }
                    break;
                }
                if (cur_o >= sp->len) {
                    cur_s++;
                    cur_o = 0;
                }
            }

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

/* Invert the exact bounding rectangles for character range [range_lo, range_hi)
 * using 68k ASM fb_invert_rect_asm (via gfx_invert_rect). */
static void rt_invert_range(const rt_doc_t *doc, const gfx_rect_t *view,
                            int32_t scroll_y, int32_t range_lo, int32_t range_hi)
{
    int i;
    int first;
    int32_t view_bot;

    if (!doc || !view || doc->line_count == 0 || range_hi <= range_lo)
        return;

    view_bot = scroll_y + (int32_t)view->h;
    first = find_first_visible_line(doc, scroll_y);
    {
        int def_font = gfx_get_font();
        int cached_fid = -1;
        const crisp_font_t *cached_f = 0;

    for (i = first; i < (int)doc->line_count; i++) {
        const rt_line_t *ln = &doc->lines[i];
        const rt_block_t *blk;
        int32_t next_char;
        int sy;
        int x;
        int sel_x0 = -1;
        int sel_x1 = -1;
        uint16_t s;
        int32_t cpos;

        if (ln->y >= view_bot)
            break;
        if (ln->char_start >= range_hi)
            break;

        /* Skip lines completely before range_lo */
        if (i + 1 < (int)doc->line_count) {
            next_char = doc->lines[i + 1].char_start;
            if (next_char <= range_lo)
                continue;
        }

        blk = &doc->blocks[ln->block_idx];
        if (blk->kind == RT_BLK_HR)
            continue;

        sy = (int)view->y + (int)(ln->y - scroll_y);
        x = (int)view->x + rt_block_left_pad(blk);
        cpos = ln->char_start;

        for (s = ln->start_span; s <= ln->end_span && s < doc->span_count; s++) {
            const rt_span_t *sp = &doc->spans[s];
            uint16_t a = (s == ln->start_span) ? ln->start_off : 0;
            uint16_t b_end = (s == ln->end_span) ? ln->end_off : sp->len;
            int fid;
            uint32_t st;
            const crisp_font_t *f;
            uint16_t j;

            if (b_end > sp->len)
                b_end = sp->len;
            if (b_end <= a)
                continue;

            fid = rt_span_font(blk, sp);
            st = rt_span_style(blk, sp, doc->hover_link);
            if (fid != cached_fid) {
                cached_f = font_acquire(fid, def_font);
                cached_fid = fid;
            }
            f = cached_f;

            for (j = a; j < b_end; j++) {
                unsigned char ch = (unsigned char)sp->text[j];
                int cw = (ch == '\n') ? 0 : rt_char_width(f, ch, st);
                if (cpos >= range_lo && cpos < range_hi && cw > 0) {
                    if (sel_x0 < 0)
                        sel_x0 = x;
                    sel_x1 = x + cw;
                }
                x += cw;
                cpos++;
            }
        }

        if (sel_x0 >= 0 && sel_x1 > sel_x0)
            gfx_invert_rect(sel_x0, sy, sel_x1 - sel_x0, (int)ln->h);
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
    {
        int def_font = gfx_get_font();
        int cached_fid = -1;
        const crisp_font_t *cached_f = 0;

    for (i = first; i < (int)doc->line_count; i++) {
        const rt_line_t *ln = &doc->lines[i];
        const rt_block_t *blk;
        int sy;
        int x;
        uint16_t s;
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

        for (s = ln->start_span; s <= ln->end_span && s < doc->span_count; s++) {
            const rt_span_t *sp = &doc->spans[s];
            uint16_t a = (s == ln->start_span) ? ln->start_off : 0;
            uint16_t b_end = (s == ln->end_span) ? ln->end_off : sp->len;
            int draw_len;
            int fid;
            uint32_t st;
            const crisp_font_t *f;
            int gy;
            gfx_text_req_t treq;

            if (b_end > sp->len)
                b_end = sp->len;
            if (b_end <= a)
                continue;
            draw_len = (int)(b_end - a);
            if (draw_len > 0 && sp->text[a + draw_len - 1] == '\n')
                draw_len--;

            fid = rt_span_font(blk, sp);
            st = rt_span_style(blk, sp, doc->hover_link);
            if (fid != cached_fid) {
                cached_f = font_acquire(fid, def_font);
                cached_fid = fid;
            }
            f = cached_f;
            gy = sy + (int)ln->ascent - (int)f->ascent;

            if (sp->flags & RT_SPAN_ICON) {
                if (doc->icons && sp->link_id < doc->icon_count)
                    gfx_draw_icon(x, sy, &doc->icons[sp->link_id]);
                x += 18;
            } else if (draw_len > 0) {
                treq.x = (int16_t)x;
                treq.y = (int16_t)gy;
                treq.font_id = (int16_t)fid;
                treq.len = (int16_t)draw_len;
                treq.style = st;
                treq.text = sp->text + a;
                x += gfx_draw_text_ex_w(&treq);
            }
        }
    }
    }

    if (sel_lo >= 0 && sel_hi > sel_lo)
        rt_invert_range(doc, view, scroll_y, sel_lo, sel_hi);

    if (doc->search && doc->search_len > 0 && first < (int)doc->line_count) {
        /* Only scan spans overlapping visible lines instead of the entire document */
        int last = first;
        while (last + 1 < (int)doc->line_count && doc->lines[last + 1].y < view_bot)
            last++;
        uint16_t s_start = doc->lines[first].start_span;
        uint16_t o_start = doc->lines[first].start_off;
        uint16_t s_end = doc->lines[last].end_span;
        uint16_t o_end = doc->lines[last].end_off;
        int32_t pos = doc->lines[first].char_start;
        uint16_t si;
        if (s_end >= doc->span_count)
            s_end = (uint16_t)(doc->span_count - 1);
        for (si = s_start; si <= s_end; si++) {
            uint16_t j0 = (si == s_start) ? o_start : 0;
            uint16_t j1 = (si == s_end && o_end < doc->spans[si].len) ? o_end : doc->spans[si].len;
            uint16_t j;
            for (j = j0; j < j1; j++, pos++) {
                if (doc->spans[si].text[j] != doc->search[0])
                    continue;
                uint16_t k = 1, s2 = si, o2 = (uint16_t)(j + 1);
                while (k < doc->search_len && s2 < doc->span_count) {
                    if (o2 >= doc->spans[s2].len) {
                        s2++;
                        o2 = 0;
                        continue;
                    }
                    if (doc->spans[s2].text[o2] != doc->search[k])
                        break;
                    o2++;
                    k++;
                }
                if (k == doc->search_len)
                    rt_invert_range(doc, view, scroll_y, pos, pos + (int32_t)doc->search_len);
            }
        }
    }

    if (doc->caret >= 0)
        rt_invert_range(doc, view, scroll_y, doc->caret, doc->caret + 1);

    if (doc->flags & RT_DOC_INVERT)
        gfx_invert_rect(view->x, view->y, view->w, view->h);

    gfx_pop_clip();
}

void rt_select_update(const rt_sel_req_t *req)
{
    rt_doc_t *doc;
    int32_t old_s, old_e, new_s, new_e;

    if (!req || !req->doc || !req->view || req->doc->line_count == 0)
        return;
    doc = req->doc;
    old_s = doc->sel_start;
    old_e = doc->sel_end;
    new_s = req->new_start;
    new_e = req->new_end;

    doc->sel_start = new_s;
    doc->sel_end = new_e;

    if (gfx_push_clip(req->view) != 0)
        return;

    /* Fast path: anchor unchanged -> symmetric diff is [min(old_e,new_e), max(old_e,new_e)) */
    if (old_s >= 0 && old_s == new_s && old_e >= 0 && new_e >= 0) {
        if (old_e != new_e) {
            int32_t lo = old_e < new_e ? old_e : new_e;
            int32_t hi = old_e < new_e ? new_e : old_e;
            rt_invert_range(doc, req->view, req->scroll_y, lo, hi);
        }
    } else {
        if (old_s >= 0 && old_e >= 0 && old_s != old_e) {
            int32_t lo = old_s < old_e ? old_s : old_e;
            int32_t hi = old_s < old_e ? old_e : old_s;
            rt_invert_range(doc, req->view, req->scroll_y, lo, hi);
        }
        if (new_s >= 0 && new_e >= 0 && new_s != new_e) {
            int32_t lo = new_s < new_e ? new_s : new_e;
            int32_t hi = new_s < new_e ? new_e : new_s;
            rt_invert_range(doc, req->view, req->scroll_y, lo, hi);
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
        /* Rasterize only lines that intersect the exposed strip. */
        int32_t strip_scroll = new_y + (int32_t)(strip.y - view->y);
        gfx_fill_rect(strip.x, strip.y, strip.w, strip.h, GFX_PAT_WHITE);
        rt_draw(doc, &strip, strip_scroll);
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

static int32_t rt_doc_len(const rt_doc_t *doc)
{
    int32_t n = 0;
    uint16_t i;
    if (!doc)
        return 0;
    for (i = 0; i < doc->span_count; i++)
        n += (int32_t)doc->spans[i].len;
    return n;
}

int rt_copy_selection(rt_doc_t *doc)
{
    char tmp[UI_CLIP_TEXT_MAX];
    int32_t lo, hi, pos = 0;
    uint16_t i;
    uint16_t n = 0;
    ui_clip_req_t req;

    if (!doc || doc->sel_start < 0 || doc->sel_end < 0 || doc->sel_start == doc->sel_end)
        return 0;
    if (doc->sel_start < doc->sel_end) {
        lo = doc->sel_start;
        hi = doc->sel_end;
    } else {
        lo = doc->sel_end;
        hi = doc->sel_start;
    }
    for (i = 0; i < doc->span_count && n + 1 < UI_CLIP_TEXT_MAX; i++) {
        uint16_t j;
        for (j = 0; j < doc->spans[i].len && n + 1 < UI_CLIP_TEXT_MAX; j++, pos++) {
            if (pos >= lo && pos < hi)
                tmp[n++] = doc->spans[i].text[j];
        }
    }
    req.mime = UI_CLIP_TEXT;
    req.len = n;
    req.data = tmp;
    req.out = 0;
    req.cap = 0;
    req.pad = 0;
    return ui_clip_set(&req);
}

int rt_handle_key(const rt_key_req_t *req)
{
    rt_doc_t *doc;
    int32_t len, caret, anchor;

    if (!req || !req->doc)
        return 0;
    doc = req->doc;
    len = rt_doc_len(doc);
    caret = doc->caret;
    if (caret < 0)
        caret = (doc->sel_end >= 0) ? doc->sel_end : 0;
    if (caret > len)
        caret = len;
    anchor = (doc->sel_start >= 0) ? doc->sel_start : caret;

    if ((req->mods & UI_MOD_CMD) && (req->key == 'c' || req->key == 'C'))
        return rt_copy_selection(doc) > 0;

    if (req->key == UI_KEY_LEFT) {
        if (caret > 0) caret--;
    } else if (req->key == UI_KEY_RIGHT) {
        if (caret < len) caret++;
    } else if (req->key == UI_KEY_HOME) {
        caret = 0;
    } else if (req->key == UI_KEY_END) {
        caret = len;
    } else {
        return 0;
    }

    doc->caret = caret;
    if (req->mods & UI_MOD_SHIFT) {
        doc->sel_start = anchor;
        doc->sel_end = caret;
    } else {
        doc->sel_start = caret;
        doc->sel_end = caret;
    }
    return 1;
}

int rt_search(rt_doc_t *doc, const char *needle)
{
    int32_t pos = 0;
    uint16_t i;
    uint16_t nlen;

    if (!doc)
        return -1;
    doc->search = needle;
    nlen = 0;
    if (needle) {
        while (needle[nlen])
            nlen++;
    }
    doc->search_len = nlen;
    if (!needle || nlen == 0)
        return -1;

    for (i = 0; i < doc->span_count; i++) {
        uint16_t j;
        for (j = 0; j < doc->spans[i].len; j++, pos++) {
            uint16_t k = 0;
            uint16_t si = i;
            uint16_t sj = j;
            int32_t p = pos;
            while (k < nlen && si < doc->span_count) {
                if (sj >= doc->spans[si].len) {
                    si++;
                    sj = 0;
                    continue;
                }
                if (doc->spans[si].text[sj] != needle[k])
                    break;
                sj++;
                k++;
            }
            if (k == nlen) {
                doc->sel_start = p;
                doc->sel_end = p + (int32_t)nlen;
                doc->caret = doc->sel_end;
                return (int)p;
            }
        }
    }
    return -1;
}
