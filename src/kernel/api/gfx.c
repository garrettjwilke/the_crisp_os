/*
 * the crisp kernel — resident 1-bit graphics engine (TRAP #1 gfx_*)
 */
#include "gui.h"
#include "ui_theme.h"
#include "kalloc.h"
#include "kstring.h"
#include "font.h"
#include "gen_patterns.h"

static const uint8_t g_dim_ltgray[8] = {
    0x88, 0x22, 0x88, 0x22, 0x88, 0x22, 0x88, 0x22
};

#define GFX_CLIP_STACK_MAX 8
#define GFX_PRESENT_MAX    8

static fb_info_t  g_fb;
static uint8_t   *g_back;
static uint32_t   g_back_bytes;
static uint8_t   *g_snap;
static gfx_rect_t g_pq[GFX_PRESENT_MAX];
static int        g_pq_n;
static gfx_rect_t g_clip;
static gfx_rect_t g_clip_stack[GFX_CLIP_STACK_MAX];
static int        g_clip_sp;
#define GFX_PROTECT_MAX 8
static gfx_rect_t g_protect[GFX_PROTECT_MAX];
static int        g_protect_n;
static int        g_ox;
static int        g_oy;
static int        g_font_id = UI_FONT_BODY;
static int        g_dirty_track;
static int        g_dirty_has;
static int        g_dirty_x0;
static int        g_dirty_y0;
static int        g_dirty_x1;
static int        g_dirty_y1;
static int        g_ext_track;
static int        g_ext_on;
static int        g_ext_has;
static int        g_ext_x0;
static int        g_ext_y0;
static int        g_ext_x1;
static int        g_ext_y1;
static int        g_draw_front;
static int        g_fl_shown;
static int        g_fl_x;
static int        g_fl_y;
static int        g_fl_w;
static int        g_fl_h;
static char       g_fl_text[32];

static int        g_ol_x;
static int        g_ol_y;
static int        g_ol_w;
static int        g_ol_h;
static int        g_ol_shown;

static void gfx_float_label_stamp(void);
static void ol_invert_frame(int x, int y, int w, int h);
static int  gfx_rects_overlap(int ax, int ay, int aw, int ah,
                              int bx, int by, int bw, int bh);

void gfx_dirty_begin(void)
{
    g_dirty_track = 1;
    g_dirty_has = 0;
}

int gfx_dirty_end(gfx_rect_t *out)
{
    int had = g_dirty_has;
    g_dirty_track = 0;
    g_dirty_has = 0;
    if (had && out) {
        out->x = (int16_t)g_dirty_x0;
        out->y = (int16_t)g_dirty_y0;
        out->w = (int16_t)(g_dirty_x1 - g_dirty_x0);
        out->h = (int16_t)(g_dirty_y1 - g_dirty_y0);
    }
    return had;
}

static inline void dirty_touch(int x, int y, int w, int h)
{
    int x1, y1;
    if (!g_dirty_track || w <= 0 || h <= 0)
        return;
    x1 = x + w;
    y1 = y + h;
    if (!g_dirty_has) {
        g_dirty_x0 = x;
        g_dirty_y0 = y;
        g_dirty_x1 = x1;
        g_dirty_y1 = y1;
        g_dirty_has = 1;
    } else {
        if (x < g_dirty_x0) g_dirty_x0 = x;
        if (y < g_dirty_y0) g_dirty_y0 = y;
        if (x1 > g_dirty_x1) g_dirty_x1 = x1;
        if (y1 > g_dirty_y1) g_dirty_y1 = y1;
    }
}

void gfx_extent_begin(void)
{
    g_ext_track = 1;
    g_ext_on = 0;
    g_ext_has = 0;
}

void gfx_extent_enable(int on)
{
    g_ext_on = on ? 1 : 0;
}

int gfx_extent_end(gfx_rect_t *out)
{
    int had = g_ext_has;
    g_ext_track = 0;
    g_ext_on = 0;
    g_ext_has = 0;
    if (had && out) {
        out->x = (int16_t)g_ext_x0;
        out->y = (int16_t)g_ext_y0;
        out->w = (int16_t)(g_ext_x1 - g_ext_x0);
        out->h = (int16_t)(g_ext_y1 - g_ext_y0);
    }
    return had;
}

static inline void extent_touch(int x, int y, int w, int h)
{
    int x1, y1;
    if (!g_ext_track || !g_ext_on || w <= 0 || h <= 0)
        return;
    x1 = x + w;
    y1 = y + h;
    if (!g_ext_has) {
        g_ext_x0 = x;
        g_ext_y0 = y;
        g_ext_x1 = x1;
        g_ext_y1 = y1;
        g_ext_has = 1;
    } else {
        if (x < g_ext_x0) g_ext_x0 = x;
        if (y < g_ext_y0) g_ext_y0 = y;
        if (x1 > g_ext_x1) g_ext_x1 = x1;
        if (y1 > g_ext_y1) g_ext_y1 = y1;
    }
}

/* Active draw target: offscreen backbuffer when enabled, else live framebuffer */
static inline uint8_t *draw_base(void)
{
    return (g_back && !g_draw_front) ? g_back : g_fb.base;
}

void gfx_init(const fb_info_t *fb)
{
    g_fb = *fb;
    g_back = NULL;
    g_back_bytes = 0;
    g_fl_shown = 0;
    g_snap = NULL;
    g_pq_n = 0;
    g_ox = 0;
    g_oy = 0;
    g_clip_sp = 0;
    gfx_reset_clip();
    font_init();
    g_font_id = UI_FONT_BODY;
}

int gfx_backbuffer_enable(uint16_t pid)
{
    uint32_t bytes;
    if (!g_fb.base)
        return -1;
    if (g_back)
        return 0;
    bytes = (uint32_t)g_fb.stride * g_fb.height;
    g_back = (uint8_t *)kmalloc_pid(bytes, pid);
    if (!g_back)
        return -1;
    g_back_bytes = bytes;
    g_pq_n = 0;
    fb_clear_asm(g_back, bytes >> 2, 0);
    return 0;
}

void gfx_backbuffer_sync_from_fb(void)
{
    if (!g_back || !g_fb.base || g_back_bytes == 0)
        return;
    fb_scroll_asm(g_back, g_fb.base, g_back_bytes >> 2);
}

void gfx_back_free_snapshot(void)
{
    if (g_snap) {
        kfree(g_snap);
        g_snap = NULL;
    }
}

void gfx_backbuffer_disable(void)
{
    gfx_back_free_snapshot();
    g_pq_n = 0;
    if (g_back) {
        kfree(g_back);
        g_back = NULL;
        g_back_bytes = 0;
    }
}

uint8_t *gfx_back_base(void)
{
    return g_back;
}

/* Fast 32-byte movem.l snapshot of g_back for instant system-critical modals */
int gfx_back_snapshot(uint16_t pid)
{
    if (!g_back || g_back_bytes == 0)
        return -1;
    if (!g_snap) {
        g_snap = (uint8_t *)kmalloc_pid(g_back_bytes, pid);
        if (!g_snap)
            return -1;
    }
    fb_scroll_asm(g_snap, g_back, g_back_bytes >> 2);
    return 0;
}

int gfx_back_restore_snapshot(void)
{
    if (!g_back || !g_snap || g_back_bytes == 0)
        return -1;
    fb_scroll_asm(g_back, g_snap, g_back_bytes >> 2);
    gfx_back_free_snapshot();
    return 0;
}

static void gfx_copy_present_rect(int x, int y, int w, int h)
{
    if (x == 0 && w == (int)g_fb.width) {
        uint32_t off = (uint32_t)y * g_fb.stride;
        uint32_t longs = ((uint32_t)h * g_fb.stride) >> 2;
        fb_scroll_asm(g_fb.base + off, g_back + off, longs);
    } else {
        fb_copy_rect_asm(g_fb.base, g_back, g_fb.stride,
                         (uint32_t)x, (uint32_t)y, (uint32_t)y,
                         (uint32_t)w, (uint32_t)h, (int32_t)g_fb.stride);
    }
}

/* Atomically copy a dirty rectangle from backbuffer to live framebuffer */
void gfx_present_rect(int x, int y, int w, int h)
{
    if (!g_back || !g_fb.base || w <= 0 || h <= 0)
        return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int)g_fb.width)  w = (int)g_fb.width - x;
    if (y + h > (int)g_fb.height) h = (int)g_fb.height - y;
    if (w <= 0 || h <= 0)
        return;

    /* A partial copy can overwrite only part of the pointer. Restore the
     * clean under-save first, copy, then stamp. IRQ stays off so Snow
     * cannot present the hidden frame. */
    {
        uint16_t sr = irq_save();
        int hit = cursor_present_overlaps(x, y, w, h);
        int restamp = g_fl_shown &&
                      gfx_rects_overlap(x, y, w, h, g_fl_x, g_fl_y, g_fl_w, g_fl_h);
        if (restamp && !hit)
            hit = cursor_present_overlaps(g_fl_x, g_fl_y, g_fl_w, g_fl_h);
        if (hit)
            cursor_present_hide();
        gfx_copy_present_rect(x, y, w, h);
        if (restamp)
            gfx_float_label_stamp();
        if (hit)
            cursor_present_show();
        irq_restore(sr);
    }
}

void gfx_present_all(void)
{
    g_pq_n = 0;
    gfx_present_rect(0, 0, (int)g_fb.width, (int)g_fb.height);
}

void gfx_queue_present(int x, int y, int w, int h)
{
    int x1, y1;
    if (!g_back || !g_fb.base || w <= 0 || h <= 0)
        return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int)g_fb.width)  w = (int)g_fb.width - x;
    if (y + h > (int)g_fb.height) h = (int)g_fb.height - y;
    if (w <= 0 || h <= 0)
        return;

    /* If full-screen is already queued, nothing more to add */
    if (g_pq_n == 1 && g_pq[0].x == 0 && g_pq[0].y == 0 &&
        g_pq[0].w == (int16_t)g_fb.width && g_pq[0].h == (int16_t)g_fb.height)
        return;
    if (x == 0 && y == 0 && w == (int)g_fb.width && h == (int)g_fb.height) {
        g_pq[0].x = 0; g_pq[0].y = 0;
        g_pq[0].w = (int16_t)w; g_pq[0].h = (int16_t)h;
        g_pq_n = 1;
        return;
    }

    /* Deduplicate / merge with existing queued rects before appending */
    {
        int i;
        int nx1 = x + w, ny1 = y + h;
        for (i = 0; i < g_pq_n; i++) {
            int ex0 = g_pq[i].x;
            int ey0 = g_pq[i].y;
            int ex1 = ex0 + g_pq[i].w;
            int ey1 = ey0 + g_pq[i].h;
            /* New rect already covered by existing rect */
            if (x >= ex0 && y >= ey0 && nx1 <= ex1 && ny1 <= ey1)
                return;
            /* Existing rect covered by new rect: replace in place */
            if (ex0 >= x && ey0 >= y && ex1 <= nx1 && ey1 <= ny1) {
                g_pq[i].x = (int16_t)x;
                g_pq[i].y = (int16_t)y;
                g_pq[i].w = (int16_t)w;
                g_pq[i].h = (int16_t)h;
                return;
            }
            /* Merge vertically adjacent rects with identical x-span */
            if (x == ex0 && nx1 == ex1 && y <= ey1 && ny1 >= ey0) {
                int uy0 = (y < ey0) ? y : ey0;
                int uy1 = (ny1 > ey1) ? ny1 : ey1;
                g_pq[i].y = (int16_t)uy0;
                g_pq[i].h = (int16_t)(uy1 - uy0);
                return;
            }
            /* Merge horizontally adjacent rects with identical y-span */
            if (y == ey0 && ny1 == ey1 && x <= ex1 && nx1 >= ex0) {
                int ux0 = (x < ex0) ? x : ex0;
                int ux1 = (nx1 > ex1) ? nx1 : ex1;
                g_pq[i].x = (int16_t)ux0;
                g_pq[i].w = (int16_t)(ux1 - ux0);
                return;
            }
        }
    }

    if (g_pq_n < GFX_PRESENT_MAX) {
        g_pq[g_pq_n].x = (int16_t)x;
        g_pq[g_pq_n].y = (int16_t)y;
        g_pq[g_pq_n].w = (int16_t)w;
        g_pq[g_pq_n].h = (int16_t)h;
        g_pq_n++;
        return;
    }

    /* Overflow: collapse into union bbox in slot 0 */
    {
        int i;
        int ux0 = x, uy0 = y, ux1 = x + w, uy1 = y + h;
        for (i = 0; i < g_pq_n; i++) {
            x1 = g_pq[i].x + g_pq[i].w;
            y1 = g_pq[i].y + g_pq[i].h;
            if (g_pq[i].x < ux0) ux0 = g_pq[i].x;
            if (g_pq[i].y < uy0) uy0 = g_pq[i].y;
            if (x1 > ux1) ux1 = x1;
            if (y1 > uy1) uy1 = y1;
        }
        g_pq[0].x = (int16_t)ux0;
        g_pq[0].y = (int16_t)uy0;
        g_pq[0].w = (int16_t)(ux1 - ux0);
        g_pq[0].h = (int16_t)(uy1 - uy0);
        g_pq_n = 1;
    }
}

void gfx_flush_present(void)
{
    int i;

    if (!g_back || !g_fb.base || g_pq_n <= 0) {
        g_pq_n = 0;
        return;
    }

    /* If any rect touches the pointer, restore the clean under-save first,
     * copy, then stamp so leftover cursor bits cannot stick. */
    {
        uint16_t sr = irq_save();
        int hit = 0;
        int restamp = 0;
        int restamp_ol = 0;
        for (i = 0; i < g_pq_n; i++) {
            if (cursor_present_overlaps(g_pq[i].x, g_pq[i].y,
                                        g_pq[i].w, g_pq[i].h))
                hit = 1;
            if (g_fl_shown &&
                gfx_rects_overlap(g_pq[i].x, g_pq[i].y, g_pq[i].w, g_pq[i].h,
                                  g_fl_x, g_fl_y, g_fl_w, g_fl_h))
                restamp = 1;
            if (g_ol_shown &&
                gfx_rects_overlap(g_pq[i].x, g_pq[i].y, g_pq[i].w, g_pq[i].h,
                                  g_ol_x, g_ol_y, g_ol_w, g_ol_h))
                restamp_ol = 1;
        }
        if (restamp && !hit)
            hit = cursor_present_overlaps(g_fl_x, g_fl_y, g_fl_w, g_fl_h);
        if (restamp_ol && !hit)
            hit = cursor_present_overlaps(g_ol_x, g_ol_y, g_ol_w, g_ol_h);
        if (hit)
            cursor_present_hide();
        if (restamp_ol)
            fb_restore_frame_asm(g_fb.base, g_back, g_fb.stride,
                                 (uint32_t)g_ol_x, (uint32_t)g_ol_y,
                                 (uint32_t)g_ol_w, (uint32_t)g_ol_h);
        for (i = 0; i < g_pq_n; i++)
            gfx_copy_present_rect(g_pq[i].x, g_pq[i].y, g_pq[i].w, g_pq[i].h);
        if (restamp_ol)
            ol_invert_frame(g_ol_x, g_ol_y, g_ol_w, g_ol_h);
        if (restamp)
            gfx_float_label_stamp();
        if (hit)
            cursor_present_show();
        irq_restore(sr);
    }
    g_pq_n = 0;
}

fb_info_t *gfx_fb(void)
{
    return &g_fb;
}

void gfx_get_info(gfx_info_t *out)
{
    if (!out)
        return;
    out->width  = g_fb.width;
    out->height = g_fb.height;
    out->stride = g_fb.stride;
    out->bpp    = 1;
}

void gfx_reset_clip(void)
{
    g_clip_sp = 0;
    g_clip.x = 0;
    g_clip.y = 0;
    g_clip.w = (int16_t)g_fb.width;
    g_clip.h = (int16_t)g_fb.height;
}

void gfx_protect_clear(void)
{
    g_protect_n = 0;
}

void gfx_protect_add(const gfx_rect_t *r)
{
    if (!r || r->w <= 0 || r->h <= 0 || g_protect_n >= GFX_PROTECT_MAX)
        return;
    g_protect[g_protect_n++] = *r;
}

static int gfx_rect_subtract(const gfx_rect_t *a, const gfx_rect_t *b, gfx_rect_t *out)
{
    gfx_rect_t hit;
    int n = 0;
    int ax1 = a->x + a->w;
    int ay1 = a->y + a->h;
    int bx0 = b->x;
    int by0 = b->y;
    int bx1 = b->x + b->w;
    int by1 = b->y + b->h;
    int hx0, hy0, hx1, hy1;

    hx0 = a->x > bx0 ? a->x : bx0;
    hy0 = a->y > by0 ? a->y : by0;
    hx1 = ax1 < bx1 ? ax1 : bx1;
    hy1 = ay1 < by1 ? ay1 : by1;
    if (hx0 >= hx1 || hy0 >= hy1) {
        out[0] = *a;
        return 1;
    }
    hit.x = (int16_t)hx0;
    hit.y = (int16_t)hy0;
    hit.w = (int16_t)(hx1 - hx0);
    hit.h = (int16_t)(hy1 - hy0);
    if (hit.y > a->y) {
        out[n].x = a->x;
        out[n].y = a->y;
        out[n].w = a->w;
        out[n].h = (int16_t)(hit.y - a->y);
        n++;
    }
    if (hit.y + hit.h < ay1) {
        out[n].x = a->x;
        out[n].y = (int16_t)(hit.y + hit.h);
        out[n].w = a->w;
        out[n].h = (int16_t)(ay1 - (hit.y + hit.h));
        n++;
    }
    if (hit.x > a->x) {
        out[n].x = a->x;
        out[n].y = hit.y;
        out[n].w = (int16_t)(hit.x - a->x);
        out[n].h = hit.h;
        n++;
    }
    if (hit.x + hit.w < ax1) {
        out[n].x = (int16_t)(hit.x + hit.w);
        out[n].y = hit.y;
        out[n].w = (int16_t)(ax1 - (hit.x + hit.w));
        out[n].h = hit.h;
        n++;
    }
    return n;
}

static int gfx_unprotected_pieces(const gfx_rect_t *in, gfx_rect_t *out, int max)
{
    gfx_rect_t cur[16];
    gfx_rect_t next[16];
    int n = 1;
    int i, p, k;

    if (!in || in->w <= 0 || in->h <= 0 || max <= 0)
        return 0;
    cur[0] = *in;
    for (i = 0; i < g_protect_n && n > 0; i++) {
        int m = 0;
        for (p = 0; p < n; p++) {
            gfx_rect_t parts[4];
            int c = gfx_rect_subtract(&cur[p], &g_protect[i], parts);
            for (k = 0; k < c && m < 16; k++)
                next[m++] = parts[k];
        }
        n = m;
        for (p = 0; p < n; p++)
            cur[p] = next[p];
    }
    if (n > max)
        n = max;
    for (p = 0; p < n; p++)
        out[p] = cur[p];
    return n;
}

void gfx_set_clip(const gfx_rect_t *r)
{
    if (!r) {
        gfx_reset_clip();
        return;
    }
    g_clip = *r;
}

int gfx_push_clip(const gfx_rect_t *r)
{
    int x0, y0, x1, y1;
    int cx0, cy0, cx1, cy1;
    if (!r || g_clip_sp >= GFX_CLIP_STACK_MAX)
        return -1;
    g_clip_stack[g_clip_sp++] = g_clip;
    x0 = r->x + g_ox;
    y0 = r->y + g_oy;
    x1 = x0 + r->w;
    y1 = y0 + r->h;
    cx0 = g_clip.x;
    cy0 = g_clip.y;
    cx1 = g_clip.x + g_clip.w;
    cy1 = g_clip.y + g_clip.h;
    if (x0 < cx0) x0 = cx0;
    if (y0 < cy0) y0 = cy0;
    if (x1 > cx1) x1 = cx1;
    if (y1 > cy1) y1 = cy1;
    if (x0 >= x1 || y0 >= y1) {
        g_clip.x = g_clip.y = g_clip.w = g_clip.h = 0;
    } else {
        g_clip.x = (int16_t)x0;
        g_clip.y = (int16_t)y0;
        g_clip.w = (int16_t)(x1 - x0);
        g_clip.h = (int16_t)(y1 - y0);
    }
    return 0;
}

int gfx_pop_clip(void)
{
    if (g_clip_sp <= 0)
        return -1;
    g_clip = g_clip_stack[--g_clip_sp];
    return 0;
}

void gfx_set_origin(int x, int y)
{
    g_ox = x;
    g_oy = y;
}

void gfx_get_origin(int *x, int *y)
{
    if (x) *x = g_ox;
    if (y) *y = g_oy;
}

static bool clip_span(int *x, int *y, int *w, int *h)
{
    int x0 = *x;
    int y0 = *y;
    int x1 = *x + *w;
    int y1 = *y + *h;
    int cx0 = g_clip.x;
    int cy0 = g_clip.y;
    int cx1 = g_clip.x + g_clip.w;
    int cy1 = g_clip.y + g_clip.h;

    if (x0 < cx0) x0 = cx0;
    if (y0 < cy0) y0 = cy0;
    if (x1 > cx1) x1 = cx1;
    if (y1 > cy1) y1 = cy1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)g_fb.width) x1 = (int)g_fb.width;
    if (y1 > (int)g_fb.height) y1 = (int)g_fb.height;
    if (x0 >= x1 || y0 >= y1)
        return false;
    *x = x0;
    *y = y0;
    *w = x1 - x0;
    *h = y1 - y0;
    return true;
}

void gfx_clear(uint32_t pattern)
{
    uint32_t longs;
    uint8_t *base = draw_base();
    if (!base)
        return;
    if (!g_back)
        cursor_lock();
    longs = ((uint32_t)g_fb.stride * g_fb.height) >> 2;
    fb_clear_asm(base, longs, pattern);
    if (!g_back)
        cursor_unlock();
}

void gfx_fill_pattern(int x, int y, int w, int h, const gfx_pattern_t *pat)
{
    int sh = 0;
    uint32_t y_mask;
    uint8_t *base = draw_base();

    if (!base || !pat || !pat->rows || w <= 0 || h <= 0)
        return;
    if (pat->h != 8 && pat->h != 16 && pat->h != 32)
        return;
    x += g_ox;
    y += g_oy;
    extent_touch(x - g_ox, y - g_oy, w, h);
    if (!clip_span(&x, &y, &w, &h))
        return;
    dirty_touch(x, y, w, h);
    if (!g_back)
        sh = cursor_shield_rect(x, y, w, h);
    y_mask = (uint32_t)(pat->h - 1U);
    fb_fill_pat32_rect_asm(base, g_fb.stride, (uint32_t)x, (uint32_t)y,
                           (uint32_t)w, (uint32_t)h, pat->rows, y_mask);
    if (!g_back)
        cursor_unshield(sh);
}

int gfx_get_builtin_pat(int id, gfx_pattern_t *out, uint32_t *rows_out)
{
    int i;
    if (!out || !rows_out || id < 0 || id >= CRISP_PNG_PAT_COUNT)
        return -1;
    if (id == GFX_PAT_WHITE || id == GFX_PAT_BLACK) {
        uint32_t fill = (id == GFX_PAT_BLACK) ? 0xFFFFFFFFU : 0U;
        out->w = 8;
        out->h = 8;
        out->reserved = 0;
        for (i = 0; i < 8; i++)
            rows_out[i] = fill;
        out->rows = rows_out;
        return 0;
    }
    out->w = g_builtin_pats[id].w;
    out->h = g_builtin_pats[id].h;
    out->reserved = 0;
    for (i = 0; i < (int)out->h && i < 32; i++)
        rows_out[i] = g_builtin_pats[id].rows[i];
    out->rows = rows_out;
    return 0;
}

void gfx_fill_rect(int x, int y, int w, int h, uint32_t pattern)
{
    uint8_t byte;
    int sh = 0;
    uint8_t *base = draw_base();

    if (!base || w <= 0 || h <= 0)
        return;
    g_ui_perf.fills++;
    g_ui_perf.fill_pixels += (uint32_t)w * (uint32_t)h;
    if (pattern > GFX_PAT_BLACK) {
        if (pattern >= CRISP_PNG_PAT_COUNT)
            pattern = GFX_PAT_GRAY;
        gfx_fill_pattern(x, y, w, h, &g_builtin_pats[pattern]);
        return;
    }
    x += g_ox;
    y += g_oy;
    extent_touch(x - g_ox, y - g_oy, w, h);
    if (!clip_span(&x, &y, &w, &h))
        return;
    dirty_touch(x, y, w, h);
    if (!g_back)
        sh = cursor_shield_rect(x, y, w, h);
    byte = pattern ? 0xFFU : 0x00U;
    fb_fill_rect_asm(base, g_fb.stride, (uint32_t)x, (uint32_t)y,
                     (uint32_t)w, (uint32_t)h, byte);
    if (!g_back)
        cursor_unshield(sh);
}

void gfx_hline(int x, int y, int w)
{
    gfx_fill_rect(x, y, w, 1, 1);
}

void gfx_vline(int x, int y, int h)
{
    int w = 1;
    int sh = 0;
    uint8_t *base = draw_base();
    if (!base || h <= 0)
        return;
    x += g_ox;
    y += g_oy;
    extent_touch(x - g_ox, y - g_oy, w, h);
    if (!clip_span(&x, &y, &w, &h))
        return;
    dirty_touch(x, y, w, h);
    if (!g_back)
        sh = cursor_shield_rect(x, y, w, h);
    fb_vline_asm(base, g_fb.stride, (uint32_t)x, (uint32_t)y, (uint32_t)h);
    if (!g_back)
        cursor_unshield(sh);
}

void gfx_frame_rect(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0)
        return;
    gfx_hline(x, y, w);
    gfx_hline(x, y + h - 1, w);
    gfx_vline(x, y, h);
    gfx_vline(x + w - 1, y, h);
}

void gfx_box(int x, int y, int w, int h, uint32_t style, uint32_t fill)
{
    if (w <= 0 || h <= 0)
        return;
    if (style == GFX_BOX_INSET) {
        gfx_fill_rect(x, y, w, h, fill ? fill : GFX_PAT_LTGRAY);
        gfx_frame_rect(x, y, w, h);
        if (w > 2 && h > 2) {
            gfx_hline(x + 1, y + 1, w - 2);
            gfx_vline(x + 1, y + 1, h - 2);
        }
        return;
    }
    if (style == GFX_BOX_FILL || fill)
        gfx_fill_rect(x, y, w, h, fill);
    gfx_frame_rect(x, y, w, h);
    if (style == GFX_BOX_DOUBLE && w > 4 && h > 4)
        gfx_frame_rect(x + 2, y + 2, w - 4, h - 4);
}

void gfx_box_pattern(int x, int y, int w, int h, uint32_t style, const gfx_pattern_t *pat)
{
    if (w <= 0 || h <= 0)
        return;
    if (pat)
        gfx_fill_pattern(x, y, w, h, pat);
    else if (style == GFX_BOX_INSET)
        gfx_fill_rect(x, y, w, h, GFX_PAT_LTGRAY);
    else if (style == GFX_BOX_FILL)
        gfx_fill_rect(x, y, w, h, GFX_PAT_WHITE);
    gfx_frame_rect(x, y, w, h);
    if (style == GFX_BOX_INSET && w > 2 && h > 2) {
        gfx_hline(x + 1, y + 1, w - 2);
        gfx_vline(x + 1, y + 1, h - 2);
    } else if (style == GFX_BOX_DOUBLE && w > 4 && h > 4) {
        gfx_frame_rect(x + 2, y + 2, w - 4, h - 4);
    }
}

/* Horizontal inset of row j (0 = outer edge) inside a quarter-circle of
 * radius r. Small radii are the common case (tiles, buttons, keys). */
static int round_corner_inset(int r, int j)
{
    int limit = 4 * r * r;
    int dy = 2 * r - 1 - 2 * j;
    int dy2 = dy * dy;
    int x;

    if (j < 0)
        j = 0;
    if (j >= r)
        return 0;
    for (x = 0; x < r; x++) {
        int dx = 2 * r - 1 - 2 * x;
        if (dx * dx + dy2 <= limit)
            return x;
    }
    return r;
}

void gfx_fill_round_rect(int x, int y, int w, int h, int radius, uint32_t pattern)
{
    int r = radius;
    int j;
    int mid;

    if (w <= 0 || h <= 0)
        return;
    if (r > w / 2)
        r = w / 2;
    if (r > h / 2)
        r = h / 2;
    if (r <= 0) {
        gfx_fill_rect(x, y, w, h, pattern);
        return;
    }
    for (j = 0; j < r; j++) {
        int in = round_corner_inset(r, j);
        gfx_fill_rect(x + in, y + j, w - 2 * in, 1, pattern);
        gfx_fill_rect(x + in, y + h - 1 - j, w - 2 * in, 1, pattern);
    }
    mid = h - 2 * r;
    if (mid > 0)
        gfx_fill_rect(x, y + r, w, mid, pattern);
}

void gfx_frame_round_rect(int x, int y, int w, int h, int radius, int thickness)
{
    int r = radius;
    int t = thickness;
    int ri;
    int j;
    int mid;

    if (w <= 0 || h <= 0 || t <= 0)
        return;
    if (t > w / 2)
        t = w / 2;
    if (t > h / 2)
        t = h / 2;
    if (t <= 0)
        return;
    if (r > w / 2)
        r = w / 2;
    if (r > h / 2)
        r = h / 2;
    if (r <= 0) {
        if (t == 1) {
            gfx_frame_rect(x, y, w, h);
            return;
        }
        gfx_fill_rect(x, y, w, t, GFX_PAT_BLACK);
        gfx_fill_rect(x, y + h - t, w, t, GFX_PAT_BLACK);
        gfx_fill_rect(x, y + t, t, h - 2 * t, GFX_PAT_BLACK);
        gfx_fill_rect(x + w - t, y + t, t, h - 2 * t, GFX_PAT_BLACK);
        return;
    }
    ri = r - t;
    if (ri < 0)
        ri = 0;

    /* Top/bottom corner bands: outer arc minus inner arc. */
    for (j = 0; j < r; j++) {
        int o = round_corner_inset(r, j);
        int xl = x + o;
        int xr = x + w - o;
        int hole = 0;
        int il = 0;
        int ir = 0;
        int jj = j - t;

        if (jj >= 0 && h > 2 * t && w > 2 * t) {
            int oi = 0;
            if (ri > 0) {
                int d = jj;
                int other = ri - 1 - jj;
                if (other < d)
                    d = other;
                if (d < 0)
                    d = 0;
                oi = round_corner_inset(ri, d);
            }
            il = x + t + oi;
            ir = x + w - t - oi;
            if (il < ir)
                hole = 1;
        }
        if (!hole) {
            gfx_fill_rect(xl, y + j, xr - xl, 1, GFX_PAT_BLACK);
            gfx_fill_rect(xl, y + h - 1 - j, xr - xl, 1, GFX_PAT_BLACK);
        } else {
            if (il > xl) {
                gfx_fill_rect(xl, y + j, il - xl, 1, GFX_PAT_BLACK);
                gfx_fill_rect(xl, y + h - 1 - j, il - xl, 1, GFX_PAT_BLACK);
            }
            if (xr > ir) {
                gfx_fill_rect(ir, y + j, xr - ir, 1, GFX_PAT_BLACK);
                gfx_fill_rect(ir, y + h - 1 - j, xr - ir, 1, GFX_PAT_BLACK);
            }
        }
    }

    /* Straight sides between the corner bands. */
    mid = h - 2 * r;
    if (mid > 0) {
        if (x + t < x + w - t) {
            gfx_fill_rect(x, y + r, t, mid, GFX_PAT_BLACK);
            gfx_fill_rect(x + w - t, y + r, t, mid, GFX_PAT_BLACK);
        } else {
            gfx_fill_rect(x, y + r, w, mid, GFX_PAT_BLACK);
        }
    }
}

void gfx_separator(int x, int y, int len, uint32_t flags)
{
    int gray = (flags & GFX_SEP_GRAY) != 0;
    int dbl = (flags & GFX_SEP_DOUBLE) != 0;
    int vert = (flags & GFX_SEP_V) != 0;
    uint32_t pat = gray ? GFX_PAT_GRAY : GFX_PAT_BLACK;

    if (len <= 0)
        return;
    if (vert) {
        gfx_fill_rect(x, y, 1, len, pat);
        if (dbl)
            gfx_fill_rect(x + 2, y, 1, len, pat);
    } else {
        gfx_fill_rect(x, y, len, 1, pat);
        if (dbl)
            gfx_fill_rect(x, y + 2, len, 1, pat);
    }
}

void gfx_invert_rect(int x, int y, int w, int h)
{
    int sh = 0;
    uint8_t *base = draw_base();
    if (!base || w <= 0 || h <= 0)
        return;
    x += g_ox;
    y += g_oy;
    extent_touch(x - g_ox, y - g_oy, w, h);
    if (!clip_span(&x, &y, &w, &h))
        return;
    dirty_touch(x, y, w, h);
    if (!g_back)
        sh = cursor_shield_rect(x, y, w, h);
    fb_invert_rect_asm(base, g_fb.stride, (uint32_t)x, (uint32_t)y,
                       (uint32_t)w, (uint32_t)h);
    if (!g_back)
        cursor_unshield(sh);
}

static void xor_pixel(uint8_t *base, int x, int y)
{
    uint8_t *p;
    if (x < g_clip.x || y < g_clip.y || x >= g_clip.x + g_clip.w || y >= g_clip.y + g_clip.h)
        return;
    if (x < 0 || y < 0 || x >= (int)g_fb.width || y >= (int)g_fb.height)
        return;
    p = base + (uint32_t)y * g_fb.stride + (uint32_t)(x >> 3);
    *p = (uint8_t)(*p ^ (uint8_t)(0x80u >> (x & 7)));
}

static void xor_line(uint8_t *base, int x0, int y0, int x1, int y1)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    int x = x0;
    int y = y0;

    for (;;) {
        int e2;
        xor_pixel(base, x, y);
        if (x == x1 && y == y1)
            break;
        e2 = err * 2;
        if (e2 > -dy) {
            err -= dy;
            x += sx;
        }
        if (e2 < dx) {
            err += dx;
            y += sy;
        }
    }
}

void gfx_xor_segs(const gfx_seg_t *segs, int n)
{
    uint8_t *base = draw_base();
    int i;
    int sh = 0;
    int minx, miny, maxx, maxy;

    if (!base || !segs || n <= 0)
        return;
    if (n > 256)
        n = 256;
    minx = miny = 0x7fff;
    maxx = maxy = -1;
    for (i = 0; i < n; i++) {
        int x0 = (int)segs[i].x0 + g_ox;
        int y0 = (int)segs[i].y0 + g_oy;
        int x1 = (int)segs[i].x1 + g_ox;
        int y1 = (int)segs[i].y1 + g_oy;
        if (x0 < minx) minx = x0;
        if (y0 < miny) miny = y0;
        if (x1 < minx) minx = x1;
        if (y1 < miny) miny = y1;
        if (x0 > maxx) maxx = x0;
        if (y0 > maxy) maxy = y0;
        if (x1 > maxx) maxx = x1;
        if (y1 > maxy) maxy = y1;
    }
    if (maxx < minx || maxy < miny)
        return;
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= (int)g_fb.width) maxx = (int)g_fb.width - 1;
    if (maxy >= (int)g_fb.height) maxy = (int)g_fb.height - 1;
    if (maxx < minx || maxy < miny)
        return;
    extent_touch(minx - g_ox, miny - g_oy, maxx - minx + 1, maxy - miny + 1);
    dirty_touch(minx, miny, maxx - minx + 1, maxy - miny + 1);
    if (!g_back)
        sh = cursor_shield_rect(minx, miny, maxx - minx + 1, maxy - miny + 1);
    for (i = 0; i < n; i++) {
        xor_line(base,
                 (int)segs[i].x0 + g_ox, (int)segs[i].y0 + g_oy,
                 (int)segs[i].x1 + g_ox, (int)segs[i].y1 + g_oy);
    }
    if (!g_back)
        cursor_unshield(sh);
}

/* Overlay a light-gray dither veil over a rect (68k ASM longword OR) */
void gfx_dim_rect(int x, int y, int w, int h)
{
    int sh = 0;
    uint8_t *base = draw_base();

    if (!base || w <= 0 || h <= 0)
        return;
    x += g_ox;
    y += g_oy;
    /* Dim is a veil, not content. Screen-space pieces must not grow overflow. */
    if (!clip_span(&x, &y, &w, &h))
        return;
    if (!g_back)
        sh = cursor_shield_rect(x, y, w, h);
    fb_dim_rect_asm(base, g_fb.stride, (uint32_t)x, (uint32_t)y,
                    (uint32_t)w, (uint32_t)h, g_dim_ltgray);
    if (!g_back)
        cursor_unshield(sh);
}

static void gfx_scroll_clipped(int x, int y, int w, int h, int dx, int dy)
{
    int cw, ch;
    int sy0, dy0, step, row;
    int sh = 0;
    uint8_t *base = draw_base();

    if (!base || w <= 0 || h <= 0)
        return;
    cw = w - (dx < 0 ? -dx : dx);
    ch = h - (dy < 0 ? -dy : dy);
    if (cw <= 0 || ch <= 0)
        return;

    if (!g_back)
        sh = cursor_shield_rect(x, y, w, h);

    if (dy > 0) {
        sy0 = y + ch - 1;
        dy0 = y + dy + ch - 1;
        step = -1;
    } else {
        sy0 = y - dy;
        dy0 = y;
        step = 1;
    }

    if (dx == 0) {
        fb_copy_rect_asm(base, base, g_fb.stride,
                         (uint32_t)x, (uint32_t)dy0, (uint32_t)sy0,
                         (uint32_t)w, (uint32_t)ch,
                         step * (int32_t)g_fb.stride);
    } else {
        /* Overlapping horizontal shift: snapshot each source row, then BitBlt. */
        uint8_t tmp[128];
        int sx0 = dx < 0 ? x - dx : x;
        int dx_start = dx < 0 ? x : x + dx;
        int nbytes = (int)g_fb.stride;
        if (nbytes > (int)sizeof(tmp))
            nbytes = (int)sizeof(tmp);
        for (row = 0; row < ch; row++) {
            const uint8_t *src = base + (uint32_t)(sy0 + row * step) * g_fb.stride;
            fb_bitblt_req_t req;
            kmemcpy(tmp, src, (uint32_t)nbytes);
            if (nbytes < (int)sizeof(tmp))
                tmp[nbytes] = 0;
            req.dst = base;
            req.src = tmp;
            req.dst_stride = g_fb.stride;
            req.src_stride = (uint16_t)nbytes;
            req.dx = (uint16_t)dx_start;
            req.dy = (uint16_t)(dy0 + row * step);
            req.sx = (uint16_t)sx0;
            req.sy = 0;
            req.w = (uint16_t)cw;
            req.h = 1;
            req.mode = GFX_BLIT_COPY;
            fb_bitblt_asm(&req);
        }
    }

    if (!g_back)
        cursor_unshield(sh);
}

void gfx_scroll_rect(const gfx_rect_t *r, int dx, int dy)
{
    int x, y, w, h;
    gfx_rect_t clipped;
    gfx_rect_t pieces[16];
    int n, i;

    if (!r || r->w <= 0 || r->h <= 0)
        return;
    if (dx == 0 && dy == 0)
        return;
    g_ui_perf.strip_moves++;
    {
        int cw = r->w - (dx < 0 ? -dx : dx);
        int ch = r->h - (dy < 0 ? -dy : dy);
        if (cw > 0 && ch > 0)
            g_ui_perf.strip_pixels += (uint32_t)cw * (uint32_t)ch;
    }
    x = r->x + g_ox;
    y = r->y + g_oy;
    w = r->w;
    h = r->h;
    extent_touch(r->x, r->y, r->w, r->h);
    if (!clip_span(&x, &y, &w, &h))
        return;
    dirty_touch(x, y, w, h);

    clipped.x = (int16_t)x;
    clipped.y = (int16_t)y;
    clipped.w = (int16_t)w;
    clipped.h = (int16_t)h;
    if (g_protect_n <= 0) {
        gfx_scroll_clipped(x, y, w, h, dx, dy);
        return;
    }
    n = gfx_unprotected_pieces(&clipped, pieces, 16);
    for (i = 0; i < n; i++)
        gfx_scroll_clipped(pieces[i].x, pieces[i].y, pieces[i].w, pieces[i].h, dx, dy);
}

int gfx_bitblt(const gfx_bitblt_req_t *req)
{
    gfx_bitblt_req_t clip;
    fb_bitblt_req_t hw;
    uint8_t *base = draw_base();
    int dx, dy, sx, sy, w, h;
    int sh = 0;

    if (!base || !req || !req->src || req->src_stride == 0 ||
        req->w <= 0 || req->h <= 0)
        return -1;
    g_ui_perf.bitblts++;
    g_ui_perf.fill_pixels += (uint32_t)req->w * (uint32_t)req->h;

    clip = *req;
    dx = (int)clip.dx + g_ox;
    dy = (int)clip.dy + g_oy;
    sx = (int)clip.sx;
    sy = (int)clip.sy;
    w = (int)clip.w;
    h = (int)clip.h;
    extent_touch((int)req->dx, (int)req->dy, (int)req->w, (int)req->h);

    if (dx < g_clip.x) {
        sx += g_clip.x - dx;
        w -= g_clip.x - dx;
        dx = g_clip.x;
    }
    if (dy < g_clip.y) {
        sy += g_clip.y - dy;
        h -= g_clip.y - dy;
        dy = g_clip.y;
    }
    if (dx + w > g_clip.x + g_clip.w)
        w = g_clip.x + g_clip.w - dx;
    if (dy + h > g_clip.y + g_clip.h)
        h = g_clip.y + g_clip.h - dy;
    if (dx < 0) {
        sx -= dx;
        w += dx;
        dx = 0;
    }
    if (dy < 0) {
        sy -= dy;
        h += dy;
        dy = 0;
    }
    if (dx + w > (int)g_fb.width)
        w = (int)g_fb.width - dx;
    if (dy + h > (int)g_fb.height)
        h = (int)g_fb.height - dy;
    if (sx < 0 || sy < 0)
        return 0;
    {
        int src_w = (int)clip.src_stride * 8;
        if (sx >= src_w)
            return 0;
        if (sx + w > src_w)
            w = src_w - sx;
    }
    if (w <= 0 || h <= 0)
        return 0;

    dirty_touch(dx, dy, w, h);
    if (!g_back)
        sh = cursor_shield_rect(dx, dy, w, h);

    if (g_protect_n <= 0) {
        hw.dst = base;
        hw.src = clip.src;
        hw.dst_stride = g_fb.stride;
        hw.src_stride = clip.src_stride;
        hw.dx = (uint16_t)dx;
        hw.dy = (uint16_t)dy;
        hw.sx = (uint16_t)sx;
        hw.sy = (uint16_t)sy;
        hw.w = (uint16_t)w;
        hw.h = (uint16_t)h;
        hw.mode = clip.mode;
        fb_bitblt_asm(&hw);
    } else {
        gfx_rect_t dest;
        gfx_rect_t pieces[16];
        int n, i;

        dest.x = (int16_t)dx;
        dest.y = (int16_t)dy;
        dest.w = (int16_t)w;
        dest.h = (int16_t)h;
        n = gfx_unprotected_pieces(&dest, pieces, 16);
        for (i = 0; i < n; i++) {
            hw.dst = base;
            hw.src = clip.src;
            hw.dst_stride = g_fb.stride;
            hw.src_stride = clip.src_stride;
            hw.dx = (uint16_t)pieces[i].x;
            hw.dy = (uint16_t)pieces[i].y;
            hw.sx = (uint16_t)(sx + (pieces[i].x - dx));
            hw.sy = (uint16_t)(sy + (pieces[i].y - dy));
            hw.w = (uint16_t)pieces[i].w;
            hw.h = (uint16_t)pieces[i].h;
            hw.mode = clip.mode;
            fb_bitblt_asm(&hw);
        }
    }

    if (!g_back)
        cursor_unshield(sh);
    return 0;
}

void gfx_blit_many(const gfx_bitblt_req_t *reqs, int count)
{
    uint8_t *base = draw_base();
    int i, sh = 0;
    int ux0 = 0, uy0 = 0, ux1 = 0, uy1 = 0, any = 0;

    if (!base || !reqs || count <= 0)
        return;

    /* Shield the cursor once for the whole batch instead of per tile. */
    if (!g_back) {
        for (i = 0; i < count; i++) {
            const gfx_bitblt_req_t *r = &reqs[i];
            int dx, dy, x1, y1;
            if (!r->src || r->src_stride == 0 || r->w <= 0 || r->h <= 0)
                continue;
            dx = (int)r->dx + g_ox;
            dy = (int)r->dy + g_oy;
            x1 = dx + r->w;
            y1 = dy + r->h;
            if (dx < g_clip.x) dx = g_clip.x;
            if (dy < g_clip.y) dy = g_clip.y;
            if (x1 > g_clip.x + g_clip.w) x1 = g_clip.x + g_clip.w;
            if (y1 > g_clip.y + g_clip.h) y1 = g_clip.y + g_clip.h;
            if (dx < 0) dx = 0;
            if (dy < 0) dy = 0;
            if (x1 > (int)g_fb.width) x1 = (int)g_fb.width;
            if (y1 > (int)g_fb.height) y1 = (int)g_fb.height;
            if (dx >= x1 || dy >= y1)
                continue;
            if (!any) {
                ux0 = dx; uy0 = dy; ux1 = x1; uy1 = y1;
                any = 1;
            } else {
                if (dx < ux0) ux0 = dx;
                if (dy < uy0) uy0 = dy;
                if (x1 > ux1) ux1 = x1;
                if (y1 > uy1) uy1 = y1;
            }
        }
        if (any)
            sh = cursor_shield_rect(ux0, uy0, ux1 - ux0, uy1 - uy0);
    }

    for (i = 0; i < count; i++) {
        const gfx_bitblt_req_t *req = &reqs[i];
        fb_bitblt_req_t hw;
        int dx, dy, sx, sy, w, h;

        if (!req->src || req->src_stride == 0 || req->w <= 0 || req->h <= 0)
            continue;
        g_ui_perf.bitblts++;
        g_ui_perf.fill_pixels += (uint32_t)req->w * (uint32_t)req->h;
        dx = (int)req->dx + g_ox;
        dy = (int)req->dy + g_oy;
        sx = (int)req->sx;
        sy = (int)req->sy;
        w = (int)req->w;
        h = (int)req->h;
        extent_touch((int)req->dx, (int)req->dy, (int)req->w, (int)req->h);

        /* Fast 16x16 opaque tile path (board repaints) with no clip math. */
        if (g_protect_n <= 0 && req->mode == GFX_BLIT_COPY &&
            sx == 0 && sy == 0 && w == 16 && h == 16 &&
            req->src_stride == 2 && (dx & 7) == 0 &&
            dx >= g_clip.x && dy >= g_clip.y &&
            dx + w <= g_clip.x + g_clip.w &&
            dy + h <= g_clip.y + g_clip.h &&
            dx >= 0 && dy >= 0 &&
            dx + w <= (int)g_fb.width && dy + h <= (int)g_fb.height) {
            dirty_touch(dx, dy, w, h);
            fb_blit_tile16_asm(base + (uint32_t)dy * g_fb.stride + (dx >> 3),
                               req->src, g_fb.stride);
            continue;
        }

        if (dx < g_clip.x) {
            sx += g_clip.x - dx;
            w -= g_clip.x - dx;
            dx = g_clip.x;
        }
        if (dy < g_clip.y) {
            sy += g_clip.y - dy;
            h -= g_clip.y - dy;
            dy = g_clip.y;
        }
        if (dx + w > g_clip.x + g_clip.w)
            w = g_clip.x + g_clip.w - dx;
        if (dy + h > g_clip.y + g_clip.h)
            h = g_clip.y + g_clip.h - dy;
        if (dx < 0) {
            sx -= dx;
            w += dx;
            dx = 0;
        }
        if (dy < 0) {
            sy -= dy;
            h += dy;
            dy = 0;
        }
        if (dx + w > (int)g_fb.width)
            w = (int)g_fb.width - dx;
        if (dy + h > (int)g_fb.height)
            h = (int)g_fb.height - dy;
        if (sx < 0 || sy < 0)
            continue;
        {
            int src_w = (int)req->src_stride * 8;
            if (sx >= src_w)
                continue;
            if (sx + w > src_w)
                w = src_w - sx;
        }
        if (w <= 0 || h <= 0)
            continue;
        dirty_touch(dx, dy, w, h);

        hw.dst = base;
        hw.src = req->src;
        hw.dst_stride = g_fb.stride;
        hw.src_stride = req->src_stride;
        hw.dx = (uint16_t)dx;
        hw.dy = (uint16_t)dy;
        hw.sx = (uint16_t)sx;
        hw.sy = (uint16_t)sy;
        hw.w = (uint16_t)w;
        hw.h = (uint16_t)h;
        hw.mode = req->mode;

        if (g_protect_n <= 0) {
            fb_bitblt_asm(&hw);
        } else {
            gfx_rect_t dest;
            gfx_rect_t pieces[16];
            int n, k;
            dest.x = (int16_t)dx;
            dest.y = (int16_t)dy;
            dest.w = (int16_t)w;
            dest.h = (int16_t)h;
            n = gfx_unprotected_pieces(&dest, pieces, 16);
            for (k = 0; k < n; k++) {
                hw.dx = (uint16_t)pieces[k].x;
                hw.dy = (uint16_t)pieces[k].y;
                hw.sx = (uint16_t)(sx + (pieces[k].x - dx));
                hw.sy = (uint16_t)(sy + (pieces[k].y - dy));
                hw.w = (uint16_t)pieces[k].w;
                hw.h = (uint16_t)pieces[k].h;
                fb_bitblt_asm(&hw);
            }
        }
    }

    if (!g_back && sh)
        cursor_unshield(sh);
}

int gfx_draw_icon(int x, int y, const gfx_icon_t *icon)
{
    gfx_bitblt_req_t req;
    uint8_t *base = draw_base();
    int dx, dy, w, h;

    if (!base || !icon || !icon->bits || icon->w == 0 || icon->h == 0 || icon->stride == 0)
        return -1;

    /* Fast single-pass 68k ASM path for unclipped 16px and 32px icons */
    dx = x + g_ox;
    dy = y + g_oy;
    w = (int)icon->w;
    h = (int)icon->h;
    if (((w == 16 && icon->stride == 2) || (w == 32 && icon->stride == 4)) &&
        dx >= g_clip.x && dy >= g_clip.y &&
        dx + w <= g_clip.x + g_clip.w && dy + h <= g_clip.y + g_clip.h &&
        dx >= 0 && dy >= 0 &&
        dx + w <= (int)g_fb.width && dy + h <= (int)g_fb.height) {
        int shift = dx & 7;
        int bx = dx >> 3;
        int need = (w >> 3) + (shift ? 1 : 0);
        if (bx + need <= (int)g_fb.stride) {
            int sh = 0;
            uint8_t *dst = base + (uint32_t)dy * g_fb.stride + (uint32_t)bx;
            extent_touch(x, y, w, h);
            dirty_touch(dx, dy, w, h);
            if (!g_back)
                sh = cursor_shield_rect(dx, dy, w, h);
            if (w == 16)
                fb_blit_icon16_asm(dst, g_fb.stride, icon->bits, icon->mask,
                                   (uint32_t)h, (uint32_t)shift);
            else
                fb_blit_icon32_asm(dst, g_fb.stride, icon->bits, icon->mask,
                                   (uint32_t)h, (uint32_t)shift);
            if (!g_back)
                cursor_unshield(sh);
            return 0;
        }
    }

    req.src = icon->bits;
    req.src_stride = icon->stride;
    req.sx = 0;
    req.sy = 0;
    req.dx = (int16_t)x;
    req.dy = (int16_t)y;
    req.w = (int16_t)icon->w;
    req.h = (int16_t)icon->h;
    if (icon->mask) {
        req.src = icon->mask;
        req.mode = GFX_BLIT_BIC;
        if (gfx_bitblt(&req) != 0)
            return -1;
        req.src = icon->bits;
        req.mode = GFX_BLIT_OR;
        return gfx_bitblt(&req);
    }
    req.mode = GFX_BLIT_COPY;
    return gfx_bitblt(&req);
}

int gfx_draw_icon_size(int x, int y, const gfx_icon_set_t *set, int size)
{
    const gfx_icon_t *ic;
    if (!set)
        return -1;
    if (size <= GFX_ICON_SMALL)
        ic = set->small ? set->small : set->large;
    else
        ic = set->large ? set->large : set->small;
    return gfx_draw_icon(x, y, ic);
}

int gfx_draw_icon_label(int cx, int y, const char *s, int selected)
{
    int w, h, x;

    if (!s)
        return -1;
    w = gfx_measure_text(s);
    h = gfx_font_height();
    x = cx - w / 2;
    gfx_fill_rect(x - 2, y, w + 4, h + 1, selected ? GFX_PAT_BLACK : GFX_PAT_WHITE);
    gfx_draw_text(x, y, s, selected ? 1 : 0);
    return 0;
}

static int ol_clip_span(int *x, int *y, int *w, int *h)
{
    if (*w <= 0 || *h <= 0)
        return 0;
    if (*x < 0) {
        *w += *x;
        *x = 0;
    }
    if (*y < 0) {
        *h += *y;
        *y = 0;
    }
    if (*x + *w > (int)g_fb.width)
        *w = (int)g_fb.width - *x;
    if (*y + *h > (int)g_fb.height)
        *h = (int)g_fb.height - *y;
    return *w > 0 && *h > 0;
}

static void ol_xor_dither_hline(int x, int y, int w)
{
    uint8_t *row = g_fb.base + (uint32_t)y * g_fb.stride;
    uint8_t pat = (y & 1) ? 0x55u : 0xAAu;
    int x1 = x + w - 1;
    int bx0 = x >> 3;
    int bx1 = x1 >> 3;
    uint8_t m0 = (uint8_t)(0xFFu >> (x & 7));
    uint8_t m1 = (uint8_t)(0xFFu << (7 - (x1 & 7)));

    if (bx0 == bx1) {
        row[bx0] ^= (uint8_t)(pat & m0 & m1);
    } else {
        int b;
        row[bx0] ^= (uint8_t)(pat & m0);
        for (b = bx0 + 1; b < bx1; b++)
            row[b] ^= pat;
        row[bx1] ^= (uint8_t)(pat & m1);
    }
}

static void ol_invert_frame(int x, int y, int w, int h)
{
    int ry, rx;
    uint8_t *row;
    uint8_t lmask, rmask;
    int lbyte, rbyte;

    if (!g_fb.base || w <= 0 || h <= 0)
        return;

    /* Top edge */
    ol_xor_dither_hline(x, y, w);
    if (h <= 1)
        return;

    /* Bottom edge */
    ol_xor_dither_hline(x, y + h - 1, w);
    if (h <= 2)
        return;

    /* Left and right vertical edges (checkerboard: (x + ry) even) */
    rx = x + w - 1;
    lbyte = x >> 3;
    lmask = (uint8_t)(0x80u >> (x & 7));
    rbyte = rx >> 3;
    rmask = (uint8_t)(0x80u >> (rx & 7));
    row = g_fb.base + (uint32_t)(y + 1) * g_fb.stride;
    for (ry = y + 1; ry < y + h - 1; ry++) {
        if (((x + ry) & 1) == 0)
            row[lbyte] ^= lmask;
        if (w > 1 && ((rx + ry) & 1) == 0)
            row[rbyte] ^= rmask;
        row += g_fb.stride;
    }
}

/* Classic 1-bit drag outline: XOR a 1px frame so a second draw erases it. */
void gfx_xor_dither_frame(int x, int y, int w, int h)
{
    if (!g_fb.base || !ol_clip_span(&x, &y, &w, &h))
        return;
    cursor_lock();
    ol_invert_frame(x, y, w, h);
    cursor_unlock();
}

void gfx_outline_hide(void)
{
    if (!g_ol_shown || !g_fb.base)
        return;
    g_ol_shown = 0;
    if (g_back) {
        uint16_t sr = irq_save();
        int hit = cursor_present_overlaps(g_ol_x, g_ol_y, g_ol_w, g_ol_h);
        if (hit)
            cursor_present_hide();
        fb_restore_frame_asm(g_fb.base, g_back, g_fb.stride,
                             (uint32_t)g_ol_x, (uint32_t)g_ol_y,
                             (uint32_t)g_ol_w, (uint32_t)g_ol_h);
        if (hit)
            cursor_present_show();
        irq_restore(sr);
        return;
    }
    cursor_lock();
    ol_invert_frame(g_ol_x, g_ol_y, g_ol_w, g_ol_h);
    cursor_unlock();
}

void gfx_outline_show(int x, int y, int w, int h)
{
    int sh;
    int had = 0;
    int ox = 0, oy = 0, ow = 0, oh = 0;
    if (!g_fb.base || !ol_clip_span(&x, &y, &w, &h))
        return;
    if (g_ol_shown && x == g_ol_x && y == g_ol_y && w == g_ol_w && h == g_ol_h)
        return;
    if (g_ol_shown) {
        had = 1;
        ox = g_ol_x;
        oy = g_ol_y;
        ow = g_ol_w;
        oh = g_ol_h;
    }
    g_ol_x = x;
    g_ol_y = y;
    g_ol_w = w;
    g_ol_h = h;
    if (g_back) {
        /* Restore only the 4 1px edges of the old outline and XOR the 4 1px
         * edges of the new outline in one atomic, flicker-free pass. */
        uint16_t sr = irq_save();
        int hit = cursor_present_overlaps(x, y, w, h) ||
                  (had && cursor_present_overlaps(ox, oy, ow, oh));
        if (hit)
            cursor_present_hide();
        if (had)
            fb_restore_frame_asm(g_fb.base, g_back, g_fb.stride,
                                 (uint32_t)ox, (uint32_t)oy,
                                 (uint32_t)ow, (uint32_t)oh);
        ol_invert_frame(x, y, w, h);
        if (hit)
            cursor_present_show();
        irq_restore(sr);
        g_ol_shown = 1;
        return;
    }
    if (had) {
        cursor_lock();
        ol_invert_frame(ox, oy, ow, oh);
        cursor_unlock();
    }
    sh = cursor_shield_rect(x, y, w, h);
    ol_invert_frame(x, y, w, h);
    cursor_unshield(sh);
    g_ol_shown = 1;
}

static int gfx_rects_overlap(int ax, int ay, int aw, int ah,
                             int bx, int by, int bw, int bh)
{
    return ax < bx + bw && ax + aw > bx && ay < by + bh && ay + ah > by;
}

/* Draw the floating label directly onto g_fb.base (never touching g_back).
 * Caller must hold irq_save() and have cursor shielded if overlapping. */
static void gfx_float_label_stamp(void)
{
    int saved_ox = g_ox;
    int saved_oy = g_oy;
    gfx_rect_t saved_clip = g_clip;
    int saved_font = g_font_id;
    int saved_dirty = g_dirty_track;
    int saved_ext = g_ext_on;

    if (!g_fl_shown || !g_fb.base || !g_fl_text[0])
        return;

    g_ox = 0;
    g_oy = 0;
    g_clip.x = 0;
    g_clip.y = 0;
    g_clip.w = (int16_t)g_fb.width;
    g_clip.h = (int16_t)g_fb.height;
    g_font_id = UI_FONT_BODY;
    g_dirty_track = 0;
    g_ext_on = 0;
    g_draw_front = 1;

    gfx_fill_rect(g_fl_x, g_fl_y, g_fl_w, g_fl_h, GFX_PAT_WHITE);
    gfx_frame_rect(g_fl_x, g_fl_y, g_fl_w, g_fl_h);
    gfx_draw_text(g_fl_x + 4, g_fl_y + 2, g_fl_text, 0);

    g_draw_front = 0;
    g_ox = saved_ox;
    g_oy = saved_oy;
    g_clip = saved_clip;
    g_font_id = saved_font;
    g_dirty_track = saved_dirty;
    g_ext_on = saved_ext;
}

void gfx_float_label_hide(void)
{
    if (!g_fl_shown || !g_fb.base)
        return;
    g_fl_shown = 0;
    if (g_back) {
        uint16_t sr = irq_save();
        int hit = cursor_present_overlaps(g_fl_x, g_fl_y, g_fl_w, g_fl_h);
        if (hit)
            cursor_present_hide();
        gfx_copy_present_rect(g_fl_x, g_fl_y, g_fl_w, g_fl_h);
        if (hit)
            cursor_present_show();
        irq_restore(sr);
    }
}

void gfx_float_label_show(int cx, int bottom_y, const char *text)
{
    int saved_font = g_font_id;
    int tw, fh, w, h, x, y;
    int had = 0;
    int ox = 0, oy = 0, ow = 0, oh = 0;
    char buf[sizeof(g_fl_text)];

    if (!g_fb.base || !text || !text[0]) {
        gfx_float_label_hide();
        return;
    }

    kstrncpy(buf, text, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    g_font_id = UI_FONT_BODY;
    tw = gfx_measure_text(buf);
    fh = gfx_font_height();
    g_font_id = saved_font;
    if (fh <= 0)
        fh = 10;

    w = tw + 8;
    h = fh + 4;
    if (w > (int)g_fb.width - 4)
        w = (int)g_fb.width - 4;
    x = cx - w / 2;
    y = bottom_y - h;
    if (x < 2)
        x = 2;
    if (x + w > (int)g_fb.width - 2)
        x = (int)g_fb.width - 2 - w;
    if (y < 2)
        y = 2;
    if (y + h > (int)g_fb.height - 2)
        y = (int)g_fb.height - 2 - h;

    if (g_fl_shown && x == g_fl_x && y == g_fl_y && w == g_fl_w && h == g_fl_h &&
        kstrcmp(buf, g_fl_text) == 0)
        return;

    if (g_fl_shown) {
        had = 1;
        ox = g_fl_x;
        oy = g_fl_y;
        ow = g_fl_w;
        oh = g_fl_h;
    }

    g_fl_x = x;
    g_fl_y = y;
    g_fl_w = w;
    g_fl_h = h;
    kstrncpy(g_fl_text, buf, sizeof(g_fl_text) - 1);
    g_fl_text[sizeof(g_fl_text) - 1] = '\0';
    g_fl_shown = 1;

    if (g_back) {
        uint16_t sr = irq_save();
        int hit = cursor_present_overlaps(x, y, w, h) ||
                  (had && cursor_present_overlaps(ox, oy, ow, oh));
        if (hit)
            cursor_present_hide();
        if (had)
            gfx_copy_present_rect(ox, oy, ow, oh);
        gfx_float_label_stamp();
        if (hit)
            cursor_present_show();
        irq_restore(sr);
    } else {
        cursor_lock();
        gfx_float_label_stamp();
        cursor_unlock();
    }
}

int gfx_font_count(void)
{
    return font_count();
}

int gfx_font_info(int id, gfx_font_info_t *out)
{
    return font_get_info(id, out);
}

int gfx_font_find(const char *name)
{
    return font_find(name);
}

int gfx_set_font(int id)
{
    if (id < 0 || id >= font_count())
        return -1;
    g_font_id = id;
    return 0;
}

int gfx_get_font(void)
{
    return g_font_id;
}

int gfx_font_height(void)
{
    const crisp_font_t *f = font_acquire(g_font_id, g_font_id);
    return (int)f->height;
}

static int font_glyph_index(const crisp_font_t *f, unsigned char uc)
{
    int fc = (int)f->first_char;
    int gc = (int)f->glyph_count;
    if ((int)uc < fc || (int)uc >= fc + gc) {
        if ('?' >= fc && '?' < fc + gc)
            return '?' - fc;
        return 0;
    }
    return (int)uc - fc;
}

static int font_glyph_advance(const crisp_font_t *f, int idx, int bold_extra)
{
    int adv = f->advance ? (int)f->advance[idx] : (int)f->max_width;
    return adv + bold_extra;
}

int gfx_measure_text_ex(const gfx_text_req_t *req)
{
    const crisp_font_t *f;
    int fid;
    int len;
    int bold_extra;
    int w = 0;
    int i;

    if (!req || !req->text)
        return 0;
    fid = (req->font_id < 0) ? g_font_id : (int)req->font_id;
    f = font_acquire(fid, g_font_id);
    len = (req->len < 0) ? (int)kstrlen(req->text) : (int)req->len;
    bold_extra = (req->style & GFX_TEXT_BOLD) ? 1 : 0;

    if (!f->advance)
        return len * ((int)f->max_width + bold_extra);
    for (i = 0; i < len; i++) {
        int idx = font_glyph_index(f, (unsigned char)req->text[i]);
        w += font_glyph_advance(f, idx, bold_extra);
    }
    return w;
}

int gfx_measure_text(const char *s)
{
    gfx_text_req_t req;
    if (!s)
        return 0;
    req.x = 0;
    req.y = 0;
    req.font_id = GFX_FONT_CURRENT;
    req.len = -1;
    req.style = GFX_TEXT_NORMAL;
    req.text = s;
    return gfx_measure_text_ex(&req);
}

static void unpack_glyph_row32(const uint8_t *src, int row_bytes, int height,
                               uint32_t *out32, uint32_t style, int y_screen)
{
    int r;
    int bold = (style & GFX_TEXT_BOLD) != 0;
    int italic = (style & GFX_TEXT_ITALIC) != 0;
    int dim = (style & GFX_TEXT_DIM) != 0;
    int top_band = height / 3;
    int bot_band = (height * 2) / 3;

    for (r = 0; r < height; r++) {
        uint32_t v;
        if (row_bytes == 1) {
            v = ((uint32_t)src[r]) << 24;
        } else if (row_bytes == 2) {
            const uint8_t *p = src + (r << 1);
            v = (((uint32_t)p[0]) << 24) | (((uint32_t)p[1]) << 16);
        } else {
            const uint8_t *p = src + r * 3;
            v = (((uint32_t)p[0]) << 24) | (((uint32_t)p[1]) << 16) | (((uint32_t)p[2]) << 8);
        }
        if (bold)
            v |= (v >> 1);
        if (italic) {
            if (r < top_band)
                v >>= 1;
            else if (r >= bot_band)
                v <<= 1;
        }
        if (dim) {
            uint32_t dmask = ((y_screen + r) & 1) ? 0x55555555UL : 0xAAAAAAAAUL;
            v &= dmask;
        }
        out32[r] = v;
    }
}

int gfx_draw_text_ex_w(const gfx_text_req_t *req)
{
    const crisp_font_t *f;
    uint8_t *base = draw_base();
    int fid;
    int len;
    int x0, x, y;
    int tw, th;
    int sh = 0;
    uint32_t style;
    uint32_t mode;
    int styled;
    int bold_extra;
    int i;
    uint32_t row32[32];

    if (!base || !req || !req->text)
        return 0;
    fid = (req->font_id < 0) ? g_font_id : (int)req->font_id;
    f = font_acquire(fid, g_font_id);
    len = (req->len < 0) ? (int)kstrlen(req->text) : (int)req->len;
    if (len <= 0)
        return 0;

    style = req->style;
    bold_extra = (style & GFX_TEXT_BOLD) ? 1 : 0;
    x0 = (int)req->x + g_ox;
    y = (int)req->y + g_oy;
    th = (int)f->height;
    if (th > 32)
        th = 32;

    /* Fast reject if completely outside clip vertically or to the right.
     * Still compute tw for extent tracking & caller return value. */
    if (x0 >= g_clip.x + g_clip.w || y + th <= g_clip.y || y >= g_clip.y + g_clip.h) {
        tw = 0;
        for (i = 0; i < len; i++) {
            int idx = font_glyph_index(f, (unsigned char)req->text[i]);
            tw += font_glyph_advance(f, idx, bold_extra);
        }
        extent_touch((int)req->x, (int)req->y, tw, th);
        return tw;
    }

    if (!g_back) {
        tw = 0;
        for (i = 0; i < len; i++) {
            int idx = font_glyph_index(f, (unsigned char)req->text[i]);
            tw += font_glyph_advance(f, idx, bold_extra);
        }
        extent_touch((int)req->x, (int)req->y, tw, th);
        if (x0 + tw <= g_clip.x)
            return tw;
        sh = cursor_shield_rect(x0, y, tw, th);
    }

    mode = (style & GFX_TEXT_INVERT) ? 1U : ((style & GFX_TEXT_OPAQUE) ? 2U : 0U);
    styled = (style & (GFX_TEXT_BOLD | GFX_TEXT_ITALIC | GFX_TEXT_DIM)) != 0;
    x = x0;

    {
        uint16_t glyph_bytes = (uint16_t)f->height * (uint16_t)f->row_bytes;
        int clip_x0 = g_clip.x;
        int clip_x1 = g_clip.x + g_clip.w;
        int y_unclipped = (y >= g_clip.y && y + th <= g_clip.y + g_clip.h &&
                           y >= 0 && y + th <= (int)g_fb.height);
        uint8_t *row_base = y_unclipped ? (base + (uint32_t)(uint16_t)y * (uint16_t)g_fb.stride) : 0;

        for (i = 0; i < len; i++) {
            int idx = font_glyph_index(f, (unsigned char)req->text[i]);
            int adv = font_glyph_advance(f, idx, bold_extra);
            int draw_w = adv;
            const uint8_t *gsrc;
            int bx;
            int shift;

            if (draw_w <= 0)
                continue;
            if (x >= clip_x1) {
                /* Finish width accumulation without drawing */
                x += adv;
                for (i++; i < len; i++) {
                    int ridx = font_glyph_index(f, (unsigned char)req->text[i]);
                    x += font_glyph_advance(f, ridx, bold_extra);
                }
                break;
            }
            if (x + draw_w <= clip_x0) {
                x += adv;
                continue;
            }

            gsrc = f->bitmap + (uint32_t)(uint16_t)idx * glyph_bytes;
            bx = x >> 3;
            shift = x & 7;

            /* Fast unclipped ASM paths */
            if (y_unclipped && x >= clip_x0 && x + draw_w <= clip_x1 &&
                x >= 0 && x + draw_w <= (int)g_fb.width) {
                uint8_t *dst = row_base + bx;
                if (!styled && f->row_bytes == 1 && draw_w == 8 && shift == 0) {
                    fb_blit_glyph8_aligned_asm(dst, gsrc, g_fb.stride, (uint32_t)th, mode);
                    x += adv;
                    continue;
                }
                if (!styled && f->row_bytes == 1 && draw_w <= 8 &&
                    bx + 1 < (int)g_fb.stride) {
                    fb_blit_glyph8_shifted_asm(dst, g_fb.stride, gsrc, (uint32_t)th,
                                               (uint32_t)draw_w, (uint32_t)shift, mode);
                    x += adv;
                    continue;
                }
                if (!styled && f->row_bytes == 2 && draw_w <= 16 &&
                    (((uintptr_t)gsrc & 1U) == 0) &&
                    bx + 2 < (int)g_fb.stride) {
                    fb_blit_glyph16_asm(dst, g_fb.stride, (const uint16_t *)gsrc, (uint32_t)th,
                                        (uint32_t)draw_w, (uint32_t)shift, mode);
                    x += adv;
                    continue;
                }
                if (draw_w <= 24 && bx + 3 < (int)g_fb.stride) {
                    unpack_glyph_row32(gsrc, (int)f->row_bytes, th, row32, style, y);
                    fb_blit_glyph32_asm(dst, g_fb.stride, row32, (uint32_t)th,
                                        (uint32_t)draw_w, (uint32_t)shift, mode);
                    x += adv;
                    continue;
                }
            }

            /* Clipped byte-span fallback: write dest bytes, never per-pixel stores. */
            unpack_glyph_row32(gsrc, (int)f->row_bytes, th, row32, style, y);
            {
                int r;
                int cx0 = x;
                int cx1 = x + draw_w;
                if (cx0 < clip_x0) cx0 = clip_x0;
                if (cx1 > clip_x1) cx1 = clip_x1;
                if (cx0 < 0) cx0 = 0;
                if (cx1 > (int)g_fb.width) cx1 = (int)g_fb.width;
                for (r = 0; r < th; r++) {
                    int py = y + r;
                    uint32_t bits;
                    int px;
                    if (py < g_clip.y || py >= g_clip.y + g_clip.h)
                        continue;
                    if (py < 0 || py >= (int)g_fb.height)
                        continue;
                    bits = row32[r];
                    px = cx0;
                    while (px < cx1) {
                        uint8_t *dst = base + (uint32_t)(uint16_t)py * (uint16_t)g_fb.stride + ((uint32_t)px >> 3);
                        uint8_t mask = 0;
                        uint8_t srcb = 0;
                        int bit = px & 7;
                        while (px < cx1 && (px & 7) == bit) {
                            uint8_t m = (uint8_t)(0x80U >> bit);
                            int ink = (bits & (0x80000000UL >> (px - x))) ? 1 : 0;
                            mask |= m;
                            if (ink)
                                srcb |= m;
                            px++;
                            bit++;
                            if (bit == 8)
                                break;
                        }
                        if (mode == 0) {
                            *dst |= (uint8_t)(srcb & mask);
                        } else if (mode == 1) {
                            uint8_t inv = (uint8_t)((uint8_t)~srcb & mask);
                            *dst = (uint8_t)((*dst & (uint8_t)~mask) | inv);
                        } else {
                            *dst = (uint8_t)((*dst & (uint8_t)~mask) | (srcb & mask));
                        }
                    }
                }
            }
            x += adv;
        }
    }

    tw = x - x0;
    if (g_back)
        extent_touch((int)req->x, (int)req->y, tw, th);
    {
        int tx = x0, ty = y, ttw = tw, tth = th;
        if (clip_span(&tx, &ty, &ttw, &tth))
            dirty_touch(tx, ty, ttw, tth);
    }

    /* Underline and strikethrough decorations */
    if (style & (GFX_TEXT_UNDERLINE | GFX_TEXT_STRIKE)) {
        uint32_t pat = (style & GFX_TEXT_INVERT) ? GFX_PAT_WHITE :
                       ((style & GFX_TEXT_DIM) ? GFX_PAT_GRAY : GFX_PAT_BLACK);
        int lx = x0 - g_ox;
        int ly = y - g_oy;
        if (style & GFX_TEXT_UNDERLINE) {
            int uy = (int)f->ascent + 1;
            if (uy >= th) uy = th - 1;
            gfx_fill_rect(lx, ly + uy, tw, 1, pat);
        }
        if (style & GFX_TEXT_STRIKE) {
            int sy = ((int)f->ascent * 2) / 3;
            gfx_fill_rect(lx, ly + sy, tw, 1, pat);
        }
    }

    if (!g_back)
        cursor_unshield(sh);
    return tw;
}

void gfx_draw_text_ex(const gfx_text_req_t *req)
{
    g_ui_perf.texts++;
    (void)gfx_draw_text_ex_w(req);
}

void gfx_draw_text(int x, int y, const char *s, int invert)
{
    gfx_text_req_t req;
    if (!s)
        return;
    req.x = (int16_t)x;
    req.y = (int16_t)y;
    req.font_id = GFX_FONT_CURRENT;
    req.len = -1;
    req.style = invert ? GFX_TEXT_INVERT : GFX_TEXT_NORMAL;
    req.text = s;
    gfx_draw_text_ex(&req);
}

int gfx_truncate_text(const gfx_trunc_req_t *req)
{
    const crisp_font_t *f;
    const char *src;
    const char *ell;
    char *dst;
    int cap, max_w, ell_w = 0, ell_len = 0;
    int total_w = 0, src_len = 0, fit_len = 0, fit_w = 0, i;

    if (!req || !req->dst || req->cap <= 0)
        return 0;
    dst = req->dst;
    cap = req->cap;
    dst[0] = '\0';
    src = req->src;
    if (!src || !src[0] || req->max_w <= 0)
        return 0;

    f = font_acquire(req->font_id, gfx_get_font());
    if (!f)
        return 0;
    max_w = req->max_w;
    ell = req->ellipsis;
    if (ell && ell[0]) {
        for (i = 0; ell[i]; i++) {
            int idx = font_glyph_index(f, (unsigned char)ell[i]);
            ell_w += font_glyph_advance(f, idx, 0);
        }
        ell_len = i;
    }

    /* Single pass: compute full width and last prefix that fits with ellipsis */
    for (src_len = 0; src[src_len]; src_len++) {
        int idx = font_glyph_index(f, (unsigned char)src[src_len]);
        int adv = font_glyph_advance(f, idx, 0);
        if (total_w + adv <= max_w - ell_w && src_len + 1 + ell_len < cap) {
            fit_len = src_len + 1;
            fit_w = total_w + adv;
        }
        total_w += adv;
    }

    if (total_w <= max_w && src_len < cap) {
        kmemcpy(dst, src, (size_t)src_len);
        dst[src_len] = '\0';
        return total_w;
    }

    if (ell_len > 0 && ell_w <= max_w && ell_len < cap) {
        if (fit_len > 0)
            kmemcpy(dst, src, (size_t)fit_len);
        kmemcpy(dst + fit_len, ell, (size_t)ell_len);
        dst[fit_len + ell_len] = '\0';
        return fit_w + ell_w;
    }

    /* Hard truncate without ellipsis */
    fit_w = 0;
    for (i = 0; i < src_len && i + 1 < cap; i++) {
        int idx = font_glyph_index(f, (unsigned char)src[i]);
        int adv = font_glyph_advance(f, idx, 0);
        if (fit_w + adv > max_w)
            break;
        dst[i] = src[i];
        fit_w += adv;
    }
    dst[i] = '\0';
    return fit_w;
}
