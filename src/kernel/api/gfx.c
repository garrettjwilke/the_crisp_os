/*
 * the crisp kernel — resident 1-bit graphics engine (TRAP #1 gfx_*)
 */
#include "gui.h"
#include "kstring.h"
#include "rom.h"
#include "font_terminus_8x14.h"

static fb_info_t  g_fb;
static gfx_rect_t g_clip;
static int        g_chicago;
static uint16_t   g_ch_bits[ROM_CHICAGO_COUNT][16];
static uint8_t    g_ch_w[ROM_CHICAGO_COUNT];

void gfx_init(const fb_info_t *fb)
{
    g_fb = *fb;
    gfx_reset_clip();
    g_chicago = rom_load_chicago(g_ch_bits, g_ch_w) ? 1 : 0;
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
    if (!g_fb.base)
        return;
    cursor_lock();
    longs = ((uint32_t)g_fb.stride * g_fb.height) >> 2;
    fb_clear_asm(g_fb.base, longs, pattern);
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
    p = g_fb.base + (uint32_t)y * g_fb.stride + ((uint32_t)x >> 3);
    mask = (uint8_t)(0x80U >> (x & 7));
    if (black)
        *p |= mask;
    else
        *p &= (uint8_t)~mask;
}

static void fill_row(int x, int y, int w, uint8_t pattern)
{
    uint8_t *row = g_fb.base + (uint32_t)y * g_fb.stride;
    int x1 = x + w;
    int bx0 = x >> 3;
    int bx1 = (x1 - 1) >> 3;

    if (bx0 == bx1) {
        uint8_t mask = (uint8_t)((0xFFU >> (x & 7)) & (uint8_t)(0xFFU << (7 - ((x1 - 1) & 7))));
        if (pattern)
            row[bx0] |= mask;
        else
            row[bx0] &= (uint8_t)~mask;
        return;
    }

    if (x & 7) {
        uint8_t mask = (uint8_t)(0xFFU >> (x & 7));
        if (pattern)
            row[bx0] |= mask;
        else
            row[bx0] &= (uint8_t)~mask;
        bx0++;
    }
    {
        int last_full = (x1 & 7) ? (bx1 - 1) : bx1;
        if (bx0 <= last_full)
            fb_fill_bytes_asm(row + bx0, (uint32_t)(last_full - bx0 + 1), pattern);
        if (x1 & 7) {
            uint8_t mask = (uint8_t)(0xFFU << (8 - (x1 & 7)));
            if (pattern)
                row[bx1] |= mask;
            else
                row[bx1] &= (uint8_t)~mask;
        }
    }
}

void gfx_fill_rect(int x, int y, int w, int h, uint32_t pattern)
{
    uint8_t byte = (pattern & 1U) ? 0xFFU : 0x00U;
    int row;
    if (!g_fb.base || w <= 0 || h <= 0)
        return;
    if (!clip_span(&x, &y, &w, &h))
        return;
    cursor_lock();
    for (row = 0; row < h; row++)
        fill_row(x, y + row, w, byte);
    cursor_unlock();
}

void gfx_hline(int x, int y, int w)
{
    gfx_fill_rect(x, y, w, 1, 1);
}

void gfx_vline(int x, int y, int h)
{
    gfx_fill_rect(x, y, 1, h, 1);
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
    int row, col;
    if (!g_fb.base || w <= 0 || h <= 0)
        return;
    if (!clip_span(&x, &y, &w, &h))
        return;
    cursor_lock();
    for (row = 0; row < h; row++) {
        for (col = 0; col < w; col++)
            xor_pixel(x + col, y + row);
    }
    cursor_unlock();
}

/* Classic 1-bit drag outline: XOR a checkerboard frame so a second draw erases it. */
void gfx_xor_dither_frame(int x, int y, int w, int h)
{
    int i;
    if (!g_fb.base || w <= 0 || h <= 0)
        return;
    cursor_lock();
    for (i = 0; i < w; i++) {
        if (((x + i) ^ y) & 1)
            xor_pixel(x + i, y);
        if (h > 1 && (((x + i) ^ (y + h - 1)) & 1))
            xor_pixel(x + i, y + h - 1);
    }
    for (i = 1; i < h - 1; i++) {
        if ((x ^ (y + i)) & 1)
            xor_pixel(x, y + i);
        if (w > 1 && ((x + w - 1) ^ (y + i)) & 1)
            xor_pixel(x + w - 1, y + i);
    }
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
    while (*s) {
        int idx = chicago_index((unsigned char)*s++);
        int wid = (int)g_ch_w[idx];
        int r, c;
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
    if (!g_fb.base || !s)
        return;
    cursor_lock();
    if (g_chicago) {
        draw_chicago_text(x, y, s, invert);
        cursor_unlock();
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
            fb_blit_glyph14_asm(g_fb.base + (uint32_t)y * g_fb.stride + ((uint32_t)x >> 3),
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
    cursor_unlock();
}
