/*
 * crisp-wordle — a slim, fast 1-bit Wordle for the crisp OS
 *
 * Speed-first rewrite:
 *  - Instant feedback: no flip/shake/bounce animations, no timers, no disk
 *    writes while typing. State/stats save once on close (and on New Game).
 *  - Every tile/key background is a pre-baked 1-bit sprite blitted with
 *    gfx_blit_many() (68k ASM BitBlt), letters/labels via batched text_ex.
 *  - Only the tiles/keys/message that actually changed are repainted.
 *  - Fixed slim portrait layout; uniform square on-screen keys.
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <crisp_help.h>
#include <crisp_xdg.h>
#include <crisp_config.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/time.h>
#include <sys/stat.h>

#include "game.h"
#include "words.h"
#include "sprites.h"
#include "crisp_ui_icons.h"

#define APP_NAME "crisp-wordle"

#define KEY_DEL 8
#define KEY_ENTER 13

/* Slim fixed layout metrics */
#define GRID_W (WORD_LEN * SPRITE_TILE_W + (WORD_LEN - 1) * TILE_GAP)
#define GRID_H (MAX_GUESSES * SPRITE_TILE_H + (MAX_GUESSES - 1) * TILE_GAP)
#define TILE_GAP 3
#define KEY_GAP 2
#define KB_H (3 * SPRITE_KEY_H + 2 * KEY_GAP)
#define MSG_H 13
#define PAD 4
#define TOP_PAD 2
#define GRID_TOP_GAP 2
#define KB_TOP_GAP 4
#define BLOCK_H (MSG_H + GRID_TOP_GAP + GRID_H + KB_TOP_GAP + KB_H)
#define DOCK_RESERVE 32

typedef struct {
    int played;
    int won;
    int streak;
    int max_streak;
    int started;
    int dist[MAX_GUESSES];
} Stats;

typedef struct {
    int id;
    int h;
} FontRef;

typedef struct {
    unsigned char code;
    gfx_rect_t r;
} KeyRect;

typedef struct {
    gfx_rect_t msg;
    gfx_rect_t stats_btn;
    gfx_rect_t new_btn;
    gfx_rect_t grid;
    int kb_y;
    int key_count[3];
    KeyRect keys[3][10];
} Layout;

static const char *const g_kb_rows[3] = {
    "QWERTYUIOP",
    "ASDFGHJKL",
    "ZXCVBNM"
};

static int g_win = -1;
static Game g_game;
static Stats g_stats;
static unsigned long g_rng;
static char g_msg[80];
static int g_need_draw;
static int g_quit;

static unsigned char g_pressed_code;
static int g_new_pressed;
static int g_stats_pressed;

/* Dirty-rect tracking: the WM clears the whole dirty bbox with the window
 * background before calling us, so every item intersecting our union bbox
 * must be repainted (not just the item that was invalidated). */
static gfx_rect_t g_dirty_bbox;
static int        g_dirty_any;
static int        g_dirty_all;

static FontRef g_f_tile, g_f_key, g_f_small, g_f_msg, g_f_num;
static unsigned char g_tile_w[26];
static unsigned char g_key_w[26];
static unsigned char g_del_w, g_ent_w;
static int g_state_dirty;
static int g_stats_dirty;

/* ---- Fonts ---- */

static int find_font(const char *name, int fallback)
{
    int id = gfx_font_find(name);
    return id >= 0 ? id : fallback;
}

static void font_ref_init(FontRef *f, int id)
{
    gfx_font_info_t fi;
    f->id = id;
    f->h = 12;
    if (gfx_font_info(id, &fi) == 0 && fi.height > 0)
        f->h = fi.height;
}

static void fonts_init(void)
{
    char s[2];
    int i;

    font_ref_init(&g_f_tile,  find_font("Helvetica 18", UI_FONT_HEADER));
    font_ref_init(&g_f_key,   find_font("Helvetica 12", UI_FONT_HEADER));
    font_ref_init(&g_f_small, UI_FONT_BODY);
    font_ref_init(&g_f_msg,   find_font("Helvetica 10", UI_FONT_BODY));
    font_ref_init(&g_f_num,   find_font("Helvetica 18", UI_FONT_HEADER));

    /* Cache single-glyph widths so drawing never calls measure per tile/key. */
    s[1] = '\0';
    for (i = 0; i < 26; i++) {
        s[0] = (char)('A' + i);
        g_tile_w[i] = (unsigned char)gfx_measure_text_ex(s, 1, g_f_tile.id, GFX_TEXT_BOLD);
        g_key_w[i] = (unsigned char)gfx_measure_text_ex(s, 1, g_f_key.id, GFX_TEXT_BOLD);
    }
    g_del_w = (unsigned char)gfx_measure_text_ex("DEL", -1, g_f_small.id, GFX_TEXT_BOLD);
    g_ent_w = (unsigned char)gfx_measure_text_ex("ENTER", -1, g_f_small.id, GFX_TEXT_BOLD);
}

/* ---- Persistence ---- */

static void cfg_dir(char *out, size_t cap)
{
    crisp_xdg_config(out, cap);
    if (strlen(out) + 16 < cap)
        strcat(out, "/" APP_NAME);
}

static void cfg_file(char *out, size_t cap, const char *name)
{
    cfg_dir(out, cap);
    if (strlen(out) + 1 + strlen(name) < cap) {
        strcat(out, "/");
        strcat(out, name);
    }
}

static void ensure_cfg(void)
{
    char dir[512];
    cfg_dir(dir, sizeof(dir));
    crisp_config_mkdirs(dir);
    mkdir(dir, 0755);
}

static int parse_int_range(const char *val, int lo, int hi, int dflt)
{
    int v;
    if (!val || !val[0])
        return dflt;
    v = atoi(val);
    if (v < lo || v > hi)
        return dflt;
    return v;
}

static void load_stats(void)
{
    char path[512];
    char val[64];
    int i;

    memset(&g_stats, 0, sizeof(g_stats));
    cfg_file(path, sizeof(path), "stats");
    if (crisp_config_get(path, "played", val, sizeof(val)) == 0)
        g_stats.played = parse_int_range(val, 0, 1000000, 0);
    if (crisp_config_get(path, "won", val, sizeof(val)) == 0)
        g_stats.won = parse_int_range(val, 0, 1000000, 0);
    if (crisp_config_get(path, "streak", val, sizeof(val)) == 0)
        g_stats.streak = parse_int_range(val, 0, 1000000, 0);
    if (crisp_config_get(path, "max_streak", val, sizeof(val)) == 0)
        g_stats.max_streak = parse_int_range(val, 0, 1000000, 0);
    if (crisp_config_get(path, "started", val, sizeof(val)) == 0)
        g_stats.started = parse_int_range(val, 0, 1000000000, 0);
    for (i = 0; i < MAX_GUESSES; i++) {
        char key[16];
        snprintf(key, sizeof(key), "dist%d", i + 1);
        if (crisp_config_get(path, key, val, sizeof(val)) == 0)
            g_stats.dist[i] = parse_int_range(val, 0, 1000000, 0);
    }
    if (g_stats.won > g_stats.played)
        g_stats.won = g_stats.played;
}

static void save_stats(void)
{
    char path[512];
    char body[384];
    int n, i;

    ensure_cfg();
    cfg_file(path, sizeof(path), "stats");
    n = snprintf(body, sizeof(body),
                 "played=%d\nwon=%d\nstreak=%d\nmax_streak=%d\nstarted=%d\n",
                 g_stats.played, g_stats.won, g_stats.streak,
                 g_stats.max_streak, g_stats.started);
    for (i = 0; i < MAX_GUESSES && n > 0 && n < (int)sizeof(body); i++)
        n += snprintf(body + n, sizeof(body) - (size_t)n, "dist%d=%d\n",
                      i + 1, g_stats.dist[i]);
    crisp_config_write(path, body);
}

static void save_game(void)
{
    char path[512];
    char body[512];
    char keys[27];
    char rows[MAX_GUESSES][17];
    int i, j, n, k;

    ensure_cfg();
    cfg_file(path, sizeof(path), "state");
    for (i = 0; i < 26; i++)
        keys[i] = (char)('0' + g_game.keys[i]);
    keys[26] = '\0';
    for (i = 0; i < MAX_GUESSES; i++) {
        k = 0;
        for (j = 0; j < WORD_LEN; j++) {
            char c = g_game.letters[i][j];
            rows[i][k++] = (c >= 'A' && c <= 'Z') ? c : '-';
        }
        rows[i][k++] = ':';
        for (j = 0; j < WORD_LEN; j++)
            rows[i][k++] = (char)('0' + g_game.states[i][j]);
        rows[i][k] = '\0';
    }
    n = snprintf(body, sizeof(body),
                 "version=1\nanswer=%.5s\nrow=%d\ncol=%d\nstatus=%d\nkeys=%s\n",
                 g_game.answer, g_game.row, g_game.col, g_game.status, keys);
    for (i = 0; i < MAX_GUESSES && n > 0 && n < (int)sizeof(body); i++)
        n += snprintf(body + n, sizeof(body) - (size_t)n, "r%d=%s\n", i, rows[i]);
    crisp_config_write(path, body);
}

static int load_game(void)
{
    char path[512];
    char val[80];
    char answer[8];
    char keys[40];
    int row, col, status, i, j;

    cfg_file(path, sizeof(path), "state");
    if (crisp_config_get(path, "version", val, sizeof(val)) != 0 || atoi(val) != 1)
        return 0;
    if (crisp_config_get(path, "answer", answer, sizeof(answer)) != 0 ||
        strlen(answer) != WORD_LEN)
        return 0;
    for (i = 0; i < WORD_LEN; i++) {
        if (answer[i] < 'A' || answer[i] > 'Z')
            return 0;
    }
    if (crisp_config_get(path, "row", val, sizeof(val)) != 0)
        return 0;
    row = parse_int_range(val, 0, MAX_GUESSES - 1, -1);
    if (row < 0)
        return 0;
    if (crisp_config_get(path, "col", val, sizeof(val)) != 0)
        return 0;
    col = parse_int_range(val, 0, WORD_LEN, -1);
    if (col < 0)
        return 0;
    if (crisp_config_get(path, "status", val, sizeof(val)) != 0)
        return 0;
    status = parse_int_range(val, GAME_PLAYING, GAME_LOST, -1);
    if (status < 0)
        return 0;
    if (crisp_config_get(path, "keys", keys, sizeof(keys)) != 0 ||
        strlen(keys) != 26)
        return 0;

    game_set_answer(&g_game, answer);
    g_game.row = row;
    g_game.col = col;
    g_game.status = status;
    for (i = 0; i < 26; i++) {
        if (keys[i] < '0' || keys[i] > '3')
            return 0;
        g_game.keys[i] = (unsigned char)(keys[i] - '0');
    }
    for (i = 0; i < MAX_GUESSES; i++) {
        char key[8];
        char rowbuf[32];
        snprintf(key, sizeof(key), "r%d", i);
        if (crisp_config_get(path, key, rowbuf, sizeof(rowbuf)) != 0)
            continue;
        if (strlen(rowbuf) != WORD_LEN * 2 + 1 || rowbuf[WORD_LEN] != ':')
            return 0;
        for (j = 0; j < WORD_LEN; j++) {
            char c = rowbuf[j];
            char s = rowbuf[WORD_LEN + 1 + j];
            if (c >= 'A' && c <= 'Z')
                g_game.letters[i][j] = c;
            else if (c == '-')
                g_game.letters[i][j] = 0;
            else
                return 0;
            if (s < '0' || s > '4')
                return 0;
            g_game.states[i][j] = (unsigned char)(s - '0');
        }
    }
    for (i = 0; i < MAX_GUESSES; i++) {
        for (j = 0; j < WORD_LEN; j++) {
            unsigned char st = g_game.states[i][j];
            char c = g_game.letters[i][j];
            if (st == CELL_FILLED && !c)
                return 0;
            if ((st == CELL_CORRECT || st == CELL_PRESENT || st == CELL_ABSENT) && !c)
                return 0;
        }
    }
    return 1;
}

static void seed_rng(void)
{
    struct timeval tv;
    mouse_state_t m;
    unsigned long s;
    int i;

    memset(&m, 0, sizeof(m));
    mouse_get(&m);
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    gettimeofday(&tv, 0);
    s = (unsigned long)(uint32_t)time(0)
      ^ ((unsigned long)(uint32_t)tv.tv_usec << 9)
      ^ ((unsigned long)(uint16_t)m.x << 17)
      ^ ((unsigned long)(uint16_t)m.y << 3)
      ^ ((unsigned long)(uint32_t)g_stats.started * 2654435761UL);
    if (!s)
        s = 0x5EED1234UL;
    g_rng = s;
    for (i = 0; i < 4; i++)
        words_next_rng(&g_rng);
}

/* ---- Layout ---- */

static void layout_compute(const gfx_rect_t *c, Layout *L)
{
    int top;
    int r, i;

    top = c->y + TOP_PAD;
    (void)BLOCK_H;

    L->stats_btn.x = (int16_t)(c->x + PAD);
    L->stats_btn.y = (int16_t)top;
    L->stats_btn.w = 16;
    L->stats_btn.h = 16;
    L->new_btn.x = (int16_t)(c->x + c->w - PAD - 16);
    L->new_btn.y = (int16_t)top;
    L->new_btn.w = 16;
    L->new_btn.h = 16;

    L->msg.x = (int16_t)(c->x + PAD + 20);
    L->msg.y = (int16_t)top;
    L->msg.w = (int16_t)(c->w - 2 * PAD - 40);
    L->msg.h = MSG_H;

    L->grid.x = (int16_t)(c->x + (c->w - GRID_W) / 2);
    L->grid.y = (int16_t)(top + MSG_H + GRID_TOP_GAP);
    L->grid.w = GRID_W;
    L->grid.h = GRID_H;
    L->kb_y = L->grid.y + GRID_H + KB_TOP_GAP;

    for (r = 0; r < 3; r++) {
        int n, rw, x, y;
        if (r == 2) {
            n = 9; /* DEL + ZXCVBNM + ENTER */
            rw = SPRITE_KEYDEL_W + SPRITE_KEYENTER_W + 7 * SPRITE_KEY_W + 8 * KEY_GAP;
        } else {
            n = (int)strlen(g_kb_rows[r]);
            rw = n * SPRITE_KEY_W + (n - 1) * KEY_GAP;
        }
        x = c->x + (c->w - rw) / 2;
        y = L->kb_y + r * (SPRITE_KEY_H + KEY_GAP);
        for (i = 0; i < n; i++) {
            int kw = SPRITE_KEY_W;
            unsigned char code;
            if (r == 2) {
                if (i == 0) {
                    code = KEY_DEL;
                    kw = SPRITE_KEYDEL_W;
                } else if (i == 8) {
                    code = KEY_ENTER;
                    kw = SPRITE_KEYENTER_W;
                } else {
                    code = (unsigned char)g_kb_rows[2][i - 1];
                }
            } else {
                code = (unsigned char)g_kb_rows[r][i];
            }
            L->keys[r][i].code = code;
            L->keys[r][i].r.x = (int16_t)x;
            L->keys[r][i].r.y = (int16_t)y;
            L->keys[r][i].r.w = (int16_t)kw;
            L->keys[r][i].r.h = SPRITE_KEY_H;
            x += kw + KEY_GAP;
        }
        L->key_count[r] = n;
    }
}

static int get_layout(Layout *L)
{
    gfx_rect_t c;
    if (ui_win_content(g_win, &c) != 0)
        return 0;
    layout_compute(&c, L);
    return 1;
}

static void cell_rect(const Layout *L, int row, int col, gfx_rect_t *out)
{
    out->x = (int16_t)(L->grid.x + col * (SPRITE_TILE_W + TILE_GAP));
    out->y = (int16_t)(L->grid.y + row * (SPRITE_TILE_H + TILE_GAP));
    out->w = SPRITE_TILE_W;
    out->h = SPRITE_TILE_H;
}

static int key_at(const Layout *L, int x, int y, unsigned char *code)
{
    int r, i;
    for (r = 0; r < 3; r++) {
        for (i = 0; i < L->key_count[r]; i++) {
            if (gfx_rect_contains(&L->keys[r][i].r, x, y)) {
                if (code)
                    *code = L->keys[r][i].code;
                return 1;
            }
        }
    }
    return 0;
}

static int find_key_rect(const Layout *L, unsigned char code, gfx_rect_t *out)
{
    int r, i;
    for (r = 0; r < 3; r++) {
        for (i = 0; i < L->key_count[r]; i++) {
            if (L->keys[r][i].code == code) {
                if (out)
                    *out = L->keys[r][i].r;
                return 1;
            }
        }
    }
    return 0;
}

/* ---- Invalidation ---- */

static void dirty_add(const gfx_rect_t *r)
{
    if (!g_dirty_any) {
        g_dirty_bbox = *r;
        g_dirty_any = 1;
    } else {
        int x0 = g_dirty_bbox.x < r->x ? g_dirty_bbox.x : r->x;
        int y0 = g_dirty_bbox.y < r->y ? g_dirty_bbox.y : r->y;
        int x1 = g_dirty_bbox.x + g_dirty_bbox.w;
        int y1 = g_dirty_bbox.y + g_dirty_bbox.h;
        int rx1 = r->x + r->w;
        int ry1 = r->y + r->h;
        if (rx1 > x1) x1 = rx1;
        if (ry1 > y1) y1 = ry1;
        g_dirty_bbox.x = (int16_t)x0;
        g_dirty_bbox.y = (int16_t)y0;
        g_dirty_bbox.w = (int16_t)(x1 - x0);
        g_dirty_bbox.h = (int16_t)(y1 - y0);
    }
}

static int rect_dirty(const gfx_rect_t *r)
{
    if (g_dirty_all)
        return 1;
    if (!g_dirty_any)
        return 0;
    return gfx_rect_intersect(0, r, &g_dirty_bbox);
}

static void invalidate_rect(const gfx_rect_t *r)
{
    ui_win_invalidate(g_win, r);
    dirty_add(r);
    g_need_draw = 1;
}

static void mark_tile(int row, int col)
{
    Layout L;
    gfx_rect_t r;
    if (row < 0 || row >= MAX_GUESSES || col < 0 || col >= WORD_LEN)
        return;
    if (get_layout(&L)) {
        cell_rect(&L, row, col, &r);
        invalidate_rect(&r);
    }
}

static void mark_key(unsigned char code)
{
    Layout L;
    gfx_rect_t r;
    if (get_layout(&L) && find_key_rect(&L, code, &r))
        invalidate_rect(&r);
}

static void mark_msg(void)
{
    Layout L;
    if (get_layout(&L))
        invalidate_rect(&L.msg);
}

static void mark_new_btn(void)
{
    Layout L;
    if (get_layout(&L))
        invalidate_rect(&L.new_btn);
}

static void mark_stats_btn(void)
{
    Layout L;
    if (get_layout(&L))
        invalidate_rect(&L.stats_btn);
}

static void mark_all(void)
{
    g_dirty_all = 1;
    ui_win_invalidate(g_win, 0);
    g_need_draw = 1;
}

/* ---- Drawing ---- */

static void draw_text_center(const gfx_rect_t *r, const char *s, int font_id,
                             int font_h, uint32_t style)
{
    int tw = gfx_measure_text_ex(s, -1, font_id, style);
    int x = r->x + (r->w - tw) / 2;
    int y = r->y + (r->h - font_h) / 2;
    gfx_draw_text_ex(x, y, s, -1, font_id, style);
}

static int tile_sprite_index(int row, int col)
{
    unsigned char st = g_game.states[row][col];
    if (st == CELL_CORRECT)
        return TILE_SPR_CORRECT;
    if (st == CELL_PRESENT)
        return TILE_SPR_PRESENT;
    if (st == CELL_ABSENT)
        return TILE_SPR_ABSENT;
    if (g_game.status == GAME_PLAYING && row == g_game.row && col == g_game.col)
        return TILE_SPR_ACTIVE;
    return TILE_SPR_EMPTY;
}

static int key_sprite_index(unsigned char code)
{
    int state = KEY_UNUSED;
    if (code == g_pressed_code)
        return KEY_SPR_PRESSED;
    if (code >= 'A' && code <= 'Z')
        state = g_game.keys[code - 'A'];
    if (state == KEY_CORRECT)
        return KEY_SPR_CORRECT;
    if (state == KEY_PRESENT)
        return KEY_SPR_PRESENT;
    if (state == KEY_ABSENT)
        return KEY_SPR_ABSENT;
    return KEY_SPR_UNUSED;
}

static void add_blit(gfx_bitblt_req_t *reqs, int *n, const unsigned char *src,
                     int stride, int x, int y, int w, int h)
{
    gfx_bitblt_req_t *q = &reqs[*n];
    q->src = src;
    q->src_stride = (uint16_t)stride;
    q->sx = 0;
    q->sy = 0;
    q->dx = (int16_t)x;
    q->dy = (int16_t)y;
    q->w = (int16_t)w;
    q->h = (int16_t)h;
    q->mode = GFX_BLIT_COPY;
    (*n)++;
    if (*n >= 24) {
        gfx_blit_many(reqs, *n);
        *n = 0;
    }
}

static void draw_msg_glyph(const Layout *L)
{
    if (!g_msg[0])
        return;
    draw_text_center(&L->msg, g_msg, g_f_msg.id, g_f_msg.h, GFX_TEXT_NORMAL);
}

static void paint(void)
{
    static gfx_bitblt_req_t reqs[24];
    gfx_rect_t c;
    Layout L;
    int nreq = 0;
    int r, i, col;

    if (g_win < 0)
        return;
    if (ui_win_begin_draw(g_win) != 0) {
        g_dirty_all = 0;
        g_dirty_any = 0;
        return;
    }
    do {
        if (ui_win_content(g_win, &c) != 0)
            break;
        layout_compute(&c, &L);
        nreq = 0;
        if (g_dirty_all)
            gfx_fill_rect(&c, GFX_PAT_WHITE);

        /* 1. Background sprites for every dirty-intersecting tile/key. */
        for (r = 0; r < MAX_GUESSES; r++) {
            for (col = 0; col < WORD_LEN; col++) {
                gfx_rect_t tr;
                int spr;
                cell_rect(&L, r, col, &tr);
                if (!rect_dirty(&tr))
                    continue;
                spr = tile_sprite_index(r, col);
                add_blit(reqs, &nreq, g_tile_bg[spr], SPRITE_TILE_STRIDE,
                         tr.x, tr.y, SPRITE_TILE_W, SPRITE_TILE_H);
            }
        }
        for (r = 0; r < 3; r++) {
            for (i = 0; i < L.key_count[r]; i++) {
                const KeyRect *k = &L.keys[r][i];
                int spr;
                if (!rect_dirty(&k->r))
                    continue;
                spr = key_sprite_index(k->code);
                if (k->r.w == SPRITE_KEYDEL_W)
                    add_blit(reqs, &nreq, g_key_del_bg[spr], SPRITE_KEYDEL_STRIDE,
                             k->r.x, k->r.y, SPRITE_KEYDEL_W, SPRITE_KEY_H);
                else if (k->r.w == SPRITE_KEYENTER_W)
                    add_blit(reqs, &nreq, g_key_enter_bg[spr], SPRITE_KEYENTER_STRIDE,
                             k->r.x, k->r.y, SPRITE_KEYENTER_W, SPRITE_KEY_H);
                else
                    add_blit(reqs, &nreq, g_key_bg[spr], SPRITE_KEY_STRIDE,
                             k->r.x, k->r.y, SPRITE_KEY_W, SPRITE_KEY_H);
            }
        }
        if (nreq > 0)
            gfx_blit_many(reqs, nreq);

        if (rect_dirty(&L.new_btn))
            ui_draw_icon_button(&L.new_btn, &crisp_icon_sparkles,
                                g_new_pressed ? UI_BUTTON_PRESSED : 0);
        if (rect_dirty(&L.stats_btn))
            ui_draw_icon_button(&L.stats_btn, &crisp_icon_analytics,
                                g_stats_pressed ? UI_BUTTON_PRESSED : 0);

        /* 2. Message area + glyphs (queued in the draw batch). */
        if (rect_dirty(&L.msg)) {
            if (!g_dirty_all)
                gfx_fill_rect(&L.msg, GFX_PAT_WHITE);
            draw_msg_glyph(&L);
        }

        /* 3. Tile letters. */
        for (r = 0; r < MAX_GUESSES; r++) {
            for (col = 0; col < WORD_LEN; col++) {
                gfx_rect_t tr;
                char letter = g_game.letters[r][col];
                unsigned char st = g_game.states[r][col];
                uint32_t style = GFX_TEXT_BOLD;
                char s[2];
                int tw, x, y;
                cell_rect(&L, r, col, &tr);
                if (!rect_dirty(&tr))
                    continue;
                if (letter < 'A' || letter > 'Z')
                    continue;
                if (st == CELL_CORRECT)
                    style |= GFX_TEXT_INVERT;
                s[0] = letter;
                s[1] = '\0';
                tw = g_tile_w[letter - 'A'];
                x = tr.x + (tr.w - tw) / 2;
                y = tr.y + (tr.h - g_f_tile.h) / 2;
                gfx_draw_text_ex(x, y, s, 1, g_f_tile.id, style);
            }
        }

        /* 4. Key labels. */
        for (r = 0; r < 3; r++) {
            for (i = 0; i < L.key_count[r]; i++) {
                const KeyRect *k = &L.keys[r][i];
                int spr;
                uint32_t style = GFX_TEXT_BOLD;
                const char *label;
                char buf[2];
                FontRef *f;
                int tw;
                if (!rect_dirty(&k->r))
                    continue;
                spr = key_sprite_index(k->code);
                if (spr == KEY_SPR_CORRECT || spr == KEY_SPR_PRESSED)
                    style |= GFX_TEXT_INVERT;
                if (k->code == KEY_DEL) {
                    label = "DEL";
                    f = &g_f_small;
                    tw = g_del_w;
                } else if (k->code == KEY_ENTER) {
                    label = "ENTER";
                    f = &g_f_small;
                    tw = g_ent_w;
                } else {
                    buf[0] = (char)k->code;
                    buf[1] = '\0';
                    label = buf;
                    f = &g_f_key;
                    tw = g_key_w[k->code - 'A'];
                }
                gfx_draw_text_ex(k->r.x + (k->r.w - tw) / 2,
                                 k->r.y + (k->r.h - f->h) / 2,
                                 label, -1, f->id, style);
            }
        }
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();

    g_dirty_all = 0;
    g_dirty_any = 0;
}

/* ---- Game actions ---- */

static void stats_record(int won, int guesses)
{
    g_stats.played++;
    if (won) {
        g_stats.won++;
        g_stats.streak++;
        if (g_stats.streak > g_stats.max_streak)
            g_stats.max_streak = g_stats.streak;
        if (guesses >= 1 && guesses <= MAX_GUESSES)
            g_stats.dist[guesses - 1]++;
    } else {
        g_stats.streak = 0;
    }
}

static void set_end_message(void)
{
    static const char *const win_words[MAX_GUESSES] = {
        "Genius!", "Magnificent!", "Impressive!",
        "Splendid!", "Great!", "Phew!"
    };
    if (g_game.status == GAME_WON) {
        int r = g_game.row;
        if (r < 0 || r >= MAX_GUESSES)
            r = 0;
        snprintf(g_msg, sizeof(g_msg), "%s  [Enter]", win_words[r]);
    } else if (g_game.status == GAME_LOST) {
        snprintf(g_msg, sizeof(g_msg), "Answer: %.5s  [Enter]", g_game.answer);
    }
}

static void start_new_game(int count_started)
{
    game_new(&g_game, &g_rng);
    g_state_dirty = 1;
    if (count_started) {
        g_stats.started++;
        g_stats_dirty = 1;
    }
    g_pressed_code = 0;
    g_new_pressed = 0;
    g_stats_pressed = 0;
    snprintf(g_msg, sizeof(g_msg), "Type a 5-letter word");
    mark_all();
}

static void handle_letter(char code)
{
    int row, oldcol, newcol;

    if (code >= 'a' && code <= 'z')
        code = (char)(code - 'a' + 'A');
    if (code < 'A' || code > 'Z')
        return;
    row = g_game.row;
    oldcol = g_game.col;
    if (!game_type_letter(&g_game, code))
        return;
    if (g_msg[0]) {
        g_msg[0] = '\0';
        mark_msg();
    }
    g_state_dirty = 1;
    newcol = g_game.col;
    mark_tile(row, oldcol);
    if (newcol < WORD_LEN)
        mark_tile(row, newcol);
}

static void handle_backspace(void)
{
    int row, oldcol, newcol;

    row = g_game.row;
    oldcol = g_game.col;
    if (!game_backspace(&g_game))
        return;
    if (g_msg[0]) {
        g_msg[0] = '\0';
        mark_msg();
    }
    g_state_dirty = 1;
    newcol = g_game.col;
    if (oldcol < WORD_LEN)
        mark_tile(row, oldcol);
    mark_tile(row, newcol);
}

static void handle_submit(void)
{
    int row, rc;

    if (g_game.status != GAME_PLAYING) {
        start_new_game(1);
        return;
    }
    row = g_game.row;
    rc = game_submit(&g_game);
    if (rc == SUBMIT_TOO_SHORT) {
        snprintf(g_msg, sizeof(g_msg), "Need 5 letters");
        mark_msg();
        return;
    }
    if (rc == SUBMIT_NOT_IN_LIST) {
        snprintf(g_msg, sizeof(g_msg), "Not in word list");
        mark_msg();
        return;
    }
    if (rc != SUBMIT_OK)
        return;

    if (g_msg[0]) {
        g_msg[0] = '\0';
        mark_msg();
    }
    g_state_dirty = 1;
    if (g_game.status == GAME_WON) {
        stats_record(1, row + 1);
        g_stats_dirty = 1;
        set_end_message();
    } else if (g_game.status == GAME_LOST) {
        stats_record(0, 0);
        g_stats_dirty = 1;
        set_end_message();
    }
    /* A full guess changes row tiles, keyboard states, message and active
     * cell. Repaint everything inside the new dirty bbox with fast blits. */
    mark_all();
}

static void activate_key(unsigned char code)
{
    if (code == KEY_DEL)
        handle_backspace();
    else if (code == KEY_ENTER)
        handle_submit();
    else
        handle_letter((char)code);
}

/* ---- Menus / dialogs ---- */

static void stats_close_rect(const gfx_rect_t *c, gfx_rect_t *r)
{
    r->w = 72;
    r->h = 22;
    r->x = (int16_t)(c->x + c->w - 14 - r->w);
    r->y = (int16_t)(c->y + c->h - 12 - r->h);
}

static ui_button_t g_stats_btn;

static void draw_stats_window(int win)
{
    gfx_rect_t c, close_r;
    int pad = 14;
    int cols_w, maxd, i;
    int y;
    char num[24];

    if (ui_win_content(win, &c) != 0)
        return;
    if (ui_win_begin_draw(win) != 0)
        return;
    do {
        gfx_fill_rect(&c, GFX_PAT_WHITE);

        cols_w = (c.w - 2 * pad) / 4;
        y = c.y + pad;
        {
            static const char *const labels[4] = { "Played", "Win %", "Streak", "Max" };
            int vals[4];
            vals[0] = g_stats.played;
            vals[1] = g_stats.played > 0 ? (g_stats.won * 100) / g_stats.played : 0;
            vals[2] = g_stats.streak;
            vals[3] = g_stats.max_streak;
            for (i = 0; i < 4; i++) {
                gfx_rect_t cell;
                cell.x = (int16_t)(c.x + pad + i * cols_w);
                cell.y = (int16_t)y;
                cell.w = (int16_t)cols_w;
                cell.h = 26;
                snprintf(num, sizeof(num), "%d", vals[i]);
                draw_text_center(&cell, num, g_f_num.id, g_f_num.h, GFX_TEXT_BOLD);
                cell.y = (int16_t)(y + 26);
                cell.h = 12;
                draw_text_center(&cell, labels[i], g_f_small.id, g_f_small.h, GFX_TEXT_NORMAL);
            }
        }
        y += 44;
        gfx_hline(c.x + pad, y, c.w - 2 * pad);
        y += 8;
        gfx_draw_text_ex(c.x + pad, y, "GUESS DISTRIBUTION", -1, g_f_small.id, GFX_TEXT_BOLD);
        y += g_f_small.h + 6;

        maxd = 1;
        for (i = 0; i < MAX_GUESSES; i++) {
            if (g_stats.dist[i] > maxd)
                maxd = g_stats.dist[i];
        }
        {
            int row_h = 17;
            int label_w = 14;
            int count_w = 26;
            int bar_x = c.x + pad + label_w;
            int bar_max = c.w - 2 * pad - label_w - count_w - 4;
            for (i = 0; i < MAX_GUESSES; i++) {
                gfx_rect_t lr, br, cr;
                int bw;
                lr.x = (int16_t)(c.x + pad);
                lr.y = (int16_t)(y + i * row_h);
                lr.w = (int16_t)label_w;
                lr.h = 14;
                snprintf(num, sizeof(num), "%d", i + 1);
                draw_text_center(&lr, num, g_f_small.id, g_f_small.h, GFX_TEXT_NORMAL);
                if (bar_max < 20)
                    bar_max = 20;
                bw = g_stats.dist[i] > 0 ? (g_stats.dist[i] * bar_max) / maxd : 0;
                if (g_stats.dist[i] > 0 && bw < 3)
                    bw = 3;
                br.x = (int16_t)bar_x;
                br.y = (int16_t)(y + i * row_h + 1);
                br.w = (int16_t)bw;
                br.h = 13;
                if (bw > 0)
                    gfx_fill_round_rect(&br, 3, GFX_PAT_BLACK);
                cr.x = (int16_t)(bar_x + bar_max + 4);
                cr.y = (int16_t)(y + i * row_h);
                cr.w = (int16_t)count_w;
                cr.h = 14;
                snprintf(num, sizeof(num), "%d", g_stats.dist[i]);
                draw_text_center(&cr, num, g_f_small.id, g_f_small.h, GFX_TEXT_NORMAL);
            }
        }

        stats_close_rect(&c, &close_r);
        ui_w_button_draw(&close_r, &g_stats_btn);
    } while (ui_win_more_draw(win));
    ui_win_end_draw();
}

static void show_stats(void)
{
    ui_win_desc_t d;
    ui_event_t ev;
    int win;

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.parent = (uint16_t)g_win;
    d.title = "Statistics";
    ui_win_center(&d, 290, 260);
    win = ui_win_create(&d);
    if (win < 0)
        return;
    memset(&g_stats_btn, 0, sizeof(g_stats_btn));
    g_stats_btn.label = "Close";
    g_stats_btn.flags = UI_W_DEFAULT;
    draw_stats_window(win);
    for (;;) {
        gfx_rect_t c, close_r;
        int rc;
        if (ui_wait_event_for(win, &ev) <= 0)
            continue;
        if (ev.type == UI_EV_REDRAW) {
            draw_stats_window(win);
            continue;
        }
        if (ev.type == UI_EV_CLOSE ||
            (ev.type == UI_EV_KEY && (ev.key == UI_KEY_ESC || ev.key == UI_KEY_ENTER)))
            break;
        if (ev.win != (uint16_t)win || ui_win_content(win, &c) != 0)
            continue;
        stats_close_rect(&c, &close_r);
        rc = ui_w_button_event(&close_r, &g_stats_btn, &ev);
        if (rc == 2)
            break;
    }
    ui_win_destroy(win);
    mark_all();
}

static void request_new_game(void)
{
    if (g_game.status == GAME_PLAYING && (g_game.row > 0 || g_game.col > 0)) {
        if (!ui_confirm_ex("New Game", "Start a new game? Your current game will be lost.",
                           "New Game", "Cancel")) {
            mark_all();
            return;
        }
    }
    start_new_game(1);
    mark_all();
}

/* ---- Input ---- */

static void handle_mouse(const ui_event_t *ev)
{
    Layout L;
    unsigned char code;

    if (!get_layout(&L))
        return;
    if (ev->type == UI_EV_MOUSE_MOVE) {
        if (!g_pressed_code && !g_new_pressed && !g_stats_pressed) {
            if (gfx_rect_contains(&L.new_btn, ev->x, ev->y) ||
                gfx_rect_contains(&L.stats_btn, ev->x, ev->y) ||
                key_at(&L, ev->x, ev->y, &code))
                ui_set_cursor(UI_CURSOR_HAND);
            else
                ui_set_cursor(UI_CURSOR_ARROW);
        }
    } else if (ev->type == UI_EV_MOUSE_DOWN) {
        if (ev->buttons && !(ev->buttons & UI_BTN_LEFT))
            return;
        if (gfx_rect_contains(&L.new_btn, ev->x, ev->y)) {
            g_new_pressed = 1;
            ui_capture_set(g_win);
            ui_set_cursor(UI_CURSOR_HAND);
            mark_new_btn();
            return;
        }
        if (gfx_rect_contains(&L.stats_btn, ev->x, ev->y)) {
            g_stats_pressed = 1;
            ui_capture_set(g_win);
            ui_set_cursor(UI_CURSOR_HAND);
            mark_stats_btn();
            return;
        }
        if (!key_at(&L, ev->x, ev->y, &code))
            return;
        if (g_pressed_code)
            mark_key(g_pressed_code);
        g_pressed_code = code;
        ui_capture_set(g_win);
        ui_set_cursor(UI_CURSOR_HAND);
        mark_key(g_pressed_code);
    } else if (ev->type == UI_EV_MOUSE_UP) {
        if (g_new_pressed || g_stats_pressed) {
            int was_new = g_new_pressed;
            int hit;
            g_new_pressed = 0;
            g_stats_pressed = 0;
            ui_capture_release();
            mark_new_btn();
            mark_stats_btn();
            hit = was_new ? gfx_rect_contains(&L.new_btn, ev->x, ev->y)
                          : gfx_rect_contains(&L.stats_btn, ev->x, ev->y);
            if (key_at(&L, ev->x, ev->y, &code) || hit)
                ui_set_cursor(UI_CURSOR_HAND);
            else
                ui_set_cursor(UI_CURSOR_ARROW);
            if (hit) {
                if (was_new)
                    request_new_game();
                else
                    show_stats();
            }
            return;
        }
        if (!g_pressed_code)
            return;
        {
            unsigned char pressed = g_pressed_code;
            g_pressed_code = 0;
            ui_capture_release();
            mark_key(pressed);
            if (key_at(&L, ev->x, ev->y, &code) && code == pressed)
                activate_key(code);
            if (key_at(&L, ev->x, ev->y, &code))
                ui_set_cursor(UI_CURSOR_HAND);
            else
                ui_set_cursor(UI_CURSOR_ARROW);
        }
    }
}

static void handle_key(const ui_event_t *ev)
{
    uint16_t k = ev->key;

    if (ev->mods & UI_MOD_CMD) {
        char c = (char)k;
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        if (c == 'n')
            request_new_game();
        else if (c == 's')
            show_stats();
        return;
    }
    if (ev->mods & UI_MOD_CTRL)
        return;
    if (k == UI_KEY_ENTER || k == '\n' || k == '\r') {
        handle_submit();
        return;
    }
    if (k == UI_KEY_BACK || k == UI_KEY_DEL || k == 127) {
        handle_backspace();
        return;
    }
    if (k < 128) {
        char c = (char)k;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
            handle_letter(c);
    }
}

/* ---- Main ---- */

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa;
    int have_state;

    if (crisp_maybe_help(argc, argv, APP_NAME))
        return 0;
    if (ui_init() != 0)
        return 1;

    load_stats();
    seed_rng();
    fonts_init();

    have_state = load_game();
    if (!have_state) {
        game_new(&g_game, &g_rng);
        g_state_dirty = 1;
        snprintf(g_msg, sizeof(g_msg), "Type a 5-letter word");
    } else if (g_game.status != GAME_PLAYING) {
        set_end_message();
    } else {
        g_msg[0] = '\0';
    }

    ui_get_work_area(&wa);
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_DOCUMENT;
    d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_CLOSE_BTN |
              UI_WF_MIN_BTN | UI_WF_MAX_BTN | UI_WF_RESIZABLE |
              UI_WF_MOVABLE | UI_WF_BORDER | UI_WF_SHADOW | UI_WF_NO_MARGIN;
    d.title = APP_NAME;
    d.min_w = 240;
    d.min_h = 294;
    {
        int saved = (ui_win_geom_restore(&d, APP_NAME) == 0);
        int fixed_w = 244;
        int fixed_h = 294;
        int x, y;
        int max_bottom;

        if (fixed_w > wa.w - 8)
            fixed_w = wa.w - 8;
        {
            int avail_h = wa.h - DOCK_RESERVE - 10;
            if (avail_h >= 270 && fixed_h > avail_h)
                fixed_h = avail_h;
        }
        if (saved) {
            x = d.x;
            y = d.y;
        } else {
            x = wa.x + (wa.w - fixed_w) / 2;
            y = wa.y + 4;
        }
        if (x < wa.x)
            x = wa.x;
        if (x + fixed_w > wa.x + wa.w)
            x = wa.x + wa.w - fixed_w;
        if (x < wa.x)
            x = wa.x;
        max_bottom = wa.y + wa.h - DOCK_RESERVE - 4;
        if (y + fixed_h > max_bottom)
            y = max_bottom - fixed_h;
        if (y < wa.y)
            y = wa.y;
        d.w = (int16_t)fixed_w;
        d.h = (int16_t)fixed_h;
        d.x = (int16_t)x;
        d.y = (int16_t)y;
        /* Remember position only; keep the fixed slim size. */
        d.flags &= ~(UI_WF_START_MAXIMIZED | UI_WF_START_FULLSCREEN);
    }
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_icon(g_win, crisp_app_icon(APP_NAME));
    ui_win_geom_watch(g_win, APP_NAME);
    ui_win_set_overflow(g_win, UI_OVERFLOW_CLIP);

    mark_all();
    paint();
    g_need_draw = 0;

    while (!g_quit) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE) {
            break;
        } else if (ev.type == UI_EV_REDRAW || ev.type == UI_EV_RESIZE) {
            g_dirty_all = 1;
            paint();
            g_need_draw = 0;
        } else if (ev.type == UI_EV_MENU) {
            /* No popup menu: shortcuts are handled in handle_key(). */
        } else if (ev.type == UI_EV_KEY) {
            handle_key(&ev);
        } else if (ev.type == UI_EV_MOUSE_MOVE ||
                   ev.type == UI_EV_MOUSE_DOWN ||
                   ev.type == UI_EV_MOUSE_UP) {
            handle_mouse(&ev);
        } else if (ev.type == UI_EV_FOCUS) {
            if (g_pressed_code) {
                unsigned char p = g_pressed_code;
                g_pressed_code = 0;
                ui_capture_release();
                mark_key(p);
            }
            if (g_new_pressed) {
                g_new_pressed = 0;
                ui_capture_release();
                mark_new_btn();
            }
            if (g_stats_pressed) {
                g_stats_pressed = 0;
                ui_capture_release();
                mark_stats_btn();
            }
        }
        if (g_need_draw) {
            g_need_draw = 0;
            paint();
        }
    }

    if (g_state_dirty)
        save_game();
    if (g_stats_dirty)
        save_stats();
    ui_shutdown();
    return 0;
}
