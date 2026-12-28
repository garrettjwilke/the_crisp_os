/*
 * Sliding vertical bars. Frames scroll the previous image and fill the
 * new strip. The flash beat inverts the screen instead of repainting it.
 */
#include "crisp_saver.h"

static int bar_black(int x, int off, int bar, int inv)
{
    int rel = x + off;
    int phase;
    if (rel < 0)
        rel = 0;
    phase = (rel / bar) & 1;
    if (phase == 0)
        return !inv;
    return inv;
}

static void paint_full(crisp_saver_ctx_t *ctx, int off, int bar, int inv)
{
    int x;
    crisp_saver_fill(0, 0, ctx->w, ctx->h, inv);
    for (x = -off; x < ctx->w; x += bar * 2) {
        int x0 = x < 0 ? 0 : x;
        int x1 = x + bar;
        if (x1 > ctx->w)
            x1 = ctx->w;
        if (x1 > x0)
            crisp_saver_fill(x0, 0, x1 - x0, ctx->h, !inv);
    }
}

static void paint_gap(crisp_saver_ctx_t *ctx, int off, int bar, int inv, int speed)
{
    int x = ctx->w - speed;
    if (x < 0)
        x = 0;
    while (x < ctx->w) {
        int black = bar_black(x, off, bar, inv);
        int x1 = x + 1;
        while (x1 < ctx->w && bar_black(x1, off, bar, inv) == black)
            x1++;
        crisp_saver_fill(x, 0, x1 - x, ctx->h, black);
        x = x1;
    }
}

static int bars_step(crisp_saver_ctx_t *ctx)
{
    int n = ctx->param[0];
    int speed = ctx->param[1];
    int bar, period, off, inv;

    if (n < 2)
        n = 2;
    if (speed < 1)
        speed = 1;
    bar = ctx->w / n;
    if (bar < 4)
        bar = 4;
    period = bar * 2;
    off = ((int)ctx->frame * speed) % period;
    inv = ((int)ctx->frame / (20 - speed)) & 1;

    if (ctx->force || !ctx->priv[0] || speed >= ctx->w || speed >= period) {
        paint_full(ctx, off, bar, inv);
        ctx->priv[0] = 1;
        ctx->priv[1] = off;
        ctx->priv[2] = inv;
        return CRISP_SAVER_PAINT;
    }

    crisp_saver_scroll(ctx, -speed, 0);
    paint_gap(ctx, off, bar, ctx->priv[2], speed);
    ctx->priv[1] = off;
    if (inv != ctx->priv[2]) {
        ctx->priv[2] = inv;
        crisp_saver_invert(ctx);
    }
    return CRISP_SAVER_PAINT;
}

const crisp_saver_def_t crisp_saver_bars = {
    "bars",
    "Flashing Bars",
    2,
    {
        { "Bars", 16, 2, 40 },
        { "Speed", 4, 1, 10 }
    },
    bars_step
};
