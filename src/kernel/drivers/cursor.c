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

#define CURSOR_N 7

static uint16_t g_arrow[CURSOR_H];
static uint16_t g_mask[CURSOR_H];
static int16_t  g_hotx = 1;
static int16_t  g_hoty = 1;
static int      g_shape = UI_CURSOR_ARROW;
static uint16_t g_cink[CURSOR_N][CURSOR_H];
static uint16_t g_cmask[CURSOR_N][CURSOR_H];
static int16_t  g_chotx[CURSOR_N];
static int16_t  g_choty[CURSOR_N];
static int      g_cached;

static const uint16_t g_ibeam[CURSOR_H] = {
    0x0000, 0x0F00, 0x0600, 0x0600, 0x0600, 0x0600, 0x0600, 0x0600,
    0x0600, 0x0600, 0x0600, 0x0600, 0x0600, 0x0F00, 0x0000, 0x0000
};
static const uint16_t g_ibeam_m[CURSOR_H] = {
    0x1F80, 0x1F80, 0x0F00, 0x0F00, 0x0F00, 0x0F00, 0x0F00, 0x0F00,
    0x0F00, 0x0F00, 0x0F00, 0x0F00, 0x0F00, 0x1F80, 0x1F80, 0x0000
};
static const uint16_t g_hand[CURSOR_H] = {
    0x0000, 0x0C00, 0x1200, 0x1200, 0x13C0, 0x1240, 0x1240, 0x7240,
    0x9240, 0x8000, 0x8000, 0x4000, 0x4000, 0x2000, 0x0000, 0x0000
};
static const uint16_t g_hand_m[CURSOR_H] = {
    0x1E00, 0x1E00, 0x3F00, 0x3F00, 0x3FE0, 0x3FE0, 0x3FE0, 0xFFE0,
    0xFFE0, 0xFFE0, 0xC000, 0xE000, 0xE000, 0x7000, 0x3000, 0x0000
};
static const uint16_t g_wait[CURSOR_H] = {
    0x0000, 0x3FC0, 0x2040, 0x1F80, 0x0F00, 0x0600, 0x0600, 0x0900,
    0x1080, 0x2040, 0x3FC0, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000
};
static const uint16_t g_wait_m[CURSOR_H] = {
    0x7FE0, 0x7FE0, 0x7FE0, 0x3FC0, 0x1F80, 0x0F00, 0x0F00, 0x1F80,
    0x3FC0, 0x7FE0, 0x7FE0, 0x7FE0, 0x0000, 0x0000, 0x0000, 0x0000
};
static const uint16_t g_rh[CURSOR_H] = {
    0x0000, 0x0000, 0x0000, 0x0000, 0x0800, 0x1800, 0x3FF8, 0x7FFC,
    0x3FF8, 0x1800, 0x0800, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000
};
static const uint16_t g_rh_m[CURSOR_H] = {
    0x0000, 0x0000, 0x0000, 0x1C00, 0x3E00, 0x7FFC, 0xFFFE, 0xFFFE,
    0xFFFE, 0x7FFC, 0x3E00, 0x1C00, 0x0000, 0x0000, 0x0000, 0x0000
};
static const uint16_t g_rv[CURSOR_H] = {
    0x0600, 0x0F00, 0x1F80, 0x0600, 0x0600, 0x0600, 0x0600, 0x0600,
    0x0600, 0x0600, 0x0600, 0x1F80, 0x0F00, 0x0600, 0x0000, 0x0000
};
static const uint16_t g_rv_m[CURSOR_H] = {
    0x0F00, 0x1F80, 0x3FC0, 0x1F80, 0x0F00, 0x0F00, 0x0F00, 0x0F00,
    0x0F00, 0x0F00, 0x1F80, 0x3FC0, 0x1F80, 0x0F00, 0x0F00, 0x0000
};
static const uint16_t g_rd[CURSOR_H] = {
    0x0000, 0x7C00, 0x7800, 0x7C00, 0x6E00, 0x4700, 0x0380, 0x01C0,
    0x00E0, 0x0070, 0x0038, 0x001C, 0x000E, 0x0000, 0x0000, 0x0000
};
static const uint16_t g_rd_m[CURSOR_H] = {
    0xFE00, 0xFE00, 0xFC00, 0xFE00, 0xFF00, 0xEF80, 0xC7C0, 0x03E0,
    0x01F0, 0x00F8, 0x007C, 0x003E, 0x001F, 0x000E, 0x0000, 0x0000
};

static uint8_t  g_save[CURSOR_H][3];
static int      g_saved;
static int      g_shown;
static int      g_lock;
static int16_t  g_sx;
static int16_t  g_sy;
static bool     g_want;

static void cursor_ensure_mask(void);
static void cursor_origin(int16_t *x, int16_t *y);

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

/* Restamp at the current mouse origin, even if the hotspot did not move.
 * Used when the shape bits change under a stationary pointer. */
static void cursor_restamp(void)
{
    int16_t x, y;
    uint8_t new_save[CURSOR_H][3];
    int row;

    cursor_origin(&x, &y);
    if (!g_shown) {
        save_under(x, y);
        blit_cursor(x, y);
        g_shown = 1;
        return;
    }
    if (g_sx != x || g_sy != y) {
        cursor_move_to(x, y);
        return;
    }
    reconstruct_under(x, y, new_save);
    blit_cursor_from(x, y, new_save);
    for (row = 0; row < CURSOR_H; row++) {
        g_save[row][0] = new_save[row][0];
        g_save[row][1] = new_save[row][1];
        g_save[row][2] = new_save[row][2];
    }
    g_saved = 1;
}

static void cursor_origin(int16_t *x, int16_t *y)
{
    *x = (int16_t)(mouse_x() - g_hotx);
    *y = (int16_t)(mouse_y() - g_hoty);
}

static void cursor_apply_fallback(int shape);
static void cursor_ensure_mask(void);

static void cursor_store_cache(int shape)
{
    int i;
    for (i = 0; i < CURSOR_H; i++) {
        g_cink[shape][i] = g_arrow[i];
        g_cmask[shape][i] = g_mask[i];
    }
    g_chotx[shape] = g_hotx;
    g_choty[shape] = g_hoty;
}

static void cursor_load_cache(int shape)
{
    int i;
    for (i = 0; i < CURSOR_H; i++) {
        g_arrow[i] = g_cink[shape][i];
        g_mask[i] = g_cmask[shape][i];
    }
    g_hotx = g_chotx[shape];
    g_hoty = g_choty[shape];
    g_shape = shape;
}

static void cursor_build_shape(int shape)
{
    int16_t hx = 1, hy = 1;
    int16_t id = 0;

    if (shape == UI_CURSOR_ARROW) {
        if (!rom_load_arrow(g_arrow, g_mask, &g_hotx, &g_hoty))
            cursor_apply_fallback(shape);
    } else {
        if (shape == UI_CURSOR_IBEAM) id = 1;
        else if (shape == UI_CURSOR_WAIT) id = 4;
        if (!id || !rom_load_curs(id, g_arrow, g_mask, &hx, &hy)) {
            cursor_apply_fallback(shape);
        } else {
            g_hotx = hx;
            g_hoty = hy;
        }
    }
    cursor_ensure_mask();
    cursor_store_cache(shape);
}

static void cursor_cache_all(void)
{
    int s;
    for (s = 0; s < CURSOR_N; s++)
        cursor_build_shape(s);
    cursor_load_cache(UI_CURSOR_ARROW);
    g_cached = 1;
}

void cursor_init(void)
{
    g_saved = 0;
    g_shown = 0;
    g_lock = 0;
    g_want = false;
    g_cached = 0;
    kmemset(g_save, 0, sizeof(g_save));
    cursor_cache_all();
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

void cursor_repair(void)
{
    uint16_t sr = irq_save();
    if (g_want && !g_lock && !g_shown)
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

static void cursor_ensure_mask(void)
{
    int i;
    int empty = 1;

    for (i = 0; i < CURSOR_H; i++) {
        if (g_mask[i])
            empty = 0;
        g_mask[i] |= g_arrow[i];
    }
    /* Mac ROM I-beam/cross ship with an empty mask, so ink-only pixels vanish
     * on black window chrome. Build a 1-pixel halo so the shape stays visible. */
    if (!empty)
        return;
    for (i = 0; i < CURSOR_H; i++) {
        uint16_t ink = g_arrow[i];
        uint16_t m = (uint16_t)(ink | (uint16_t)(ink << 1) | (uint16_t)(ink >> 1));
        if (i > 0)
            m |= g_arrow[i - 1];
        if (i + 1 < CURSOR_H)
            m |= g_arrow[i + 1];
        g_mask[i] = m;
    }
}

static void cursor_apply_fallback(int shape)
{
    int i;
    const uint16_t *ink = g_arrow_rom;
    const uint16_t *mask = g_mask_rom;
    g_hotx = 1;
    g_hoty = 1;
    if (shape == UI_CURSOR_IBEAM) {
        ink = g_ibeam; mask = g_ibeam_m; g_hotx = 4; g_hoty = 8;
    } else if (shape == UI_CURSOR_HAND) {
        ink = g_hand; mask = g_hand_m; g_hotx = 5; g_hoty = 1;
    } else if (shape == UI_CURSOR_WAIT) {
        ink = g_wait; mask = g_wait_m; g_hotx = 8; g_hoty = 8;
    } else if (shape == UI_CURSOR_RESIZE_H) {
        ink = g_rh; mask = g_rh_m; g_hotx = 8; g_hoty = 7;
    } else if (shape == UI_CURSOR_RESIZE_V) {
        ink = g_rv; mask = g_rv_m; g_hotx = 7; g_hoty = 8;
    } else if (shape == UI_CURSOR_RESIZE_D) {
        ink = g_rd; mask = g_rd_m; g_hotx = 2; g_hoty = 2;
    }
    for (i = 0; i < CURSOR_H; i++) {
        g_arrow[i] = ink[i];
        g_mask[i] = mask[i];
    }
}

int cursor_set_shape(int shape)
{
    uint16_t sr;

    if (shape < UI_CURSOR_ARROW || shape > UI_CURSOR_RESIZE_D)
        return -1;
    if (shape == g_shape)
        return 0;

    sr = irq_save();
    if (!g_cached)
        cursor_cache_all();
    if (!g_shown || !g_want || g_lock) {
        cursor_load_cache(shape);
        irq_restore(sr);
        return 0;
    }

    /* Swap bits in place and restamp. Hide/show here is what made hover
     * shape changes disappear and hitch on every mouse move. */
    cursor_load_cache(shape);
    cursor_restamp();
    irq_restore(sr);
    return 0;
}

int cursor_get_shape(void)
{
    return g_shape;
}

int ui_set_cursor(int shape)
{
    return cursor_set_shape(shape);
}
