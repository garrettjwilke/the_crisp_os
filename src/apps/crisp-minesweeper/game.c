/* crisp-minesweeper — pure game logic (no OS dependencies) */
#include <string.h>
#include "game.h"

static unsigned int ms_rand_below(MsGame *g, unsigned int n)
{
    unsigned long x = g->rng ? g->rng : 0x9E3779B9UL;
    unsigned int mask;

    if (n <= 1)
        return 0;
    if (n <= 4) mask = 3;
    else if (n <= 8) mask = 7;
    else if (n <= 16) mask = 15;
    else if (n <= 32) mask = 31;
    else if (n <= 64) mask = 63;
    else if (n <= 128) mask = 127;
    else if (n <= 256) mask = 255;
    else mask = 511;
    for (;;) {
        unsigned int r;
        x ^= (x << 13) & 0xFFFFFFFFUL;
        x ^= x >> 17;
        x ^= (x << 5) & 0xFFFFFFFFUL;
        r = (unsigned int)(x >> 16) & mask;
        if (r < n) {
            g->rng = x;
            return r;
        }
    }
}

void ms_difficulty_info(MsDifficulty d, int *w, int *h, int *mines)
{
    switch (d) {
    case MS_INTERMEDIATE:
        *w = 16; *h = 16; *mines = 40;
        break;
    case MS_EXPERT:
        *w = 30; *h = 16; *mines = 99;
        break;
    case MS_BEGINNER:
    default:
        *w = 9; *h = 9; *mines = 10;
        break;
    }
}

static int in_bounds(const MsGame *g, int x, int y)
{
    return x >= 0 && y >= 0 && x < g->w && y < g->h;
}

static void note_change(MsGame *g, int x, int y)
{
    if (g->changed_count < MS_MAX_CELLS)
        g->changed[g->changed_count++] = (unsigned short)((y << 5) | x);
}

void ms_game_new(MsGame *g, MsDifficulty d, unsigned long seed)
{
    int w, h, mines;

    ms_difficulty_info(d, &w, &h, &mines);
    memset(g, 0, sizeof(*g));
    g->w = w;
    g->h = h;
    g->mine_count = mines;
    g->difficulty = d;
    g->status = MS_PLAYING;
    g->rng = seed ? seed : 0x1234567UL;
}

static void place_mines(MsGame *g, int safe_x, int safe_y)
{
    int total = g->w * g->h;
    int placed = 0;
    int sx0 = safe_x - 1, sx1 = safe_x + 1;
    int sy0 = safe_y - 1, sy1 = safe_y + 1;

    memset(g->mines, 0, (size_t)total);
    /* Random cell rejection: no division/modulo (expensive on 68000),
     * no allowed-cell array, and the 3x3 around the first click stays safe. */
    while (placed < g->mine_count) {
        int x = (int)ms_rand_below(g, (unsigned int)g->w);
        int y = (int)ms_rand_below(g, (unsigned int)g->h);
        int idx;
        if (x >= sx0 && x <= sx1 && y >= sy0 && y <= sy1)
            continue;
        idx = y * g->w + x;
        if (g->mines[idx])
            continue;
        g->mines[idx] = 1;
        placed++;
    }
    ms_game_recount(g);
}

void ms_game_recount(MsGame *g)
{
    int w = g->w;
    int h = g->h;
    int total = w * h;
    int i, x, y;

    memset(g->counts, 0, (size_t)total);
    g->flag_count = 0;
    g->revealed_count = 0;
    for (i = 0; i < total; i++) {
        if (g->flags[i])
            g->flag_count++;
        if (g->revealed[i])
            g->revealed_count++;
    }
    /* Increment counts only around actual mines (<=99) instead of scanning
     * eight neighbors for all 480 cells. Nested loops avoid % and / by w. */
    for (y = 0; y < h; y++) {
        int row = y * w;
        for (x = 0; x < w; x++) {
            int dx, dy;
            if (!g->mines[row + x])
                continue;
            for (dy = -1; dy <= 1; dy++) {
                int ny = y + dy;
                int nrow;
                if (ny < 0 || ny >= h)
                    continue;
                nrow = ny * w;
                for (dx = -1; dx <= 1; dx++) {
                    int nx = x + dx;
                    if ((!dx && !dy) || nx < 0 || nx >= w)
                        continue;
                    g->counts[nrow + nx]++;
                }
            }
        }
    }
    for (i = 0; i < total; i++) {
        if (g->mines[i])
            g->counts[i] = 0;
    }
}

static void flood_reveal(MsGame *g, int sx, int sy)
{
    int top = 0;
    int w = g->w;

    g->queued[sy * w + sx] = 1;
    g->stack[top++] = (unsigned short)((sy << 5) | sx);

    while (top > 0) {
        unsigned short cell = g->stack[--top];
        int x = cell & 31;
        int y = cell >> 5;
        int idx = y * w + x;
        int dx, dy;

        if (g->revealed[idx] || g->flags[idx] || g->unsure[idx])
            continue;
        g->revealed[idx] = 1;
        g->revealed_count++;
        note_change(g, x, y);
        if (g->mines[idx]) {
            g->status = MS_LOST;
            return;
        }
        if (g->counts[idx] != 0)
            continue;
        for (dy = -1; dy <= 1; dy++) {
            int ny = y + dy;
            if (ny < 0 || ny >= g->h)
                continue;
            for (dx = -1; dx <= 1; dx++) {
                int nx = x + dx;
                int nidx;
                if ((!dx && !dy) || nx < 0 || nx >= w)
                    continue;
                nidx = ny * w + nx;
                if (g->revealed[nidx] || g->flags[nidx] ||
                    g->unsure[nidx] || g->queued[nidx])
                    continue;
                g->queued[nidx] = 1;
                if (top < MS_MAX_CELLS)
                    g->stack[top++] = (unsigned short)((ny << 5) | nx);
            }
        }
    }
}

static void check_win(MsGame *g)
{
    if (g->status == MS_PLAYING &&
        g->revealed_count >= g->w * g->h - g->mine_count)
        g->status = MS_WON;
}

int ms_game_mark(MsGame *g, int x, int y)
{
    int idx;

    if (!g || g->status != MS_PLAYING || !in_bounds(g, x, y))
        return 0;
    idx = y * g->w + x;
    if (g->revealed[idx])
        return 0;
    g->changed_count = 0;
    if (g->flags[idx]) {
        g->flags[idx] = 0;
        g->unsure[idx] = 1;
        g->flag_count--;
    } else if (g->unsure[idx]) {
        g->unsure[idx] = 0;
    } else {
        g->flags[idx] = 1;
        g->unsure[idx] = 0;
        g->flag_count++;
    }
    note_change(g, x, y);
    return 1;
}

static int chord_reveal(MsGame *g, int x, int y)
{
    int idx = y * g->w + x;
    int need = g->counts[idx];
    int dx, dy;
    int flagged = 0;

    if (need <= 0)
        return 0;
    for (dy = -1; dy <= 1; dy++) {
        for (dx = -1; dx <= 1; dx++) {
            int nx = x + dx;
            int ny = y + dy;
            if (!dx && !dy)
                continue;
            if (in_bounds(g, nx, ny) && g->flags[ny * g->w + nx])
                flagged++;
        }
    }
    if (flagged != need)
        return 0;

    memset(g->queued, 0, (size_t)(g->w * g->h));
    g->changed_count = 0;
    for (dy = -1; dy <= 1; dy++) {
        for (dx = -1; dx <= 1; dx++) {
            int nx = x + dx;
            int ny = y + dy;
            int nidx;
            if (!dx && !dy)
                continue;
            if (!in_bounds(g, nx, ny))
                continue;
            nidx = ny * g->w + nx;
            if (g->revealed[nidx] || g->flags[nidx] || g->unsure[nidx])
                continue;
            flood_reveal(g, nx, ny);
            if (g->status == MS_LOST)
                return g->changed_count > 0;
        }
    }
    check_win(g);
    return g->changed_count > 0;
}

int ms_game_reveal(MsGame *g, int x, int y)
{
    int idx;

    if (!g || g->status != MS_PLAYING || !in_bounds(g, x, y))
        return 0;
    idx = y * g->w + x;
    if (g->revealed[idx])
        return chord_reveal(g, x, y);
    if (g->flags[idx] || g->unsure[idx])
        return 0;

    if (!g->started) {
        place_mines(g, x, y);
        g->started = 1;
    }
    memset(g->queued, 0, (size_t)(g->w * g->h));
    g->changed_count = 0;
    flood_reveal(g, x, y);
    check_win(g);
    return g->changed_count > 0;
}

int ms_remaining_mines(const MsGame *g)
{
    int r = g->mine_count - g->flag_count;
    return r < 0 ? 0 : r;
}
