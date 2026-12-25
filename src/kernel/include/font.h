/*
 * the crisp kernel — unified font registry & on-demand .cfnt cache
 */
#ifndef THE_CRISP_FONT_H
#define THE_CRISP_FONT_H

#include <stdint.h>
#include "crisp_api.h"

#define FONT_MAX           32
#define FONT_CACHE_BUDGET  (64U * 1024U)

typedef struct {
    char           name[16];
    uint16_t       flags;       /* GFX_FONT_F_* */
    uint8_t        first_char;
    uint8_t        glyph_count;
    uint8_t        height;
    uint8_t        ascent;
    uint8_t        descent;
    uint8_t        leading;
    uint8_t        max_width;
    uint8_t        row_bytes;   /* 1 (<=8px), 2 (<=16px), 3 (<=24px) */
    const uint8_t *advance;     /* NULL => fixed width max_width */
    const uint8_t *bitmap;      /* glyph_count * height * row_bytes */
} crisp_font_t;

void                font_init(void);
void                font_scan_disk(void);
int                 font_count(void);
int                 font_get_info(int id, gfx_font_info_t *out);
int                 font_find(const char *name);
const crisp_font_t *font_acquire(int id, int active_pin_id);

#endif /* THE_CRISP_FONT_H */
