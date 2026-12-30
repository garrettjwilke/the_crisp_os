/* crisp-minesweeper — pure game state, first-click-safe mines, chording */
#ifndef MS_GAME_H
#define MS_GAME_H

#define MS_MAX_W 30
#define MS_MAX_H 16
#define MS_MAX_CELLS (MS_MAX_W * MS_MAX_H)

typedef enum {
    MS_BEGINNER = 0,
    MS_INTERMEDIATE,
    MS_EXPERT
} MsDifficulty;

typedef enum {
    MS_PLAYING = 0,
    MS_WON,
    MS_LOST
} MsStatus;

typedef struct {
    int          w, h, mine_count;
    int          flag_count;
    int          revealed_count;
    int          started;        /* timer starts on first reveal */
    int          elapsed_seconds;
    MsStatus     status;
    MsDifficulty difficulty;
    unsigned char mines[MS_MAX_CELLS];
    unsigned char flags[MS_MAX_CELLS];
    unsigned char unsure[MS_MAX_CELLS];
    unsigned char revealed[MS_MAX_CELLS];
    unsigned char counts[MS_MAX_CELLS];

    /* Cells changed by the last reveal/mark action. */
    unsigned short changed[MS_MAX_CELLS];
    int            changed_count;

    /* Scratch for placement and flood fill. */
    unsigned short stack[MS_MAX_CELLS];
    unsigned char  queued[MS_MAX_CELLS];
    unsigned long  rng;
} MsGame;

void ms_difficulty_info(MsDifficulty d, int *w, int *h, int *mines);
void ms_game_new(MsGame *g, MsDifficulty d, unsigned long seed);
int  ms_game_mark(MsGame *g, int x, int y);
int  ms_game_reveal(MsGame *g, int x, int y);
int  ms_remaining_mines(const MsGame *g);
void ms_game_recount(MsGame *g);

#endif
