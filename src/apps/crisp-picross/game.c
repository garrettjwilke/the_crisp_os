/* crisp-picross - pure Picross rules and board state (no OS dependencies) */
#include <string.h>
#include "game.h"

static uint8_t g_tmp_solution[PC_MAX_CELLS];

static uint32_t pc_rng_next(uint32_t *s)
{
    uint32_t x = *s ? *s : 0x9E3779B9UL;
    x ^= (x << 13) & 0xFFFFFFFFUL;
    x ^= x >> 17;
    x ^= (x << 5) & 0xFFFFFFFFUL;
    *s = x;
    return x;
}

static void line_hints(const uint8_t *line, int len, uint8_t *out, uint8_t *count)
{
    int i;
    int run = 0;
    int n = 0;

    for (i = 0; i < len; i++) {
        if (line[i]) {
            run++;
        } else if (run > 0) {
            if (n < PC_MAX_HINTS)
                out[n++] = (uint8_t)run;
            run = 0;
        }
    }
    if (run > 0 && n < PC_MAX_HINTS)
        out[n++] = (uint8_t)run;
    if (n == 0) {
        out[0] = 0;
        n = 1;
    }
    *count = (uint8_t)n;
}

void pc_board_compute_hints(PicrossBoard *b)
{
    uint8_t line[PC_MAX_DIM];
    int x, y;
    uint8_t maxr = 0, maxc = 0;

    memset(b->row_hints, 0, sizeof(b->row_hints));
    memset(b->col_hints, 0, sizeof(b->col_hints));
    memset(b->row_hint_count, 0, sizeof(b->row_hint_count));
    memset(b->col_hint_count, 0, sizeof(b->col_hint_count));

    for (y = 0; y < (int)b->height; y++) {
        for (x = 0; x < (int)b->width; x++)
            line[x] = b->solution[y * (int)b->width + x];
        line_hints(line, (int)b->width, b->row_hints[y], &b->row_hint_count[y]);
        if (b->row_hint_count[y] > maxr)
            maxr = b->row_hint_count[y];
    }

    for (x = 0; x < (int)b->width; x++) {
        for (y = 0; y < (int)b->height; y++)
            line[y] = b->solution[y * (int)b->width + x];
        line_hints(line, (int)b->height, b->col_hints[x], &b->col_hint_count[x]);
        if (b->col_hint_count[x] > maxc)
            maxc = b->col_hint_count[x];
    }

    b->max_row_hints = maxr;
    b->max_col_hints = maxc;
}

void pc_board_init_solution(PicrossBoard *b, int w, int h, const uint8_t *solution_cells)
{
    int i, total;

    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (w > PC_MAX_DIM) w = PC_MAX_DIM;
    if (h > PC_MAX_DIM) h = PC_MAX_DIM;
    total = w * h;

    memset(b, 0, sizeof(*b));
    b->width = (uint8_t)w;
    b->height = (uint8_t)h;
    for (i = 0; i < total; i++)
        b->solution[i] = solution_cells[i] ? 1 : 0;
    for (i = 0; i < total; i++)
        b->cells[i] = PC_CELL_EMPTY;

    b->focus = PC_FOCUS_BOARD;
    b->hint_side = PC_HINT_ROW;
    b->cursor_x = 0;
    b->cursor_y = 0;
    b->time_seconds = PC_TIME_START_SECONDS;
    pc_board_compute_hints(b);
}

void pc_board_init(PicrossBoard *b, int w, int h, const uint8_t *packed_bits)
{
    int i, total;

    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (w > PC_MAX_DIM) w = PC_MAX_DIM;
    if (h > PC_MAX_DIM) h = PC_MAX_DIM;
    total = w * h;

    memset(g_tmp_solution, 0, (size_t)total);
    for (i = 0; i < total; i++)
        g_tmp_solution[i] = (uint8_t)((packed_bits[i >> 3] >> (i & 7)) & 1);
    pc_board_init_solution(b, w, h, g_tmp_solution);
}

void pc_board_init_random(PicrossBoard *b, int size, uint32_t seed)
{
    int cells, target, placed;
    int guard = 0;
    uint32_t rng = seed ? seed : 0x9E3779B9UL;

    if (size < 5) size = 5;
    if (size > PC_MAX_DIM) size = PC_MAX_DIM;
    cells = size * size;
    target = (cells * PC_RANDOM_DENSITY) / 100;
    if (target < 1) target = 1;
    if (target >= cells) target = cells - 1;

    memset(g_tmp_solution, 0, (size_t)cells);
    placed = 0;
    while (placed < target && guard < 8192) {
        int idx = (int)(pc_rng_next(&rng) % (uint32_t)cells);
        guard++;
        if (!g_tmp_solution[idx]) {
            g_tmp_solution[idx] = 1;
            placed++;
        }
    }
    pc_board_init_solution(b, size, size, g_tmp_solution);
}

static int hint_count_at(const PicrossBoard *b, int side, int line)
{
    if (side == PC_HINT_ROW)
        return b->row_hint_count[line];
    return b->col_hint_count[line];
}

static void clamp_hint_depth(PicrossBoard *b)
{
    int count = hint_count_at(b, b->hint_side, b->hint_line);
    if (count < 1) count = 1;
    if (b->hint_depth >= count)
        b->hint_depth = (uint8_t)(count - 1);
}

static void move_on_board(PicrossBoard *b, int dx, int dy)
{
    int nx = (int)b->cursor_x + dx;
    int ny = (int)b->cursor_y + dy;

    if (dx < 0 && b->cursor_x == 0) {
        b->focus = PC_FOCUS_HINT;
        b->hint_side = PC_HINT_ROW;
        b->hint_line = b->cursor_y;
        b->hint_depth = 0;
        return;
    }
    if (dy < 0 && b->cursor_y == 0) {
        b->focus = PC_FOCUS_HINT;
        b->hint_side = PC_HINT_COL;
        b->hint_line = b->cursor_x;
        b->hint_depth = 0;
        return;
    }
    if (nx < 0) nx = 0;
    if (nx >= (int)b->width) nx = (int)b->width - 1;
    if (ny < 0) ny = 0;
    if (ny >= (int)b->height) ny = (int)b->height - 1;
    b->cursor_x = (uint8_t)nx;
    b->cursor_y = (uint8_t)ny;
}

static void move_on_hints(PicrossBoard *b, int dx, int dy)
{
    if (b->hint_side == PC_HINT_ROW) {
        if (dx > 0) {
            if (b->hint_depth == 0) {
                b->focus = PC_FOCUS_BOARD;
                b->cursor_x = 0;
                b->cursor_y = b->hint_line;
            } else {
                b->hint_depth--;
            }
            return;
        }
        if (dx < 0) {
            int count = hint_count_at(b, PC_HINT_ROW, b->hint_line);
            if ((int)b->hint_depth + 1 < count)
                b->hint_depth++;
            return;
        }
        if (dy != 0) {
            int next = (int)b->hint_line + dy;
            if (next < 0) next = 0;
            if (next >= (int)b->height) next = (int)b->height - 1;
            b->hint_line = (uint8_t)next;
            clamp_hint_depth(b);
        }
        return;
    }

    /* Column hint margin: up/down walks the clues, left/right changes column. */
    if (dy > 0) {
        if (b->hint_depth == 0) {
            b->focus = PC_FOCUS_BOARD;
            b->cursor_x = b->hint_line;
            b->cursor_y = 0;
        } else {
            b->hint_depth--;
        }
        return;
    }
    if (dy < 0) {
        int count = hint_count_at(b, PC_HINT_COL, b->hint_line);
        if ((int)b->hint_depth + 1 < count)
            b->hint_depth++;
        return;
    }
    if (dx != 0) {
        int next = (int)b->hint_line + dx;
        if (next < 0) next = 0;
        if (next >= (int)b->width) next = (int)b->width - 1;
        b->hint_line = (uint8_t)next;
        clamp_hint_depth(b);
    }
}

void pc_board_move_cursor(PicrossBoard *b, int dx, int dy)
{
    if (!dx && !dy)
        return;
    if (dx && dy)
        dy = 0;
    if (b->focus == PC_FOCUS_HINT)
        move_on_hints(b, dx, dy);
    else
        move_on_board(b, dx, dy);
}

int pc_hint_focus_slot(const PicrossBoard *b)
{
    int count;

    if (b->focus != PC_FOCUS_HINT)
        return -1;
    count = hint_count_at(b, b->hint_side, b->hint_line);
    if (count < 1 || (int)b->hint_depth >= count)
        return -1;
    return count - 1 - (int)b->hint_depth;
}

int pc_toggle_hint_mark(PicrossBoard *b)
{
    int slot = pc_hint_focus_slot(b);

    if (slot < 0)
        return 0;
    if (b->hint_side == PC_HINT_ROW) {
        b->row_marked[b->hint_line][slot] ^= 1;
        return 1;
    }
    b->col_marked[b->hint_line][slot] ^= 1;
    return 1;
}

int pc_check_win(PicrossBoard *b)
{
    int i, total = (int)b->width * (int)b->height;

    for (i = 0; i < total; i++) {
        int filled = (b->cells[i] == PC_CELL_FILL) ? 1 : 0;
        int should = b->solution[i] ? 1 : 0;
        if (filled != should) {
            b->is_solved = 0;
            return 0;
        }
    }
    b->is_solved = 1;
    return 1;
}

static PcChiselResult chisel_cell_index(PicrossBoard *b, int idx)
{
    uint8_t state = b->cells[idx];

    if (state == PC_CELL_FILL || state == PC_CELL_MISTAKE)
        return PC_CHISEL_NOOP;

    if (b->solution[idx]) {
        b->cells[idx] = PC_CELL_FILL;
        pc_check_win(b);
        return PC_CHISEL_FILLED;
    }

    b->cells[idx] = PC_CELL_MISTAKE;
    b->time_seconds -= PC_MISTAKE_PENALTY;
    if (b->time_seconds < 0)
        b->time_seconds = 0;
    if (b->time_seconds <= 0)
        b->is_lost = 1;
    return PC_CHISEL_MISTAKE;
}

PcChiselResult pc_chisel(PicrossBoard *b)
{
    if (b->focus != PC_FOCUS_BOARD || b->is_solved || b->is_lost)
        return PC_CHISEL_NOOP;
    return chisel_cell_index(b, pc_cell_index(b, b->cursor_x, b->cursor_y));
}

PcChiselResult pc_chisel_at(PicrossBoard *b, int x, int y)
{
    if (x < 0 || y < 0 || x >= (int)b->width || y >= (int)b->height)
        return PC_CHISEL_NOOP;
    b->focus = PC_FOCUS_BOARD;
    b->cursor_x = (uint8_t)x;
    b->cursor_y = (uint8_t)y;
    if (b->is_solved || b->is_lost)
        return PC_CHISEL_NOOP;
    return chisel_cell_index(b, pc_cell_index(b, x, y));
}

static void mark_index(PicrossBoard *b, int idx, int toggle)
{
    uint8_t state = b->cells[idx];

    if (state == PC_CELL_MISTAKE || state == PC_CELL_FILL)
        return;
    if (toggle) {
        if (state == PC_CELL_EMPTY)
            b->cells[idx] = PC_CELL_CROSS;
        else if (state == PC_CELL_CROSS)
            b->cells[idx] = PC_CELL_EMPTY;
    } else if (state == PC_CELL_EMPTY) {
        b->cells[idx] = PC_CELL_CROSS;
    }
}

void pc_mark(PicrossBoard *b)
{
    if (b->focus != PC_FOCUS_BOARD || b->is_solved || b->is_lost)
        return;
    mark_index(b, pc_cell_index(b, b->cursor_x, b->cursor_y), 1);
}

void pc_mark_at(PicrossBoard *b, int x, int y, int toggle)
{
    if (x < 0 || y < 0 || x >= (int)b->width || y >= (int)b->height)
        return;
    b->focus = PC_FOCUS_BOARD;
    b->cursor_x = (uint8_t)x;
    b->cursor_y = (uint8_t)y;
    if (b->is_solved || b->is_lost)
        return;
    mark_index(b, pc_cell_index(b, x, y), toggle);
}

void pc_paint_mark_at(PicrossBoard *b, int x, int y)
{
    if (x < 0 || y < 0 || x >= (int)b->width || y >= (int)b->height)
        return;
    b->focus = PC_FOCUS_BOARD;
    b->cursor_x = (uint8_t)x;
    b->cursor_y = (uint8_t)y;
    if (b->is_solved || b->is_lost)
        return;
    mark_index(b, pc_cell_index(b, x, y), 0);
}

void pc_tick_second(PicrossBoard *b)
{
    if (b->is_solved || b->is_lost)
        return;
    if (b->time_seconds > 0)
        b->time_seconds--;
    if (b->time_seconds <= 0) {
        b->time_seconds = 0;
        b->is_lost = 1;
    }
}
