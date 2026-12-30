/* crisp-wordle — pure game state, scoring and keyboard tracking */
#include "game.h"

static void copy_word(const char src[WORD_LEN], char dst[WORD_LEN])
{
    int i;
    for (i = 0; i < WORD_LEN; i++)
        dst[i] = src[i];
}

void game_clear(Game *g)
{
    int r, c, i;

    for (r = 0; r < MAX_GUESSES; r++) {
        for (c = 0; c < WORD_LEN; c++) {
            g->letters[r][c] = 0;
            g->states[r][c] = CELL_EMPTY;
        }
    }
    for (i = 0; i < 26; i++)
        g->keys[i] = KEY_UNUSED;
    g->row = 0;
    g->col = 0;
    g->status = GAME_PLAYING;
}

void game_new(Game *g, unsigned long *rng)
{
    words_pick_answer(rng, g->answer);
    game_clear(g);
}

void game_set_answer(Game *g, const char answer[WORD_LEN])
{
    copy_word(answer, g->answer);
    game_clear(g);
}

int game_type_letter(Game *g, char letter)
{
    if (g->status != GAME_PLAYING)
        return 0;
    if (letter >= 'a' && letter <= 'z')
        letter = (char)(letter - 'a' + 'A');
    if (letter < 'A' || letter > 'Z')
        return 0;
    if (g->row < 0 || g->row >= MAX_GUESSES || g->col < 0 || g->col >= WORD_LEN)
        return 0;
    g->letters[g->row][g->col] = letter;
    g->states[g->row][g->col] = CELL_FILLED;
    g->col++;
    return 1;
}

int game_backspace(Game *g)
{
    if (g->status != GAME_PLAYING)
        return 0;
    if (g->col <= 0)
        return 0;
    g->col--;
    g->letters[g->row][g->col] = 0;
    g->states[g->row][g->col] = CELL_EMPTY;
    return 1;
}

void game_eval_row(const char guess[WORD_LEN], const char answer[WORD_LEN],
                   unsigned char out[WORD_LEN])
{
    unsigned char used[WORD_LEN];
    int i, j;

    for (i = 0; i < WORD_LEN; i++) {
        out[i] = CELL_ABSENT;
        used[i] = 0;
    }
    /* Exact matches first, consuming answer slots. */
    for (i = 0; i < WORD_LEN; i++) {
        if (guess[i] == answer[i]) {
            out[i] = CELL_CORRECT;
            used[i] = 1;
        }
    }
    /* Then present-but-wrong-place against remaining slots. */
    for (i = 0; i < WORD_LEN; i++) {
        if (out[i] == CELL_CORRECT)
            continue;
        for (j = 0; j < WORD_LEN; j++) {
            if (!used[j] && guess[i] == answer[j]) {
                out[i] = CELL_PRESENT;
                used[j] = 1;
                break;
            }
        }
    }
}

static void promote_key(Game *g, char letter, unsigned char state)
{
    int idx;
    unsigned char kstate;

    if (letter < 'A' || letter > 'Z')
        return;
    idx = letter - 'A';
    if (state == CELL_CORRECT)
        kstate = KEY_CORRECT;
    else if (state == CELL_PRESENT)
        kstate = KEY_PRESENT;
    else
        kstate = KEY_ABSENT;
    if (kstate > g->keys[idx])
        g->keys[idx] = kstate;
}

int game_submit(Game *g)
{
    unsigned char result[WORD_LEN];
    char guess[WORD_LEN];
    int i, all_correct;

    if (g->status != GAME_PLAYING)
        return SUBMIT_GAME_OVER;
    if (g->col < WORD_LEN)
        return SUBMIT_TOO_SHORT;
    for (i = 0; i < WORD_LEN; i++)
        guess[i] = g->letters[g->row][i];
    if (!words_is_valid(guess))
        return SUBMIT_NOT_IN_LIST;

    game_eval_row(guess, g->answer, result);
    all_correct = 1;
    for (i = 0; i < WORD_LEN; i++) {
        g->states[g->row][i] = result[i];
        if (result[i] != CELL_CORRECT)
            all_correct = 0;
        promote_key(g, guess[i], result[i]);
    }
    if (all_correct) {
        g->status = GAME_WON;
        return SUBMIT_OK;
    }
    if (g->row + 1 >= MAX_GUESSES) {
        g->status = GAME_LOST;
        return SUBMIT_OK;
    }
    g->row++;
    g->col = 0;
    return SUBMIT_OK;
}
