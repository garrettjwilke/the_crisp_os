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

static void save_under(int16_t x, int16_t y)
{
    fb_info_t *fb = gfx_fb();
    int row;
    g_sx = x;
    g_sy = y;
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

static int strip_bit(const uint8_t save[CURSOR_H][3], int16_t sx, int16_t sy,
                     int x, int y)
{
    int row = y - sy;
    int col = (x >> 3) - (sx >> 3);
    if (row < 0 || row >= CURSOR_H || col < 0 || col >= 3)
        return -1;
    return (save[row][col] >> (7 - (x & 7))) & 1;
}

static void set_fb_bit(int x, int y, int bit)
{
    fb_info_t *fb = gfx_fb();
    uint8_t *p;
    uint8_t mask;
    if (x < 0 || y < 0 || x >= (int)fb->width || y >= (int)fb->height)
        return;
    p = fb->base + (uint32_t)y * fb->stride + ((uint32_t)x >> 3);
    mask = (uint8_t)(0x80U >> (x & 7));
    if (bit)
        *p |= mask;
    else
        *p &= (uint8_t)~mask;
}

static int fb_bit(int x, int y)
{
    fb_info_t *fb = gfx_fb();
    uint8_t *p;
    if (x < 0 || y < 0 || x >= (int)fb->width || y >= (int)fb->height)
        return 0;
    p = fb->base + (uint32_t)y * fb->stride + ((uint32_t)x >> 3);
    return (*p >> (7 - (x & 7))) & 1;
}

static int background_bit(int x, int y)
{
    int bit;
    if (g_saved) {
        bit = strip_bit(g_save, g_sx, g_sy, x, y);
        if (bit >= 0)
            return bit;
    }
    return fb_bit(x, y);
}

static void reconstruct_under(int16_t x, int16_t y, uint8_t out[CURSOR_H][3])
{
    int row;
    for (row = 0; row < CURSOR_H; row++) {
        int py = y + row;
        int col;
        out[row][0] = out[row][1] = out[row][2] = 0;
        for (col = 0; col < 3; col++) {
            uint8_t v = 0;
            int b;
            for (b = 0; b < 8; b++) {
                int px = ((x >> 3) + col) * 8 + b;
                v = (uint8_t)((v << 1) | (background_bit(px, py) & 1));
            }
            out[row][col] = v;
        }
    }
}

static int in_strip(int16_t sx, int16_t sy, int x, int y)
{
    int row = y - sy;
    int col = (x >> 3) - (sx >> 3);
    return row >= 0 && row < CURSOR_H && col >= 0 && col < 3;
}

/* Draw the new pointer before erasing the old one. Snow can present the
 * framebuffer at the end of vblank, so a hide-then-show leaves a blank or
 * half-drawn cursor on screen. */
static void cursor_move_to(int16_t x, int16_t y)
{
    uint8_t new_save[CURSOR_H][3];
    int16_t ox, oy;
    uint8_t old_save[CURSOR_H][3];
    int row, col, b;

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

    for (row = 0; row < CURSOR_H; row++) {
        int py = oy + row;
        for (col = 0; col < 3; col++) {
            int base = ((ox >> 3) + col) * 8;
            for (b = 0; b < 8; b++) {
                int px = base + b;
                int bit;
                if (in_strip(x, y, px, py))
                    continue;
                bit = (old_save[row][col] >> (7 - b)) & 1;
                set_fb_bit(px, py, bit);
            }
        }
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
