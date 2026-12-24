/*
 * the crisp kernel — 1-bit framebuffer text console (Terminus 8x14 + 68k ASM)
 *
 * Supports VT100/ANSI escape sequences for full-screen POSIX terminal apps:
 *   ESC [ H / ESC [ r;c H   cursor position (1-based)
 *   ESC [ 2 J               clear entire screen
 *   ESC [ K / ESC [ 0 K     clear from cursor to end of line
 *   ESC [ 7 m               reverse video on
 *   ESC [ 0 m / ESC [ m     normal video
 *   ESC [ ? 25 l / h        hide / show cursor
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
static bool      g_reverse = false;
static bool      g_cursor_on = true;
static bool      g_cursor_block = false; /* false = underline (default), true = block */
static bool      g_suspended = false;

/* VT100 CSI parser state */
static enum { ESC_NONE, ESC_GOT_ESC, ESC_CSI } g_esc_state;
static uint16_t g_csi_params[4];
static uint8_t  g_csi_nparams;
static bool     g_csi_priv;
static bool     g_csi_has_digit;

static inline uint8_t *cell_ptr(uint16_t col, uint16_t row)
{
    uint32_t y = (uint32_t)g_top_pad + (uint32_t)row * CONSOLE_FONT_H;
    return g_fb.base + y * g_fb.stride + col;
}

static inline uint32_t glyph_invert_flag(bool rev)
{
    bool inv = g_dark ? !rev : rev;
    return inv ? 1U : 0U;
}

/* Toggle cursor by XORing directly on the framebuffer so the character under
 * the cursor stays visible and is restored losslessly when turned off. */
static bool g_cursor_drawn = false;

static void draw_cursor_cell(bool on)
{
    if (!g_fb.base || g_cursor_drawn == on)
        return;
    g_cursor_drawn = on;
    uint8_t *p = cell_ptr(g_cx, g_cy);
    int start_row = g_cursor_block ? 0 : 12;
    for (int r = start_row; r < (int)CONSOLE_FONT_H; r++)
        p[r * g_fb.stride] ^= 0xFFU;
}

void fb_console_set_cursor_block(bool block)
{
    if (g_cursor_block == block)
        return;
    bool was_on = g_cursor_on;
    if (was_on)
        draw_cursor_cell(false);
    g_cursor_block = block;
    if (was_on)
        draw_cursor_cell(true);
}

void fb_console_toggle_theme(void)
{
    g_dark = !g_dark;
    fb_console_clear();
}

void fb_console_get_size(uint16_t *cols, uint16_t *rows)
{
    if (cols) *cols = g_cols;
    if (rows) *rows = g_rows;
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
    if (!g_fb.base || g_suspended)
        return;
    g_cursor_drawn = false;
    uint32_t total_longs = ((uint32_t)g_fb.stride * g_fb.height) >> 2;
    fb_clear_asm(g_fb.base, total_longs, g_dark ? 0xFFFFFFFFUL : 0x00000000UL);
    g_cx = 0;
    g_cy = 0;
    if (g_cursor_on)
        draw_cursor_cell(true);
}

void fb_console_get_fb(fb_info_t *out)
{
    if (out)
        *out = g_fb;
}

bool fb_console_is_suspended(void)
{
    return g_suspended;
}

void fb_console_suspend(void)
{
    if (g_suspended)
        return;
    if (g_cursor_on)
        draw_cursor_cell(false);
    g_suspended = true;
}

void fb_console_resume(void)
{
    if (!g_suspended)
        return;
    g_suspended = false;
    g_cursor_drawn = false;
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
    g_reverse = false;
    g_cursor_on = true;
    g_cursor_block = false;
    g_esc_state = ESC_NONE;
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

static void clear_to_eol(void)
{
    uint32_t inv = glyph_invert_flag(false);
    for (uint16_t x = g_cx; x < g_cols; x++)
        fb_blit_glyph14_asm(cell_ptr(x, g_cy), font_terminus_8x14[0], g_fb.stride, inv);
}

static void handle_csi(char cmd)
{
    if (g_csi_has_digit && g_csi_nparams < 4)
        g_csi_nparams++;

    if (g_csi_priv) {
        if (g_csi_nparams >= 1 && g_csi_params[0] == 25) {
            if (cmd == 'l') fb_console_set_cursor(false);
            else if (cmd == 'h') fb_console_set_cursor(true);
        }
        return;
    }

    switch (cmd) {
    case 'A': {
        uint16_t n = (g_csi_nparams >= 1 && g_csi_params[0] > 0) ? g_csi_params[0] : 1;
        g_cy = (g_cy >= n) ? (uint16_t)(g_cy - n) : 0;
        break;
    }
    case 'B': {
        uint16_t n = (g_csi_nparams >= 1 && g_csi_params[0] > 0) ? g_csi_params[0] : 1;
        g_cy = (uint16_t)(g_cy + n < g_rows ? g_cy + n : g_rows - 1);
        break;
    }
    case 'C': {
        uint16_t n = (g_csi_nparams >= 1 && g_csi_params[0] > 0) ? g_csi_params[0] : 1;
        g_cx = (uint16_t)(g_cx + n < g_cols ? g_cx + n : g_cols - 1);
        break;
    }
    case 'D': {
        uint16_t n = (g_csi_nparams >= 1 && g_csi_params[0] > 0) ? g_csi_params[0] : 1;
        g_cx = (g_cx >= n) ? (uint16_t)(g_cx - n) : 0;
        break;
    }
    case 'H':
    case 'f': {
        uint16_t r = (g_csi_nparams >= 1 && g_csi_params[0] > 0) ? (uint16_t)(g_csi_params[0] - 1) : 0;
        uint16_t c = (g_csi_nparams >= 2 && g_csi_params[1] > 0) ? (uint16_t)(g_csi_params[1] - 1) : 0;
        if (r >= g_rows) r = (uint16_t)(g_rows - 1);
        if (c >= g_cols) c = (uint16_t)(g_cols - 1);
        g_cy = r;
        g_cx = c;
        break;
    }
    case 'J':
        if (g_csi_nparams == 0 || g_csi_params[0] == 2)
            fb_console_clear();
        break;
    case 'K':
        if (g_csi_nparams >= 1 && g_csi_params[0] == 2) {
            uint16_t saved = g_cx;
            g_cx = 0;
            clear_to_eol();
            g_cx = saved;
        } else {
            clear_to_eol();
        }
        break;
    case 'm':
        if (g_csi_nparams == 0 || g_csi_params[0] == 0)
            g_reverse = false;
        else if (g_csi_params[0] == 7)
            g_reverse = true;
        break;
    case 'q':
        /* DECSCUSR: 1/2 = block, 3/4 = underline */
        if (g_csi_nparams >= 1 && (g_csi_params[0] == 1 || g_csi_params[0] == 2))
            fb_console_set_cursor_block(true);
        else
            fb_console_set_cursor_block(false);
        break;
    default:
        break;
    }
}

void fb_console_putc(char c)
{
    if (!g_fb.base || g_suspended)
        return;

    /* VT100 / ANSI escape state machine */
    if (g_esc_state == ESC_NONE && c == 0x1B) {
        g_esc_state = ESC_GOT_ESC;
        return;
    }
    if (g_esc_state == ESC_GOT_ESC) {
        if (c == '[') {
            g_esc_state = ESC_CSI;
            g_csi_nparams = 0;
            g_csi_params[0] = 0;
            g_csi_priv = false;
            g_csi_has_digit = false;
        } else {
            g_esc_state = ESC_NONE;
        }
        return;
    }
    if (g_esc_state == ESC_CSI) {
        if (c == '?') {
            g_csi_priv = true;
            return;
        }
        if (c >= '0' && c <= '9') {
            if (g_csi_nparams < 4) {
                g_csi_params[g_csi_nparams] = (uint16_t)(g_csi_params[g_csi_nparams] * 10U + (uint16_t)(c - '0'));
                g_csi_has_digit = true;
            }
            return;
        }
        if (c == ';') {
            if (g_csi_nparams < 3) {
                g_csi_nparams++;
                g_csi_params[g_csi_nparams] = 0;
            }
            g_csi_has_digit = false;
            return;
        }
        bool had_cursor = g_cursor_on;
        if (had_cursor)
            draw_cursor_cell(false);
        handle_csi(c);
        g_esc_state = ESC_NONE;
        if (had_cursor && g_cursor_on)
            draw_cursor_cell(true);
        return;
    }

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
                                g_fb.stride, glyph_invert_flag(g_reverse));
        }
    } else if (c == '\t') {
        uint16_t next = (g_cx + 8U) & ~7U;
        while (g_cx < next && g_cx < g_cols) {
            fb_blit_glyph14_asm(cell_ptr(g_cx, g_cy), font_terminus_8x14[0],
                                g_fb.stride, glyph_invert_flag(g_reverse));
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
                            g_fb.stride, glyph_invert_flag(g_reverse));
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

void fb_console_write(const char *buf, uint32_t len)
{
    if (!g_fb.base || g_suspended || len == 0)
        return;
    bool had_cursor = g_cursor_on;
    if (had_cursor)
        draw_cursor_cell(false);
    g_cursor_on = false;
    for (uint32_t i = 0; i < len; i++)
        fb_console_putc(buf[i]);
    g_cursor_on = had_cursor;
    if (had_cursor)
        draw_cursor_cell(true);
}

void fb_console_puts(const char *s)
{
    if (!g_fb.base || g_suspended)
        return;
    bool had_cursor = g_cursor_on;
    if (had_cursor)
        draw_cursor_cell(false);
    g_cursor_on = false;
    while (*s)
        fb_console_putc(*s++);
    g_cursor_on = had_cursor;
    if (had_cursor)
        draw_cursor_cell(true);
}
