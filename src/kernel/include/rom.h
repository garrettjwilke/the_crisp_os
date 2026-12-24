/*
 * the crisp kernel — Mac ROM resource helpers
 *
 * Compact Mac ROM stays mapped at 0x400000. These readers copy artwork
 * (Chicago 12, the standard arrow) without calling Toolbox traps.
 */
#ifndef THE_CRISP_ROM_H
#define THE_CRISP_ROM_H

#include <stdint.h>
#include <stdbool.h>

#define ROM_CHICAGO_FIRST  32
#define ROM_CHICAGO_COUNT  95
#define ROM_CHICAGO_H      15

bool rom_load_chicago(uint16_t bits[ROM_CHICAGO_COUNT][16],
                      uint8_t width[ROM_CHICAGO_COUNT]);
bool rom_load_arrow(uint16_t ink[16], uint16_t mask[16],
                    int16_t *hotx, int16_t *hoty);

#endif /* THE_CRISP_ROM_H */
