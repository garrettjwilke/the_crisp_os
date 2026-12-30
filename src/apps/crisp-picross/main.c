/*
 * crisp-picross - fullscreen 1-bit Picross for crisp OS
 *
 * Fixed 5x5 chunked boards up to 25x25 with dynamic tile sizes,
 * Genesis rules:
 *  - left / Space: chisel (wrong chisel is permanent + 1:30 penalty)
 *  - right / X: mark or toggle X
 *  - clue margins can be focused and crossed out
 *  - 15:00 countdown; 0:00 loses; filled cells matching solution wins
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <crisp_help.h>
#include <crisp_config.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/time.h>

#include "game.h"
#include "crisp_picross_puzzles.h"

#define APP_NAME "crisp-picross"
#define APP_TITLE "the crisp picross"
#define HEADER_H 18
#define TIMER_TICK 1
#define REPEAT_TIMER_ID 2
#define REPEAT_DELAY_MS 160
#define REPEAT_RATE_MS 40
#define LIST_ROW_H 24
#define MAX_TILE 48
#define MAX_TILE_STRIDE 6
#define MAX_CLUE_H 18
#define MAX_CLUE_STRIDE 2
#define PROG_MAX_WORLDS 8
#define PROG_MAX_LEVELS 32

enum {
    SCR_MENU = 0,
    SCR_WORLD,
    SCR_LEVEL,
    SCR_SIZE,
    SCR_PLAY
};

enum {
    OV_NONE = 0,
    OV_PAUSE,
    OV_HELP,
    OV_WIN,
    OV_LOSE
};

static const int g_sizes[] = { 5, 10, 15, 20, 25 };
#define SIZE_COUNT ((int)(sizeof(g_sizes) / sizeof(g_sizes[0])))

static const char *const g_main_items[] = { "Puzzles", "Random", "Help", "Quit" };
#define MAIN_COUNT ((int)(sizeof(g_main_items) / sizeof(g_main_items[0])))

/* ---- State ---- */
static int g_win = -1;
static int g_quit;
static int g_screen = SCR_MENU;
static int g_overlay = OV_NONE;
static int g_help_from_pause;
static PicrossBoard g_board;
static int g_random_mode;
static int g_cur_world;
static int g_cur_level;

static int g_main_sel;
static int g_world_sel;
static int g_level_sel;
static int g_size_sel;
static int g_list_top;

static int g_timer_running;
static int g_need_draw;
static gfx_rect_t g_content;
static uint16_t g_repeat_key;
static int g_repeat_active;

static int g_pressed_btn = -1;      /* 0 = MENU, 1 = HELP */
static int g_pressed_overlay = -1;
static int g_pressed_back;
static int g_drag_mode;             /* 1 = chisel, 2 = mark-paint */
static int g_drag_x, g_drag_y;

static int g_font_ui, g_font_ui_h;
static int g_font_body, g_font_body_h;
static int g_font_title, g_font_title_h;

static int g_tile;
static int g_tile_stride;
static int g_clue_w, g_clue_h, g_clue_stride, g_clue_pitch;
static int g_clue_gap, g_digit_gap;
static unsigned char g_cell_bits[4][MAX_TILE * MAX_TILE_STRIDE];
static unsigned char g_cell_inv_bits[MAX_TILE * MAX_TILE_STRIDE];
static gfx_blit_batch_t g_blits;
/* Pre-scaled clue digit bitmaps for the active tile size (MSB-left rows). */
static unsigned char g_clue_digit_rows[10][MAX_CLUE_H][MAX_CLUE_STRIDE];

static const unsigned char g_digit_small[10][6] = {
    { 0x60, 0x90, 0x90, 0x90, 0x90, 0x60 },
    { 0x20, 0x60, 0x20, 0x20, 0x20, 0x70 },
    { 0x60, 0x90, 0x10, 0x20, 0x40, 0xF0 },
    { 0xE0, 0x10, 0x60, 0x10, 0x10, 0xE0 },
    { 0x20, 0x60, 0xA0, 0xF0, 0x20, 0x20 },
    { 0xF0, 0x80, 0xE0, 0x10, 0x10, 0xE0 },
    { 0x60, 0x80, 0xE0, 0x90, 0x90, 0x60 },
    { 0xF0, 0x10, 0x20, 0x40, 0x40, 0x40 },
    { 0x60, 0x90, 0x60, 0x90, 0x90, 0x60 },
    { 0x60, 0x90, 0x90, 0x70, 0x10, 0x60 }
};

static const unsigned char g_digit_spleen[10][8] = {
    { 0x00, 0x60, 0x90, 0xB0, 0xD0, 0x90, 0x60, 0x00 },
    { 0x00, 0x20, 0x60, 0x20, 0x20, 0x20, 0x70, 0x00 },
    { 0x00, 0x60, 0x90, 0x10, 0x60, 0x80, 0xF0, 0x00 },
    { 0x00, 0x60, 0x90, 0x20, 0x10, 0x90, 0x60, 0x00 },
    { 0x00, 0x80, 0xA0, 0xA0, 0xF0, 0x20, 0x20, 0x00 },
    { 0x00, 0xF0, 0x80, 0xE0, 0x10, 0x10, 0xE0, 0x00 },
    { 0x00, 0x60, 0x80, 0xE0, 0x90, 0x90, 0x60, 0x00 },
    { 0x00, 0xF0, 0x90, 0x10, 0x20, 0x40, 0x40, 0x00 },
    { 0x00, 0x60, 0x90, 0x60, 0x90, 0x90, 0x60, 0x00 },
    { 0x00, 0x60, 0x90, 0x90, 0x70, 0x10, 0x60, 0x00 }
};

static uint16_t g_best[PROG_MAX_WORLDS][PROG_MAX_LEVELS];
static char g_state_buf[856];
static char g_prog_buf[400];

typedef struct {
    gfx_rect_t header;
    gfx_rect_t btn_menu;
    gfx_rect_t btn_help;
    int timer_x;
    int timer_y;
    int bx, by, bw, bh;
    int row_margin, col_margin;
    int clue_pitch;
    gfx_rect_t row_hint_rect;
    gfx_rect_t col_hint_rect;
    gfx_rect_t board_rect;
} PlayLayout;

static PlayLayout g_play_layout;
static int g_play_layout_valid;

static int get_play_layout(PlayLayout *L);

typedef struct {
    uint8_t focus;
    uint8_t cursor_x;
    uint8_t cursor_y;
    uint8_t hint_side;
    uint8_t hint_line;
    uint8_t hint_depth;
} CursorSnap;

typedef struct {
    gfx_rect_t panel;
    gfx_rect_t btns[4];
    const char *labels[4];
    int nbtns;
} OverlayLayout;

/* ---- Small helpers ---- */

static int text_w(const char *s, int font)
{
    return gfx_measure_text_ex(s, -1, font, GFX_TEXT_NORMAL);
}

static void draw_text_center(const gfx_rect_t *r, const char *s, int font, int font_h,
                             uint32_t style)
{
    int tw = gfx_measure_text_ex(s, -1, font, style);
    int x = r->x + (r->w - tw) / 2;
    int y = r->y + (r->h - font_h) / 2;
    gfx_draw_text_ex(x, y, s, -1, font, style);
}

static void invalidate_all(void)
{
    g_need_draw = 1;
    if (g_win >= 0)
        ui_win_invalidate(g_win, 0);
}

static int world_has_progress_slot(int wi, int li)
{
    return wi >= 0 && wi < PROG_MAX_WORLDS && li >= 0 && li < PROG_MAX_LEVELS;
}

static const PicrossPuzzle *catalog_puzzle(int wi, int li)
{
    if (wi < 0 || wi >= PC_WORLD_COUNT)
        return NULL;
    if (li < 0 || li >= (int)pc_worlds[wi].count)
        return NULL;
    return &pc_worlds[wi].levels[li];
}

static const char *current_puzzle_name(void)
{
    if (g_random_mode)
        return "Random";
    {
        const PicrossPuzzle *p = catalog_puzzle(g_cur_world, g_cur_level);
        return p ? p->name : "Puzzle";
    }
}

static void format_time(char *out, size_t cap, int seconds)
{
    if (seconds < 0)
        seconds = 0;
    snprintf(out, cap, "%02d:%02d", seconds / 60, seconds % 60);
}

static void format_elapsed(char *out, size_t cap, int elapsed)
{
    if (elapsed < 0)
        elapsed = 0;
    snprintf(out, cap, "%02d:%02d", elapsed / 60, elapsed % 60);
}

/* ---- Fonts & cell sprites ---- */

static void font_ref_init(const char *name, int fallback, int *id, int *h)
{
    gfx_font_info_t fi;
    int f = gfx_font_find(name);
    if (f < 0)
        f = fallback;
    *id = f;
    *h = 12;
    if (gfx_font_info(f, &fi) == 0 && fi.height > 0)
        *h = (int)fi.height;
}

static void fonts_init(void)
{
    font_ref_init("Helvetica 12", UI_FONT_HEADER, &g_font_ui, &g_font_ui_h);
    font_ref_init("Helvetica 12", UI_FONT_BODY, &g_font_body, &g_font_body_h);
    font_ref_init("Helvetica 18", UI_FONT_HEADER, &g_font_title, &g_font_title_h);
}

static void init_clue_glyphs(int tile)
{
    const unsigned char *src;
    int src_w, src_h, scale;
    int d, sx, sy, kx, ky;

    if (tile >= 48) {
        src = &g_digit_small[0][0];
        src_w = 4; src_h = 6; scale = 3;
    } else if (tile >= 24) {
        src = &g_digit_small[0][0];
        src_w = 4; src_h = 6; scale = 2;
    } else if (tile >= 16) {
        src = &g_digit_spleen[0][0];
        src_w = 5; src_h = 8; scale = 1;
    } else {
        src = &g_digit_small[0][0];
        src_w = 4; src_h = 6; scale = 1;
    }

    g_clue_w = src_w * scale;
    g_clue_h = src_h * scale;
    /* g_clue_digit_rows is [digit][row][MAX_CLUE_STRIDE]; keep rows aligned
     * at the fixed stride so blits read the same layout for all glyph widths. */
    g_clue_stride = MAX_CLUE_STRIDE;
    g_clue_pitch = g_clue_h + (g_clue_h >= 12 ? 2 : 1);
    g_digit_gap = (g_clue_w >= 8) ? 1 : 0;
    g_clue_gap = (g_clue_h >= 12) ? 4 : (g_clue_h >= 8 ? 3 : 2);

    memset(g_clue_digit_rows, 0, sizeof(g_clue_digit_rows));
    for (d = 0; d < 10; d++) {
        for (sy = 0; sy < src_h; sy++) {
            unsigned char row = src[d * src_h + sy];
            for (sx = 0; sx < src_w; sx++) {
                if ((row & (0x80 >> sx)) == 0)
                    continue;
                for (ky = 0; ky < scale; ky++) {
                    int dy = sy * scale + ky;
                    for (kx = 0; kx < scale; kx++) {
                        int dx = sx * scale + kx;
                        g_clue_digit_rows[d][dy][dx >> 3] |=
                            (unsigned char)(1 << (7 - (dx & 7)));
                    }
                }
            }
        }
    }
}

static void init_cell_sprites(int tile)
{
    int st, y, x, stride;
    int margin = tile >= 24 ? 2 : 1;
    int dot_step = tile >= 32 ? 4 : (tile >= 20 ? 3 : 2);
    int xthick = tile >= 32 ? 2 : (tile >= 16 ? 1 : 0);
    int mid = tile - 1;

    g_tile = tile;
    stride = (tile + 7) / 8;
    g_tile_stride = stride;
    memset(g_cell_bits, 0, sizeof(g_cell_bits));

    for (st = 0; st < 4; st++) {
        for (y = 0; y < tile; y++) {
            for (x = 0; x < tile; x++) {
                int on = 0;
                int edge_dot = (x == tile - 1 && (y % dot_step) == 0) ||
                               (y == tile - 1 && (x % dot_step) == 0);
                int inside = x >= margin && x <= tile - 1 - margin &&
                             y >= margin && y <= tile - 1 - margin;

                if (st == PC_CELL_EMPTY) {
                    on = edge_dot;
                } else if (st == PC_CELL_FILL) {
                    /* Full-bleed fill so adjacent filled cells join seamlessly. */
                    on = 1;
                } else {
                    on = edge_dot;
                    if (inside) {
                        int dx = x * 2 - mid;
                        int dy = y * 2 - mid;
                        int adx = dx < 0 ? -dx : dx;
                        int ady = dy < 0 ? -dy : dy;
                        int d = adx - ady;
                        if (d < 0) d = -d;
                        if (st == PC_CELL_MISTAKE && ((x + y) & 1) == 0)
                            on = 1;
                        if (d <= xthick)
                            on = 1;
                    }
                }
                if (on)
                    g_cell_bits[st][y * stride + (x >> 3)] |=
                        (unsigned char)(1 << (7 - (x & 7)));
            }
        }
    }
}

static void init_puzzle_visuals(void)
{
    int m = g_board.width > g_board.height ? g_board.width : g_board.height;
    int tile;

    if (m <= 5)
        tile = 48;
    else if (m <= 10)
        tile = 24;
    else if (m <= 15)
        tile = 16;
    else if (m <= 20)
        tile = 12;
    else
        tile = 8;

    init_clue_glyphs(tile);
    init_cell_sprites(tile);
    g_play_layout_valid = 0;
}

/* ---- Persistence ---- */

static int state_path(char *out, size_t cap)
{
    return crisp_config_app_path(APP_NAME, "state", out, cap);
}

static int progress_path(char *out, size_t cap)
{
    return crisp_config_app_path(APP_NAME, "progress", out, cap);
}

static int parse_int_buf(const char *buf, const char *key, int lo, int hi, int *out)
{
    char val[64];
    int v;
    if (crisp_config_buf_get(buf, key, val, sizeof(val)) != 0 || !val[0])
        return 0;
    v = atoi(val);
    if (v < lo || v > hi)
        return 0;
    *out = v;
    return 1;
}

static void save_progress(void)
{
    static char path[512];
    char *buf = g_prog_buf;
    int wi, li, n = 0;

    if (progress_path(path, sizeof(path)) != 0)
        return;
    for (wi = 0; wi < PC_WORLD_COUNT && wi < PROG_MAX_WORLDS; wi++) {
        int count = (int)pc_worlds[wi].count;
        for (li = 0; li < count && li < PROG_MAX_LEVELS; li++) {
            if (g_best[wi][li] > 0) {
                int r = snprintf(buf + n, 400 - (size_t)n, "%d %d %u\n",
                                 wi, li, (unsigned)g_best[wi][li]);
                if (r < 0 || n + r >= 400)
                    break;
                n += r;
            }
        }
    }
    crisp_config_write(path, buf);
}

static void load_progress(void)
{
    static char path[512];
    char *buf = g_prog_buf;
    char *p;
    int len;

    memset(g_best, 0, sizeof(g_best));
    if (progress_path(path, sizeof(path)) != 0)
        return;
    len = crisp_config_read_file(path, buf, 400);
    if (len <= 0)
        return;
    buf[len < 400 ? len : 399] = '\0';
    p = buf;
    while (*p) {
        char *line = p;
        int w = -1, l = -1, b = -1;
        while (*p && *p != '\n')
            p++;
        if (*p)
            *p++ = '\0';
        if (sscanf(line, "%d %d %d", &w, &l, &b) == 3 &&
            world_has_progress_slot(w, l) && b > 0) {
            if (w < PC_WORLD_COUNT && l < (int)pc_worlds[w].count)
                g_best[w][l] = (uint16_t)b;
        }
    }
}

static void save_state(void)
{
    static char path[512];
    char *buf = g_state_buf;
    int total, nbytes, i, n;
    unsigned char packed[128];
    char *cells, *hex;

    if (state_path(path, sizeof(path)) != 0)
        return;
    if (g_screen != SCR_PLAY || g_board.is_solved || g_board.is_lost ||
        g_board.time_seconds <= 0) {
        crisp_config_write(path, "version=0\n");
        return;
    }

    total = (int)g_board.width * (int)g_board.height;
    nbytes = (total + 7) / 8;
    memset(packed, 0, sizeof(packed));
    for (i = 0; i < total; i++)
        if (g_board.solution[i])
            packed[i >> 3] |= (unsigned char)(1 << (i & 7));

    n = snprintf(buf, sizeof(g_state_buf),
                 "version=1\nmode=%d\nworld=%d\nlevel=%d\nw=%d\nh=%d\ntime=%d\n"
                 "solution=",
                 g_random_mode ? 1 : 0, g_cur_world, g_cur_level,
                 (int)g_board.width, (int)g_board.height, (int)g_board.time_seconds);
    if (n < 0 || n + nbytes * 2 + 7 + total + 4 >= (int)sizeof(g_state_buf))
        return;

    hex = buf + n;
    for (i = 0; i < nbytes; i++) {
        static const char hx[] = "0123456789abcdef";
        hex[i * 2] = hx[packed[i] >> 4];
        hex[i * 2 + 1] = hx[packed[i] & 15];
    }
    n += nbytes * 2;
    buf[n++] = '\n';
    memcpy(buf + n, "cells=", 6);
    n += 6;
    cells = buf + n;
    for (i = 0; i < total; i++)
        cells[i] = (char)('0' + (g_board.cells[i] & 3));
    n += total;
    buf[n++] = '\n';
    buf[n] = '\0';
    crisp_config_write(path, buf);
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int load_state(void)
{
    static char path[512];
    char *buf = g_state_buf;
    static char hexbuf[256];
    static char cellbuf[800];
    static uint8_t sol[PC_MAX_CELLS];
    int version, mode, world, level, w, h, tsec, total, nbytes, i, hi, lo;

    if (state_path(path, sizeof(path)) != 0)
        return 0;
    if (crisp_config_read_file(path, buf, sizeof(g_state_buf)) <= 0)
        return 0;
    if (crisp_config_buf_get(buf, "version", hexbuf, sizeof(hexbuf)) != 0)
        return 0;
    version = atoi(hexbuf);
    if (version != 1)
        return 0;
    if (!parse_int_buf(buf, "mode", 0, 1, &mode) ||
        !parse_int_buf(buf, "world", -1, PROG_MAX_WORLDS - 1, &world) ||
        !parse_int_buf(buf, "level", -1, PROG_MAX_LEVELS - 1, &level) ||
        !parse_int_buf(buf, "w", 1, PC_MAX_DIM, &w) ||
        !parse_int_buf(buf, "h", 1, PC_MAX_DIM, &h) ||
        !parse_int_buf(buf, "time", 1, PC_TIME_START_SECONDS, &tsec))
        return 0;
    total = w * h;
    nbytes = (total + 7) / 8;
    if (crisp_config_buf_get(buf, "solution", hexbuf, sizeof(hexbuf)) != 0)
        return 0;
    if ((int)strlen(hexbuf) != nbytes * 2)
        return 0;
    if (crisp_config_buf_get(buf, "cells", cellbuf, sizeof(cellbuf)) != 0)
        return 0;
    if ((int)strlen(cellbuf) != total)
        return 0;

    if (mode == 0) {
        const PicrossPuzzle *p = catalog_puzzle(world, level);
        if (!p || (int)p->w != w || (int)p->h != h)
            return 0;
    }

    memset(sol, 0, sizeof(sol));
    for (i = 0; i < total; i++) {
        hi = hex_nibble(hexbuf[(i >> 3) * 2]);
        lo = hex_nibble(hexbuf[(i >> 3) * 2 + 1]);
        if (hi < 0 || lo < 0)
            return 0;
        sol[i] = (uint8_t)((((hi << 4) | lo) >> (i & 7)) & 1);
    }
    for (i = 0; i < total; i++) {
        char c = cellbuf[i];
        if (c < '0' || c > '3')
            return 0;
    }

    pc_board_init_solution(&g_board, w, h, sol);
    init_puzzle_visuals();
    for (i = 0; i < total; i++)
        g_board.cells[i] = (uint8_t)(cellbuf[i] - '0');
    g_board.time_seconds = tsec;
    g_board.is_solved = 0;
    g_board.is_lost = 0;
    g_board.focus = PC_FOCUS_BOARD;
    g_board.cursor_x = 0;
    g_board.cursor_y = 0;
    g_random_mode = mode;
    g_cur_world = world;
    g_cur_level = level;
    g_screen = SCR_PLAY;
    g_overlay = OV_NONE;
    return 1;
}

/* ---- Layout ---- */

static int clue_width_val(int value)
{
    (void)value;
    return 2 * g_clue_w + g_digit_gap;
}

static void add_digit_blit(gfx_blit_batch_t *b, int digit, int x, int y)
{
    if (digit < 0 || digit > 9)
        return;
    gfx_blit_batch_add(b, g_clue_digit_rows[digit][0], g_clue_stride, x, y,
                       g_clue_w, g_clue_h, GFX_BLIT_COPY);
}

static void add_clue_blit(gfx_blit_batch_t *b, int value, int x, int y)
{
    if (value >= 10) {
        add_digit_blit(b, value / 10, x, y);
        add_digit_blit(b, value % 10, x + g_clue_w + g_digit_gap, y);
    } else {
        int off = (clue_width_val(value) - g_clue_w) / 2;
        add_digit_blit(b, value, x + off, y);
    }
}

static void layout_header(const gfx_rect_t *c, PlayLayout *L)
{
    int timer_w = text_w("00:00", g_font_ui);
    int help_w = text_w("HELP", g_font_ui) + 10;
    int menu_w = text_w("MENU", g_font_ui) + 10;
    int tx = c->x + c->w - 6 - timer_w;
    int hx = tx - 6 - help_w;
    int mx = hx - 4 - menu_w;

    L->header.x = c->x;
    L->header.y = c->y;
    L->header.w = c->w;
    L->header.h = HEADER_H;

    L->btn_help.x = (int16_t)hx;
    L->btn_help.y = (int16_t)(c->y + 2);
    L->btn_help.w = (int16_t)help_w;
    L->btn_help.h = 14;

    L->btn_menu.x = (int16_t)mx;
    L->btn_menu.y = (int16_t)(c->y + 2);
    L->btn_menu.w = (int16_t)menu_w;
    L->btn_menu.h = 14;

    L->timer_x = tx;
    L->timer_y = c->y + (HEADER_H - g_font_ui_h) / 2;
}

static void layout_play(const gfx_rect_t *c, PlayLayout *L)
{
    int max_row_w = 0;
    int x, y, max_col_count, board_w, board_h, total_w, total_h, x_block, y_block;
    int play_top, play_h;

    layout_header(c, L);

    L->clue_pitch = g_clue_pitch;

    for (y = 0; y < (int)g_board.height; y++) {
        int count = g_board.row_hint_count[y];
        int w = 0;
        for (x = 0; x < count; x++) {
            w += clue_width_val((int)g_board.row_hints[y][x]);
            if (x + 1 < count)
                w += g_clue_gap;
        }
        if (w > max_row_w)
            max_row_w = w;
    }
    L->row_margin = max_row_w + g_clue_gap + 1;

    max_col_count = g_board.max_col_hints;
    L->col_margin = max_col_count * L->clue_pitch + 2;

    board_w = (int)g_board.width * g_tile;
    board_h = (int)g_board.height * g_tile;
    total_w = L->row_margin + board_w;
    total_h = L->col_margin + board_h;

    x_block = c->x + (c->w - total_w) / 2;
    if (x_block < c->x)
        x_block = c->x;
    play_top = c->y + HEADER_H;
    play_h = c->y + c->h - play_top;
    y_block = play_top + (play_h - total_h) / 2;
    if (y_block < play_top)
        y_block = play_top;

    L->bx = x_block + L->row_margin;
    L->by = y_block + L->col_margin;
    L->bw = board_w;
    L->bh = board_h;

    L->row_hint_rect.x = (int16_t)x_block;
    L->row_hint_rect.y = (int16_t)L->by;
    L->row_hint_rect.w = (int16_t)(L->row_margin - 1);
    L->row_hint_rect.h = (int16_t)board_h;

    L->col_hint_rect.x = (int16_t)L->bx;
    L->col_hint_rect.y = (int16_t)y_block;
    L->col_hint_rect.w = (int16_t)board_w;
    L->col_hint_rect.h = (int16_t)(L->col_margin - 1);

    L->board_rect.x = (int16_t)L->bx;
    L->board_rect.y = (int16_t)L->by;
    L->board_rect.w = (int16_t)board_w;
    L->board_rect.h = (int16_t)board_h;
}

static void list_geometry(const gfx_rect_t *c, int count, int *x, int *y, int *w,
                          int *row_h, int *rows)
{
    int max_rows;
    int top = c->y + 64;
    int bottom = c->y + c->h - 34;
    max_rows = (bottom - top) / LIST_ROW_H;
    if (max_rows < 1)
        max_rows = 1;
    *x = c->x + 88;
    *y = top;
    *w = c->w - 176;
    *row_h = LIST_ROW_H;
    *rows = count < max_rows ? count : max_rows;
    if (*rows < 1)
        *rows = 1;
}

static void clamp_list_top(int count, int sel)
{
    int x, y, w, row_h, rows;
    gfx_rect_t c;
    if (g_win < 0 || ui_win_content(g_win, &c) != 0)
        return;
    list_geometry(&c, count, &x, &y, &w, &row_h, &rows);
    if (sel < g_list_top)
        g_list_top = sel;
    if (sel >= g_list_top + rows)
        g_list_top = sel - rows + 1;
    if (g_list_top > count - rows)
        g_list_top = count - rows;
    if (g_list_top < 0)
        g_list_top = 0;
}

static void back_rect(const gfx_rect_t *c, gfx_rect_t *r)
{
    r->x = (int16_t)(c->x + 10);
    r->y = (int16_t)(c->y + c->h - 28);
    r->w = 54;
    r->h = 18;
}

static void overlay_compute(const gfx_rect_t *c, OverlayLayout *L)
{
    int pw = 300, ph = 96;

    L->nbtns = 0;
    for (int i = 0; i < 4; i++) {
        L->btns[i].x = L->btns[i].y = L->btns[i].w = L->btns[i].h = 0;
        L->labels[i] = NULL;
    }
    if (g_overlay == OV_NONE)
        return;

    if (g_overlay == OV_PAUSE) {
        L->labels[0] = "Resume";
        L->labels[1] = "Restart";
        L->labels[2] = "Help";
        L->labels[3] = "Main Menu";
        L->nbtns = 4;
        pw = 336;
        ph = 108;
    } else if (g_overlay == OV_HELP) {
        L->labels[0] = "Close";
        L->nbtns = 1;
        pw = 456;
        ph = 276;
    } else {
        L->labels[0] = "Continue";
        L->nbtns = 1;
        pw = 330;
        ph = 110;
    }

    L->panel.x = (int16_t)(c->x + (c->w - pw) / 2);
    L->panel.y = (int16_t)(c->y + (c->h - ph) / 2);
    L->panel.w = (int16_t)pw;
    L->panel.h = (int16_t)ph;

    {
        int total = 0, i, bx, bw[4];
        int gap = 5;
        for (i = 0; i < L->nbtns; i++) {
            bw[i] = text_w(L->labels[i], g_font_body) + 16;
            total += bw[i];
            if (i)
                total += gap;
        }
        if (L->nbtns == 1) {
            bx = L->panel.x + L->panel.w - 12 - bw[0];
        } else {
            bx = L->panel.x + (L->panel.w - total) / 2;
        }
        for (i = 0; i < L->nbtns; i++) {
            L->btns[i].x = (int16_t)bx;
            L->btns[i].y = (int16_t)(L->panel.y + L->panel.h - 12 - 20);
            L->btns[i].w = (int16_t)bw[i];
            L->btns[i].h = 20;
            bx += bw[i] + gap;
        }
    }
}

/* ---- Drawing ---- */

static void draw_small_button(const gfx_rect_t *r, const char *label, int pressed)
{
    gfx_rect_t rr = *r;
    int tw = text_w(label, g_font_ui);
    int x = r->x + (r->w - tw) / 2;
    int y = r->y + (r->h - g_font_ui_h) / 2;

    gfx_fill_rect(&rr, GFX_PAT_WHITE);
    gfx_frame_rect(&rr);
    gfx_draw_text_ex(x, y, label, -1, g_font_ui, GFX_TEXT_NORMAL);
    if (pressed)
        gfx_invert_rect(&rr);
}

static void paint_header(const gfx_rect_t *c, const PlayLayout *L)
{
    char buf[64];
    char timebuf[16];
    int y;

    gfx_fill_rect(&L->header, GFX_PAT_WHITE);
    gfx_hline(c->x, c->y + HEADER_H - 1, c->w);

    snprintf(buf, sizeof(buf), "%s  %dx%d",
             current_puzzle_name(), (int)g_board.width, (int)g_board.height);
    y = c->y + (HEADER_H - g_font_ui_h) / 2;
    gfx_draw_text_ex(c->x + 8, y, buf, -1, g_font_ui, GFX_TEXT_NORMAL);

    draw_small_button(&L->btn_menu, "MENU", g_pressed_btn == 0);
    draw_small_button(&L->btn_help, "HELP", g_pressed_btn == 1);

    format_time(timebuf, sizeof(timebuf), g_board.time_seconds);
    gfx_draw_text_ex(L->timer_x, L->timer_y, timebuf, -1, g_font_ui, GFX_TEXT_NORMAL);
}

static void clue_rect_for(const PicrossBoard *b, int side, int line, int slot,
                          const PlayLayout *L, gfx_rect_t *out)
{
    int tw, x, y, count;

    if (side == PC_HINT_ROW) {
        count = b->row_hint_count[line];
        tw = clue_width_val((int)b->row_hints[line][slot]);
        /* Sum widths of clues to the right of this slot. */
        x = L->bx - g_clue_gap;
        for (int i = count - 1; i > slot; i--)
            x -= clue_width_val((int)b->row_hints[line][i]) + g_clue_gap;
        x -= tw;
        y = L->by + line * g_tile + (g_tile - g_clue_h) / 2;
        out->x = (int16_t)x;
        out->y = (int16_t)y;
        out->w = (int16_t)tw;
        out->h = (int16_t)g_clue_h;
    } else {
        count = b->col_hint_count[line];
        tw = clue_width_val((int)b->col_hints[line][slot]);
        x = L->bx + line * g_tile + (g_tile - tw) / 2;
        y = L->by - 2 - (count - slot) * g_clue_pitch +
            (g_clue_pitch - g_clue_h);
        out->x = (int16_t)x;
        out->y = (int16_t)y;
        out->w = (int16_t)tw;
        out->h = (int16_t)g_clue_h;
    }
}

static void paint_hints_base(const PicrossBoard *b, const PlayLayout *L)
{
    int x, y, i;

    gfx_blit_batch_reset(&g_blits);
    for (y = 0; y < (int)b->height; y++) {
        int count = b->row_hint_count[y];
        int tx = L->bx - g_clue_gap;
        for (i = count - 1; i >= 0; i--) {
            int v = (int)b->row_hints[y][i];
            int tw = clue_width_val(v);
            tx -= tw;
            add_clue_blit(&g_blits, v, tx,
                          L->by + y * g_tile + (g_tile - g_clue_h) / 2);
            tx -= g_clue_gap;
        }
    }
    for (x = 0; x < (int)b->width; x++) {
        int count = b->col_hint_count[x];
        for (i = 0; i < count; i++) {
            int v = (int)b->col_hints[x][i];
            int tw = clue_width_val(v);
            int tx = L->bx + x * g_tile + (g_tile - tw) / 2;
            int ty = L->by - 2 - (count - i) * g_clue_pitch +
                     (g_clue_pitch - g_clue_h);
            add_clue_blit(&g_blits, v, tx, ty);
        }
    }
    gfx_blit_batch_flush(&g_blits);
}

static void toggle_hint_mark_xor(const PicrossBoard *b, const PlayLayout *L,
                                 int side, int line, int slot)
{
    unsigned char dither[MAX_CLUE_H][4];
    gfx_rect_t cr;
    int w, h, x, y;
    int value, nd, d, off;

    value = (side == PC_HINT_ROW) ? (int)b->row_hints[line][slot]
                                  : (int)b->col_hints[line][slot];
    clue_rect_for(b, side, line, slot, L, &cr);
    w = (int)cr.w;
    h = (int)cr.h;
    if (w <= 0 || h <= 0 || w > 32 || h > MAX_CLUE_H)
        return;

    /* Light 25% dot dither over the clue box, excluding the digit strokes
     * themselves so the original number stays solid black. */
    memset(dither, 0, sizeof(dither));
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            if ((x & 1) == 0 && (y & 1) == 0)
                dither[y][x >> 3] |= (unsigned char)(1 << (7 - (x & 7)));
        }
    }

    nd = value >= 10 ? 2 : 1;
    for (d = 0; d < nd; d++) {
        int digit = (nd == 2) ? (d == 0 ? value / 10 : value % 10) : value;
        if (nd == 1)
            off = (w - g_clue_w) / 2;
        else
            off = (d == 0) ? 0 : (g_clue_w + g_digit_gap);
        if (digit < 0 || digit > 9)
            continue;
        for (y = 0; y < g_clue_h && y < h; y++) {
            for (x = 0; x < g_clue_w && off + x < w; x++) {
                if (g_clue_digit_rows[digit][y][x >> 3] &
                    (unsigned char)(1 << (7 - (x & 7)))) {
                    dither[y][(off + x) >> 3] &=
                        (unsigned char)~(1 << (7 - ((off + x) & 7)));
                }
            }
        }
    }

    gfx_blit_batch_reset(&g_blits);
    gfx_blit_batch_add(&g_blits, &dither[0][0], 4, cr.x, cr.y, w, h,
                       GFX_BLIT_XOR);
    gfx_blit_batch_flush(&g_blits);
}

static void toggle_all_hint_marks_xor(const PicrossBoard *b, const PlayLayout *L)
{
    int x, y, i;
    for (y = 0; y < (int)b->height; y++)
        for (i = 0; i < b->row_hint_count[y]; i++)
            if (b->row_marked[y][i])
                toggle_hint_mark_xor(b, L, PC_HINT_ROW, y, i);
    for (x = 0; x < (int)b->width; x++)
        for (i = 0; i < b->col_hint_count[x]; i++)
            if (b->col_marked[x][i])
                toggle_hint_mark_xor(b, L, PC_HINT_COL, x, i);
}

static void cursor_snap(CursorSnap *s)
{
    s->focus = g_board.focus;
    s->cursor_x = g_board.cursor_x;
    s->cursor_y = g_board.cursor_y;
    s->hint_side = g_board.hint_side;
    s->hint_line = g_board.hint_line;
    s->hint_depth = g_board.hint_depth;
}

static int clue_slot_for_snap(const PicrossBoard *b, const CursorSnap *s)
{
    int count;
    if (s->focus != PC_FOCUS_HINT)
        return -1;
    count = (s->hint_side == PC_HINT_ROW) ? b->row_hint_count[s->hint_line]
                                         : b->col_hint_count[s->hint_line];
    if (count < 1)
        count = 1;
    if (s->hint_depth >= count)
        return count - 1;
    return count - 1 - s->hint_depth;
}

static void invert_rect_xy(int x, int y, int w, int h)
{
    gfx_rect_t r;
    r.x = (int16_t)x;
    r.y = (int16_t)y;
    r.w = (int16_t)w;
    r.h = (int16_t)h;
    gfx_invert_rect(&r);
}

static void invert_cell_rect(const PlayLayout *L, int x, int y)
{
    invert_rect_xy(L->bx + x * g_tile, L->by + y * g_tile, g_tile, g_tile);
}

static void invert_row_band(const PlayLayout *L, int row)
{
    invert_rect_xy(L->row_hint_rect.x, L->by + row * g_tile,
                   L->row_hint_rect.w, g_tile);
}

static void invert_col_band(const PlayLayout *L, int col)
{
    invert_rect_xy(L->bx + col * g_tile, L->col_hint_rect.y,
                   g_tile, L->col_hint_rect.h);
}

static const unsigned char *inverted_cell_sprite(uint8_t st)
{
    int n = g_tile * g_tile_stride;
    int i;
    if (st > 3)
        st = PC_CELL_EMPTY;
    for (i = 0; i < n; i++)
        g_cell_inv_bits[i] = (unsigned char)~g_cell_bits[st][i];
    return g_cell_inv_bits;
}

static int snap_focus_rect(const PicrossBoard *b, const PlayLayout *L,
                           const CursorSnap *s, gfx_rect_t *out)
{
    int slot, pad;
    if (s->focus != PC_FOCUS_HINT)
        return 0;
    slot = clue_slot_for_snap(b, s);
    if (slot < 0)
        return 0;
    pad = g_tile >= 24 ? 2 : 1;
    clue_rect_for(b, s->hint_side, s->hint_line, slot, L, out);
    out->x = (int16_t)(out->x - pad);
    out->y = (int16_t)(out->y - pad);
    out->w = (int16_t)(out->w + 2 * pad);
    out->h = (int16_t)(out->h + 2 * pad);
    return 1;
}

/* Apply the current highlight/focus/cursor overlay once on a full repaint. */
static void toggle_cursor_overlays(const PicrossBoard *b, const PlayLayout *L,
                                   const CursorSnap *s)
{
    gfx_rect_t fr;
    int active_row = (s->focus == PC_FOCUS_HINT && s->hint_side == PC_HINT_ROW)
                         ? s->hint_line : s->cursor_y;
    int active_col = (s->focus == PC_FOCUS_HINT && s->hint_side == PC_HINT_COL)
                         ? s->hint_line : s->cursor_x;
    invert_row_band(L, active_row);
    invert_col_band(L, active_col);
    if (snap_focus_rect(b, L, s, &fr))
        gfx_invert_rect(&fr);
    else
        invert_cell_rect(L, s->cursor_x, s->cursor_y);
}

/* Toggle only the highlight/focus pieces that differ between cursor states. */
static void apply_focus_diff(const PicrossBoard *b, const PlayLayout *L,
                             const CursorSnap *old, const CursorSnap *cur)
{
    gfx_rect_t old_fr, new_fr;
    int old_row = (old->focus == PC_FOCUS_HINT && old->hint_side == PC_HINT_ROW)
                      ? old->hint_line : old->cursor_y;
    int new_row = (cur->focus == PC_FOCUS_HINT && cur->hint_side == PC_HINT_ROW)
                      ? cur->hint_line : cur->cursor_y;
    int old_col = (old->focus == PC_FOCUS_HINT && old->hint_side == PC_HINT_COL)
                      ? old->hint_line : old->cursor_x;
    int new_col = (cur->focus == PC_FOCUS_HINT && cur->hint_side == PC_HINT_COL)
                      ? cur->hint_line : cur->cursor_x;
    int old_fv = snap_focus_rect(b, L, old, &old_fr);
    int new_fv = snap_focus_rect(b, L, cur, &new_fr);

    if (old_row != new_row) {
        invert_row_band(L, old_row);
        invert_row_band(L, new_row);
    }
    if (old_col != new_col) {
        invert_col_band(L, old_col);
        invert_col_band(L, new_col);
    }
    if (old_fv && new_fv &&
        old_fr.x == new_fr.x && old_fr.y == new_fr.y &&
        old_fr.w == new_fr.w && old_fr.h == new_fr.h)
        return;
    if (old_fv)
        gfx_invert_rect(&old_fr);
    if (new_fv)
        gfx_invert_rect(&new_fr);
}

static void restore_cell_edges(const PicrossBoard *b, const PlayLayout *L,
                               int x, int y)
{
    int px = L->bx + x * g_tile;
    int py = L->by + y * g_tile;
    if (x == 0 || (x % 5) == 0)
        gfx_vline(px, py, g_tile);
    if (y == 0 || (y % 5) == 0)
        gfx_hline(px, py, g_tile);
    if (x == (int)b->width - 1)
        gfx_vline(L->bx + L->bw - 1, py, g_tile);
    if (y == (int)b->height - 1)
        gfx_hline(px, L->by + L->bh - 1, g_tile);
}

static void paint_board_base(const PicrossBoard *b, const PlayLayout *L)
{
    int x, y;

    gfx_blit_batch_reset(&g_blits);
    for (y = 0; y < (int)b->height; y++) {
        for (x = 0; x < (int)b->width; x++) {
            int idx = y * (int)b->width + x;
            uint8_t st = b->cells[idx];
            if (st > 3)
                st = PC_CELL_EMPTY;
            gfx_blit_batch_add(&g_blits, g_cell_bits[st], g_tile_stride,
                               L->bx + x * g_tile, L->by + y * g_tile,
                               g_tile, g_tile, GFX_BLIT_COPY);
        }
    }
    gfx_blit_batch_flush(&g_blits);

    for (x = 5; x < (int)b->width; x += 5)
        gfx_vline(L->bx + x * g_tile, L->by, L->bh + 1);
    for (y = 5; y < (int)b->height; y += 5)
        gfx_hline(L->bx, L->by + y * g_tile, L->bw + 1);
    gfx_frame_rect(&L->board_rect);
}

static void add_cell_tile_blit(const PlayLayout *L, int x, int y,
                               uint8_t st, int inverted)
{
    const unsigned char *src = inverted ? inverted_cell_sprite(st) : g_cell_bits[st];
    gfx_blit_batch_add(&g_blits, src, g_tile_stride,
                       L->bx + x * g_tile, L->by + y * g_tile,
                       g_tile, g_tile, GFX_BLIT_COPY);
}

static void paint_play(const gfx_rect_t *c)
{
    PlayLayout L;
    CursorSnap cur;

    if (!get_play_layout(&L))
        layout_play(c, &L);
    paint_header(c, &L);
    paint_hints_base(&g_board, &L);
    toggle_all_hint_marks_xor(&g_board, &L);
    paint_board_base(&g_board, &L);
    cursor_snap(&cur);
    toggle_cursor_overlays(&g_board, &L, &cur);
}

static int get_play_layout(PlayLayout *L)
{
    if (g_win < 0 || g_content.w <= 0 || g_content.h <= 0)
        return 0;
    if (!g_play_layout_valid) {
        layout_play(&g_content, &g_play_layout);
        g_play_layout_valid = 1;
    }
    *L = g_play_layout;
    return 1;
}

static void paint_timer_only(const PlayLayout *L)
{
    char timebuf[16];
    gfx_rect_t r;
    int tw = text_w("00:00", g_font_ui);

    r.x = (int16_t)(L->timer_x - 1);
    r.y = (int16_t)(L->header.y + 1);
    r.w = (int16_t)(tw + 2);
    r.h = HEADER_H - 2;
    gfx_fill_rect(&r, GFX_PAT_WHITE);
    format_time(timebuf, sizeof(timebuf), g_board.time_seconds);
    gfx_draw_text_ex(L->timer_x, L->timer_y, timebuf, -1, g_font_ui, GFX_TEXT_NORMAL);
}

static void fast_header_repaint(void)
{
    PlayLayout L;
    if (!get_play_layout(&L))
        return;
    if (ui_win_begin_scroll(g_win) != 0) {
        invalidate_all();
        return;
    }
    paint_header(&g_content, &L);
    ui_win_end_draw();
}

static void fast_timer_repaint(void)
{
    PlayLayout L;
    if (!get_play_layout(&L))
        return;
    if (ui_win_begin_scroll(g_win) != 0) {
        invalidate_all();
        return;
    }
    paint_timer_only(&L);
    ui_win_end_draw();
}

/* Apply a play change in one in-place transaction: blit old/new cursor
 * sprites (plus a changed cell if any), toggle clue mark/timer/focus. */
static void fast_play_commit(const PlayLayout *L, const CursorSnap *old,
                             int cell_idx, int mark_side, int mark_line,
                             int mark_slot, int timer_changed)
{
    CursorSnap cur;
    int old_cv, new_cv, old_idx, new_idx;
    int xs[3], ys[3], nlist = 0;
    int i;

    cursor_snap(&cur);
    old_cv = old->focus == PC_FOCUS_BOARD;
    new_cv = cur.focus == PC_FOCUS_BOARD;
    old_idx = (int)old->cursor_y * (int)g_board.width + old->cursor_x;
    new_idx = (int)cur.cursor_y * (int)g_board.width + cur.cursor_x;

    if (cell_idx < 0 && mark_slot < 0 && !timer_changed &&
        old->focus == cur.focus &&
        old->cursor_x == cur.cursor_x && old->cursor_y == cur.cursor_y &&
        old->hint_side == cur.hint_side && old->hint_line == cur.hint_line &&
        old->hint_depth == cur.hint_depth)
        return;

    if (ui_win_begin_scroll(g_win) != 0) {
        invalidate_all();
        return;
    }

    gfx_blit_batch_reset(&g_blits);
    if (old_cv && !(cell_idx >= 0 && old_idx == cell_idx) &&
        !(new_cv && new_idx == old_idx && cell_idx < 0)) {
        uint8_t st = g_board.cells[old_idx];
        if (st > 3) st = PC_CELL_EMPTY;
        add_cell_tile_blit(L, old->cursor_x, old->cursor_y, st, 0);
        xs[nlist] = old->cursor_x;
        ys[nlist] = old->cursor_y;
        nlist++;
    }
    if (cell_idx >= 0) {
        int cx = cell_idx % (int)g_board.width;
        int cy = cell_idx / (int)g_board.width;
        uint8_t st = g_board.cells[cell_idx];
        int inv = new_cv && new_idx == cell_idx;
        if (st > 3) st = PC_CELL_EMPTY;
        add_cell_tile_blit(L, cx, cy, st, inv);
        xs[nlist] = cx;
        ys[nlist] = cy;
        nlist++;
    }
    if (new_cv && new_idx != cell_idx &&
        !(old_cv && old_idx == new_idx && cell_idx < 0)) {
        uint8_t st = g_board.cells[new_idx];
        if (st > 3) st = PC_CELL_EMPTY;
        add_cell_tile_blit(L, cur.cursor_x, cur.cursor_y, st, 1);
        xs[nlist] = cur.cursor_x;
        ys[nlist] = cur.cursor_y;
        nlist++;
    }
    if (g_blits.count)
        gfx_blit_batch_flush(&g_blits);
    for (i = 0; i < nlist; i++)
        restore_cell_edges(&g_board, L, xs[i], ys[i]);

    if (mark_side >= 0 && mark_slot >= 0)
        toggle_hint_mark_xor(&g_board, L, mark_side, mark_line, mark_slot);
    if (timer_changed)
        paint_timer_only(L);
    apply_focus_diff(&g_board, L, old, &cur);
    ui_win_end_draw();
}

static void paint_menu_title(const gfx_rect_t *c, const char *title, const char *sub)
{
    gfx_rect_t r;
    r.x = c->x;
    r.y = (int16_t)(c->y + 18);
    r.w = (int16_t)c->w;
    r.h = (int16_t)(g_font_title_h + 2);
    draw_text_center(&r, title, g_font_title, g_font_title_h, GFX_TEXT_BOLD);
    if (sub && sub[0]) {
        r.y = (int16_t)(c->y + 40);
        r.h = (int16_t)g_font_ui_h;
        draw_text_center(&r, sub, g_font_ui, g_font_ui_h, GFX_TEXT_NORMAL);
    }
}

static void paint_list_row(const gfx_rect_t *box, int row, const char *left,
                           const char *right, int selected, int x, int y, int w,
                           int row_h)
{
    gfx_rect_t rr;
    int th = g_font_body_h;
    int ty = y + row * row_h + (row_h - th) / 2;

    rr.x = (int16_t)(x + 1);
    rr.y = (int16_t)(y + row * row_h + 1);
    rr.w = (int16_t)(w - 2);
    rr.h = (int16_t)(row_h - 2);

    if (selected) {
        gfx_fill_rect(&rr, GFX_PAT_BLACK);
        gfx_draw_text_ex(x + 10, ty, left, -1, g_font_body, GFX_TEXT_INVERT);
        if (right && right[0]) {
            int tw = text_w(right, g_font_body);
            gfx_draw_text_ex(x + w - 10 - tw, ty, right, -1, g_font_body, GFX_TEXT_INVERT);
        }
    } else {
        gfx_fill_rect(&rr, GFX_PAT_WHITE);
        gfx_draw_text_ex(x + 10, ty, left, -1, g_font_body, GFX_TEXT_NORMAL);
        if (right && right[0]) {
            int tw = text_w(right, g_font_body);
            gfx_draw_text_ex(x + w - 10 - tw, ty, right, -1, g_font_body, GFX_TEXT_NORMAL);
        }
    }
    (void)box;
}

static void paint_back_button(const gfx_rect_t *c)
{
    gfx_rect_t br;
    back_rect(c, &br);
    ui_draw_button(&br, "Back", g_pressed_back ? UI_BUTTON_PRESSED : 0);
}

static void paint_footer_hint(const gfx_rect_t *c, const char *hint)
{
    gfx_rect_t r;
    r.x = c->x + 70;
    r.y = (int16_t)(c->y + c->h - 24);
    r.w = (int16_t)(c->w - 80);
    r.h = (int16_t)g_font_ui_h;
    draw_text_center(&r, hint, g_font_ui, g_font_ui_h, GFX_TEXT_NORMAL);
}

static char *size_label(int sz, char *buf, size_t cap)
{
    snprintf(buf, cap, "%dx%d", sz, sz);
    return buf;
}

static void paint_main_menu(const gfx_rect_t *c)
{
    int x, y, w, row_h, rows, i;
    gfx_rect_t box;
    char sub[64];
    int total_solved = 0;

    for (int wi = 0; wi < PC_WORLD_COUNT && wi < PROG_MAX_WORLDS; wi++)
        for (int li = 0; li < (int)pc_worlds[wi].count && li < PROG_MAX_LEVELS; li++)
            if (g_best[wi][li] > 0)
                total_solved++;

    {
        int total = 0;
        for (int wi = 0; wi < PC_WORLD_COUNT; wi++)
            total += (int)pc_worlds[wi].count;
        snprintf(sub, sizeof(sub), "%d worlds  -  %d puzzles  -  %d solved",
                 PC_WORLD_COUNT, total, total_solved);
    }
    paint_menu_title(c, "the crisp picross", sub);

    clamp_list_top(MAIN_COUNT, g_main_sel);
    list_geometry(c, MAIN_COUNT, &x, &y, &w, &row_h, &rows);
    box.x = (int16_t)(x - 1);
    box.y = (int16_t)(y - 1);
    box.w = (int16_t)(w + 2);
    box.h = (int16_t)(rows * row_h + 2);
    gfx_fill_rect(&box, GFX_PAT_WHITE);
    gfx_frame_rect(&box);
    for (i = 0; i < rows; i++) {
        int idx = g_list_top + i;
        paint_list_row(&box, i, g_main_items[idx], NULL,
                       idx == g_main_sel, x, y, w, row_h);
    }
    paint_footer_hint(c, "UP/DOWN SELECT   ENTER OPEN");
}

static void paint_world_select(const gfx_rect_t *c)
{
    int x, y, w, row_h, rows, i;
    gfx_rect_t box;
    char sub[64];

    snprintf(sub, sizeof(sub), "choose a world to solve");
    paint_menu_title(c, "SELECT WORLD", sub);
    clamp_list_top(PC_WORLD_COUNT, g_world_sel);
    list_geometry(c, PC_WORLD_COUNT, &x, &y, &w, &row_h, &rows);
    box.x = (int16_t)(x - 1);
    box.y = (int16_t)(y - 1);
    box.w = (int16_t)(w + 2);
    box.h = (int16_t)(rows * row_h + 2);
    gfx_fill_rect(&box, GFX_PAT_WHITE);
    gfx_frame_rect(&box);
    for (i = 0; i < rows; i++) {
        int idx = g_list_top + i;
        int solved = 0;
        char right[32];
        int count = (int)pc_worlds[idx].count;
        for (int li = 0; li < count && li < PROG_MAX_LEVELS; li++)
            if (g_best[idx][li] > 0)
                solved++;
        snprintf(right, sizeof(right), "%d/%d", solved, count);
        paint_list_row(&box, i, pc_worlds[idx].name, right,
                       idx == g_world_sel, x, y, w, row_h);
    }
    paint_back_button(c);
    paint_footer_hint(c, "ESC BACK");
}

static void paint_level_select(const gfx_rect_t *c)
{
    int x, y, w, row_h, rows, i;
    gfx_rect_t box;
    const PicrossWorld *world = &pc_worlds[g_world_sel];
    char sub[64];

    snprintf(sub, sizeof(sub), "%d puzzles", (int)world->count);
    paint_menu_title(c, world->name, sub);
    clamp_list_top((int)world->count, g_level_sel);
    list_geometry(c, (int)world->count, &x, &y, &w, &row_h, &rows);
    box.x = (int16_t)(x - 1);
    box.y = (int16_t)(y - 1);
    box.w = (int16_t)(w + 2);
    box.h = (int16_t)(rows * row_h + 2);
    gfx_fill_rect(&box, GFX_PAT_WHITE);
    gfx_frame_rect(&box);
    for (i = 0; i < rows; i++) {
        int idx = g_list_top + i;
        const PicrossPuzzle *p = &world->levels[idx];
        char right[32];
        if (world_has_progress_slot(g_world_sel, idx) &&
            g_best[g_world_sel][idx] > 0) {
            char tb[16];
            format_elapsed(tb, sizeof(tb), (int)g_best[g_world_sel][idx] - 1);
            snprintf(right, sizeof(right), "SOLVED %s", tb);
        } else {
            snprintf(right, sizeof(right), "%ux%u", (unsigned)p->w, (unsigned)p->h);
        }
        paint_list_row(&box, i, p->name, right,
                       idx == g_level_sel, x, y, w, row_h);
    }
    paint_back_button(c);
    paint_footer_hint(c, "ESC BACK");
}

static void paint_size_select(const gfx_rect_t *c)
{
    int x, y, w, row_h, rows, i;
    gfx_rect_t box;

    paint_menu_title(c, "RANDOM PUZZLE", "choose a board size  -  55% filled");
    clamp_list_top(SIZE_COUNT, g_size_sel);
    list_geometry(c, SIZE_COUNT, &x, &y, &w, &row_h, &rows);
    box.x = (int16_t)(x - 1);
    box.y = (int16_t)(y - 1);
    box.w = (int16_t)(w + 2);
    box.h = (int16_t)(rows * row_h + 2);
    gfx_fill_rect(&box, GFX_PAT_WHITE);
    gfx_frame_rect(&box);
    for (i = 0; i < rows; i++) {
        int idx = g_list_top + i;
        char lab[16], right[16];
        size_label(g_sizes[idx], lab, sizeof(lab));
        snprintf(right, sizeof(right), "%d cells", g_sizes[idx] * g_sizes[idx]);
        paint_list_row(&box, i, lab, right, idx == g_size_sel, x, y, w, row_h);
    }
    paint_back_button(c);
    paint_footer_hint(c, "ESC BACK");
}

static void paint_overlay(const gfx_rect_t *c)
{
    OverlayLayout L;
    int i;

    if (g_overlay == OV_NONE)
        return;
    overlay_compute(c, &L);
    gfx_fill_rect(&L.panel, GFX_PAT_WHITE);
    gfx_box(&L.panel, GFX_BOX_DOUBLE, GFX_PAT_WHITE);

    if (g_overlay == OV_PAUSE) {
        gfx_rect_t r = L.panel;
        r.x = (int16_t)(L.panel.x + 12);
        r.y = (int16_t)(L.panel.y + 12);
        r.w = (int16_t)(L.panel.w - 24);
        r.h = (int16_t)(g_font_title_h + 2);
        draw_text_center(&r, "PAUSED", g_font_title, g_font_title_h, GFX_TEXT_BOLD);
        r.y = (int16_t)(L.panel.y + 38);
        r.h = (int16_t)g_font_body_h;
        draw_text_center(&r, current_puzzle_name(), g_font_body, g_font_body_h,
                         GFX_TEXT_NORMAL);
        r.y = (int16_t)(L.panel.y + 56);
        r.h = (int16_t)g_font_ui_h;
        draw_text_center(&r, "The clock is stopped.", g_font_ui, g_font_ui_h,
                         GFX_TEXT_NORMAL);
    } else if (g_overlay == OV_HELP) {
        int x0 = L.panel.x + 20;
        int y0 = L.panel.y + 12;
        int inner_w = L.panel.w - 40;
        gfx_rect_t r;
        static const char *const labels[] = {
            "Chisel", "Mark X", "Move", "Cross out clue", "Pause"
        };
        static const char *const actions[] = {
            "Left-click or Space",
            "Right-click or X",
            "Arrow keys",
            "Click clue or Space",
            "Esc or MENU button"
        };
        static const char *const rules[] = {
            "Fill every square that matches the clue numbers.",
            "A wrong chisel is permanent and costs 1:30.",
            "Clear the board before the clock reaches 0:00."
        };
        int j;

        r.x = (int16_t)x0;
        r.y = (int16_t)y0;
        r.w = (int16_t)inner_w;
        r.h = (int16_t)(g_font_title_h + 2);
        draw_text_center(&r, "HOW TO PLAY", g_font_title, g_font_title_h, GFX_TEXT_BOLD);
        gfx_hline(x0, y0 + 28, inner_w);

        gfx_draw_text_ex(x0, y0 + 38, "CONTROLS", -1, g_font_body, GFX_TEXT_BOLD);
        for (j = 0; j < (int)(sizeof(labels) / sizeof(labels[0])); j++) {
            int ry = y0 + 56 + j * 16;
            gfx_draw_text_ex(x0 + 4, ry, labels[j], -1, g_font_body, GFX_TEXT_BOLD);
            gfx_draw_text_ex(x0 + 132, ry, actions[j], -1, g_font_body, GFX_TEXT_NORMAL);
        }

        gfx_hline(x0, y0 + 142, inner_w);
        gfx_draw_text_ex(x0, y0 + 152, "RULES", -1, g_font_body, GFX_TEXT_BOLD);
        for (j = 0; j < (int)(sizeof(rules) / sizeof(rules[0])); j++) {
            gfx_draw_text_ex(x0 + 4, y0 + 170 + j * 16, rules[j], -1,
                             g_font_body, GFX_TEXT_NORMAL);
        }
    } else if (g_overlay == OV_WIN) {
        gfx_rect_t r = L.panel;
        char tb[16];
        char line[64];
        r.x = (int16_t)(L.panel.x + 12);
        r.y = (int16_t)(L.panel.y + 12);
        r.w = (int16_t)(L.panel.w - 24);
        r.h = (int16_t)(g_font_title_h + 2);
        draw_text_center(&r, "CLEAR!", g_font_title, g_font_title_h, GFX_TEXT_BOLD);
        format_elapsed(tb, sizeof(tb), PC_TIME_START_SECONDS - g_board.time_seconds);
        snprintf(line, sizeof(line), "%s  -  %s", current_puzzle_name(), tb);
        r.y = (int16_t)(L.panel.y + 40);
        r.h = (int16_t)g_font_body_h;
        draw_text_center(&r, line, g_font_body, g_font_body_h, GFX_TEXT_NORMAL);
        r.y = (int16_t)(L.panel.y + 58);
        r.h = (int16_t)g_font_ui_h;
        draw_text_center(&r, "Every square is filled.", g_font_ui, g_font_ui_h,
                         GFX_TEXT_NORMAL);
    } else { /* OV_LOSE */
        gfx_rect_t r = L.panel;
        r.x = (int16_t)(L.panel.x + 12);
        r.y = (int16_t)(L.panel.y + 12);
        r.w = (int16_t)(L.panel.w - 24);
        r.h = (int16_t)(g_font_title_h + 2);
        draw_text_center(&r, "TIME UP", g_font_title, g_font_title_h, GFX_TEXT_BOLD);
        r.y = (int16_t)(L.panel.y + 44);
        r.h = (int16_t)g_font_body_h;
        draw_text_center(&r, current_puzzle_name(), g_font_body, g_font_body_h,
                         GFX_TEXT_NORMAL);
        r.y = (int16_t)(L.panel.y + 62);
        r.h = (int16_t)g_font_ui_h;
        draw_text_center(&r, "Out of time.", g_font_ui, g_font_ui_h, GFX_TEXT_NORMAL);
    }

    for (i = 0; i < L.nbtns; i++) {
        uint32_t flags = 0;
        if (i == 0)
            flags |= UI_BUTTON_DEFAULT;
        if (g_pressed_overlay == i)
            flags |= UI_BUTTON_PRESSED;
        ui_draw_button(&L.btns[i], L.labels[i], flags);
    }
}

static void paint(void)
{
    gfx_rect_t c;

    if (g_win < 0)
        return;
    if (ui_win_begin_draw(g_win) != 0) {
        g_need_draw = 0;
        return;
    }
    do {
        if (ui_win_content(g_win, &c) != 0)
            break;
        gfx_fill_rect(&c, GFX_PAT_WHITE);
        switch (g_screen) {
        case SCR_PLAY:
            paint_play(&c);
            break;
        case SCR_WORLD:
            paint_world_select(&c);
            break;
        case SCR_LEVEL:
            paint_level_select(&c);
            break;
        case SCR_SIZE:
            paint_size_select(&c);
            break;
        case SCR_MENU:
        default:
            paint_main_menu(&c);
            break;
        }
        if (g_overlay != OV_NONE)
            paint_overlay(&c);
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
    g_need_draw = 0;
}

/* ---- Timer ---- */

static void stop_timer(void)
{
    if (g_timer_running) {
        g_timer_running = 0;
        if (g_win >= 0)
            ui_timer_cancel(g_win, TIMER_TICK);
    }
}

static int timer_should_run(void)
{
    return g_screen == SCR_PLAY && g_overlay == OV_NONE &&
           !g_board.is_solved && !g_board.is_lost;
}

static void sync_timer(void)
{
    if (timer_should_run()) {
        if (!g_timer_running) {
            g_timer_running = 1;
            ui_timer_set(g_win, TIMER_TICK, 1000);
        }
    } else {
        stop_timer();
    }
}

static void stop_key_repeat(void)
{
    if (g_repeat_active) {
        g_repeat_active = 0;
        if (g_win >= 0)
            ui_timer_cancel(g_win, REPEAT_TIMER_ID);
    }
}

static void start_key_repeat(uint16_t key)
{
    if (g_win < 0)
        return;
    g_repeat_key = key;
    g_repeat_active = 1;
    ui_timer_set(g_win, REPEAT_TIMER_ID, REPEAT_DELAY_MS);
}

/* ---- Game/progress transitions ---- */

static void record_win(void)
{
    int elapsed;
    if (g_random_mode)
        return;
    if (!world_has_progress_slot(g_cur_world, g_cur_level))
        return;
    if (g_cur_world >= PC_WORLD_COUNT || g_cur_level >= (int)pc_worlds[g_cur_world].count)
        return;
    elapsed = PC_TIME_START_SECONDS - (int)g_board.time_seconds;
    if (elapsed < 0)
        elapsed = 0;
    if (g_best[g_cur_world][g_cur_level] == 0 ||
        elapsed + 1 < (int)g_best[g_cur_world][g_cur_level]) {
        g_best[g_cur_world][g_cur_level] = (uint16_t)(elapsed + 1);
        save_progress();
    }
}

static void enter_screen(int s)
{
    stop_timer();
    stop_key_repeat();
    g_screen = s;
    g_overlay = OV_NONE;
    g_help_from_pause = 0;
    g_list_top = 0;
    g_pressed_btn = -1;
    g_pressed_overlay = -1;
    g_pressed_back = 0;
    g_drag_mode = 0;
    ui_capture_release();
    invalidate_all();
}

static void start_play_common(void)
{
    stop_key_repeat();
    g_screen = SCR_PLAY;
    g_overlay = OV_NONE;
    g_help_from_pause = 0;
    g_pressed_btn = -1;
    g_pressed_overlay = -1;
    g_drag_mode = 0;
    sync_timer();
    invalidate_all();
}

static void start_catalog(int wi, int li)
{
    const PicrossPuzzle *p = catalog_puzzle(wi, li);
    if (!p)
        return;
    g_random_mode = 0;
    g_cur_world = wi;
    g_cur_level = li;
    pc_board_init(&g_board, p->w, p->h, p->solution);
    init_puzzle_visuals();
    start_play_common();
}

static uint32_t next_seed(void)
{
    static uint32_t counter;
    struct timeval tv;
    mouse_state_t m;
    uint32_t s;

    counter++;
    memset(&m, 0, sizeof(m));
    mouse_get(&m);
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    gettimeofday(&tv, 0);
    s = (uint32_t)time(0) ^ ((uint32_t)tv.tv_usec << 9) ^
        ((uint32_t)(uint16_t)m.x << 17) ^ ((uint32_t)(uint16_t)m.y << 3) ^
        (counter * 2654435761UL) ^ (uint32_t)get_ticks();
    if (!s)
        s = 0x5EED1234UL;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

static void start_random(int size)
{
    g_random_mode = 1;
    g_cur_world = -1;
    g_cur_level = -1;
    pc_board_init_random(&g_board, size, next_seed());
    init_puzzle_visuals();
    start_play_common();
}

static void open_overlay(int ov)
{
    stop_key_repeat();
    if (ov == OV_HELP)
        g_help_from_pause = (g_overlay == OV_PAUSE);
    g_overlay = ov;
    g_pressed_overlay = -1;
    g_drag_mode = 0;
    g_pressed_btn = -1;
    ui_capture_release();
    sync_timer();
    invalidate_all();
}

static void action_cursor_move(int dx, int dy)
{
    PlayLayout L;
    CursorSnap old;

    if (g_screen != SCR_PLAY || g_board.is_solved || g_board.is_lost)
        return;
    if (!get_play_layout(&L))
        return;
    cursor_snap(&old);
    pc_board_move_cursor(&g_board, dx, dy);
    fast_play_commit(&L, &old, -1, -1, 0, -1, 0);
}

static void action_chisel_at(int cx, int cy)
{
    PlayLayout L;
    CursorSnap old;
    PcChiselResult r;
    int idx;

    if (g_screen != SCR_PLAY || g_board.is_solved || g_board.is_lost)
        return;
    if (!get_play_layout(&L))
        return;
    cursor_snap(&old);
    r = pc_chisel_at(&g_board, cx, cy);
    if (r == PC_CHISEL_FILLED && g_board.is_solved) {
        stop_timer();
        record_win();
        open_overlay(OV_WIN);
        return;
    }
    if (r == PC_CHISEL_MISTAKE && g_board.is_lost) {
        stop_timer();
        open_overlay(OV_LOSE);
        return;
    }
    if (r == PC_CHISEL_NOOP) {
        fast_play_commit(&L, &old, -1, -1, 0, -1, 0);
        return;
    }
    idx = pc_cell_index(&g_board, g_board.cursor_x, g_board.cursor_y);
    fast_play_commit(&L, &old, idx, -1, 0, -1, r == PC_CHISEL_MISTAKE);
}

static void action_mark_at(int cx, int cy, int toggle)
{
    PlayLayout L;
    CursorSnap old;
    int idx;

    if (g_screen != SCR_PLAY || g_board.is_solved || g_board.is_lost)
        return;
    if (!get_play_layout(&L))
        return;
    cursor_snap(&old);
    if (toggle)
        pc_mark_at(&g_board, cx, cy, 1);
    else
        pc_paint_mark_at(&g_board, cx, cy);
    idx = pc_cell_index(&g_board, g_board.cursor_x, g_board.cursor_y);
    fast_play_commit(&L, &old, idx, -1, 0, -1, 0);
}

static void action_mark_current(void)
{
    PlayLayout L;
    CursorSnap old;
    int idx;

    if (g_screen != SCR_PLAY || g_board.is_solved || g_board.is_lost ||
        g_board.focus != PC_FOCUS_BOARD)
        return;
    if (!get_play_layout(&L))
        return;
    cursor_snap(&old);
    pc_mark(&g_board);
    idx = pc_cell_index(&g_board, g_board.cursor_x, g_board.cursor_y);
    fast_play_commit(&L, &old, idx, -1, 0, -1, 0);
}

static void action_toggle_focused_hint(void)
{
    PlayLayout L;
    CursorSnap old;
    int slot;

    if (g_screen != SCR_PLAY || g_board.is_solved || g_board.is_lost ||
        g_board.focus != PC_FOCUS_HINT)
        return;
    slot = pc_hint_focus_slot(&g_board);
    if (slot < 0)
        return;
    if (!get_play_layout(&L))
        return;
    cursor_snap(&old);
    pc_toggle_hint_mark(&g_board);
    fast_play_commit(&L, &old, -1, g_board.hint_side, g_board.hint_line, slot, 0);
}

static void action_click_clue(int side, int line, int slot)
{
    PlayLayout L;
    CursorSnap old;
    int count;

    if (g_screen != SCR_PLAY || g_board.is_solved || g_board.is_lost)
        return;
    if (!get_play_layout(&L))
        return;
    cursor_snap(&old);
    count = (side == PC_HINT_ROW) ? g_board.row_hint_count[line]
                                  : g_board.col_hint_count[line];
    g_board.focus = PC_FOCUS_HINT;
    g_board.hint_side = (uint8_t)side;
    g_board.hint_line = (uint8_t)line;
    g_board.hint_depth = (uint8_t)(count - 1 - slot);
    pc_toggle_hint_mark(&g_board);
    fast_play_commit(&L, &old, -1, side, line, slot, 0);
}

static void key_repeat_tick(void)
{
    int dx = 0, dy = 0;

    if (!g_repeat_active)
        return;
    if (g_screen != SCR_PLAY || g_overlay != OV_NONE ||
        g_board.is_solved || g_board.is_lost) {
        stop_key_repeat();
        return;
    }
    switch (g_repeat_key) {
    case UI_KEY_LEFT: dx = -1; break;
    case UI_KEY_RIGHT: dx = 1; break;
    case UI_KEY_UP: dy = -1; break;
    case UI_KEY_DOWN: dy = 1; break;
    default: stop_key_repeat(); return;
    }
    action_cursor_move(dx, dy);
    if (g_repeat_active && g_screen == SCR_PLAY && g_overlay == OV_NONE &&
        !g_board.is_solved && !g_board.is_lost && g_win >= 0)
        ui_timer_set(g_win, REPEAT_TIMER_ID, REPEAT_RATE_MS);
    else
        stop_key_repeat();
}

static void arrow_key_down(uint16_t key, int dx, int dy)
{
    if (g_repeat_active && g_repeat_key == key)
        return; /* kernel auto-repeat; our repeat timer drives movement */
    if (g_repeat_active)
        stop_key_repeat();
    action_cursor_move(dx, dy);
    if (g_screen == SCR_PLAY && g_overlay == OV_NONE &&
        !g_board.is_solved && !g_board.is_lost)
        start_key_repeat(key);
}

static void restart_current(void)
{
    if (g_random_mode) {
        int sz = (int)g_board.width;
        pc_board_init_random(&g_board, sz, next_seed());
    } else {
        const PicrossPuzzle *p = catalog_puzzle(g_cur_world, g_cur_level);
        if (!p)
            return;
        pc_board_init(&g_board, p->w, p->h, p->solution);
    }
    init_puzzle_visuals();
    g_overlay = OV_NONE;
    g_help_from_pause = 0;
    g_pressed_overlay = -1;
    g_drag_mode = 0;
    sync_timer();
    invalidate_all();
}

static void activate_overlay_button(int which)
{
    if (g_overlay == OV_HELP) {
        if (g_help_from_pause) {
            g_overlay = OV_PAUSE;
            g_help_from_pause = 0;
        } else {
            g_overlay = OV_NONE;
        }
        g_pressed_overlay = -1;
        sync_timer();
        invalidate_all();
        return;
    }
    if (g_overlay == OV_PAUSE) {
        if (which == 0) { /* Resume */
            g_overlay = OV_NONE;
            g_pressed_overlay = -1;
            sync_timer();
            invalidate_all();
        } else if (which == 1) { /* Restart */
            restart_current();
        } else if (which == 2) { /* Help */
            open_overlay(OV_HELP);
        } else if (which == 3) { /* Menu */
            g_cur_world = -1;
            g_cur_level = -1;
            g_random_mode = 0;
            enter_screen(SCR_MENU);
            g_main_sel = 0;
            invalidate_all();
        }
        return;
    }
    if (g_overlay == OV_WIN || g_overlay == OV_LOSE) {
        int was_random = g_random_mode;
        int w = g_cur_world;
        int l = g_cur_level;
        g_overlay = OV_NONE;
        g_pressed_overlay = -1;
        if (was_random) {
            enter_screen(SCR_SIZE);
        } else {
            g_world_sel = w < 0 ? 0 : w;
            g_level_sel = l < 0 ? 0 : l;
            enter_screen(SCR_LEVEL);
        }
        invalidate_all();
    }
}

/* ---- Menu helpers ---- */

static int current_list_count(void)
{
    switch (g_screen) {
    case SCR_MENU: return MAIN_COUNT;
    case SCR_WORLD: return PC_WORLD_COUNT;
    case SCR_LEVEL:
        if (g_world_sel < 0 || g_world_sel >= PC_WORLD_COUNT)
            return 0;
        return (int)pc_worlds[g_world_sel].count;
    case SCR_SIZE: return SIZE_COUNT;
    default: return 0;
    }
}

static int *current_list_sel(void)
{
    switch (g_screen) {
    case SCR_MENU: return &g_main_sel;
    case SCR_WORLD: return &g_world_sel;
    case SCR_LEVEL: return &g_level_sel;
    case SCR_SIZE: return &g_size_sel;
    default: return NULL;
    }
}

static void activate_menu_item(void)
{
    if (g_screen == SCR_MENU) {
        if (g_main_sel == 0) {
            enter_screen(SCR_WORLD);
            g_world_sel = 0;
        } else if (g_main_sel == 1) {
            enter_screen(SCR_SIZE);
            g_size_sel = 0;
        } else if (g_main_sel == 2) {
            open_overlay(OV_HELP);
        } else {
            g_quit = 1;
        }
    } else if (g_screen == SCR_WORLD) {
        if (g_world_sel >= 0 && g_world_sel < PC_WORLD_COUNT) {
            enter_screen(SCR_LEVEL);
            g_level_sel = 0;
        }
    } else if (g_screen == SCR_LEVEL) {
        start_catalog(g_world_sel, g_level_sel);
    } else if (g_screen == SCR_SIZE) {
        if (g_size_sel >= 0 && g_size_sel < SIZE_COUNT)
            start_random(g_sizes[g_size_sel]);
    }
}

static void menu_back(void)
{
    if (g_screen == SCR_LEVEL) {
        enter_screen(SCR_WORLD);
    } else if (g_screen == SCR_WORLD || g_screen == SCR_SIZE) {
        enter_screen(SCR_MENU);
    }
    invalidate_all();
}

/* ---- Hit testing ---- */

static int point_to_cell(const PlayLayout *L, int px, int py, int *cx, int *cy)
{
    if (px < L->bx || py < L->by || px >= L->bx + L->bw || py >= L->by + L->bh)
        return 0;
    *cx = (px - L->bx) / g_tile;
    *cy = (py - L->by) / g_tile;
    if (*cx < 0 || *cy < 0 || *cx >= (int)g_board.width || *cy >= (int)g_board.height)
        return 0;
    return 1;
}

static int point_to_clue(const PlayLayout *L, int px, int py, int *side, int *line, int *slot)
{
    int x, y, i;
    gfx_rect_t r;

    for (y = 0; y < (int)g_board.height; y++) {
        for (i = 0; i < g_board.row_hint_count[y]; i++) {
            clue_rect_for(&g_board, PC_HINT_ROW, y, i, L, &r);
            r.x = (int16_t)(r.x - 1);
            r.y = (int16_t)(r.y - 1);
            r.w = (int16_t)(r.w + 2);
            r.h = (int16_t)(r.h + 2);
            if (gfx_rect_contains(&r, px, py)) {
                *side = PC_HINT_ROW;
                *line = y;
                *slot = i;
                return 1;
            }
        }
    }
    for (x = 0; x < (int)g_board.width; x++) {
        for (i = 0; i < g_board.col_hint_count[x]; i++) {
            clue_rect_for(&g_board, PC_HINT_COL, x, i, L, &r);
            r.x = (int16_t)(r.x - 1);
            r.y = (int16_t)(r.y - 1);
            r.w = (int16_t)(r.w + 2);
            r.h = (int16_t)(r.h + 2);
            if (gfx_rect_contains(&r, px, py)) {
                *side = PC_HINT_COL;
                *line = x;
                *slot = i;
                return 1;
            }
        }
    }
    return 0;
}

/* ---- Event handlers ---- */

static void handle_overlay_mouse_down(const ui_event_t *ev, const OverlayLayout *OL)
{
    int i;
    for (i = 0; i < OL->nbtns; i++) {
        if (gfx_rect_contains(&OL->btns[i], ev->x, ev->y)) {
            g_pressed_overlay = i;
            ui_capture_set(g_win);
            invalidate_all();
            return;
        }
    }
}

static void handle_mouse_down(const ui_event_t *ev)
{
    gfx_rect_t c = g_content;
    if (g_win < 0 || c.w <= 0)
        return;
    if (ev->buttons && !(ev->buttons & UI_BTN_LEFT))
        return;

    if (g_overlay != OV_NONE) {
        OverlayLayout OL;
        overlay_compute(&c, &OL);
        handle_overlay_mouse_down(ev, &OL);
        return;
    }

    if (g_screen == SCR_PLAY) {
        PlayLayout L;

        if (!get_play_layout(&L))
            return;
        if (gfx_rect_contains(&L.btn_menu, ev->x, ev->y)) {
            g_pressed_btn = 0;
            ui_capture_set(g_win);
            fast_header_repaint();
            return;
        }
        if (gfx_rect_contains(&L.btn_help, ev->x, ev->y)) {
            g_pressed_btn = 1;
            ui_capture_set(g_win);
            fast_header_repaint();
            return;
        }
        if (g_board.is_solved || g_board.is_lost)
            return;

        {
            int cx, cy, side, line, slot;
            if (point_to_cell(&L, ev->x, ev->y, &cx, &cy)) {
                int mark = (ev->mods & (UI_MOD_OPT | UI_MOD_CMD)) != 0;
                g_drag_mode = mark ? 2 : 1;
                g_drag_x = cx;
                g_drag_y = cy;
                ui_capture_set(g_win);
                if (mark)
                    action_mark_at(cx, cy, 1);
                else
                    action_chisel_at(cx, cy);
                return;
            }
            if (point_to_clue(&L, ev->x, ev->y, &side, &line, &slot)) {
                action_click_clue(side, line, slot);
                return;
            }
        }
        return;
    }

    /* Menu screens */
    {
        gfx_rect_t br;
        int x, y, w, row_h, rows, count, i;
        back_rect(&c, &br);
        if (gfx_rect_contains(&br, ev->x, ev->y)) {
            g_pressed_back = 1;
            ui_capture_set(g_win);
            invalidate_all();
            return;
        }
        count = current_list_count();
        if (count <= 0)
            return;
        list_geometry(&c, count, &x, &y, &w, &row_h, &rows);
        if (ev->x < x || ev->x >= x + w || ev->y < y || ev->y >= y + rows * row_h)
            return;
        i = (ev->y - y) / row_h;
        if (g_list_top + i >= count)
            return;
        {
            int *sel = current_list_sel();
            if (sel) {
                *sel = g_list_top + i;
                activate_menu_item();
                invalidate_all();
            }
        }
    }
}

static void handle_mouse_up(const ui_event_t *ev)
{
    gfx_rect_t c = g_content;
    if (g_win < 0 || c.w <= 0)
        return;

    if (g_overlay != OV_NONE) {
        OverlayLayout OL;
        overlay_compute(&c, &OL);
        if (g_pressed_overlay >= 0 && g_pressed_overlay < OL.nbtns) {
            int which = g_pressed_overlay;
            int inside = gfx_rect_contains(&OL.btns[which], ev->x, ev->y);
            g_pressed_overlay = -1;
            ui_capture_release();
            invalidate_all();
            if (inside)
                activate_overlay_button(which);
        }
        return;
    }

    if (g_screen == SCR_PLAY) {
        if (g_pressed_btn >= 0) {
            PlayLayout L;
            int which = g_pressed_btn;
            gfx_rect_t *r;
            if (!get_play_layout(&L))
                return;
            r = (which == 0) ? &L.btn_menu : &L.btn_help;
            g_pressed_btn = -1;
            ui_capture_release();
            if (gfx_rect_contains(r, ev->x, ev->y)) {
                if (which == 0)
                    open_overlay(OV_PAUSE);
                else
                    open_overlay(OV_HELP);
            } else {
                fast_header_repaint();
            }
            return;
        }
        if (g_drag_mode) {
            g_drag_mode = 0;
            ui_capture_release();
        }
        return;
    }

    if (g_pressed_back) {
        gfx_rect_t br;
        back_rect(&c, &br);
        g_pressed_back = 0;
        ui_capture_release();
        invalidate_all();
        if (gfx_rect_contains(&br, ev->x, ev->y))
            menu_back();
    }
}

static void handle_mouse_move(const ui_event_t *ev)
{
    PlayLayout L;
    int cx, cy;

    if (g_win < 0)
        return;
    if (g_overlay != OV_NONE || g_screen != SCR_PLAY || !g_drag_mode)
        return;
    if (!get_play_layout(&L))
        return;
    if (!point_to_cell(&L, ev->x, ev->y, &cx, &cy))
        return;
    if (cx == g_drag_x && cy == g_drag_y)
        return;
    g_drag_x = cx;
    g_drag_y = cy;
    if (g_board.is_solved || g_board.is_lost)
        return;
    if (g_drag_mode == 1)
        action_chisel_at(cx, cy);
    else
        action_mark_at(cx, cy, 0);
}

static void handle_context(const ui_event_t *ev)
{
    PlayLayout L;
    int cx, cy;
    if (g_overlay != OV_NONE || g_screen != SCR_PLAY || g_win < 0)
        return;
    if (g_board.is_solved || g_board.is_lost)
        return;
    if (!get_play_layout(&L))
        return;
    if (point_to_cell(&L, ev->x, ev->y, &cx, &cy))
        action_mark_at(cx, cy, 1);
}

static void handle_key_play(const ui_event_t *ev)
{
    uint16_t key = ev->key;

    if (g_board.is_solved || g_board.is_lost)
        return;
    switch (key) {
    case UI_KEY_LEFT:
        arrow_key_down(key, -1, 0);
        return;
    case UI_KEY_RIGHT:
        arrow_key_down(key, 1, 0);
        return;
    case UI_KEY_UP:
        arrow_key_down(key, 0, -1);
        return;
    case UI_KEY_DOWN:
        arrow_key_down(key, 0, 1);
        return;
    case UI_KEY_ENTER:
    case ' ':
        if (g_board.focus == PC_FOCUS_HINT)
            action_toggle_focused_hint();
        else
            action_chisel_at(g_board.cursor_x, g_board.cursor_y);
        return;
    case 'x':
    case 'X':
    case UI_KEY_BACK:
    case UI_KEY_DEL:
        if (g_board.focus == PC_FOCUS_HINT)
            action_toggle_focused_hint();
        else
            action_mark_current();
        return;
    case UI_KEY_ESC:
        open_overlay(OV_PAUSE);
        return;
    default:
        return;
    }
}

static void handle_key_menu(const ui_event_t *ev)
{
    int count = current_list_count();
    int *sel = current_list_sel();

    if (ev->key == UI_KEY_ESC) {
        if (g_screen != SCR_MENU)
            menu_back();
        return;
    }
    if (!sel || count <= 0)
        return;
    switch (ev->key) {
    case UI_KEY_UP:
        if (*sel > 0)
            (*sel)--;
        else
            *sel = count - 1;
        clamp_list_top(count, *sel);
        invalidate_all();
        break;
    case UI_KEY_DOWN:
        if (*sel + 1 < count)
            (*sel)++;
        else
            *sel = 0;
        clamp_list_top(count, *sel);
        invalidate_all();
        break;
    case UI_KEY_ENTER:
    case ' ':
        activate_menu_item();
        invalidate_all();
        break;
    default:
        break;
    }
}

static void handle_key_overlay(const ui_event_t *ev)
{
    uint16_t key = ev->key;
    if (key == UI_KEY_ESC || key == UI_KEY_ENTER || key == ' ')
        activate_overlay_button(0);
}

/* ---- Main ---- */

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_event_t ev;
    int restored;

    if (crisp_maybe_help(argc, argv, APP_NAME))
        return 0;
    if (ui_init() != 0)
        return 1;

    fonts_init();
    load_progress();

    restored = load_state();
    if (!restored) {
        memset(&g_board, 0, sizeof(g_board));
        g_screen = SCR_MENU;
        g_overlay = OV_NONE;
        g_main_sel = 0;
        g_world_sel = 0;
        g_level_sel = 0;
        g_size_sel = 0;
    }

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_FULLSCREEN;
    d.title = APP_TITLE;
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_icon(g_win, crisp_app_icon(APP_NAME));
    ui_win_set_overflow(g_win, UI_OVERFLOW_CLIP);
    ui_set_cursor(UI_CURSOR_ARROW);
    if (ui_win_content(g_win, &g_content) != 0)
        memset(&g_content, 0, sizeof(g_content));

    if (restored)
        sync_timer();
    invalidate_all();
    paint();
    g_need_draw = 0;

    while (!g_quit) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE) {
            break;
        } else if (ev.type == UI_EV_REDRAW || ev.type == UI_EV_RESIZE) {
            ui_win_content(g_win, &g_content);
            g_play_layout_valid = 0;
            g_need_draw = 1;
            paint();
        } else if (ev.type == UI_EV_TIMER) {
            if (ev.key == TIMER_TICK) {
                g_timer_running = 0;
                if (timer_should_run()) {
                    pc_tick_second(&g_board);
                    if (g_board.is_lost) {
                        stop_timer();
                        open_overlay(OV_LOSE);
                    } else if (timer_should_run()) {
                        g_timer_running = 1;
                        ui_timer_set(g_win, TIMER_TICK, 1000);
                        fast_timer_repaint();
                    }
                }
            } else if (ev.key == REPEAT_TIMER_ID) {
                key_repeat_tick();
            }
        } else if (ev.type == UI_EV_KEY) {
            if (g_overlay != OV_NONE)
                handle_key_overlay(&ev);
            else if (g_screen == SCR_PLAY)
                handle_key_play(&ev);
            else
                handle_key_menu(&ev);
        } else if (ev.type == UI_EV_KEY_UP) {
            if (g_repeat_active && ev.key == g_repeat_key)
                stop_key_repeat();
        } else if (ev.type == UI_EV_CONTEXT) {
            handle_context(&ev);
        } else if (ev.type == UI_EV_MOUSE_DOWN) {
            handle_mouse_down(&ev);
        } else if (ev.type == UI_EV_MOUSE_MOVE) {
            handle_mouse_move(&ev);
        } else if (ev.type == UI_EV_MOUSE_UP) {
            handle_mouse_up(&ev);
        } else if (ev.type == UI_EV_FOCUS) {
            stop_key_repeat();
            if (g_pressed_btn >= 0 || g_pressed_back || g_pressed_overlay >= 0 ||
                g_drag_mode) {
                g_pressed_btn = -1;
                g_pressed_back = 0;
                g_pressed_overlay = -1;
                g_drag_mode = 0;
                ui_capture_release();
                invalidate_all();
            }
        }
        if (g_need_draw)
            paint();
    }

    stop_key_repeat();
    stop_timer();
    save_state();
    ui_shutdown();
    return 0;
}
