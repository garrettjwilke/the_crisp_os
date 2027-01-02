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
 *
 * Full-screen apps (edit, kilo, TUI) rewrite the whole VT100 frame on every
 * key. A cell shadow makes those writes cheap: only glyphs that changed are
 * blitted. Every TTY write inherits this; apps do not opt in.
 *
 * VT100 wrap-pending: writing the last column leaves the cursor there until
 * the next printable. Full-width status bars therefore do not scroll.
 *
 * Full-screen apps erase and rewrite the status bar on every key. Drawing
 * those intermediate cells onto the live screen makes the bar flash and
 * lines vanish mid-frame. The console composes into a backbuffer and
 * presents once per finished frame. Apps hide the cursor (ESC[?25l) while
 * redrawing and show it again (ESC[?25h) when the frame is complete, so a
 * redraw that is split across several write() calls still becomes one
 * screen update.
 */
#include "crisp.h"
#include "kstring.h"
#include "kalloc.h"
#include "font_terminus_6x12.h"

#define CON_MAX_ROWS 72
#define CON_MAX_COLS 108

static fb_info_t g_fb;
static uint16_t  g_cols;
static uint16_t  g_rows;
static uint16_t  g_top_pad;
static uint16_t  g_left_pad;
static uint16_t  g_cx;
static uint16_t  g_cy;
static bool      g_dark = true;
static bool      g_reverse = false;
static bool      g_cursor_on = true;
static bool      g_cursor_block = false; /* false = underline (default), true = block */
static bool      g_suspended = false;
static bool      g_shadow_ok = false;
static bool      g_wrap_pending = false;
static uint8_t   g_batch;
static uint8_t  *g_draw;
static uint8_t  *g_back;
static uint8_t   g_cells[CON_MAX_ROWS][CON_MAX_COLS]; /* bits 0..6: ASCII, bit 7: reverse */
static uint8_t   g_dirty_row[CON_MAX_ROWS];
static bool      g_dirty_all = true;
static bool      g_cursor_drawn = false;
static bool      g_defer_present = false;

/* VT100 CSI parser state */
static enum { ESC_NONE, ESC_GOT_ESC, ESC_CSI } g_esc_state;
static uint16_t g_csi_params[4];
static uint8_t  g_csi_nparams;
static bool     g_csi_priv;
static bool     g_csi_has_digit;

static inline uint8_t *row_ptr(uint16_t row)
{
    uint32_t y = (uint32_t)g_top_pad + (uint32_t)row * TTY_FONT_H;
    uint8_t *base = g_draw ? g_draw : g_fb.base;
    return base + y * g_fb.stride;
}

static inline uint8_t *live_row_ptr(uint16_t row)
{
    uint32_t y = (uint32_t)g_top_pad + (uint32_t)row * TTY_FONT_H;
    return g_fb.base + y * g_fb.stride;
}

static void draw_cursor_cell(bool on);

static void mark_row_dirty(uint16_t row)
{
    if (row < g_rows)
        g_dirty_row[row] = 1;
}

static void present_console(void)
{
    uint32_t bytes;
    uint16_t row;

    if (!g_fb.base || g_suspended)
        return;
    if (g_cursor_drawn)
        draw_cursor_cell(false);
    if (g_draw && g_draw != g_fb.base) {
        if (g_dirty_all) {
            bytes = (uint32_t)g_fb.stride * g_fb.height;
            fb_scroll_asm(g_fb.base, g_draw, bytes >> 2);
        } else {
            uint32_t row_bytes = (uint32_t)g_fb.stride * TTY_FONT_H;
            for (row = 0; row < g_rows; row++) {
                uint32_t y;
                if (!g_dirty_row[row])
                    continue;
                y = (uint32_t)g_top_pad + (uint32_t)row * TTY_FONT_H;
                fb_scroll_asm(g_fb.base + y * g_fb.stride,
                              g_draw + y * g_fb.stride,
                              row_bytes >> 2);
            }
        }
    }
    kmemset(g_dirty_row, 0, sizeof(g_dirty_row));
    g_dirty_all = false;
    g_cursor_drawn = false;
    if (g_cursor_on)
        draw_cursor_cell(true);
}

static void begin_batch(void)
{
    if (g_batch < 255U)
        g_batch++;
}

static void maybe_present(void)
{
    if (g_batch == 0U && !g_defer_present && !g_suspended)
        present_console();
}

static void end_batch(void)
{
    if (g_batch > 0U)
        g_batch--;
    maybe_present();
}

static inline uint32_t glyph_invert_flag(bool rev)
{
    bool inv = g_dark ? !rev : rev;
    return inv ? 1U : 0U;
}

static void shadow_fill_row(uint16_t row)
{
    if (!g_shadow_ok || row >= g_rows)
        return;
    kmemset(g_cells[row], ' ', g_cols);
}

static void shadow_reset(void)
{
    g_shadow_ok = (g_cols > 0 && g_rows > 0 &&
                   g_cols <= CON_MAX_COLS && g_rows <= CON_MAX_ROWS);
    if (!g_shadow_ok)
        return;
    for (uint16_t r = 0; r < g_rows; r++)
        shadow_fill_row(r);
}

/* Blit a cell only when the glyph or reverse-video attribute changed. */
static void put_cell(uint16_t col, uint16_t row, uint8_t ch, bool rev)
{
    uint8_t idx;
    uint8_t packed;

    if (!g_fb.base || col >= g_cols || row >= g_rows)
        return;
    if (ch < 0x20 || ch > 0x7F)
        ch = '?';
    packed = (uint8_t)(ch | (rev ? 0x80U : 0U));
    if (g_shadow_ok && g_cells[row][col] == packed)
        return;
    if (g_shadow_ok)
        g_cells[row][col] = packed;
    mark_row_dirty(row);
    idx = (uint8_t)(ch - 0x20);
    fb_blit_glyph6x12_asm(row_ptr(row), font_terminus_6x12[idx],
                          g_fb.stride, (uint32_t)g_left_pad + (uint32_t)col * TTY_FONT_W,
                          glyph_invert_flag(rev));
}

/* Toggle cursor by XORing directly on the framebuffer so the character under
 * the cursor stays visible and is restored losslessly when turned off. */
static void draw_cursor_cell(bool on)
{
    uint32_t x;
    uint32_t bx;
    uint32_t shift;
    uint16_t mask16;
    uint8_t mhi, mlo;
    uint8_t *p;
    int start_row;

    if (!g_fb.base || g_cursor_drawn == on)
        return;
    g_cursor_drawn = on;
    x = (uint32_t)g_left_pad + (uint32_t)g_cx * TTY_FONT_W;
    bx = x >> 3;
    shift = x & 7U;
    mask16 = (uint16_t)(0xFC00U >> shift);
    mhi = (uint8_t)(mask16 >> 8);
    mlo = (uint8_t)(mask16 & 0xFFU);
    p = live_row_ptr(g_cy) + bx;
    start_row = g_cursor_block ? 0 : 10;
    for (int r = start_row; r < (int)TTY_FONT_H; r++) {
        uint8_t *dst = p + (uint32_t)r * g_fb.stride;
        dst[0] ^= mhi;
        if (mlo)
            dst[1] ^= mlo;
    }
}

void fb_console_set_cursor_block(bool block)
{
    if (g_cursor_block == block)
        return;
    bool was_on = g_cursor_on && g_batch == 0U;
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
    if (g_cursor_on == visible && g_defer_present == !visible)
        return;
    if (g_cursor_drawn)
        draw_cursor_cell(false);
    g_cursor_on = visible;
    g_defer_present = !visible;
    if (visible)
        maybe_present();
}

void fb_console_clear(void)
{
    uint8_t *base;
    uint32_t total_longs;

    if (!g_fb.base || g_suspended)
        return;
    g_cursor_drawn = false;
    base = g_draw ? g_draw : g_fb.base;
    total_longs = ((uint32_t)g_fb.stride * g_fb.height) >> 2;
    fb_clear_asm(base, total_longs, g_dark ? 0xFFFFFFFFUL : 0x00000000UL);
    g_cx = 0;
    g_cy = 0;
    g_wrap_pending = false;
    shadow_reset();
    g_dirty_all = true;
    maybe_present();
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

void fb_console_attach_back(void)
{
    uint32_t bytes;

    if (!g_fb.base || g_suspended || g_fb.stride != MAC_FB_STRIDE || g_fb.height != MAC_FB_HEIGHT)
        return;
    if (g_back)
        return;
    bytes = (uint32_t)g_fb.stride * g_fb.height;
    g_back = (uint8_t *)kmalloc(bytes);
    if (!g_back) {
        g_draw = g_fb.base;
        return;
    }
    kmemcpy(g_back, g_fb.base, bytes);
    g_draw = g_back;
}

void fb_console_sync_back(void)
{
    uint32_t bytes;
    if (!g_back || !g_fb.base)
        return;
    bytes = (uint32_t)g_fb.stride * g_fb.height;
    kmemcpy(g_back, g_fb.base, bytes);
}

static void fb_console_drop_back(void)
{
    if (g_back) {
        kfree(g_back);
        g_back = NULL;
    }
    g_draw = g_fb.base;
}

void fb_console_suspend(void)
{
    if (g_suspended)
        return;
    if (g_batch == 0U)
        present_console();
    if (g_cursor_on)
        draw_cursor_cell(false);
    g_suspended = true;
    fb_console_drop_back();
}

void fb_console_resume(void)
{
    uint8_t *base;
    uint32_t total_longs;

    if (!g_suspended)
        return;
    g_suspended = false;
    g_cursor_drawn = false;
    fb_console_attach_back();
    if (g_fb.base) {
        base = g_draw ? g_draw : g_fb.base;
        total_longs = ((uint32_t)g_fb.stride * g_fb.height) >> 2;
        fb_clear_asm(base, total_longs, g_dark ? 0xFFFFFFFFUL : 0x00000000UL);
        if (g_shadow_ok) {
            for (uint16_t r = 0; r < g_rows; r++) {
                uint8_t *rp = row_ptr(r);
                for (uint16_t c = 0; c < g_cols; c++) {
                    uint8_t packed = g_cells[r][c];
                    uint8_t ch = (uint8_t)(packed & 0x7FU);
                    bool rev = (packed & 0x80U) != 0;
                    if (ch == ' ' && !rev)
                        continue;
                    if (ch < 0x20 || ch > 0x7F)
                        ch = '?';
                    fb_blit_glyph6x12_asm(rp, font_terminus_6x12[ch - 0x20],
                                          g_fb.stride,
                                          (uint32_t)g_left_pad + (uint32_t)c * TTY_FONT_W,
                                          glyph_invert_flag(rev));
                }
            }
        }
        g_dirty_all = true;
        present_console();
    }
}

static void fb_console_init_common(const fb_info_t *fb)
{
    g_fb = *fb;
    g_cols = fb->width / TTY_FONT_W;
    g_rows = fb->height / TTY_FONT_H;
    g_left_pad = (fb->width - g_cols * TTY_FONT_W) / 2U;
    g_top_pad = (fb->height - g_rows * TTY_FONT_H) / 2U;
    g_cx = 0;
    g_cy = 0;
    g_reverse = false;
    g_cursor_on = true;
    g_cursor_block = false;
    g_esc_state = ESC_NONE;
    g_shadow_ok = false;
    g_batch = 0;
    g_defer_present = false;
    g_back = NULL;
    g_draw = g_fb.base;
}

void fb_console_init(const fb_info_t *fb)
{
    fb_console_init_common(fb);
    g_suspended = false;
    fb_console_clear();
}

void fb_console_init_quiet(const fb_info_t *fb)
{
    fb_console_init_common(fb);
    shadow_reset();
    g_suspended = true;
    g_dirty_all = true;
}

static void scroll_up(void)
{
    uint8_t *base = g_draw ? g_draw : g_fb.base;
    uint32_t row_bytes = (uint32_t)g_fb.stride * TTY_FONT_H;
    uint8_t *top = base + (uint32_t)g_top_pad * g_fb.stride;
    uint32_t move_longs = (row_bytes * (g_rows - 1U)) >> 2;
    fb_scroll_asm(top, top + row_bytes, move_longs);

    uint8_t *last_row = top + row_bytes * (g_rows - 1U);
    fb_clear_asm(last_row, row_bytes >> 2, g_dark ? 0xFFFFFFFFUL : 0x00000000UL);

    if (g_shadow_ok) {
        for (uint16_t r = 0; r + 1U < g_rows; r++)
            kmemcpy(g_cells[r], g_cells[r + 1U], g_cols);
        shadow_fill_row((uint16_t)(g_rows - 1U));
    }
    g_dirty_all = true;
}

static void clear_to_eol(void)
{
    for (uint16_t x = g_cx; x < g_cols; x++)
        put_cell(x, g_cy, ' ', g_reverse);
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
        g_wrap_pending = false;
        break;
    }
    case 'B': {
        uint16_t n = (g_csi_nparams >= 1 && g_csi_params[0] > 0) ? g_csi_params[0] : 1;
        g_cy = (uint16_t)(g_cy + n < g_rows ? g_cy + n : g_rows - 1);
        g_wrap_pending = false;
        break;
    }
    case 'C': {
        uint16_t n = (g_csi_nparams >= 1 && g_csi_params[0] > 0) ? g_csi_params[0] : 1;
        g_cx = (uint16_t)(g_cx + n < g_cols ? g_cx + n : g_cols - 1);
        g_wrap_pending = false;
        break;
    }
    case 'D': {
        uint16_t n = (g_csi_nparams >= 1 && g_csi_params[0] > 0) ? g_csi_params[0] : 1;
        g_cx = (g_cx >= n) ? (uint16_t)(g_cx - n) : 0;
        g_wrap_pending = false;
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
        g_wrap_pending = false;
        break;
    }
    case 'J':
        if (g_csi_nparams == 0 || g_csi_params[0] == 2)
            fb_console_clear();
        break;
    case 'K':
        g_wrap_pending = false;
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
#ifdef CRISP_DEBUG
    scc_putc(c);
#endif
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
        bool had_cursor = g_cursor_on && g_batch == 0U;
        if (had_cursor)
            draw_cursor_cell(false);
        handle_csi(c);
        g_esc_state = ESC_NONE;
        if (had_cursor && g_cursor_on)
            draw_cursor_cell(true);
        maybe_present();
        return;
    }

    bool had_cursor = g_cursor_on && g_batch == 0U;
    if (had_cursor)
        draw_cursor_cell(false);

    if (c == '\r') {
        g_cx = 0;
        g_wrap_pending = false;
    } else if (c == '\n') {
        g_cx = 0;
        g_wrap_pending = false;
        if (++g_cy >= g_rows) {
            scroll_up();
            g_cy = g_rows - 1U;
        }
    } else if (c == '\b') {
        g_wrap_pending = false;
        if (g_cx > 0) {
            g_cx--;
            put_cell(g_cx, g_cy, ' ', g_reverse);
        }
    } else if (c == '\t') {
        uint16_t next;
        if (g_wrap_pending) {
            g_cx = 0;
            g_wrap_pending = false;
            if (++g_cy >= g_rows) {
                scroll_up();
                g_cy = g_rows - 1U;
            }
        }
        next = (g_cx + 8U) & ~7U;
        while (g_cx < next && g_cx < g_cols) {
            put_cell(g_cx, g_cy, ' ', g_reverse);
            g_cx++;
        }
        if (g_cx >= g_cols) {
            g_cx = (uint16_t)(g_cols - 1U);
            g_wrap_pending = true;
        }
    } else {
        if (g_wrap_pending) {
            g_cx = 0;
            g_wrap_pending = false;
            if (++g_cy >= g_rows) {
                scroll_up();
                g_cy = g_rows - 1U;
            }
        }
        put_cell(g_cx, g_cy, (unsigned char)c, g_reverse);
        if (g_cx + 1U >= g_cols)
            g_wrap_pending = true;
        else
            g_cx++;
    }

    if (had_cursor)
        draw_cursor_cell(true);
    if (c == '\n' || c == '\r')
        maybe_present();
}

void fb_console_write(const char *buf, uint32_t len)
{
    if (!buf || len == 0)
        return;
    /* GUI owns the framebuffer, but the shell still talks over serial. */
    if (!g_fb.base || g_suspended) {
        for (uint32_t i = 0; i < len; i++)
            fb_console_putc(buf[i]);
        return;
    }
    if (g_cursor_drawn)
        draw_cursor_cell(false);
    begin_batch();
    for (uint32_t i = 0; i < len; i++)
        fb_console_putc(buf[i]);
    end_batch();
    if (g_cursor_on && !g_cursor_drawn)
        draw_cursor_cell(true);
}

void fb_console_puts(const char *s)
{
    if (!s)
        return;
    if (!g_fb.base || g_suspended) {
        while (*s)
            fb_console_putc(*s++);
        return;
    }
    if (g_cursor_drawn)
        draw_cursor_cell(false);
    begin_batch();
    while (*s)
        fb_console_putc(*s++);
    end_batch();
    if (g_cursor_on && !g_cursor_drawn)
        draw_cursor_cell(true);
}
