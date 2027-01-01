/*
 * Shared 1-bit drawing helpers for screensaver modules.
 */
#include "crisp_saver.h"
#include <stdlib.h>
#include <string.h>

#define DISC_MAX_R 120
#define DISC_MAX_D (DISC_MAX_R * 2 + 1)
#define DISC_STRIDE ((DISC_MAX_D + 7) / 8)

static uint8_t *g_disc_bits;
static int g_disc_r = -1;
static int g_disc_black = -1;

static int isqrt_u(int n)
{
    int x, y;
    if (n <= 0)
        return 0;
    x = n;
    y = (x + 1) >> 1;
    while (y < x) {
        x = y;
        y = (x + n / x) >> 1;
    }
    return x;
}

void crisp_saver_fill(int x, int y, int w, int h, int black)
{
    gfx_rect_t r;
    if (w <= 0 || h <= 0)
        return;
    r.x = (int16_t)x;
    r.y = (int16_t)y;
    r.w = (int16_t)w;
    r.h = (int16_t)h;
    gfx_fill_rect(&r, black ? GFX_PAT_BLACK : GFX_PAT_WHITE);
}

void crisp_saver_fill_pat(int x, int y, int w, int h, const gfx_pattern_t *pat)
{
    gfx_rect_t r;
    if (!pat || w <= 0 || h <= 0)
        return;
    r.x = (int16_t)x;
    r.y = (int16_t)y;
    r.w = (int16_t)w;
    r.h = (int16_t)h;
    gfx_fill_pattern(&r, pat);
}

void crisp_saver_invert(const crisp_saver_ctx_t *ctx)
{
    gfx_rect_t r;
    if (!ctx || ctx->w <= 0 || ctx->h <= 0)
        return;
    r.x = 0;
    r.y = 0;
    r.w = (int16_t)ctx->w;
    r.h = (int16_t)ctx->h;
    gfx_invert_rect(&r);
}

void crisp_saver_scroll(const crisp_saver_ctx_t *ctx, int dx, int dy)
{
    gfx_rect_t r;
    if (!ctx || ctx->w <= 0 || ctx->h <= 0)
        return;
    r.x = 0;
    r.y = 0;
    r.w = (int16_t)ctx->w;
    r.h = (int16_t)ctx->h;
    gfx_scroll_rect(&r, dx, dy);
}

void crisp_saver_xor_segs(const gfx_seg_t *segs, int n)
{
    if (!segs || n <= 0)
        return;
    gfx_xor_segs(segs, n);
}

static void disc_rebuild(int r, int black)
{
    int d = r * 2 + 1;
    int y;
    uint8_t bg = black ? 0 : 0xff;
    memset(g_disc_bits, bg, (size_t)DISC_STRIDE * (size_t)d);
    for (y = -r; y <= r; y++) {
        int dx = isqrt_u(r * r - y * y);
        int x;
        uint8_t *row = g_disc_bits + (size_t)(y + r) * DISC_STRIDE;
        for (x = -dx; x <= dx; x++) {
            int px = x + r;
            uint8_t bit = (uint8_t)(0x80u >> (px & 7));
            if (black)
                row[px >> 3] = (uint8_t)(row[px >> 3] | bit);
            else
                row[px >> 3] = (uint8_t)(row[px >> 3] & (uint8_t)~bit);
        }
    }
    g_disc_r = r;
    g_disc_black = black;
}

void crisp_saver_disc(int cx, int cy, int r, int black)
{
    gfx_bitblt_req_t req;
    if (!g_disc_bits) {
        g_disc_bits = (uint8_t *)malloc(DISC_STRIDE * DISC_MAX_D);
        if (!g_disc_bits)
            return;
        g_disc_r = -1;
        g_disc_black = -1;
    }
    if (r < 1)
        r = 1;
    if (r > DISC_MAX_R)
        r = DISC_MAX_R;
    if (r != g_disc_r || black != g_disc_black)
        disc_rebuild(r, black);
    memset(&req, 0, sizeof(req));
    req.src = g_disc_bits;
    req.src_stride = DISC_STRIDE;
    req.sx = 0;
    req.sy = 0;
    req.dx = (int16_t)(cx - r);
    req.dy = (int16_t)(cy - r);
    req.w = (int16_t)(r * 2 + 1);
    req.h = req.w;
    req.mode = GFX_BLIT_COPY;
    gfx_bitblt(&req);
}
