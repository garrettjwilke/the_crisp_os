/* crisp-picross - pure Picross rules and board state (no OS dependencies) */
#ifndef CRISP_PICROSS_GAME_H
#define CRISP_PICROSS_GAME_H

#include <stdint.h>

#define PC_MAX_DIM              25
#define PC_MAX_CELLS            (PC_MAX_DIM * PC_MAX_DIM)
#define PC_MAX_HINTS            16
#define PC_TIME_START_SECONDS   (15 * 60)
#define PC_MISTAKE_PENALTY      (90)
#define PC_RANDOM_DENSITY       55

typedef enum {
    PC_CELL_EMPTY = 0,
    PC_CELL_FILL,
    PC_CELL_CROSS,
    PC_CELL_MISTAKE
} PcCellState;

typedef enum {
    PC_FOCUS_BOARD = 0,
    PC_FOCUS_HINT
} PcFocus;

typedef enum {
    PC_HINT_ROW = 0,
    PC_HINT_COL
} PcHintSide;

typedef enum {
    PC_CHISEL_NOOP = 0,
    PC_CHISEL_FILLED,
    PC_CHISEL_MISTAKE
} PcChiselResult;

typedef struct {
    uint8_t  width;
    uint8_t  height;
    uint8_t  solution[PC_MAX_CELLS];   /* 0 empty, 1 filled */
    uint8_t  cells[PC_MAX_CELLS];      /* PcCellState */

    uint8_t  row_hints[PC_MAX_DIM][PC_MAX_HINTS];
    uint8_t  col_hints[PC_MAX_DIM][PC_MAX_HINTS];
    uint8_t  row_hint_count[PC_MAX_DIM];
    uint8_t  col_hint_count[PC_MAX_DIM];
    uint8_t  row_marked[PC_MAX_DIM][PC_MAX_HINTS];
    uint8_t  col_marked[PC_MAX_DIM][PC_MAX_HINTS];
    uint8_t  max_row_hints;
    uint8_t  max_col_hints;

    uint8_t  focus;                    /* PcFocus */
    uint8_t  hint_side;                /* PcHintSide */
    uint8_t  hint_line;
    uint8_t  hint_depth;               /* 0 = clue nearest the board */
    uint8_t  cursor_x;
    uint8_t  cursor_y;

    uint8_t  is_solved;
    uint8_t  is_lost;
    int32_t  time_seconds;             /* remaining countdown time */
} PicrossBoard;

/* Initialise from packed solution: cell i -> bit (i & 7) of byte i >> 3. */
void pc_board_init(PicrossBoard *b, int w, int h, const uint8_t *packed_bits);

/* Initialise from explicit 0/1 cells (row-major). Used by random/state load. */
void pc_board_init_solution(PicrossBoard *b, int w, int h, const uint8_t *solution_cells);

/* Generate a random square puzzle (55% density) with the supplied seed. */
void pc_board_init_random(PicrossBoard *b, int size, uint32_t seed);

void pc_board_compute_hints(PicrossBoard *b);

void pc_board_move_cursor(PicrossBoard *b, int dx, int dy);

/* Returns the focused clue slot (0..count-1) or -1 when not on a clue. */
int  pc_hint_focus_slot(const PicrossBoard *b);
int  pc_toggle_hint_mark(PicrossBoard *b);

PcChiselResult pc_chisel(PicrossBoard *b);
PcChiselResult pc_chisel_at(PicrossBoard *b, int x, int y);
void pc_mark(PicrossBoard *b);
void pc_mark_at(PicrossBoard *b, int x, int y, int toggle);
void pc_paint_mark_at(PicrossBoard *b, int x, int y);
int  pc_check_win(PicrossBoard *b);
void pc_tick_second(PicrossBoard *b);

static inline int pc_cell_index(const PicrossBoard *b, int x, int y)
{
    return y * (int)b->width + x;
}

#endif /* CRISP_PICROSS_GAME_H */
