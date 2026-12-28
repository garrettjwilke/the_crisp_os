/*
 * Fixed screensaver catalog. Checkerboard is index 0, the Crisp default.
 */
#include "crisp_saver.h"
#include <string.h>

extern const crisp_saver_def_t crisp_saver_checker;
extern const crisp_saver_def_t crisp_saver_bars;
extern const crisp_saver_def_t crisp_saver_ball;
extern const crisp_saver_def_t crisp_saver_stars;

static const crisp_saver_def_t *const g_savers[CRISP_SAVER_COUNT] = {
    &crisp_saver_checker,
    &crisp_saver_bars,
    &crisp_saver_ball,
    &crisp_saver_stars
};

int crisp_saver_count(void)
{
    return CRISP_SAVER_COUNT;
}

const crisp_saver_def_t *crisp_saver_get(int index)
{
    if (index < 0 || index >= CRISP_SAVER_COUNT)
        return g_savers[0];
    return g_savers[index];
}

int crisp_saver_find(const char *id)
{
    int i;
    if (!id || !id[0])
        return 0;
    for (i = 0; i < CRISP_SAVER_COUNT; i++) {
        if (strcmp(g_savers[i]->id, id) == 0)
            return i;
    }
    return -1;
}
