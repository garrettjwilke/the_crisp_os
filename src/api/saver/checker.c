/*
 * Dither checkerboard. Cell size walks 1, 2, 4, 8, 16, 32 and back.
 * Polarity changes are a full-screen invert; a new cell size repaints.
 */
#include "crisp_saver.h"

static void paint_small(int bs, int flip, int w, int h)
{
    uint32_t rows[8];
    gfx_pattern_t pat;
    int py;

    for (py = 0; py < 8; py++) {
        uint8_t rowb = 0;
        int px;
        for (px = 0; px < 8; px++) {
            if (((px / bs) + (py / bs)) & 1)
                rowb = (uint8_t)(rowb | (uint8_t)(0x80u >> px));
        }
        if (flip)
            rowb = (uint8_t)~rowb;
        rows[py] = ((uint32_t)rowb << 24) | ((uint32_t)rowb << 16) |
                   ((uint32_t)rowb << 8) | (uint32_t)rowb;
    }
    pat.w = 8;
    pat.h = 8;
    pat.reserved = 0;
    pat.rows = rows;
    crisp_saver_fill_pat(0, 0, w, h, &pat);
}

static void paint_tile(int bs, int flip, int w, int h)
{
    uint32_t rows[32];
    gfx_pattern_t pat;
    int band = bs;
    int pairs = 32 / bs;
    int i;

    if (bs == 32) {
        int y, row;
        for (y = 0, row = 0; y < h; y += bs, row++) {
            int black = ((row + flip) & 1) ? 0 : 1;
            int x, col;
            int y1 = y + bs;
            if (y1 > h)
                y1 = h;
            for (x = 0, col = 0; x < w; x += bs, col++) {
                int x1 = x + bs;
                int cell = black ^ (col & 1);
                if (x1 > w)
                    x1 = w;
                crisp_saver_fill(x, y, x1 - x, y1 - y, cell);
            }
        }
        return;
    }

    for (i = 0; i < 32; i++) {
        int vband = (i / band) & 1;
        uint32_t row;
        if (bs == 8)
            row = vband ? 0x00FF00FFu : 0xFF00FF00u;
        else
            row = vband ? 0x0000FFFFu : 0xFFFF0000u;
        if (flip)
            row = ~row;
        rows[i] = row;
    }
    pat.w = (uint8_t)bs;
    pat.h = (uint8_t)(pairs * bs);
    pat.reserved = 0;
    pat.rows = rows;
    crisp_saver_fill_pat(0, 0, w, h, &pat);
    (void)pairs;
}

static int checker_step(crisp_saver_ctx_t *ctx)
{
    int speed = ctx->param[0];
    int nflip = ctx->param[1];
    int flip_n, idx, flip, ex, bs;

    if (speed < 1)
        speed = 1;
    if (speed > 19)
        speed = 19;
    if (nflip < 1)
        nflip = 1;
    flip_n = (int)ctx->frame / (20 - speed);
    idx = (flip_n / nflip) % 10;
    flip = (flip_n % nflip) & 1;
    ex = idx <= 5 ? idx : 10 - idx;
    bs = 1 << ex;

    if (!ctx->force && ctx->priv[0] && ctx->priv[1] == bs) {
        if (ctx->priv[2] != flip) {
            ctx->priv[2] = flip;
            return CRISP_SAVER_INVERT;
        }
        return CRISP_SAVER_PAINT;
    }

    if (bs <= 4)
        paint_small(bs, flip, ctx->w, ctx->h);
    else
        paint_tile(bs, flip, ctx->w, ctx->h);
    ctx->priv[0] = 1;
    ctx->priv[1] = bs;
    ctx->priv[2] = flip;
    return CRISP_SAVER_PAINT;
}

const crisp_saver_def_t crisp_saver_checker = {
    "checker",
    "Checkerboard",
    2,
    {
        { "Flip speed", 5, 1, 10 },
        { "Amount of flips", 4, 1, 16 }
    },
    checker_step
};
