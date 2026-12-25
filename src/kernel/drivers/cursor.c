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
    0x0600, 0x0900, 0x0900, 0x0900, 0x09C0, 0x0938, 0x0926, 0x6925,
    0x9801, 0x8801, 0x4001, 0x2001, 0x2002, 0x1002, 0x0804, 0x0FFC
};
static const uint16_t g_hand_m[CURSOR_H] = {
    0x0600, 0x0F00, 0x0F00, 0x0F00, 0x0FC0, 0x0FF8, 0x0FFE, 0x6FFF,
    0xFFFF, 0xFFFF, 0x7FFF, 0x3FFF, 0x3FFE, 0x1FFE, 0x0FFC, 0x0FFC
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
    0x0000, 0x0000, 0x0000, 0x1008, 0x300C, 0x700E, 0x7FFE, 0x7FFE,
    0x700E, 0x300C, 0x1008, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000
};
static const uint16_t g_rh_m[CURSOR_H] = {
    0x0000, 0x0000, 0x381C, 0x781E, 0xF81F, 0xFFFF, 0xFFFF, 0xFFFF,
    0xFFFF, 0xF81F, 0x781E, 0x381C, 0x0000, 0x0000, 0x0000, 0x0000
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
    0x0000, 0x7E00, 0x7C00, 0x7800, 0x6C00, 0x4600, 0x0300, 0x0180,
    0x00C0, 0x0060, 0x0031, 0x001B, 0x000F, 0x001F, 0x003F, 0x0000
};
static const uint16_t g_rd_m[CURSOR_H] = {
    0xFF00, 0xFF00, 0xFF00, 0xFE00, 0xFF00, 0xFF80, 0xEFC0, 0x07E0,
    0x03F0, 0x01FB, 0x00FF, 0x007F, 0x003F, 0x007F, 0x007F, 0x007F
};

static uint8_t  g_save[CURSOR_H][3];
static int      g_saved;
static int      g_shown;
static int      g_lock;
static int16_t  g_sx;
static int16_t  g_sy;
static bool     g_want;
static int      g_wm_shape = UI_CURSOR_ARROW;
static int      g_app_shape = UI_CURSOR_ARROW;
static int      g_app_set;
static int      g_wm_owned;

static void cursor_ensure_mask(void);
static void cursor_fill_solid(void);
static void cursor_origin(int16_t *x, int16_t *y);

static void cursor_fill_op(fb_cursor_op_t *op, int16_t x, int16_t y)
{
    fb_info_t *fb = gfx_fb();
    op->fb = fb->base;
    op->stride = fb->stride;
    op->width = fb->width;
    op->height = fb->height;
    op->x = x;
    op->y = y;
    op->old_x = g_sx;
    op->old_y = g_sy;
    op->mask = g_mask;
    op->ink = g_arrow;
    op->save = &g_save[0][0];
}

static void save_under(int16_t x, int16_t y)
{
    fb_cursor_op_t op;
    g_sx = x;
    g_sy = y;
    cursor_fill_op(&op, x, y);
    fb_cursor_save_asm(&op);
    g_saved = 1;
}

static void restore_under(void)
{
    fb_cursor_op_t op;
    if (!g_saved)
        return;
    cursor_fill_op(&op, g_sx, g_sy);
    fb_cursor_restore_asm(&op);
    g_saved = 0;
}

static void blit_cursor(int16_t x, int16_t y)
{
    fb_cursor_op_t op;
    cursor_fill_op(&op, x, y);
    fb_cursor_blit_asm(&op);
}

/* Draw the new pointer before erasing the old one. Snow can present the
 * framebuffer at the end of vblank, so a hide-then-show leaves a blank or
 * half-drawn cursor on screen. */
static void cursor_move_to(int16_t x, int16_t y)
{
    fb_cursor_op_t op;

    if (!g_shown) {
        save_under(x, y);
        blit_cursor(x, y);
        g_shown = 1;
        return;
    }
    if (g_sx == x && g_sy == y)
        return;

    cursor_fill_op(&op, x, y);
    op.old_x = g_sx;
    op.old_y = g_sy;
    fb_cursor_move_asm(&op);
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
    /* The live framebuffer still has the old glyph. Saving it again would
     * bake those pixels into the background. Reuse the clean under-save. */
    blit_cursor(x, y);
    g_saved = 1;
}

static void cursor_origin(int16_t *x, int16_t *y)
{
    *x = (int16_t)(mouse_x() - g_hotx);
    *y = (int16_t)(mouse_y() - g_hoty);
}

static void cursor_apply_fallback(int shape);
static void cursor_ensure_mask(void);
static void cursor_fill_solid(void);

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
    cursor_fill_solid();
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
    g_wm_shape = UI_CURSOR_ARROW;
    g_app_shape = UI_CURSOR_ARROW;
    g_app_set = 0;
    g_wm_owned = 0;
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

int cursor_present_overlaps(int x, int y, int w, int h)
{
    int cx0, cx1, cy0, cy1;

    if (!g_want || g_lock || !g_shown || w <= 0 || h <= 0)
        return 0;
    /* Cover the full 3-byte aligned save strip. */
    cx0 = g_sx & ~7;
    cx1 = cx0 + 24;
    cy0 = g_sy;
    cy1 = g_sy + CURSOR_H;
    return !(x + w <= cx0 || x >= cx1 || y + h <= cy0 || y >= cy1);
}

void cursor_present_hide(void)
{
    uint16_t sr = irq_save();
    if (g_shown) {
        restore_under();
        g_shown = 0;
    }
    irq_restore(sr);
}

void cursor_present_show(void)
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

/* Mask 0 lets the framebuffer show through. Flood the exterior and paint
 * every remaining hole white so each cursor has a solid center. */
static void cursor_fill_solid(void)
{
    uint16_t outside[CURSOR_H];
    int changed;
    int x, y;

    for (y = 0; y < CURSOR_H; y++) {
        g_mask[y] |= g_arrow[y];
        outside[y] = 0;
    }

    for (x = 0; x < CURSOR_W; x++) {
        uint16_t bit = (uint16_t)(0x8000u >> x);
        if (!(g_mask[0] & bit))
            outside[0] |= bit;
        if (!(g_mask[CURSOR_H - 1] & bit))
            outside[CURSOR_H - 1] |= bit;
    }
    for (y = 0; y < CURSOR_H; y++) {
        if (!(g_mask[y] & 0x8000u))
            outside[y] |= 0x8000u;
        if (!(g_mask[y] & 1u))
            outside[y] |= 1u;
    }

    do {
        changed = 0;
        for (y = 0; y < CURSOR_H; y++) {
            for (x = 0; x < CURSOR_W; x++) {
                uint16_t bit = (uint16_t)(0x8000u >> x);
                if ((g_mask[y] & bit) || (outside[y] & bit))
                    continue;
                if ((x > 0 && (outside[y] & (uint16_t)(bit << 1))) ||
                    (x + 1 < CURSOR_W && (outside[y] & (uint16_t)(bit >> 1))) ||
                    (y > 0 && (outside[y - 1] & bit)) ||
                    (y + 1 < CURSOR_H && (outside[y + 1] & bit))) {
                    outside[y] |= bit;
                    changed = 1;
                }
            }
        }
    } while (changed);

    for (y = 0; y < CURSOR_H; y++)
        g_mask[y] |= (uint16_t)~outside[y];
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
        ink = g_rd; mask = g_rd_m; g_hotx = 8; g_hoty = 8;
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

void cursor_wm_default(int shape, int owned)
{
    if (shape < UI_CURSOR_ARROW || shape > UI_CURSOR_RESIZE_D)
        shape = UI_CURSOR_ARROW;
    g_wm_shape = shape;
    g_wm_owned = owned ? 1 : 0;
}

void cursor_move_delivered(void)
{
    /* The app is about to see this MOVE. Drop the previous override so a
     * leave falls back to the WM default unless the app sets a shape again. */
    if (!g_wm_owned)
        g_app_set = 0;
}

void cursor_commit(void)
{
    int shape;

    if (g_wm_owned)
        shape = g_wm_shape;
    else if (g_app_set)
        shape = g_app_shape;
    else
        shape = g_wm_shape;
    cursor_set_shape(shape);
}

int ui_set_cursor(int shape)
{
    if (shape < UI_CURSOR_ARROW || shape > UI_CURSOR_RESIZE_D)
        return -1;
    if (!g_wm_owned) {
        g_app_shape = shape;
        g_app_set = 1;
    }
    return 0;
}
