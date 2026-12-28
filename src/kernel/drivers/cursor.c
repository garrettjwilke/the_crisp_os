/*
 * the crisp kernel — VBL-synced 1-bit mouse cursor save/restore
 */
#include "gui.h"
#include "crisp.h"
#include "kstring.h"
#include "gen_cursors.h"

#define CURSOR_W 16
#define CURSOR_H 16
#define CURSOR_N UI_CURSOR_COUNT

static uint16_t g_arrow[CURSOR_H];
static uint16_t g_mask[CURSOR_H];
static int16_t  g_hotx = 1;
static int16_t  g_hoty = 1;
static int      g_shape = UI_CURSOR_ARROW;
static int      g_cached;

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
static int      g_busy_override;
static int      g_auto_busy_override;
static int      g_blank;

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

    if (g_blank)
        return;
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
    if (g_blank)
        return;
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

static uint16_t flip_bits16(uint16_t v)
{
    v = (uint16_t)(((v & 0x5555U) << 1) | ((v >> 1) & 0x5555U));
    v = (uint16_t)(((v & 0x3333U) << 2) | ((v >> 2) & 0x3333U));
    v = (uint16_t)(((v & 0x0F0FU) << 4) | ((v >> 4) & 0x0F0FU));
    return (uint16_t)((v << 8) | (v >> 8));
}

static void cursor_load_cache(int shape)
{
    int i;
    if (shape < 0 || shape >= CURSOR_N)
        shape = UI_CURSOR_ARROW;
    if (shape == UI_CURSOR_RESIZE_D2) {
        for (i = 0; i < CURSOR_H; i++) {
            g_arrow[i] = flip_bits16(g_png_cursors[UI_CURSOR_RESIZE_D].ink[i]);
            g_mask[i] = flip_bits16(g_png_cursors[UI_CURSOR_RESIZE_D].mask[i]);
        }
        g_hotx = (int16_t)(15 - g_png_cursors[UI_CURSOR_RESIZE_D].hotx);
        g_hoty = g_png_cursors[UI_CURSOR_RESIZE_D].hoty;
        g_shape = shape;
        return;
    }
    for (i = 0; i < CURSOR_H; i++) {
        g_arrow[i] = g_png_cursors[shape].ink[i];
        g_mask[i] = g_png_cursors[shape].mask[i];
    }
    g_hotx = g_png_cursors[shape].hotx;
    g_hoty = g_png_cursors[shape].hoty;
    g_shape = shape;
}

static void cursor_cache_all(void)
{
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
    g_busy_override = 0;
    g_auto_busy_override = 0;
    g_blank = 0;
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
    if (!g_want || g_lock || g_shown || g_blank) {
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
    if (g_want && !g_lock && !g_shown && !g_blank)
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

    if (!g_want || g_lock || g_shown || g_blank) {
        irq_restore(sr);
        return;
    }
    cursor_origin(&x, &y);
    save_under(x, y);
    blit_cursor(x, y);
    g_shown = 1;
    irq_restore(sr);
}

void cursor_set_blank(int on)
{
    uint16_t sr = irq_save();
    int want = on ? 1 : 0;
    if (g_blank == want) {
        irq_restore(sr);
        return;
    }
    g_blank = want;
    if (g_blank) {
        if (g_shown) {
            restore_under();
            g_shown = 0;
        }
    } else if (g_want && !g_lock && !g_shown) {
        int16_t x, y;
        cursor_origin(&x, &y);
        save_under(x, y);
        blit_cursor(x, y);
        g_shown = 1;
    }
    irq_restore(sr);
}

void cursor_vbl(void)
{
    uint16_t sr = irq_save();
    if (!g_want || g_lock || g_blank) {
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

int cursor_set_shape(int shape)
{
    uint16_t sr;

    if (shape < UI_CURSOR_ARROW || shape >= CURSOR_N)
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
    if (shape < UI_CURSOR_ARROW || shape >= CURSOR_N)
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

    if (g_busy_override || g_auto_busy_override)
        shape = UI_CURSOR_WAIT;
    else if (g_wm_owned)
        shape = g_wm_shape;
    else if (g_app_set)
        shape = g_app_shape;
    else
        shape = g_wm_shape;
    cursor_set_shape(shape);
}

void cursor_set_busy(int on)
{
    int val = on ? 1 : 0;
    if (g_busy_override == val)
        return;
    g_busy_override = val;
    if (val)
        cursor_set_shape(UI_CURSOR_WAIT);
    else
        cursor_commit();
}

void cursor_set_auto_busy(int on)
{
    int val = on ? 1 : 0;
    if (g_auto_busy_override == val)
        return;
    g_auto_busy_override = val;
    if (val)
        cursor_set_shape(UI_CURSOR_WAIT);
    else
        cursor_commit();
}

int ui_set_cursor(int shape)
{
    if (shape < UI_CURSOR_ARROW || shape >= CURSOR_N)
        return -1;
    if (!g_wm_owned) {
        g_app_shape = shape;
        g_app_set = 1;
    }
    return 0;
}
