/*
 * the crisp kernel — resident 1-bit graphics engine (TRAP #1 gfx_*)
 */
#include "gui.h"
#include "ui_theme.h"
#include "kalloc.h"
#include "kstring.h"
#include "rom.h"
#include "font_terminus_8x14.h"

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
static int        g_chicago;
static uint16_t   g_ch_bits[ROM_CHICAGO_COUNT][16];
static uint8_t    g_ch_w[ROM_CHICAGO_COUNT];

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
    g_chicago = rom_load_chicago(g_ch_bits, g_ch_w) ? 1 : 0;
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

int gfx_font_height(void)
{
    return g_chicago ? ROM_CHICAGO_H : (int)CONSOLE_FONT_H;
}

static int chicago_index(unsigned char uc)
{
    if (uc < ROM_CHICAGO_FIRST || uc >= ROM_CHICAGO_FIRST + ROM_CHICAGO_COUNT)
        uc = (unsigned char)'?';
    return (int)uc - ROM_CHICAGO_FIRST;
}

int gfx_measure_text(const char *s)
{
    int w = 0;
    if (!s)
        return 0;
    if (!g_chicago)
        return (int)kstrlen(s) * (int)CONSOLE_FONT_W;
    while (*s) {
        w += (int)g_ch_w[chicago_index((unsigned char)*s)];
        s++;
    }
    return w;
}

static void draw_chicago_text(int x, int y, const char *s, int invert)
{
    uint8_t *base = draw_base();
    while (*s) {
        int idx = chicago_index((unsigned char)*s++);
        int wid = (int)g_ch_w[idx];
        int r, c;
        int shift = x & 7;
        int bx = x >> 3;

        if (wid > 0 &&
            x >= g_clip.x && y >= g_clip.y &&
            x + wid <= g_clip.x + g_clip.w &&
            y + ROM_CHICAGO_H <= g_clip.y + g_clip.h &&
            x >= 0 && y >= 0 &&
            x + wid <= (int)g_fb.width &&
            y + ROM_CHICAGO_H <= (int)g_fb.height &&
            bx + 2 < (int)g_fb.stride) {
            fb_blit_glyph16_asm(base + (uint32_t)y * g_fb.stride + (uint32_t)bx,
                                g_fb.stride, g_ch_bits[idx], ROM_CHICAGO_H,
                                (uint32_t)wid, (uint32_t)shift, invert ? 1U : 0U);
            x += wid;
            continue;
        }

        for (r = 0; r < ROM_CHICAGO_H; r++) {
            uint16_t bits = g_ch_bits[idx][r];
            for (c = 0; c < wid; c++) {
                int ink = (bits & (uint16_t)(0x8000U >> c)) ? 1 : 0;
                int px = x + c;
                int py = y + r;
                if (!ink && !invert)
                    continue;
                if (px < g_clip.x || py < g_clip.y ||
                    px >= g_clip.x + g_clip.w || py >= g_clip.y + g_clip.h)
                    continue;
                plot_pixel(px, py, invert ? (ink ? 0 : 1) : 1);
            }
        }
        x += wid;
    }
}

void gfx_draw_text(int x, int y, const char *s, int invert)
{
    int sh = 0;
    int tw;
    int th;
    uint8_t *base = draw_base();
    if (!base || !s)
        return;
    x += g_ox;
    y += g_oy;
    tw = gfx_measure_text(s);
    th = gfx_font_height();
    if (x + tw <= g_clip.x || x >= g_clip.x + g_clip.w ||
        y + th <= g_clip.y || y >= g_clip.y + g_clip.h)
        return;
    if (!g_back)
        sh = cursor_shield_rect(x, y, tw, th);
    if (g_chicago) {
        draw_chicago_text(x, y, s, invert);
        if (!g_back)
            cursor_unshield(sh);
        return;
    }
    while (*s) {
        unsigned char uc = (unsigned char)*s++;
        uint8_t idx = (uc >= 0x20 && uc <= 0x7F) ? (uint8_t)(uc - 0x20) : (uint8_t)('?' - 0x20);
        int gx = x;
        int gy = y;
        int gw = (int)CONSOLE_FONT_W;
        int gh = (int)CONSOLE_FONT_H;
        if (clip_span(&gx, &gy, &gw, &gh) &&
            gx == x && gy == y && gw == (int)CONSOLE_FONT_W && gh == (int)CONSOLE_FONT_H &&
            (x & 7) == 0) {
            fb_blit_glyph14_asm(base + (uint32_t)y * g_fb.stride + ((uint32_t)x >> 3),
                                font_terminus_8x14[idx], g_fb.stride, invert ? 1U : 0U);
        } else {
            int r, c;
            for (r = 0; r < (int)CONSOLE_FONT_H; r++) {
                uint8_t bits = font_terminus_8x14[idx][r];
                if (invert)
                    bits = (uint8_t)~bits;
                for (c = 0; c < 8; c++) {
                    int px = x + c;
                    int py = y + r;
                    if (px < g_clip.x || py < g_clip.y ||
                        px >= g_clip.x + g_clip.w || py >= g_clip.y + g_clip.h)
                        continue;
                    plot_pixel(px, py, (bits & (uint8_t)(0x80U >> c)) ? 1 : 0);
                }
            }
        }
        x += (int)CONSOLE_FONT_W;
    }
    if (!g_back)
        cursor_unshield(sh);
}
