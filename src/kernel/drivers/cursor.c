/*
 * the crisp kernel — VBL-synced 1-bit mouse cursor save/restore
 */
#include "gui.h"
#include "crisp.h"
#include "kstring.h"
#include "rom.h"

#define CURSOR_W 16
#define CURSOR_H 16

/* Mac ROM standard arrow, used if the ROM image cannot be read. */
static const uint16_t g_arrow_rom[CURSOR_H] = {
    0x0000, 0x4000, 0x6000, 0x7000, 0x7800, 0x7C00, 0x7E00, 0x7F00,
    0x7F80, 0x7C00, 0x6C00, 0x4600, 0x0600, 0x0300, 0x0300, 0x0000
};
static const uint16_t g_mask_rom[CURSOR_H] = {
    0xC000, 0xE000, 0xF000, 0xF800, 0xFC00, 0xFE00, 0xFF00, 0xFF80,
    0xFFC0, 0xFFE0, 0xFE00, 0xEF00, 0xCF00, 0x8780, 0x0780, 0x0380
};

static uint16_t g_arrow[CURSOR_H];
static uint16_t g_mask[CURSOR_H];
static int16_t  g_hotx = 1;
static int16_t  g_hoty = 1;

static uint8_t  g_save[CURSOR_H][3];
static int      g_saved;
static int      g_shown;
static int      g_lock;
static int16_t  g_sx;
static int16_t  g_sy;
static bool     g_want;

static int cursor_fast_ok(int16_t x, int16_t y, const fb_info_t *fb)
{
    int bx = x >> 3;
    return x >= 0 && y >= 0 &&
           y + CURSOR_H <= (int)fb->height &&
           bx >= 0 && bx + 2 < (int)fb->stride;
}

static void save_under(int16_t x, int16_t y)
{
    fb_info_t *fb = gfx_fb();
    int row;
    g_sx = x;
    g_sy = y;
    if (cursor_fast_ok(x, y, fb)) {
        fb_cursor_save_asm(&g_save[0][0],
                           fb->base + (uint32_t)y * fb->stride + (uint32_t)(x >> 3),
                           fb->stride);
        g_saved = 1;
        return;
    }
    for (row = 0; row < CURSOR_H; row++) {
        int py = y + row;
        int col;
        g_save[row][0] = g_save[row][1] = g_save[row][2] = 0;
        if (py < 0 || py >= (int)fb->height)
            continue;
        for (col = 0; col < 3; col++) {
            int bx = (x >> 3) + col;
            if (bx >= 0 && bx < (int)fb->stride)
                g_save[row][col] = fb->base[(uint32_t)py * fb->stride + (uint32_t)bx];
        }
    }
    g_saved = 1;
}

static void restore_under(void)
{
    fb_info_t *fb = gfx_fb();
    int row;
    if (!g_saved)
        return;
    if (cursor_fast_ok(g_sx, g_sy, fb)) {
        fb_cursor_restore_asm(fb->base + (uint32_t)g_sy * fb->stride + (uint32_t)(g_sx >> 3),
                              &g_save[0][0], fb->stride);
        g_saved = 0;
        return;
    }
    for (row = 0; row < CURSOR_H; row++) {
        int py = g_sy + row;
        int col;
        if (py < 0 || py >= (int)fb->height)
            continue;
        for (col = 0; col < 3; col++) {
            int bx = (g_sx >> 3) + col;
            if (bx >= 0 && bx < (int)fb->stride)
                fb->base[(uint32_t)py * fb->stride + (uint32_t)bx] = g_save[row][col];
        }
    }
    g_saved = 0;
}

static void blit_cursor_from(int16_t x, int16_t y, const uint8_t save[CURSOR_H][3])
{
    fb_info_t *fb = gfx_fb();
    int row;
    int shift = x & 7;
    if (cursor_fast_ok(x, y, fb)) {
        fb_cursor_blit_asm(fb->base + (uint32_t)y * fb->stride + (uint32_t)(x >> 3),
                           fb->stride, (uint32_t)shift, g_mask, g_arrow, &save[0][0]);
        return;
    }
    for (row = 0; row < CURSOR_H; row++) {
        int py = y + row;
        uint16_t mask = g_mask[row];
        uint16_t bits = g_arrow[row];
        uint32_t m24, b24;
        int col;
        if (py < 0 || py >= (int)fb->height)
            continue;
        m24 = ((uint32_t)mask << 8) >> shift;
        b24 = ((uint32_t)bits << 8) >> shift;
        for (col = 0; col < 3; col++) {
            int bx = (x >> 3) + col;
            uint8_t mb, bb;
            uint8_t *p;
            if (bx < 0 || bx >= (int)fb->stride)
                continue;
            mb = (uint8_t)((m24 >> (16 - col * 8)) & 0xFFU);
            bb = (uint8_t)((b24 >> (16 - col * 8)) & 0xFFU);
            p = fb->base + (uint32_t)py * fb->stride + (uint32_t)bx;
            *p = (uint8_t)((save[row][col] & (uint8_t)~mb) | bb);
        }
    }
}

static void blit_cursor(int16_t x, int16_t y)
{
    blit_cursor_from(x, y, g_save);
}

static void reconstruct_under(int16_t x, int16_t y, uint8_t out[CURSOR_H][3])
{
    fb_info_t *fb = gfx_fb();
    int row;
    int new_bx = x >> 3;
    int old_bx = g_sx >> 3;

    /* The saved cursor strip is byte-aligned, so each destination byte is
     * either entirely inside the old save or entirely on the live screen. */
    for (row = 0; row < CURSOR_H; row++) {
        int py = y + row;
        int col;
        out[row][0] = out[row][1] = out[row][2] = 0;
        if (py < 0 || py >= (int)fb->height)
            continue;
        for (col = 0; col < 3; col++) {
            int bx = new_bx + col;
            if (bx < 0 || bx >= (int)fb->stride)
                continue;
            if (g_saved &&
                py >= g_sy && py < g_sy + CURSOR_H &&
                bx >= old_bx && bx < old_bx + 3)
                out[row][col] = g_save[py - g_sy][bx - old_bx];
            else
                out[row][col] = fb->base[(uint32_t)py * fb->stride + (uint32_t)bx];
        }
    }
}

/* Draw the new pointer before erasing the old one. Snow can present the
 * framebuffer at the end of vblank, so a hide-then-show leaves a blank or
 * half-drawn cursor on screen. */
static void cursor_move_to(int16_t x, int16_t y)
{
    uint8_t new_save[CURSOR_H][3];
    int16_t ox, oy;
    uint8_t old_save[CURSOR_H][3];
    int row, col;

    if (!g_shown) {
        save_under(x, y);
        blit_cursor(x, y);
        g_shown = 1;
        return;
    }
    if (g_sx == x && g_sy == y)
        return;

    ox = g_sx;
    oy = g_sy;
    for (row = 0; row < CURSOR_H; row++) {
        old_save[row][0] = g_save[row][0];
        old_save[row][1] = g_save[row][1];
        old_save[row][2] = g_save[row][2];
    }

    reconstruct_under(x, y, new_save);
    blit_cursor_from(x, y, new_save);

    /* Restore old bytes that the new pointer does not cover, then redraw
     * the new pointer so the overlap stays correct. */
    {
        fb_info_t *fb = gfx_fb();
        int new_bx = x >> 3;
        int old_bx = ox >> 3;
        for (row = 0; row < CURSOR_H; row++) {
            int py = oy + row;
            if (py < 0 || py >= (int)fb->height)
                continue;
            for (col = 0; col < 3; col++) {
                int bx = old_bx + col;
                if (bx < 0 || bx >= (int)fb->stride)
                    continue;
                if (py >= y && py < y + CURSOR_H &&
                    bx >= new_bx && bx < new_bx + 3)
                    continue;
                fb->base[(uint32_t)py * fb->stride + (uint32_t)bx] = old_save[row][col];
            }
        }
        blit_cursor_from(x, y, new_save);
    }

    for (row = 0; row < CURSOR_H; row++) {
        g_save[row][0] = new_save[row][0];
        g_save[row][1] = new_save[row][1];
        g_save[row][2] = new_save[row][2];
    }
    g_sx = x;
    g_sy = y;
    g_saved = 1;
    g_shown = 1;
}

static void cursor_origin(int16_t *x, int16_t *y)
{
    *x = (int16_t)(mouse_x() - g_hotx);
    *y = (int16_t)(mouse_y() - g_hoty);
}

void cursor_init(void)
{
    int i;
    g_saved = 0;
    g_shown = 0;
    g_lock = 0;
    g_want = false;
    g_hotx = 1;
    g_hoty = 1;
    kmemset(g_save, 0, sizeof(g_save));
    if (!rom_load_arrow(g_arrow, g_mask, &g_hotx, &g_hoty)) {
        for (i = 0; i < CURSOR_H; i++) {
            g_arrow[i] = g_arrow_rom[i];
            g_mask[i] = g_mask_rom[i];
        }
        g_hotx = 1;
        g_hoty = 1;
    }
}

void cursor_hide(void)
{
    uint16_t sr = irq_save();
    if (g_shown) {
        restore_under();
        g_shown = 0;
    }
    irq_restore(sr);
}

void cursor_show(void)
{
    uint16_t sr = irq_save();
    int16_t x, y;
    if (!g_want || g_lock || g_shown) {
        irq_restore(sr);
        return;
    }
    cursor_origin(&x, &y);
    save_under(x, y);
    blit_cursor(x, y);
    g_shown = 1;
    irq_restore(sr);
}

void cursor_lock(void)
{
    uint16_t sr = irq_save();
    if (g_lock == 0)
        cursor_hide();
    g_lock++;
    irq_restore(sr);
}

void cursor_unlock(void)
{
    uint16_t sr = irq_save();
    if (g_lock > 0)
        g_lock--;
    if (g_lock == 0)
        cursor_show();
    irq_restore(sr);
}

int cursor_shield_rect(int x, int y, int w, int h)
{
    uint16_t sr = irq_save();
    int cx0, cx1, cy0, cy1;
    if (!g_want || !g_shown || g_lock > 0 || w <= 0 || h <= 0) {
        irq_restore(sr);
        return 0;
    }
    /* Cover the full 3-byte aligned save strip so byte-level writes never
     * clobber pixels saved behind the pointer. */
    cx0 = g_sx & ~7;
    cx1 = cx0 + 24;
    cy0 = g_sy;
    cy1 = g_sy + CURSOR_H;
    if (x + w <= cx0 || x >= cx1 || y + h <= cy0 || y >= cy1) {
        irq_restore(sr);
        return 0;
    }
    restore_under();
    g_shown = 0;
    g_lock++;
    irq_restore(sr);
    return 1;
}

void cursor_unshield(int shielded)
{
    if (shielded)
        cursor_unlock();
}

void cursor_vbl(void)
{
    uint16_t sr = irq_save();
    if (!g_want || g_lock) {
        irq_restore(sr);
        return;
    }
    /* Leave a stationary cursor alone. Hide/show every VBL is invisible on a
     * real CRT during blanking, but Snow can present the hidden frame. */
    {
        int16_t x, y;
        cursor_origin(&x, &y);
        if (g_shown && g_sx == x && g_sy == y) {
            irq_restore(sr);
            return;
        }
        cursor_move_to(x, y);
    }
    irq_restore(sr);
}

bool cursor_visible(void)
{
    return g_want;
}

/* Called from ui_init / ui_shutdown */
void cursor_enable(bool on);

void cursor_enable(bool on)
{
    uint16_t sr = irq_save();
    g_want = on;
    if (!on)
        cursor_hide();
    else
        cursor_show();
    irq_restore(sr);
}
