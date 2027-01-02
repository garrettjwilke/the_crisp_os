/*
 * the crisp kernel — quiet boot loading screen
 *
 * Renders a classic Macintosh double-bordered loading card on a 50% gray
 * dithered backdrop using resident Mac ROM fonts and the desktop Mac icon,
 * advancing a smooth progress bar across kernel startup milestones.
 */
#include "crisp.h"
#include "gui.h"
#include "radius.h"
#include "kstring.h"
#include "gen_icons.h"

#define SPLASH_CARD_W   320
#define SPLASH_CARD_H   156
#define SPLASH_BAR_W    260
#define SPLASH_BAR_H     14

static bool g_splash_active;
static bool g_splash_dirty;
static int  g_splash_pct;

static void draw_centered_text(int cx, int y, int font_id, const char *text)
{
    gfx_text_req_t req;
    int w;

    if (!text || !text[0])
        return;
    kmemset(&req, 0, sizeof(req));
    req.font_id = (uint16_t)font_id;
    req.len = -1;
    req.style = GFX_TEXT_NORMAL;
    req.text = text;
    w = gfx_measure_text_ex(&req);
    req.x = (int16_t)(cx - w / 2);
    req.y = (int16_t)y;
    gfx_draw_text_ex(&req);
}

static void splash_geometry(const fb_info_t *fb,
                            int *bx, int *by,
                            int *bar_x, int *bar_y,
                            int *status_y)
{
    *bx = ((int)fb->width - SPLASH_CARD_W) / 2;
    *by = ((int)fb->height - SPLASH_CARD_H) / 2;
    *bar_x = *bx + (SPLASH_CARD_W - SPLASH_BAR_W) / 2;
    *bar_y = *by + 98;
    *status_y = *by + 122;
}

static void draw_card_frame(const fb_info_t *fb)
{
    int bx, by, bar_x, bar_y, status_y;
    int cx;
    char sub[64];

    splash_geometry(fb, &bx, &by, &bar_x, &bar_y, &status_y);
    cx = bx + SPLASH_CARD_W / 2;

    gfx_reset_clip();
    gfx_set_origin(0, 0);

    /* Classic Mac 50% gray backdrop + centered double-bordered white card */
    gfx_fill_rect(0, 0, fb->width, fb->height, GFX_PAT_GRAY);
    gfx_fill_rect(bx, by, SPLASH_CARD_W, SPLASH_CARD_H, GFX_PAT_WHITE);
    gfx_box(bx, by, SPLASH_CARD_W, SPLASH_CARD_H, GFX_BOX_DOUBLE, GFX_PAT_WHITE);

    /* Compact Mac icon */
    gfx_draw_icon_size(cx - 16, by + 16, &g_icon_desktop, 32);

    /* Title (Chicago 12) */
    draw_centered_text(cx, by + 56, UI_FONT_CHROME, "Welcome to the crisp OS");

    /* Subtitle: version + CPU (Geneva 9) */
    kstrcpy(sub, CRISP_VERSION);
    kstrcpy(sub + kstrlen(sub), arch_is_68020() ? "  -  MC68020" : "  -  MC68000");
    draw_centered_text(cx, by + 76, UI_FONT_BODY, sub);

    /* Progress bar outer frame */
    gfx_fill_rect(bar_x, bar_y, SPLASH_BAR_W, SPLASH_BAR_H, GFX_PAT_WHITE);
    gfx_frame_rect(bar_x, bar_y, SPLASH_BAR_W, SPLASH_BAR_H);

    g_splash_dirty = false;
}

static void draw_progress_and_status(const fb_info_t *fb, int percent, const char *status)
{
    int bx, by, bar_x, bar_y, status_y;
    int inner_x, inner_y, inner_w, inner_h, fill_w;
    int cx;

    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;
    if (percent < g_splash_pct && !g_splash_dirty)
        percent = g_splash_pct;
    g_splash_pct = percent;

    splash_geometry(fb, &bx, &by, &bar_x, &bar_y, &status_y);
    cx = bx + SPLASH_CARD_W / 2;

    gfx_reset_clip();
    gfx_set_origin(0, 0);

    /* Progress bar interior (1px frame + 1px white inset on all sides) */
    inner_x = bar_x + 2;
    inner_y = bar_y + 2;
    inner_w = SPLASH_BAR_W - 4;
    inner_h = SPLASH_BAR_H - 4;
    fill_w = (inner_w * percent) / 100;

    gfx_fill_rect(inner_x, inner_y, inner_w, inner_h, GFX_PAT_WHITE);
    if (fill_w > 0)
        gfx_fill_rect(inner_x, inner_y, fill_w, inner_h, GFX_PAT_BLACK);

    /* Status line (clear band inside card, then draw centered text) */
    gfx_fill_rect(bx + 12, status_y - 2, SPLASH_CARD_W - 24, 16, GFX_PAT_WHITE);
    if (status && status[0])
        draw_centered_text(cx, status_y, UI_FONT_BODY, status);
}

void boot_splash_begin(bool quiet)
{
    fb_info_t *fb;

    g_splash_active = false;
    g_splash_dirty = false;
    g_splash_pct = 0;

    if (!quiet)
        return;

    fb = gfx_fb();
    if (!fb || !fb->base || !fb->width || !fb->height)
        return;

    g_splash_active = true;
    draw_card_frame(fb);
    draw_progress_and_status(fb, 10, "Starting the crisp OS...");
    gfx_present_all();
}

void boot_splash_step(int percent, const char *status)
{
    fb_info_t *fb;

    if (!g_splash_active)
        return;

    fb = gfx_fb();
    if (!fb || !fb->base || !fb->width || !fb->height)
        return;

    if (g_splash_dirty)
        draw_card_frame(fb);
    draw_progress_and_status(fb, percent, status);
    gfx_present_all();
}

void boot_splash_mark_dirty(void)
{
    if (g_splash_active)
        g_splash_dirty = true;
}

void boot_splash_handoff(void)
{
    /* Leave fb_console suspended so crisp-desktop takes over with zero flash. */
    g_splash_active = false;
    g_splash_dirty = false;
}

void boot_splash_end(void)
{
    if (!g_splash_active)
        return;
    g_splash_active = false;
    g_splash_dirty = false;
    fb_console_resume();
    fb_console_clear();
}

bool boot_splash_active(void)
{
    return g_splash_active;
}
