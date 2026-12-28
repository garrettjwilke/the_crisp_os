/*
 * A solid disc bouncing inside the screen. The flash beat inverts the
 * whole frame; movement only repaints the old and new bounding boxes.
 */
#include "crisp_saver.h"

static int wave(int t, int span)
{
    int p;
    if (span <= 0)
        return 0;
    p = t % (span * 2);
    if (p < 0)
        p += span * 2;
    return p <= span ? p : span * 2 - p;
}

static int ball_step(crisp_saver_ctx_t *ctx)
{
    int speed = ctx->param[0];
    int r = ctx->param[1];
    int sx, sy, span_x, span_y, cx, cy, flash;
    int f = (int)ctx->frame;

    if (speed < 1)
        speed = 1;
    if (r < 1)
        r = 1;
    if (r * 2 >= ctx->h)
        r = ctx->h / 2 - 1;
    if (r * 2 >= ctx->w)
        r = ctx->w / 2 - 1;
    if (r < 1)
        r = 1;
    if (r > 120)
        r = 120;
    sx = speed;
    sy = speed * 3 / 4;
    if (sy < 1)
        sy = 1;
    span_x = ctx->w - 2 * r;
    span_y = ctx->h - 2 * r;
    cx = r + wave(f * sx, span_x);
    cy = r + wave(f * sy, span_y);
    flash = (f / 16) & 1;

    if (ctx->force || !ctx->priv[0]) {
        crisp_saver_fill(0, 0, ctx->w, ctx->h, flash);
        crisp_saver_disc(cx, cy, r, !flash);
    } else {
        if (flash != ctx->priv[4])
            crisp_saver_invert(ctx);
        if (cx != ctx->priv[1] || cy != ctx->priv[2] || r != ctx->priv[3]) {
            int or = ctx->priv[3];
            crisp_saver_fill(ctx->priv[1] - or, ctx->priv[2] - or,
                             or * 2 + 1, or * 2 + 1, flash);
            crisp_saver_disc(cx, cy, r, !flash);
        }
    }
    ctx->priv[0] = 1;
    ctx->priv[1] = cx;
    ctx->priv[2] = cy;
    ctx->priv[3] = r;
    ctx->priv[4] = flash;
    return CRISP_SAVER_PAINT;
}

const crisp_saver_def_t crisp_saver_ball = {
    "ball",
    "Bouncing Ball",
    2,
    {
        { "Speed", 4, 1, 10 },
        { "Ball size", 42, 8, 120 }
    },
    ball_step
};
