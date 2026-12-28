/*
 * Lightspeed streaks. Previous streaks are XORed off and the new ones
 * XORed on, so a frame is two line batches instead of a screen clear.
 */
#include "crisp_saver.h"

#define STAR_MAX 160

static gfx_seg_t g_old[STAR_MAX];
static int g_old_n;
static int g_flash = -1;

static void warp(int cx, int cy, int bx, int by, int t, int *x, int *y)
{
    *x = cx + (((bx - cx) * t) >> 9);
    *y = cy + (((by - cy) * t) >> 9);
}

static void build(crisp_saver_ctx_t *ctx, int n, int speed, gfx_seg_t *out)
{
    int cx = ctx->w / 2;
    int cy = ctx->h / 2;
    int f = (int)ctx->frame;
    int i;

    for (i = 0; i < n; i++) {
        int prog = f * speed * 4 + i * 97;
        int cyc = prog >> 9;
        int t1 = prog & 511;
        int seed = i * 73 + cyc * 101;
        int edge = seed & 3;
        int along = (seed * 29 + i * 17) & 511;
        int bx, by, t2, x1, y1, x2, y2;

        if (edge < 2) {
            bx = (along * ctx->w) >> 9;
            by = edge ? ctx->h - 1 : 0;
        } else {
            by = (along * ctx->h) >> 9;
            bx = edge == 2 ? 0 : ctx->w - 1;
        }
        t2 = t1 + 24 + (t1 >> 3);
        if (t2 > 511)
            t2 = 511;
        warp(cx, cy, bx, by, t1, &x1, &y1);
        warp(cx, cy, bx, by, t2, &x2, &y2);
        out[i].x0 = (int16_t)x1;
        out[i].y0 = (int16_t)y1;
        out[i].x1 = (int16_t)x2;
        out[i].y1 = (int16_t)y2;
    }
}

static int stars_step(crisp_saver_ctx_t *ctx)
{
    gfx_seg_t cur[STAR_MAX];
    int n = ctx->param[0];
    int speed = ctx->param[1];
    int flash = ((int)ctx->frame / 16) & 1;

    if (n < 1)
        n = 1;
    if (n > STAR_MAX)
        n = STAR_MAX;
    if (speed < 1)
        speed = 1;
    build(ctx, n, speed, cur);

    if (ctx->force || g_flash < 0) {
        crisp_saver_fill(0, 0, ctx->w, ctx->h, !flash);
        crisp_saver_xor_segs(cur, n);
    } else {
        if (flash != g_flash)
            crisp_saver_invert(ctx);
        if (g_old_n > 0)
            crisp_saver_xor_segs(g_old, g_old_n);
        crisp_saver_xor_segs(cur, n);
    }
    {
        int i;
        for (i = 0; i < n; i++)
            g_old[i] = cur[i];
    }
    g_old_n = n;
    g_flash = flash;
    return CRISP_SAVER_PAINT;
}

const crisp_saver_def_t crisp_saver_stars = {
    "stars",
    "Lightspeed",
    2,
    {
        { "Stars", 64, 8, 160 },
        { "Speed", 5, 1, 10 }
    },
    stars_step
};
