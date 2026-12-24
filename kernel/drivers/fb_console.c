/*
 * the crisp kernel — 1-bit framebuffer text console (Terminus 8x14 + 68k ASM)
 *
 * Mac 1-bit framebuffer convention: 0 = white pixel, 1 = black pixel.
 * 512x342 gives a crisp 64x24 Unix terminal with a centered 3px top/bottom margin.
 */
#include "crisp.h"
#include "font_terminus_8x14.h"

static fb_info_t g_fb;
static uint16_t  g_cols;
static uint16_t  g_rows;
static uint16_t  g_top_pad;
static uint16_t  g_cx;
static uint16_t  g_cy;
static bool      g_dark = true;
static bool      g_cursor_on = false;

static inline uint8_t *cell_ptr(uint16_t col, uint16_t row)
{
    uint32_t y = (uint32_t)g_top_pad + (uint32_t)row * CONSOLE_FONT_H;
    return g_fb.base + y * g_fb.stride + col;
}

static void draw_cursor_cell(bool on)
{
    if (!g_fb.base)
        return;
    uint32_t invert = on ? (g_dark ? 0U : 1U) : (g_dark ? 1U : 0U);
    fb_blit_glyph14_asm(cell_ptr(g_cx, g_cy), font_terminus_8x14[0], g_fb.stride, invert);
}

void fb_console_set_cursor(bool visible)
{
    if (g_cursor_on == visible)
        return;
    g_cursor_on = visible;
    draw_cursor_cell(visible);
}

void fb_console_clear(void)
{
    if (!g_fb.base)
        return;
    uint32_t total_longs = ((uint32_t)g_fb.stride * g_fb.height) >> 2;
    fb_clear_asm(g_fb.base, total_longs, g_dark ? 0xFFFFFFFFUL : 0x00000000UL);
    g_cx = 0;
    g_cy = 0;
    if (g_cursor_on)
        draw_cursor_cell(true);
}

void fb_console_init(const fb_info_t *fb)
{
    g_fb = *fb;
    g_cols = fb->width / CONSOLE_FONT_W;
    g_rows = fb->height / CONSOLE_FONT_H;
    g_top_pad = (fb->height - g_rows * CONSOLE_FONT_H) / 2U;
    g_cx = 0;
    g_cy = 0;
    g_cursor_on = false;
    fb_console_clear();
}

static void scroll_up(void)
{
    uint32_t row_bytes = (uint32_t)g_fb.stride * CONSOLE_FONT_H;
    uint8_t *top = g_fb.base + (uint32_t)g_top_pad * g_fb.stride;
    uint32_t move_longs = (row_bytes * (g_rows - 1U)) >> 2;
    fb_scroll_asm(top, top + row_bytes, move_longs);

    uint8_t *last_row = top + row_bytes * (g_rows - 1U);
    fb_clear_asm(last_row, row_bytes >> 2, g_dark ? 0xFFFFFFFFUL : 0x00000000UL);
}

void fb_console_putc(char c)
{
    if (!g_fb.base)
        return;

    bool had_cursor = g_cursor_on;
    if (had_cursor)
        draw_cursor_cell(false);

    if (c == '\r') {
        g_cx = 0;
    } else if (c == '\n') {
        g_cx = 0;
        if (++g_cy >= g_rows) {
            scroll_up();
            g_cy = g_rows - 1U;
        }
    } else if (c == '\b') {
        if (g_cx > 0) {
            g_cx--;
            fb_blit_glyph14_asm(cell_ptr(g_cx, g_cy), font_terminus_8x14[0],
                                g_fb.stride, g_dark ? 1U : 0U);
        }
    } else if (c == '\t') {
        uint16_t next = (g_cx + 8U) & ~7U;
        while (g_cx < next && g_cx < g_cols) {
            fb_blit_glyph14_asm(cell_ptr(g_cx, g_cy), font_terminus_8x14[0],
                                g_fb.stride, g_dark ? 1U : 0U);
            g_cx++;
        }
        if (g_cx >= g_cols) {
            g_cx = 0;
            if (++g_cy >= g_rows) {
                scroll_up();
                g_cy = g_rows - 1U;
            }
        }
    } else {
        unsigned char uc = (unsigned char)c;
        uint8_t idx = (uc >= 0x20 && uc <= 0x7F) ? (uint8_t)(uc - 0x20) : (uint8_t)('?' - 0x20);
        fb_blit_glyph14_asm(cell_ptr(g_cx, g_cy), font_terminus_8x14[idx],
                            g_fb.stride, g_dark ? 1U : 0U);
        if (++g_cx >= g_cols) {
            g_cx = 0;
            if (++g_cy >= g_rows) {
                scroll_up();
                g_cy = g_rows - 1U;
            }
        }
    }

    if (had_cursor)
        draw_cursor_cell(true);
}

void fb_console_puts(const char *s)
{
    while (*s)
        fb_console_putc(*s++);
}
