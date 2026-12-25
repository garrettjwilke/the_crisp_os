/*
 * the crisp kernel — Mac ROM resource helpers
 *
 * Compact Mac ROM stays mapped at 0x400000. These readers copy artwork
 * (Chicago 12, Geneva 9/12, Monaco 9, and the standard arrow) without
 * calling Toolbox traps.
 */
#ifndef THE_CRISP_ROM_H
#define THE_CRISP_ROM_H

#include <stdint.h>
#include <stdbool.h>

#define ROM_FONT_FIRST       32
#define ROM_FONT_COUNT       95

#define ROM_FONT_CHICAGO_12  12
#define ROM_FONT_GENEVA_9    393
#define ROM_FONT_GENEVA_12   396
#define ROM_FONT_MONACO_9    521

typedef struct {
    uint8_t height;
    uint8_t ascent;
    uint8_t descent;
    uint8_t leading;
    uint8_t max_width;
    uint8_t row_bytes;
} rom_font_metrics_t;

bool rom_probe_font(int16_t res_id, rom_font_metrics_t *out);
bool rom_load_font(int16_t res_id, uint8_t *advance_out, uint8_t *bitmap_out,
                   uint8_t row_bytes, uint8_t height);
bool rom_load_arrow(uint16_t ink[16], uint16_t mask[16],
                    int16_t *hotx, int16_t *hoty);
bool rom_load_curs(int16_t id, uint16_t ink[16], uint16_t mask[16],
                   int16_t *hotx, int16_t *hoty);

#endif /* THE_CRISP_ROM_H */
