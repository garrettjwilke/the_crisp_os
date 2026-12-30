/* crisp-minesweeper — pure game logic (no OS dependencies) */
#include <string.h>
#include "game.h"

static unsigned long ms_rand(unsigned long *state)
{
    unsigned long x = *state;
    if (!x)
        x = 0x9E3779B9UL;
    x ^= (x << 13) & 0xFFFFFFFFUL;
    x ^= x >> 17;
    x ^= (x << 5) & 0xFFFFFFFFUL;
    *state = x;
    return x;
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

static void note_change(MsGame *g, int idx)
{
    if (g->changed_count < MS_MAX_CELLS)
        g->changed[g->changed_count++] = (unsigned short)idx;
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
    int allowed = 0;
    int i, k;

    /* Collect every cell outside the 3x3 around the first click. */
    for (i = 0; i < total; i++) {
        int x = i % g->w;
        int y = i / g->w;
        if (x >= safe_x - 1 && x <= safe_x + 1 &&
            y >= safe_y - 1 && y <= safe_y + 1)
            continue;
        g->stack[allowed++] = (unsigned short)i;
    }
    /* Partial Fisher-Yates shuffle for mine cells. */
    for (k = 0; k < g->mine_count && k < allowed; k++) {
        int r = k + (int)(ms_rand(&g->rng) % (unsigned long)(allowed - k));
        unsigned short tmp = g->stack[k];
        g->stack[k] = g->stack[r];
        g->stack[r] = tmp;
        g->mines[g->stack[k]] = 1;
    }
    ms_game_recount(g);
}

void ms_game_recount(MsGame *g)
{
    int total = g->w * g->h;
    int i;

    g->flag_count = 0;
    g->revealed_count = 0;
    for (i = 0; i < total; i++) {
        int x = i % g->w;
        int y = i / g->w;
        int dx, dy;
        int count = 0;
        if (g->flags[i])
            g->flag_count++;
        if (g->revealed[i])
            g->revealed_count++;
        if (g->mines[i]) {
            g->counts[i] = 0;
            continue;
        }
        for (dy = -1; dy <= 1; dy++) {
            for (dx = -1; dx <= 1; dx++) {
                int nx = x + dx;
                int ny = y + dy;
                if (!dx && !dy)
                    continue;
                if (in_bounds(g, nx, ny) && g->mines[ny * g->w + nx])
                    count++;
            }
        }
        g->counts[i] = (unsigned char)count;
    }
}

static void flood_reveal(MsGame *g, int sx, int sy)
{
    int top = 0;

    g->queued[sy * g->w + sx] = 1;
    g->stack[top++] = (unsigned short)(sy * g->w + sx);

    while (top > 0) {
        int idx = g->stack[--top];
        int x = idx % g->w;
        int y = idx / g->w;
        int dx, dy;

        if (g->revealed[idx] || g->flags[idx] || g->unsure[idx])
            continue;
        g->revealed[idx] = 1;
        g->revealed_count++;
        note_change(g, idx);
        if (g->mines[idx]) {
            g->status = MS_LOST;
            return;
        }
        if (g->counts[idx] != 0)
            continue;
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
                if (g->revealed[nidx] || g->flags[nidx] ||
                    g->unsure[nidx] || g->queued[nidx])
                    continue;
                g->queued[nidx] = 1;
                if (top < MS_MAX_CELLS)
                    g->stack[top++] = (unsigned short)nidx;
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
    note_change(g, idx);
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
