/* crisp-wordle — packed word list lookup */
#ifndef WORDS_H
#define WORDS_H

#define WORD_LEN 5

extern const unsigned long crisp_word_count;
extern const unsigned long crisp_answer_count;
extern const char crisp_dictionary[];
extern const char crisp_answers[];

/* Pick a uniformly random answer using the app's xorshift PRNG. */
void words_pick_answer(unsigned long *rng, char out[WORD_LEN]);
unsigned long words_next_rng(unsigned long *state);

/* 1 if the uppercase 5-letter word is in the guess dictionary. */
int words_is_valid(const char word[WORD_LEN]);

#endif
