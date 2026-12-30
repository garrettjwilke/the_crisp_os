/* crisp-wordle — sorted 5-letter dictionary + curated answers */
#include "words.h"

static int word_cmp(const char *a, const char *b)
{
    int i;
    for (i = 0; i < WORD_LEN; i++) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca != cb)
            return (ca < cb) ? -1 : 1;
    }
    return 0;
}

unsigned long words_next_rng(unsigned long *state)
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

void words_pick_answer(unsigned long *rng, char out[WORD_LEN])
{
    unsigned long index;
    const char *src;
    int i;

    if (!crisp_answer_count) {
        for (i = 0; i < WORD_LEN; i++)
            out[i] = 'A';
        return;
    }
    index = words_next_rng(rng) % crisp_answer_count;
    src = crisp_answers + index * WORD_LEN;
    for (i = 0; i < WORD_LEN; i++)
        out[i] = src[i];
}

int words_is_valid(const char word[WORD_LEN])
{
    unsigned long lo = 0;
    unsigned long hi = crisp_word_count;

    while (lo < hi) {
        unsigned long mid = lo + (hi - lo) / 2;
        int cmp = word_cmp(word, crisp_dictionary + mid * WORD_LEN);
        if (cmp == 0)
            return 1;
        if (cmp < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return 0;
}
