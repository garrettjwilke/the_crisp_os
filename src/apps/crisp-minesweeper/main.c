/*
 * crisp-minesweeper — fullscreen, speed-first 1-bit Minesweeper for crisp OS
 *
 * - Fullscreen exclusive window (UI_WIN_FULLSCREEN), no titlebar or menu.
 * - 16x16 tile sprites blitted through the shared gfx_blit_batch_t helper
 *   (one gfx_blit_many TRAP per 32 tiles).
 * - Shared ui_dirty_t tracker: only items intersecting the WM dirty bbox are
 *   repainted; board, counters and buttons invalidate separately so a mark
 *   never stretches the dirty box across the whole screen.
 * - Stateless: no config files and no disk writes.
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <crisp_help.h>
#include <crisp_config.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/time.h>

#include "game.h"
#include "crisp_minesweeper_tiles.h"

#define APP_NAME "crisp-minesweeper"
#define APP_TITLE "the crisp minesweep"
#define TIMER_TICK 1

#define HEADER_H 46
#define BTN_ROW_H 20
#define PAD 8
#define BTN_H 16
#define BOX_W 26
#define BOX_H 16

enum {
    OV_NONE = 0,
    OV_NEW,
    OV_DIFF,
    OV_QUIT,
    OV_HELP
};

enum {
    BTN_BEGINNER = 0,
    BTN_INTERMEDIATE,
    BTN_EXPERT,
    BTN_HELP,
    BTN_QUIT,
    BTN_COUNT
};

static const char *const g_footer_labels[BTN_COUNT] = {
    "BEGINNER", "INTERMEDIATE", "EXPERT", "HELP", "QUIT"
};
static const char *const g_diff_titles[3] = {
    "Beginner", "Intermediate", "Expert"
};

typedef struct {
    gfx_rect_t header;
    gfx_rect_t flag_icon;
    gfx_rect_t mine_box;
    gfx_rect_t mine_text;
    gfx_rect_t timer_icon;
    gfx_rect_t time_box;
    gfx_rect_t time_text;
    gfx_rect_t face;
    gfx_rect_t btns[BTN_COUNT];
    gfx_rect_t board_frame;
    gfx_rect_t board;
    gfx_rect_t panel;
    gfx_rect_t panel_btn1;
    gfx_rect_t panel_btn2;
} Layout;

static int g_win = -1;
static MsGame g_game;
static ui_dirty_t g_dirty;
static int g_dirty_all;
static int g_need_draw;
static int g_quit;

static int g_face_pressed;
static int g_pressed_footer = -1;
static int g_overlay_btn_pressed; /* 0 none, 1 primary, 2 cancel */
static int g_overlay = OV_NONE;
static int g_pending_diff = MS_BEGINNER;

static int g_footer_w[BTN_COUNT];
static int g_confirm_w[4]; /* New Game, Quit, Cancel, Close */

static uint32_t g_start_tick;
static int g_elapsed_seconds;
static int g_timer_running;
static int g_shown_mines;
static int g_shown_time;
static int g_counter_font = UI_FONT_HEADER;
static int g_counter_font_h = 12;
static int g_title_font = UI_FONT_HEADER;
static int g_title_font_h = 12;

/* ---- Small helpers ---- */

static int text_width(const char *s)
{
    return gfx_measure_text_ex(s, -1, UI_FONT_BODY, GFX_TEXT_BOLD);
}

static void draw_text_center(const gfx_rect_t *r, const char *s, int font_id,
                             int font_h, uint32_t style)
{
    int tw = gfx_measure_text_ex(s, -1, font_id, style);
    int x = r->x + (r->w - tw) / 2;
    int y = r->y + (r->h - font_h) / 2;
    gfx_draw_text_ex(x, y, s, -1, font_id, style);
}

static int rect_dirty(const gfx_rect_t *r)
{
    if (g_dirty_all)
        return 1;
    return ui_dirty_intersects(&g_dirty, r);
}

static void invalidate_rect(const gfx_rect_t *r)
{
    ui_dirty_invalidate(&g_dirty, g_win, r);
    g_need_draw = 1;
}

static void invalidate_all(void)
{
    g_dirty_all = 1;
    ui_win_invalidate(g_win, 0);
    g_need_draw = 1;
}

static void digits3(int v, unsigned char d[3])
{
    if (v < 0)
        v = 0;
    if (v > 999)
        v = 999;
    d[0] = (unsigned char)(v / 100);
    d[1] = (unsigned char)((v / 10) % 10);
    d[2] = (unsigned char)(v % 10);
}

static void draw_counter_value(const gfx_rect_t *r, int value)
{
    unsigned char d[3];
    char buf[4];
    digits3(value, d);
    buf[0] = (char)('0' + d[0]);
    buf[1] = (char)('0' + d[1]);
    buf[2] = (char)('0' + d[2]);
    buf[3] = '\0';
    draw_text_center(r, buf, g_counter_font, g_counter_font_h, GFX_TEXT_BOLD);
}

/* ---- Layout ---- */

static void layout_compute(const gfx_rect_t *c, Layout *L)
{
    int ytop = c->y + BTN_ROW_H + 4;
    int i, total, x;
    int bw = g_game.w * TILE_W;
    int bh = g_game.h * TILE_H;
    int area_top, area_bottom, by;

    L->header.x = c->x;
    L->header.y = c->y;
    L->header.w = c->w;
    L->header.h = HEADER_H;

    L->flag_icon.x = (int16_t)(c->x + PAD);
    L->flag_icon.y = (int16_t)ytop;
    L->flag_icon.w = TILE_W;
    L->flag_icon.h = TILE_H;

    L->mine_box.x = (int16_t)(L->flag_icon.x + TILE_W + 2);
    L->mine_box.y = (int16_t)ytop;
    L->mine_box.w = BOX_W;
    L->mine_box.h = BOX_H;
    L->mine_text.x = (int16_t)(L->mine_box.x + 2);
    L->mine_text.y = (int16_t)(L->mine_box.y + 1);
    L->mine_text.w = (int16_t)(BOX_W - 4);
    L->mine_text.h = (int16_t)(BOX_H - 2);

    L->time_box.x = (int16_t)(c->x + c->w - PAD - BOX_W);
    L->time_box.y = (int16_t)ytop;
    L->time_box.w = BOX_W;
    L->time_box.h = BOX_H;
    L->time_text.x = (int16_t)(L->time_box.x + 2);
    L->time_text.y = (int16_t)(L->time_box.y + 1);
    L->time_text.w = (int16_t)(BOX_W - 4);
    L->time_text.h = (int16_t)(BOX_H - 2);
    L->timer_icon.x = (int16_t)(L->time_box.x - 2 - TILE_W);
    L->timer_icon.y = (int16_t)ytop;
    L->timer_icon.w = TILE_W;
    L->timer_icon.h = TILE_H;

    L->face.x = (int16_t)(c->x + (c->w - TILE_W) / 2);
    L->face.y = (int16_t)ytop;
    L->face.w = TILE_W;
    L->face.h = TILE_H;

    total = 0;
    for (i = 0; i < BTN_COUNT; i++) {
        total += g_footer_w[i];
        if (i)
            total += 4;
    }
    x = c->x + (c->w - total) / 2;
    for (i = 0; i < BTN_COUNT; i++) {
        L->btns[i].x = (int16_t)x;
        L->btns[i].y = (int16_t)(c->y + 2);
        L->btns[i].w = (int16_t)g_footer_w[i];
        L->btns[i].h = BTN_H;
        x += g_footer_w[i] + 4;
    }

    L->board.x = (int16_t)(c->x + (c->w - bw) / 2);
    area_top = L->header.y + HEADER_H;
    area_bottom = c->y + c->h - 8;
    by = area_top + ((area_bottom - area_top) - bh) / 2;
    if (by < area_top)
        by = area_top;
    L->board.y = (int16_t)by;
    L->board.w = (int16_t)bw;
    L->board.h = (int16_t)bh;
    L->board_frame.x = (int16_t)(L->board.x - 1);
    L->board_frame.y = (int16_t)(L->board.y - 1);
    L->board_frame.w = (int16_t)(bw + 2);
    L->board_frame.h = (int16_t)(bh + 2);

    L->panel.x = L->panel.y = L->panel.w = L->panel.h = 0;
    L->panel_btn1.x = L->panel_btn1.y = L->panel_btn1.w = L->panel_btn1.h = 0;
    L->panel_btn2.x = L->panel_btn2.y = L->panel_btn2.w = L->panel_btn2.h = 0;
    if (g_overlay != OV_NONE) {
        int pw = (g_overlay == OV_HELP) ? 420 : 260;
        int ph = (g_overlay == OV_HELP) ? 164 : 84;
        int bw1 = (g_overlay == OV_NEW || g_overlay == OV_DIFF) ? g_confirm_w[0] :
                  (g_overlay == OV_QUIT ? g_confirm_w[1] : g_confirm_w[3]);
        int bw2 = g_confirm_w[2];
        L->panel.x = (int16_t)(c->x + (c->w - pw) / 2);
        L->panel.y = (int16_t)(c->y + (c->h - ph) / 2);
        L->panel.w = (int16_t)pw;
        L->panel.h = (int16_t)ph;
        L->panel_btn1.x = (int16_t)(L->panel.x + pw - 10 - bw1);
        L->panel_btn1.y = (int16_t)(L->panel.y + ph - 10 - 18);
        L->panel_btn1.w = (int16_t)bw1;
        L->panel_btn1.h = 18;
        if (g_overlay != OV_HELP) {
            L->panel_btn2.x = (int16_t)(L->panel_btn1.x - 6 - bw2);
            L->panel_btn2.y = L->panel_btn1.y;
            L->panel_btn2.w = (int16_t)bw2;
            L->panel_btn2.h = 18;
        }
    }
}

static int get_layout(Layout *L)
{
    gfx_rect_t c;
    if (g_win < 0 || ui_win_content(g_win, &c) != 0)
        return 0;
    layout_compute(&c, L);
    return 1;
}

static void cell_rect(const Layout *L, int x, int y, gfx_rect_t *out)
{
    out->x = (int16_t)(L->board.x + x * TILE_W);
    out->y = (int16_t)(L->board.y + y * TILE_H);
    out->w = TILE_W;
    out->h = TILE_H;
}

static int point_to_cell(const Layout *L, int px, int py, int *cx, int *cy)
{
    int x, y;
    if (px < L->board.x || py < L->board.y ||
        px >= L->board.x + L->board.w || py >= L->board.y + L->board.h)
        return 0;
    x = (px - L->board.x) / TILE_W;
    y = (py - L->board.y) / TILE_H;
    if (x < 0 || y < 0 || x >= g_game.w || y >= g_game.h)
        return 0;
    *cx = x;
    *cy = y;
    return 1;
}

/* ---- Drawing ---- */

static int cell_tile_sprite(const MsGame *g, int idx)
{
    if (g->flags[idx])
        return TILE_FLAG;
    if (g->unsure[idx])
        return TILE_UNSURE;
    if (g->status == MS_LOST && g->mines[idx])
        return g->revealed[idx] ? TILE_MINE_HIT : TILE_MINE;
    if (g->status == MS_WON && g->mines[idx] && !g->revealed[idx])
        return TILE_FLAG;
    if (!g->revealed[idx])
        return TILE_COVERED;
    if (g->mines[idx])
        return TILE_MINE;
    return TILE_EMPTY + g->counts[idx];
}

static int face_tile_sprite(void)
{
    if (g_face_pressed)
        return TILE_FACE_SURPRISED;
    if (g_game.status == MS_WON)
        return TILE_FACE_COOL;
    if (g_game.status == MS_LOST)
        return TILE_FACE_DEAD;
    return TILE_FACE_NORMAL;
}

static void add_tile_blit(gfx_blit_batch_t *b, int sprite, int x, int y)
{
    gfx_blit_batch_add(b, g_tile_bits[sprite], TILE_STRIDE, x, y,
                       TILE_W, TILE_H, GFX_BLIT_COPY);
}

static void draw_counter_box(int x, int y)
{
    gfx_rect_t r;
    r.x = (int16_t)x;
    r.y = (int16_t)y;
    r.w = BOX_W;
    r.h = BOX_H;
    gfx_fill_rect(&r, GFX_PAT_WHITE);
    gfx_frame_rect(&r);
}

static void blit_tile_direct(int sprite, int x, int y)
{
    gfx_blit_batch_t b;
    gfx_blit_batch_reset(&b);
    add_tile_blit(&b, sprite, x, y);
    gfx_blit_batch_flush(&b);
}

static void draw_overlay_panel(const Layout *L)
{
    gfx_rect_t msg;
    char line[80];

    gfx_fill_rect(&L->panel, GFX_PAT_WHITE);
    gfx_box(&L->panel, GFX_BOX_DOUBLE, GFX_PAT_WHITE);
    if (g_overlay == OV_HELP) {
        int x0 = L->panel.x;
        int y0 = L->panel.y;
        int pw = L->panel.w;
        int y;

        blit_tile_direct(TILE_MINE, x0 + 14, y0 + 9);
        gfx_draw_text_ex(x0 + 38, y0 + (34 - g_title_font_h) / 2,
                         APP_TITLE, -1, g_title_font, GFX_TEXT_NORMAL);
        gfx_hline(x0 + 10, y0 + 34, pw - 20);

        gfx_draw_text_ex(x0 + 16, y0 + 44,
                         "Clear every safe square without revealing a mine.",
                         -1, UI_FONT_BODY, GFX_TEXT_NORMAL);

        y = y0 + 62;
        blit_tile_direct(TILE_COVERED, x0 + 16, y);
        gfx_draw_text_ex(x0 + 40, y + 3,
                         "Left-click a square to reveal it. First click is safe.",
                         -1, UI_FONT_BODY, GFX_TEXT_NORMAL);
        y += 22;
        blit_tile_direct(TILE_FLAG, x0 + 16, y);
        gfx_draw_text_ex(x0 + 40, y + 3,
                         "Right-click or Option-click cycles flag, ?, clear.",
                         -1, UI_FONT_BODY, GFX_TEXT_NORMAL);
        y += 22;
        blit_tile_direct(TILE_1, x0 + 16, y);
        gfx_draw_text_ex(x0 + 40, y + 3,
                         "Click a number with all its mines flagged to open its neighbors.",
                         -1, UI_FONT_BODY, GFX_TEXT_NORMAL);

        return;
    }
    msg = L->panel;
    msg.x = (int16_t)(L->panel.x + 10);
    msg.w = (int16_t)(L->panel.w - 20);
    msg.y = (int16_t)(L->panel.y + 12);
    msg.h = 16;
    if (g_overlay == OV_QUIT) {
        snprintf(line, sizeof(line), "Quit %s?", APP_TITLE);
    } else if (g_overlay == OV_DIFF) {
        snprintf(line, sizeof(line), "Start a new %s game?", g_diff_titles[g_pending_diff]);
    } else {
        snprintf(line, sizeof(line), "Start a new game?");
    }
    draw_text_center(&msg, line, UI_FONT_HEADER, 12, GFX_TEXT_BOLD);
    msg.y = (int16_t)(L->panel.y + 38);
    msg.h = 14;
    draw_text_center(&msg, "Current progress will be lost.", UI_FONT_BODY, 9, GFX_TEXT_NORMAL);
}

static void paint(void)
{
    static gfx_blit_batch_t blits;
    gfx_rect_t c;
    Layout L;
    int x, y, i;
    int cx0 = 0, cy0 = 0, cx1 = -1, cy1 = -1;

    if (g_win < 0)
        return;
    if (ui_win_begin_draw(g_win) != 0) {
        g_dirty_all = 0;
        ui_dirty_reset(&g_dirty);
        return;
    }
    do {
        if (ui_win_content(g_win, &c) != 0)
            break;
        layout_compute(&c, &L);
        gfx_blit_batch_reset(&blits);

        if (g_dirty_all) {
            gfx_fill_rect(&c, GFX_PAT_WHITE);
            gfx_hline(c.x, (int)(L.header.y + BTN_ROW_H - 1), c.w);
            gfx_hline(c.x, (int)(L.header.y + L.header.h - 1), c.w);
            draw_counter_box(L.mine_box.x, L.mine_box.y);
            draw_counter_box(L.time_box.x, L.time_box.y);
        }

        if (rect_dirty(&L.flag_icon))
            add_tile_blit(&blits, TILE_FLAG, L.flag_icon.x, L.flag_icon.y);
        if (rect_dirty(&L.timer_icon))
            add_tile_blit(&blits, TILE_TIMER, L.timer_icon.x, L.timer_icon.y);
        if (rect_dirty(&L.face))
            add_tile_blit(&blits, face_tile_sprite(), L.face.x, L.face.y);

        if (g_dirty_all) {
            cx0 = 0; cy0 = 0;
            cx1 = g_game.w - 1; cy1 = g_game.h - 1;
        } else if (g_dirty.any) {
            int dx0 = g_dirty.box.x, dy0 = g_dirty.box.y;
            int dx1 = dx0 + g_dirty.box.w, dy1 = dy0 + g_dirty.box.h;
            int bx0 = L.board.x, by0 = L.board.y;
            int bx1 = bx0 + L.board.w, by1 = by0 + L.board.h;
            int ix0 = dx0 > bx0 ? dx0 : bx0;
            int iy0 = dy0 > by0 ? dy0 : by0;
            int ix1 = dx1 < bx1 ? dx1 : bx1;
            int iy1 = dy1 < by1 ? dy1 : by1;
            if (ix0 < ix1 && iy0 < iy1) {
                cx0 = (ix0 - bx0) >> 4;
                cy0 = (iy0 - by0) >> 4;
                cx1 = (ix1 - 1 - bx0) >> 4;
                cy1 = (iy1 - 1 - by0) >> 4;
                if (cx0 < 0) cx0 = 0;
                if (cy0 < 0) cy0 = 0;
                if (cx1 >= g_game.w) cx1 = g_game.w - 1;
                if (cy1 >= g_game.h) cy1 = g_game.h - 1;
            }
        }
        for (y = cy0; y <= cy1; y++) {
            for (x = cx0; x <= cx1; x++) {
                gfx_rect_t cr;
                cell_rect(&L, x, y, &cr);
                add_tile_blit(&blits, cell_tile_sprite(&g_game, y * g_game.w + x),
                              cr.x, cr.y);
            }
        }
        gfx_blit_batch_flush(&blits);

        if (rect_dirty(&L.mine_text))
            draw_counter_value(&L.mine_text, g_shown_mines);
        if (rect_dirty(&L.time_text))
            draw_counter_value(&L.time_text, g_shown_time);
        if (rect_dirty(&L.board_frame))
            gfx_frame_rect(&L.board_frame);

        for (i = 0; i < BTN_COUNT; i++) {
            uint32_t flags = 0;
            if (i < 3 && (int)g_game.difficulty == i)
                flags |= UI_BUTTON_PRESSED;
            if (g_pressed_footer == i)
                flags |= UI_BUTTON_PRESSED;
            if (rect_dirty(&L.btns[i]))
                ui_draw_button(&L.btns[i], g_footer_labels[i], flags);
        }

        if (g_overlay != OV_NONE) {
            if (g_dirty_all)
                draw_overlay_panel(&L);
            if (rect_dirty(&L.panel_btn1)) {
                const char *label = (g_overlay == OV_NEW || g_overlay == OV_DIFF) ? "New Game" :
                                    (g_overlay == OV_QUIT ? "Quit" : "Close");
                ui_draw_button(&L.panel_btn1, label,
                               g_overlay_btn_pressed == 1 ? UI_BUTTON_PRESSED : 0);
            }
            if (g_overlay != OV_HELP && rect_dirty(&L.panel_btn2)) {
                ui_draw_button(&L.panel_btn2, "Cancel",
                               g_overlay_btn_pressed == 2 ? UI_BUTTON_PRESSED : 0);
            }
        }
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();

    g_dirty_all = 0;
    ui_dirty_reset(&g_dirty);
}

static void paint_now(void)
{
    if (!g_need_draw)
        return;
    g_need_draw = 0;
    paint();
}

/* ---- Counter updates ---- */

static void update_mine_counter(const Layout *L, int new_value)
{
    if (new_value == g_shown_mines)
        return;
    g_shown_mines = new_value;
    invalidate_rect(&L->mine_text);
}

static void update_time_counter(const Layout *L, int new_value)
{
    if (new_value == g_shown_time)
        return;
    g_shown_time = new_value;
    invalidate_rect(&L->time_text);
}

/* ---- Timer ---- */

static void stop_timer(void)
{
    if (g_timer_running) {
        g_timer_running = 0;
        ui_timer_cancel(g_win, TIMER_TICK);
    }
}

static void arm_timer_next(void)
{
    uint32_t elapsed = get_ticks() - g_start_tick;
    uint32_t rem = 60U - (elapsed % 60U);
    uint32_t ms = (rem * 1000U + 59U) / 60U;
    if (ms < 20U)
        ms = 20U;
    ui_timer_set(g_win, TIMER_TICK, ms);
}

static void start_timer_if_needed(int was_started)
{
    if (!was_started && g_game.started) {
        g_start_tick = get_ticks();
        g_elapsed_seconds = 0;
        g_timer_running = 1;
        if (g_game.status != MS_PLAYING)
            stop_timer();
        else
            arm_timer_next();
    }
}

static void poll_timer(void)
{
    int sec;
    Layout L;
    if (!g_timer_running)
        return;
    sec = (int)((get_ticks() - g_start_tick) / 60U);
    if (sec > 999)
        sec = 999;
    if (sec != g_elapsed_seconds) {
        g_elapsed_seconds = sec;
        if (get_layout(&L))
            update_time_counter(&L, sec);
    }
}

/* ---- Persistence (state + last difficulty) ---- */

static unsigned long next_seed(void);

static int state_path(char *out, int cap)
{
    return crisp_config_app_path(APP_NAME, "state", out, (size_t)cap);
}

static void save_state(void)
{
    char path[512];
    char buf[1024];
    int total = g_game.w * g_game.h;
    int n, i;

    if (state_path(path, sizeof(path)) != 0)
        return;
    n = snprintf(buf, sizeof(buf),
                 "version=1\ndifficulty=%d\nstatus=%d\nstarted=%d\nelapsed=%d\n"
                 "w=%d\nh=%d\nmine_count=%d\ncells=",
                 (int)g_game.difficulty, (int)g_game.status, g_game.started,
                 g_elapsed_seconds, g_game.w, g_game.h, g_game.mine_count);
    if (n < 0 || n > (int)sizeof(buf) - 16 - total)
        return;
    for (i = 0; i < total; i++) {
        int v = g_game.flags[i] ? 1 : (g_game.unsure[i] ? 2 : 0);
        if (g_game.revealed[i])
            v += 3;
        if (g_game.mines[i])
            v += 6;
        buf[n++] = (char)(v < 10 ? '0' + v : 'A' + (v - 10));
    }
    buf[n++] = '\n';
    buf[n] = '\0';
    crisp_config_write(path, buf);
}

static int cfg_int(const char *buf, const char *key, int lo, int hi, int *out)
{
    char val[32];
    int v;
    if (crisp_config_buf_get(buf, key, val, sizeof(val)) != 0 || !val[0])
        return 0;
    v = atoi(val);
    if (v < lo || v > hi)
        return 0;
    *out = v;
    return 1;
}

static int load_state(void)
{
    char path[512];
    char buf[1024];
    char cells[768];
    int diff, status, started, elapsed, w, h, mc;
    int ew, eh, em, i, total;
    MsDifficulty d;

    if (state_path(path, sizeof(path)) != 0)
        return 0;
    if (crisp_config_read_file(path, buf, sizeof(buf)) <= 0)
        return 0;
    if (!cfg_int(buf, "version", 1, 1, &diff))
        return 0;
    if (!cfg_int(buf, "difficulty", 0, 2, &diff))
        return 0;
    if (!cfg_int(buf, "status", MS_PLAYING, MS_LOST, &status))
        return 0;
    if (!cfg_int(buf, "started", 0, 1, &started))
        return 0;
    if (!cfg_int(buf, "elapsed", 0, 999, &elapsed))
        return 0;
    if (!cfg_int(buf, "w", 1, MS_MAX_W, &w))
        return 0;
    if (!cfg_int(buf, "h", 1, MS_MAX_H, &h))
        return 0;
    if (!cfg_int(buf, "mine_count", 0, MS_MAX_CELLS, &mc))
        return 0;
    d = (MsDifficulty)diff;
    ms_difficulty_info(d, &ew, &eh, &em);
    if (w != ew || h != eh || mc != em)
        return 0;
    if (crisp_config_buf_get(buf, "cells", cells, sizeof(cells)) != 0)
        return 0;
    total = w * h;
    if ((int)strlen(cells) != total)
        return 0;
    if (!started && status != MS_PLAYING)
        return 0;

    ms_game_new(&g_game, d, next_seed());
    for (i = 0; i < total; i++) {
        char ch = cells[i];
        int v;
        if (ch >= '0' && ch <= '9')
            v = ch - '0';
        else if (ch >= 'A' && ch <= 'B')
            v = 10 + (ch - 'A');
        else
            return 0;
        if (v < 0 || v > 11)
            return 0;
        g_game.flags[i] = (v % 3) == 1;
        g_game.unsure[i] = (v % 3) == 2;
        g_game.revealed[i] = (unsigned char)((v / 3) & 1);
        g_game.mines[i] = (unsigned char)((v / 6) & 1);
    }
    g_game.started = started;
    if (!started) {
        memset(g_game.mines, 0, sizeof(g_game.mines));
        memset(g_game.revealed, 0, sizeof(g_game.revealed));
    }
    g_game.elapsed_seconds = elapsed;
    g_game.status = (MsStatus)status;
    ms_game_recount(&g_game);
    return 1;
}

/* ---- Game actions ---- */

static unsigned long next_seed(void)
{
    static unsigned long counter;
    struct timeval tv;
    mouse_state_t m;
    unsigned long s;

    counter++;
    memset(&m, 0, sizeof(m));
    mouse_get(&m);
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    gettimeofday(&tv, 0);
    s = (unsigned long)(uint32_t)time(0)
      ^ ((unsigned long)(uint32_t)tv.tv_usec << 9)
      ^ ((unsigned long)(uint16_t)m.x << 17)
      ^ ((unsigned long)(uint16_t)m.y << 3)
      ^ (counter * 2654435761UL)
      ^ (unsigned long)get_ticks();
    if (!s)
        s = 0x5EED1234UL;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

static void begin_new_game(MsDifficulty d)
{
    stop_timer();
    ms_game_new(&g_game, d, next_seed());
    g_elapsed_seconds = 0;
    g_face_pressed = 0;
    g_pressed_footer = -1;
    g_overlay = OV_NONE;
    g_overlay_btn_pressed = 0;
    g_shown_mines = ms_remaining_mines(&g_game);
    g_shown_time = 0;
    invalidate_all();
    paint_now();
}

static void request_quit(void)
{
    if (g_game.status == MS_PLAYING && g_game.started) {
        g_overlay = OV_QUIT;
        g_overlay_btn_pressed = 0;
        invalidate_all();
        paint_now();
    } else {
        g_quit = 1;
    }
}

static void request_new_game(MsDifficulty d)
{
    if (g_game.status == MS_PLAYING && g_game.started) {
        g_pending_diff = (int)d;
        g_overlay = (d == g_game.difficulty) ? OV_NEW : OV_DIFF;
        g_overlay_btn_pressed = 0;
        invalidate_all();
        paint_now();
    } else {
        begin_new_game(d);
    }
}

static void invalidate_changed_cells(const Layout *L)
{
    int i;
    int minx = g_game.w, maxx = -1, miny = g_game.h, maxy = -1;
    gfx_rect_t r;

    if (g_game.changed_count <= 0)
        return;
    for (i = 0; i < g_game.changed_count; i++) {
        int cell = g_game.changed[i];
        int x = cell & 31;
        int y = cell >> 5;
        if (x < minx) minx = x;
        if (x > maxx) maxx = x;
        if (y < miny) miny = y;
        if (y > maxy) maxy = y;
    }
    if (maxx < minx || maxy < miny)
        return;
    r.x = (int16_t)(L->board.x + minx * TILE_W);
    r.y = (int16_t)(L->board.y + miny * TILE_H);
    r.w = (int16_t)((maxx - minx + 1) * TILE_W);
    r.h = (int16_t)((maxy - miny + 1) * TILE_H);
    invalidate_rect(&r);
}

static void add_changed_cell_blits(gfx_blit_batch_t *b, const Layout *L)
{
    int i;
    for (i = 0; i < g_game.changed_count; i++) {
        int cell = g_game.changed[i];
        int x = cell & 31;
        int y = cell >> 5;
        gfx_rect_t cr;
        cell_rect(L, x, y, &cr);
        add_tile_blit(b, cell_tile_sprite(&g_game, y * g_game.w + x), cr.x, cr.y);
    }
}

/* Fast in-place path: no WM dirty box, no white clear. Only the cells that
 * actually changed are blitted, then only the drawn extent is presented. */
static int paint_changed_cells_preserve(const Layout *L)
{
    static gfx_blit_batch_t blits;
    if (ui_win_begin_scroll(g_win) != 0)
        return 0;
    gfx_blit_batch_reset(&blits);
    add_changed_cell_blits(&blits, L);
    gfx_blit_batch_flush(&blits);
    ui_win_end_draw();
    ui_dirty_reset(&g_dirty);
    g_dirty_all = 0;
    return 1;
}

static int paint_end_state_preserve(const Layout *L)
{
    static gfx_blit_batch_t blits;
    int x, y;

    if (ui_win_begin_scroll(g_win) != 0)
        return 0;
    gfx_blit_batch_reset(&blits);
    add_changed_cell_blits(&blits, L);
    /* Loss: reveal the unflagged mines. Win: auto-flag remaining mines. */
    for (y = 0; y < g_game.h; y++) {
        for (x = 0; x < g_game.w; x++) {
            int idx = y * g_game.w + x;
            gfx_rect_t cr;
            if (!g_game.mines[idx] || g_game.flags[idx] ||
                g_game.unsure[idx] || g_game.revealed[idx])
                continue;
            cell_rect(L, x, y, &cr);
            add_tile_blit(&blits, cell_tile_sprite(&g_game, idx), cr.x, cr.y);
        }
    }
    add_tile_blit(&blits, face_tile_sprite(), L->face.x, L->face.y);
    gfx_blit_batch_flush(&blits);
    ui_win_end_draw();
    ui_dirty_reset(&g_dirty);
    g_dirty_all = 0;
    return 1;
}

static int paint_mark_preserve(const Layout *L, int new_remaining)
{
    static gfx_blit_batch_t blits;
    if (ui_win_begin_scroll(g_win) != 0)
        return 0;
    gfx_blit_batch_reset(&blits);
    add_changed_cell_blits(&blits, L);
    gfx_blit_batch_flush(&blits);
    if (new_remaining != g_shown_mines) {
        g_shown_mines = new_remaining;
        draw_counter_value(&L->mine_text, new_remaining);
    }
    ui_win_end_draw();
    ui_dirty_reset(&g_dirty);
    g_dirty_all = 0;
    return 1;
}

static void do_reveal_cell(int x, int y)
{
    Layout L;
    MsStatus old_status = g_game.status;
    int was_started = g_game.started;

    if (!ms_game_reveal(&g_game, x, y))
        return;
    if (!get_layout(&L))
        return;

    start_timer_if_needed(was_started);
    if (g_game.status != old_status) {
        stop_timer();
        if (!paint_end_state_preserve(&L)) {
            invalidate_rect(&L.board_frame);
            paint_now();
            invalidate_rect(&L.face);
            paint_now();
        }
    } else {
        if (!paint_changed_cells_preserve(&L)) {
            invalidate_changed_cells(&L);
            paint_now();
        }
    }
}

static void do_mark_cell(int x, int y)
{
    Layout L;
    int old_remaining;

    if (!get_layout(&L))
        return;
    old_remaining = ms_remaining_mines(&g_game);
    if (!ms_game_mark(&g_game, x, y))
        return;

    if (!paint_mark_preserve(&L, ms_remaining_mines(&g_game))) {
        /* Fallback: paint the cell first, then the counter separately so the
         * WM dirty bbox stays small. */
        invalidate_changed_cells(&L);
        paint_now();
        if (ms_remaining_mines(&g_game) != old_remaining) {
            update_mine_counter(&L, ms_remaining_mines(&g_game));
            paint_now();
        }
    }
}

/* ---- Overlay / buttons ---- */

static void close_overlay(void)
{
    if (g_overlay == OV_NONE)
        return;
    g_overlay = OV_NONE;
    g_overlay_btn_pressed = 0;
    g_face_pressed = 0;
    g_pressed_footer = -1;
    ui_capture_release();
    invalidate_all();
    paint_now();
}

static void activate_overlay_button(int which)
{
    if (which == 2) {
        close_overlay();
        return;
    }
    if (g_overlay == OV_HELP) {
        close_overlay();
        return;
    }
    if (g_overlay == OV_QUIT) {
        g_quit = 1;
        return;
    }
    if (g_overlay == OV_NEW || g_overlay == OV_DIFF) {
        MsDifficulty d = (MsDifficulty)g_pending_diff;
        begin_new_game(d);
    }
}

static void footer_activate(int i)
{
    if (i < 3) {
        request_new_game((MsDifficulty)i);
    } else if (i == BTN_HELP) {
        g_overlay = OV_HELP;
        g_overlay_btn_pressed = 0;
        invalidate_all();
        paint_now();
    } else if (i == BTN_QUIT) {
        request_quit();
    }
}

/* ---- Input ---- */

static void handle_mouse_down(const ui_event_t *ev, const Layout *L)
{
    int cx, cy;
    int i;

    if (ev->buttons && !(ev->buttons & UI_BTN_LEFT))
        return;
    if (g_overlay != OV_NONE) {
        if (gfx_rect_contains(&L->panel_btn1, ev->x, ev->y)) {
            g_overlay_btn_pressed = 1;
            ui_capture_set(g_win);
            invalidate_rect(&L->panel_btn1);
            paint_now();
        } else if (g_overlay != OV_HELP &&
                   gfx_rect_contains(&L->panel_btn2, ev->x, ev->y)) {
            g_overlay_btn_pressed = 2;
            ui_capture_set(g_win);
            invalidate_rect(&L->panel_btn2);
            paint_now();
        }
        return;
    }
    if (gfx_rect_contains(&L->face, ev->x, ev->y)) {
        g_face_pressed = 1;
        ui_capture_set(g_win);
        invalidate_rect(&L->face);
        paint_now();
        return;
    }
    for (i = 0; i < BTN_COUNT; i++) {
        if (gfx_rect_contains(&L->btns[i], ev->x, ev->y)) {
            g_pressed_footer = i;
            ui_capture_set(g_win);
            invalidate_rect(&L->btns[i]);
            paint_now();
            return;
        }
    }
    if (g_game.status != MS_PLAYING)
        return;
    if (!point_to_cell(L, ev->x, ev->y, &cx, &cy))
        return;
    if (ev->mods & (UI_MOD_OPT | UI_MOD_CMD))
        do_mark_cell(cx, cy);
    else
        do_reveal_cell(cx, cy);
}

static void handle_mouse_up(const ui_event_t *ev, const Layout *L)
{
    if (g_overlay_btn_pressed) {
        int which = g_overlay_btn_pressed;
        gfx_rect_t *r = (which == 1) ? (gfx_rect_t *)&L->panel_btn1 : (gfx_rect_t *)&L->panel_btn2;
        g_overlay_btn_pressed = 0;
        ui_capture_release();
        invalidate_rect(r);
        paint_now();
        if (gfx_rect_contains(r, ev->x, ev->y))
            activate_overlay_button(which);
        return;
    }
    if (g_face_pressed) {
        g_face_pressed = 0;
        ui_capture_release();
        invalidate_rect(&L->face);
        paint_now();
        if (gfx_rect_contains(&L->face, ev->x, ev->y))
            request_new_game(g_game.difficulty);
        return;
    }
    if (g_pressed_footer >= 0) {
        int i = g_pressed_footer;
        g_pressed_footer = -1;
        ui_capture_release();
        invalidate_rect(&L->btns[i]);
        paint_now();
        if (gfx_rect_contains(&L->btns[i], ev->x, ev->y))
            footer_activate(i);
        return;
    }
}

static void handle_context(const ui_event_t *ev, const Layout *L)
{
    int cx, cy;
    if (g_overlay != OV_NONE || g_game.status != MS_PLAYING)
        return;
    if (point_to_cell(L, ev->x, ev->y, &cx, &cy))
        do_mark_cell(cx, cy);
}

static void handle_key(const ui_event_t *ev)
{
    if (g_overlay != OV_NONE)
        return;
    if ((ev->mods & UI_MOD_CTRL) && (ev->key == 'n' || ev->key == 'N'))
        request_new_game(g_game.difficulty);
}

/* ---- Main ---- */

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_event_t ev;
    int i;

    if (crisp_maybe_help(argc, argv, APP_NAME))
        return 0;
    if (ui_init() != 0)
        return 1;

    {
        int fid = gfx_font_find("Helvetica 12");
        gfx_font_info_t fi;
        if (fid < 0)
            fid = UI_FONT_HEADER;
        g_counter_font = fid;
        g_counter_font_h = 12;
        if (gfx_font_info(fid, &fi) == 0 && fi.height > 0)
            g_counter_font_h = fi.height;

        fid = gfx_font_find("Helvetica 18");
        if (fid < 0)
            fid = UI_FONT_HEADER;
        g_title_font = fid;
        g_title_font_h = 18;
        if (gfx_font_info(fid, &fi) == 0 && fi.height > 0)
            g_title_font_h = fi.height;
    }
    for (i = 0; i < BTN_COUNT; i++)
        g_footer_w[i] = text_width(g_footer_labels[i]) + 14;
    g_confirm_w[0] = text_width("New Game") + 18;
    g_confirm_w[1] = text_width("Quit") + 18;
    g_confirm_w[2] = text_width("Cancel") + 18;
    g_confirm_w[3] = text_width("Close") + 18;

    {
        int restored = load_state();
        if (!restored)
            ms_game_new(&g_game, MS_BEGINNER, next_seed());
        ui_dirty_reset(&g_dirty);
        g_shown_mines = ms_remaining_mines(&g_game);
        g_elapsed_seconds = restored ? g_game.elapsed_seconds : 0;
        g_shown_time = g_elapsed_seconds;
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

    if (g_game.status == MS_PLAYING && g_game.started) {
        g_start_tick = get_ticks() - (uint32_t)g_elapsed_seconds * 60U;
        g_timer_running = 1;
        arm_timer_next();
    }

    g_dirty_all = 1;
    ui_win_invalidate(g_win, 0);
    paint_now();

    while (!g_quit) {
        Layout L;
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE) {
            break;
        } else if (ev.type == UI_EV_REDRAW || ev.type == UI_EV_RESIZE) {
            g_dirty_all = 1;
            paint();
            g_need_draw = 0;
        } else if (ev.type == UI_EV_TIMER) {
            if (ev.key == TIMER_TICK) {
                poll_timer();
                if (g_timer_running)
                    arm_timer_next();
            }
        } else if (ev.type == UI_EV_KEY) {
            handle_key(&ev);
        } else if (ev.type == UI_EV_CONTEXT) {
            if (get_layout(&L))
                handle_context(&ev, &L);
        } else if (ev.type == UI_EV_MOUSE_DOWN) {
            if (get_layout(&L))
                handle_mouse_down(&ev, &L);
        } else if (ev.type == UI_EV_MOUSE_UP) {
            if (get_layout(&L))
                handle_mouse_up(&ev, &L);
        } else if (ev.type == UI_EV_FOCUS) {
            if (g_face_pressed || g_pressed_footer >= 0 || g_overlay_btn_pressed) {
                g_face_pressed = 0;
                g_pressed_footer = -1;
                g_overlay_btn_pressed = 0;
                ui_capture_release();
                invalidate_all();
            }
        }
        paint_now();
    }

    stop_timer();
    save_state();
    ui_shutdown();
    return 0;
}
