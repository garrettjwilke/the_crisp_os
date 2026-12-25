/*
 * the crisp kernel — resident 1-bit graphics engine (TRAP #1 gfx_*)
 */
#include "gui.h"
#include "ui_theme.h"
#include "kalloc.h"
#include "kstring.h"
#include "font.h"

static const uint8_t g_pats[5][8] = {
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, /* white */
    { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF }, /* black */
    { 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 }, /* 50% gray */
    { 0x88, 0x22, 0x88, 0x22, 0x88, 0x22, 0x88, 0x22 }, /* light gray */
    { 0xDD, 0x77, 0xDD, 0x77, 0xDD, 0x77, 0xDD, 0x77 }  /* dark gray */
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
static int        g_ox;
static int        g_oy;
static int        g_font_id = UI_FONT_BODY;
static int        g_dirty_track;
static int        g_dirty_has;
static int        g_dirty_x0;
static int        g_dirty_y0;
static int        g_dirty_x1;
static int        g_dirty_y1;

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

/* Active draw target: offscreen backbuffer when enabled, else live framebuffer */
static inline uint8_t *draw_base(void)
{
    return g_back ? g_back : g_fb.base;
}

void gfx_init(const fb_info_t *fb)
{
    g_fb = *fb;
    g_back = NULL;
    g_back_bytes = 0;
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

/* Atomically copy a dirty rectangle from backbuffer to live framebuffer */
void gfx_present_rect(int x, int y, int w, int h)
{
    int sh;
    if (!g_back || !g_fb.base || w <= 0 || h <= 0)
        return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int)g_fb.width)  w = (int)g_fb.width - x;
    if (y + h > (int)g_fb.height) h = (int)g_fb.height - y;
    if (w <= 0 || h <= 0)
        return;

    sh = cursor_shield_rect(x, y, w, h);
    if (x == 0 && w == (int)g_fb.width) {
        uint32_t off = (uint32_t)y * g_fb.stride;
        uint32_t longs = ((uint32_t)h * g_fb.stride) >> 2;
        fb_scroll_asm(g_fb.base + off, g_back + off, longs);
    } else {
        fb_copy_rect_asm(g_fb.base, g_back, g_fb.stride,
                         (uint32_t)x, (uint32_t)y, (uint32_t)y,
                         (uint32_t)w, (uint32_t)h, (int32_t)g_fb.stride);
    }
    cursor_unshield(sh);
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
    int ux0, uy0, ux1, uy1;
    int sh;

    if (!g_back || !g_fb.base || g_pq_n <= 0) {
        g_pq_n = 0;
        return;
    }

    ux0 = g_pq[0].x;
    uy0 = g_pq[0].y;
    ux1 = g_pq[0].x + g_pq[0].w;
    uy1 = g_pq[0].y + g_pq[0].h;
    for (i = 1; i < g_pq_n; i++) {
        int x1 = g_pq[i].x + g_pq[i].w;
        int y1 = g_pq[i].y + g_pq[i].h;
        if (g_pq[i].x < ux0) ux0 = g_pq[i].x;
        if (g_pq[i].y < uy0) uy0 = g_pq[i].y;
        if (x1 > ux1) ux1 = x1;
        if (y1 > uy1) uy1 = y1;
    }

    /* One cursor shield for the entire atomic frame commit */
    sh = cursor_shield_rect(ux0, uy0, ux1 - ux0, uy1 - uy0);
    for (i = 0; i < g_pq_n; i++) {
        int x = g_pq[i].x;
        int y = g_pq[i].y;
        int w = g_pq[i].w;
        int h = g_pq[i].h;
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
    cursor_unshield(sh);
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

static void plot_pixel(int x, int y, int black)
{
    uint8_t *p;
    uint8_t mask;
    if (x < g_clip.x || y < g_clip.y ||
        x >= g_clip.x + g_clip.w || y >= g_clip.y + g_clip.h)
        return;
    if (x < 0 || y < 0 || x >= (int)g_fb.width || y >= (int)g_fb.height)
        return;
    p = draw_base() + (uint32_t)y * g_fb.stride + ((uint32_t)x >> 3);
    mask = (uint8_t)(0x80U >> (x & 7));
    if (black)
        *p |= mask;
    else
        *p &= (uint8_t)~mask;
}

void gfx_fill_rect(int x, int y, int w, int h, uint32_t pattern)
{
    uint8_t byte;
    int sh = 0;
    uint8_t *base = draw_base();

    if (!base || w <= 0 || h <= 0)
        return;
    x += g_ox;
    y += g_oy;
    if (!clip_span(&x, &y, &w, &h))
        return;
    dirty_touch(x, y, w, h);
    if (!g_back)
        sh = cursor_shield_rect(x, y, w, h);
    if (pattern <= GFX_PAT_BLACK) {
        byte = pattern ? 0xFFU : 0x00U;
        fb_fill_rect_asm(base, g_fb.stride, (uint32_t)x, (uint32_t)y,
                         (uint32_t)w, (uint32_t)h, byte);
    } else {
        if (pattern > GFX_PAT_DKGRAY)
            pattern = GFX_PAT_GRAY;
        fb_fill_pat_rect_asm(base, g_fb.stride, (uint32_t)x, (uint32_t)y,
                             (uint32_t)w, (uint32_t)h, g_pats[pattern]);
    }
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

static void xor_pixel(int x, int y)
{
    uint8_t *p;
    uint8_t mask;
    if (x < 0 || y < 0 || x >= (int)g_fb.width || y >= (int)g_fb.height)
        return;
    p = g_fb.base + (uint32_t)y * g_fb.stride + ((uint32_t)x >> 3);
    mask = (uint8_t)(0x80U >> (x & 7));
    *p ^= mask;
}

void gfx_invert_rect(int x, int y, int w, int h)
{
    int sh = 0;
    uint8_t *base = draw_base();
    if (!base || w <= 0 || h <= 0)
        return;
    x += g_ox;
    y += g_oy;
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

/* Overlay a light-gray dither veil over a rect (68k ASM longword OR) */
void gfx_dim_rect(int x, int y, int w, int h)
{
    int sh = 0;
    uint8_t *base = draw_base();

    if (!base || w <= 0 || h <= 0)
        return;
    x += g_ox;
    y += g_oy;
    if (!clip_span(&x, &y, &w, &h))
        return;
    if (!g_back)
        sh = cursor_shield_rect(x, y, w, h);
    fb_dim_rect_asm(base, g_fb.stride, (uint32_t)x, (uint32_t)y,
                    (uint32_t)w, (uint32_t)h, g_pats[GFX_PAT_LTGRAY]);
    if (!g_back)
        cursor_unshield(sh);
}

void gfx_scroll_rect(const gfx_rect_t *r, int dx, int dy)
{
    int x, y, w, h;
    int cw, ch;
    int sy0, dy0, step, row;
    int sh = 0;
    uint8_t *base = draw_base();

    if (!base || !r || r->w <= 0 || r->h <= 0)
        return;
    if (dx == 0 && dy == 0)
        return;
    x = r->x + g_ox;
    y = r->y + g_oy;
    w = r->w;
    h = r->h;
    if (!clip_span(&x, &y, &w, &h))
        return;
    dirty_touch(x, y, w, h);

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
        int sx0 = dx < 0 ? x - dx : x;
        int dx_start = dx < 0 ? x : x + dx;
        for (row = 0; row < ch; row++) {
            uint8_t *dst = base + (uint32_t)(dy0 + row * step) * g_fb.stride;
            const uint8_t *src = base + (uint32_t)(sy0 + row * step) * g_fb.stride;
            int col;
            if (dx > 0) {
                for (col = cw - 1; col >= 0; col--) {
                    int spx = sx0 + col;
                    int dpx = dx_start + col;
                    uint8_t bit = (uint8_t)((src[spx >> 3] >> (7 - (spx & 7))) & 1U);
                    uint8_t mask = (uint8_t)(0x80U >> (dpx & 7));
                    if (bit) dst[dpx >> 3] |= mask;
                    else     dst[dpx >> 3] &= (uint8_t)~mask;
                }
            } else {
                for (col = 0; col < cw; col++) {
                    int spx = sx0 + col;
                    int dpx = dx_start + col;
                    uint8_t bit = (uint8_t)((src[spx >> 3] >> (7 - (spx & 7))) & 1U);
                    uint8_t mask = (uint8_t)(0x80U >> (dpx & 7));
                    if (bit) dst[dpx >> 3] |= mask;
                    else     dst[dpx >> 3] &= (uint8_t)~mask;
                }
            }
        }
    }

    if (!g_back)
        cursor_unshield(sh);
}

#define OUTLINE_SAVE_MAX 2048
#define OL_ROW_BYTES     80

static uint8_t g_ol_save[OUTLINE_SAVE_MAX];
static uint8_t g_ol_top[OL_ROW_BYTES];
static uint8_t g_ol_bot[OL_ROW_BYTES];
static int     g_ol_x;
static int     g_ol_y;
static int     g_ol_w;
static int     g_ol_h;
static int     g_ol_nb;
static int     g_ol_shown;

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

static void ol_save_row(uint8_t *dst, int x, int y, int nbytes)
{
    uint8_t *row;
    int i;
    if (y < 0 || y >= (int)g_fb.height || nbytes <= 0)
        return;
    row = g_fb.base + (uint32_t)y * g_fb.stride + (uint32_t)(x >> 3);
    for (i = 0; i < nbytes && i < OL_ROW_BYTES; i++)
        dst[i] = row[i];
}

static void ol_restore_row(const uint8_t *src, int x, int y, int nbytes)
{
    uint8_t *row;
    int i;
    if (y < 0 || y >= (int)g_fb.height || nbytes <= 0)
        return;
    row = g_fb.base + (uint32_t)y * g_fb.stride + (uint32_t)(x >> 3);
    for (i = 0; i < nbytes && i < OL_ROW_BYTES; i++)
        row[i] = src[i];
}

static void ol_dither_row(int x, int y, int w)
{
    int i;
    if (y < 0 || y >= (int)g_fb.height)
        return;
    for (i = 0; i < w; i++) {
        int px = x + i;
        if (px >= 0 && px < (int)g_fb.width && ((px ^ y) & 1))
            xor_pixel(px, y);
    }
}

static void ol_save_bits(int x, int y, int w, int h)
{
    int i;
    int idx = 0;
    for (i = 1; i < h - 1 && idx + 1 < OUTLINE_SAVE_MAX; i++) {
        int py = y + i;
        uint8_t *row = g_fb.base + (uint32_t)py * g_fb.stride;
        if (x >= 0 && x < (int)g_fb.width)
            g_ol_save[idx] = (uint8_t)((row[x >> 3] >> (7 - (x & 7))) & 1);
        else
            g_ol_save[idx] = 0;
        idx++;
        if (w > 1) {
            int rx = x + w - 1;
            if (rx >= 0 && rx < (int)g_fb.width)
                g_ol_save[idx] = (uint8_t)((row[rx >> 3] >> (7 - (rx & 7))) & 1);
            else
                g_ol_save[idx] = 0;
            idx++;
        }
    }
}

static void ol_restore_bits(int x, int y, int w, int h)
{
    int i;
    int idx = 0;
    for (i = 1; i < h - 1 && idx < OUTLINE_SAVE_MAX; i++) {
        int py = y + i;
        uint8_t *row;
        uint8_t mask;
        if (py < 0 || py >= (int)g_fb.height) {
            idx += (w > 1) ? 2 : 1;
            continue;
        }
        row = g_fb.base + (uint32_t)py * g_fb.stride;
        if (x >= 0 && x < (int)g_fb.width) {
            mask = (uint8_t)(0x80U >> (x & 7));
            if (g_ol_save[idx])
                row[x >> 3] |= mask;
            else
                row[x >> 3] &= (uint8_t)~mask;
        }
        idx++;
        if (w > 1 && idx < OUTLINE_SAVE_MAX) {
            int rx = x + w - 1;
            if (rx >= 0 && rx < (int)g_fb.width) {
                mask = (uint8_t)(0x80U >> (rx & 7));
                if (g_ol_save[idx])
                    row[rx >> 3] |= mask;
                else
                    row[rx >> 3] &= (uint8_t)~mask;
            }
            idx++;
        }
    }
}

static void ol_dither_sides(int x, int y, int w, int h)
{
    int i;
    for (i = 1; i < h - 1; i++) {
        int py = y + i;
        if (x >= 0 && x < (int)g_fb.width && ((x ^ py) & 1))
            xor_pixel(x, py);
        if (w > 1) {
            int rx = x + w - 1;
            if (rx >= 0 && rx < (int)g_fb.width && ((rx ^ py) & 1))
                xor_pixel(rx, py);
        }
    }
}

/* Classic 1-bit drag outline: XOR a checkerboard frame so a second draw erases it. */
void gfx_xor_dither_frame(int x, int y, int w, int h)
{
    if (!g_fb.base || !ol_clip_span(&x, &y, &w, &h))
        return;
    cursor_lock();
    ol_dither_row(x, y, w);
    if (h > 1)
        ol_dither_row(x, y + h - 1, w);
    ol_dither_sides(x, y, w, h);
    cursor_unlock();
}

void gfx_outline_hide(void)
{
    if (!g_ol_shown || !g_fb.base)
        return;
    g_ol_shown = 0;
    if (g_back) {
        /* Restore directly from the up-to-date backbuffer so outline erase can
         * never overwrite newly drawn window borders with stale pixels. */
        gfx_present_rect(g_ol_x, g_ol_y, g_ol_w, 1);
        if (g_ol_h > 1)
            gfx_present_rect(g_ol_x, g_ol_y + g_ol_h - 1, g_ol_w, 1);
        if (g_ol_h > 2) {
            gfx_present_rect(g_ol_x, g_ol_y + 1, 1, g_ol_h - 2);
            if (g_ol_w > 1)
                gfx_present_rect(g_ol_x + g_ol_w - 1, g_ol_y + 1, 1, g_ol_h - 2);
        }
        return;
    }
    cursor_lock();
    ol_restore_row(g_ol_top, g_ol_x, g_ol_y, g_ol_nb);
    if (g_ol_h > 1)
        ol_restore_row(g_ol_bot, g_ol_x, g_ol_y + g_ol_h - 1, g_ol_nb);
    ol_restore_bits(g_ol_x, g_ol_y, g_ol_w, g_ol_h);
    cursor_unlock();
}

void gfx_outline_show(int x, int y, int w, int h)
{
    int x1;
    if (!g_fb.base || !ol_clip_span(&x, &y, &w, &h))
        return;
    if (g_ol_shown)
        gfx_outline_hide();
    cursor_lock();
    g_ol_x = x;
    g_ol_y = y;
    g_ol_w = w;
    g_ol_h = h;
    x1 = x + w - 1;
    g_ol_nb = (x1 >> 3) - (x >> 3) + 1;
    if (g_ol_nb > OL_ROW_BYTES)
        g_ol_nb = OL_ROW_BYTES;
    ol_save_row(g_ol_top, x, y, g_ol_nb);
    if (h > 1)
        ol_save_row(g_ol_bot, x, y + h - 1, g_ol_nb);
    ol_save_bits(x, y, w, h);
    ol_dither_row(x, y, w);
    if (h > 1)
        ol_dither_row(x, y + h - 1, w);
    ol_dither_sides(x, y, w, h);
    g_ol_shown = 1;
    cursor_unlock();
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

void gfx_draw_text_ex(const gfx_text_req_t *req)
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
        return;
    fid = (req->font_id < 0) ? g_font_id : (int)req->font_id;
    f = font_acquire(fid, g_font_id);
    len = (req->len < 0) ? (int)kstrlen(req->text) : (int)req->len;
    if (len <= 0)
        return;

    style = req->style;
    bold_extra = (style & GFX_TEXT_BOLD) ? 1 : 0;
    x0 = (int)req->x + g_ox;
    y = (int)req->y + g_oy;
    tw = gfx_measure_text_ex(req);
    th = (int)f->height;
    if (th > 32)
        th = 32;

    if (x0 + tw <= g_clip.x || x0 >= g_clip.x + g_clip.w ||
        y + th <= g_clip.y || y >= g_clip.y + g_clip.h)
        return;

    {
        int tx = x0, ty = y, ttw = tw, tth = th;
        if (clip_span(&tx, &ty, &ttw, &tth))
            dirty_touch(tx, ty, ttw, tth);
    }

    if (!g_back)
        sh = cursor_shield_rect(x0, y, tw, th);

    mode = (style & GFX_TEXT_INVERT) ? 1U : ((style & GFX_TEXT_OPAQUE) ? 2U : 0U);
    styled = (style & (GFX_TEXT_BOLD | GFX_TEXT_ITALIC | GFX_TEXT_DIM)) != 0;
    x = x0;

    for (i = 0; i < len; i++) {
        int idx = font_glyph_index(f, (unsigned char)req->text[i]);
        int adv = font_glyph_advance(f, idx, bold_extra);
        int draw_w = adv;
        const uint8_t *gsrc;
        int bx;
        int shift;

        if (draw_w <= 0)
            continue;
        if (x >= g_clip.x + g_clip.w)
            break;
        if (x + draw_w <= g_clip.x) {
            x += adv;
            continue;
        }

        gsrc = f->bitmap + (uint32_t)idx * (uint32_t)f->height * (uint32_t)f->row_bytes;
        bx = x >> 3;
        shift = x & 7;

        /* Fast unclipped ASM paths */
        if (x >= g_clip.x && y >= g_clip.y &&
            x + draw_w <= g_clip.x + g_clip.w &&
            y + th <= g_clip.y + g_clip.h &&
            x >= 0 && y >= 0 &&
            x + draw_w <= (int)g_fb.width &&
            y + th <= (int)g_fb.height) {
            if (!styled && f->row_bytes == 1 && draw_w == 8 && shift == 0) {
                fb_blit_glyph8_aligned_asm(base + (uint32_t)y * g_fb.stride + (uint32_t)bx,
                                           gsrc, g_fb.stride, (uint32_t)th, mode);
                x += adv;
                continue;
            }
            if (!styled && f->row_bytes == 1 && draw_w <= 8 &&
                bx + 1 < (int)g_fb.stride) {
                fb_blit_glyph8_shifted_asm(base + (uint32_t)y * g_fb.stride + (uint32_t)bx,
                                           g_fb.stride, gsrc, (uint32_t)th,
                                           (uint32_t)draw_w, (uint32_t)shift, mode);
                x += adv;
                continue;
            }
            if (!styled && f->row_bytes == 2 && draw_w <= 16 &&
                (((uintptr_t)gsrc & 1U) == 0) &&
                bx + 2 < (int)g_fb.stride) {
                fb_blit_glyph16_asm(base + (uint32_t)y * g_fb.stride + (uint32_t)bx,
                                    g_fb.stride, (const uint16_t *)gsrc, (uint32_t)th,
                                    (uint32_t)draw_w, (uint32_t)shift, mode);
                x += adv;
                continue;
            }
            if (draw_w <= 24 && bx + 3 < (int)g_fb.stride) {
                unpack_glyph_row32(gsrc, (int)f->row_bytes, th, row32, style, y);
                fb_blit_glyph32_asm(base + (uint32_t)y * g_fb.stride + (uint32_t)bx,
                                    g_fb.stride, row32, (uint32_t)th,
                                    (uint32_t)draw_w, (uint32_t)shift, mode);
                x += adv;
                continue;
            }
        }

        /* Clipped pixel fallback */
        unpack_glyph_row32(gsrc, (int)f->row_bytes, th, row32, style, y);
        {
            int r, c;
            for (r = 0; r < th; r++) {
                int py = y + r;
                uint32_t bits;
                if (py < g_clip.y || py >= g_clip.y + g_clip.h)
                    continue;
                bits = row32[r];
                for (c = 0; c < draw_w; c++) {
                    int px = x + c;
                    int ink;
                    if (px < g_clip.x || px >= g_clip.x + g_clip.w)
                        continue;
                    ink = (bits & (0x80000000UL >> c)) ? 1 : 0;
                    if (mode == 0) {
                        if (ink)
                            plot_pixel(px, py, 1);
                    } else if (mode == 1) {
                        plot_pixel(px, py, ink ? 0 : 1);
                    } else {
                        plot_pixel(px, py, ink);
                    }
                }
            }
        }
        x += adv;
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
