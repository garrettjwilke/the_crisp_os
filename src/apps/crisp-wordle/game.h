/* crisp-wordle — pure game state & scoring */
#ifndef GAME_H
#define GAME_H

#include "words.h"

#define MAX_GUESSES 6

enum {
    CELL_EMPTY = 0,
    CELL_FILLED,
    CELL_CORRECT,
    CELL_PRESENT,
    CELL_ABSENT
};

enum {
    GAME_PLAYING = 0,
    GAME_WON,
    GAME_LOST
};

enum {
    SUBMIT_OK = 0,
    SUBMIT_TOO_SHORT,
    SUBMIT_NOT_IN_LIST,
    SUBMIT_GAME_OVER
};

/* Keyboard letter strength: only ever promoted, never downgraded. */
enum {
    KEY_UNUSED = 0,
    KEY_ABSENT,
    KEY_PRESENT,
    KEY_CORRECT
};

typedef struct {
    char          answer[WORD_LEN];
    char          letters[MAX_GUESSES][WORD_LEN];
    unsigned char states[MAX_GUESSES][WORD_LEN];
    unsigned char keys[26];
    int           row;
    int           col;
    int           status;
} Game;

void game_new(Game *g, unsigned long *rng);
void game_set_answer(Game *g, const char answer[WORD_LEN]);

int game_type_letter(Game *g, char letter);
int game_backspace(Game *g);
int game_submit(Game *g);

void game_eval_row(const char guess[WORD_LEN], const char answer[WORD_LEN],
                   unsigned char out[WORD_LEN]);
void game_clear(Game *g);

#endif
