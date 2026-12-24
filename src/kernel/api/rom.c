/*
 * the crisp kernel — read FONT 12 and the standard arrow from the Mac ROM
 */
#include "rom.h"
#include "crisp.h"
#include "kstring.h"

static uint16_t rom_rd16(const volatile uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static int16_t rom_rdi16(const volatile uint8_t *p)
{
    return (int16_t)rom_rd16(p);
}

static uint32_t rom_rd32(const volatile uint8_t *p)
{
    return ((uint32_t)rom_rd16(p) << 16) | rom_rd16(p + 2);
}

static uint32_t rom_bytes(void)
{
    const volatile uint8_t *r = (const volatile uint8_t *)MAC_ROM_BASE;
    uint16_t ver = rom_rd16(r + 8);

    if (ver == MAC_ROM_VER_PLUS)
        return 0x20000UL;
    /* Classic ROM is 512 KB. SE ROM mirrors the first 256 KB. */
    if (kmemcmp((const void *)MAC_ROM_BASE,
                (const void *)(MAC_ROM_BASE + 0x40000UL), 64) != 0)
        return 0x80000UL;
    return 0x40000UL;
}

static const volatile uint8_t *rom_resource(const char *type, int16_t id)
{
    const volatile uint8_t *r = (const volatile uint8_t *)MAC_ROM_BASE;
    uint32_t size = rom_bytes();
    uint32_t map_off;
    const volatile uint8_t *map;
    const volatile uint8_t *tl;
    int nt;
    int i;

    map_off = rom_rd32(r + 0x1A);
    if (map_off < 0x100UL || map_off + 36UL > size)
        return NULL;
    map = r + map_off + 4;
    tl = map + rom_rd16(map + 24);
    if ((uint32_t)(tl - r) + 2UL > size)
        return NULL;
    nt = (int)rom_rd16(tl) + 1;
    if (nt > 64)
        nt = 64;
    for (i = 0; i < nt; i++) {
        const volatile uint8_t *t = tl + 2 + 8 * i;
        int n;
        int j;
        const volatile uint8_t *ref;

        if ((uint32_t)(t - r) + 8UL > size)
            return NULL;
        if (t[0] != (uint8_t)type[0] || t[1] != (uint8_t)type[1] ||
            t[2] != (uint8_t)type[2] || t[3] != (uint8_t)type[3])
            continue;
        n = (int)rom_rd16(t + 4) + 1;
        ref = tl + rom_rd16(t + 6);
        for (j = 0; j < n; j++) {
            const volatile uint8_t *e = ref + 12 * j;
            uint32_t data_off;

            if ((uint32_t)(e - r) + 8UL > size)
                return NULL;
            if (rom_rdi16(e) != id)
                continue;
            data_off = rom_rd32(e + 4) & 0x00FFFFFFUL;
            if (data_off + 26UL > size)
                return NULL;
            return r + data_off;
        }
    }
    return NULL;
}

bool rom_load_chicago(uint16_t bits[ROM_CHICAGO_COUNT][16],
                      uint8_t width[ROM_CHICAGO_COUNT])
{
    const volatile uint8_t *r = (const volatile uint8_t *)MAC_ROM_BASE;
    const volatile uint8_t *f = rom_resource("FONT", 12);
    uint32_t size = rom_bytes();
    int fc, lc, h, rw, kern;
    const volatile uint8_t *glyph_bits;
    const volatile uint8_t *loc;
    const volatile uint8_t *ow;
    int c;

    if (!f)
        return false;
    fc = (int)rom_rd16(f + 2);
    lc = (int)rom_rd16(f + 4);
    kern = (int)rom_rdi16(f + 8);
    h = (int)rom_rd16(f + 14);
    rw = (int)rom_rd16(f + 24);
    if (fc > ROM_CHICAGO_FIRST || lc < ROM_CHICAGO_FIRST + ROM_CHICAGO_COUNT - 1)
        return false;
    if (h != ROM_CHICAGO_H || rw < 1)
        return false;

    glyph_bits = f + 26;
    loc = glyph_bits + (uint32_t)rw * 2U * (uint32_t)h;
    ow = loc + 2 * (lc - fc + 3);
    if ((uint32_t)(ow - r) + 2UL * (uint32_t)(lc - fc + 3) > size)
        return false;

    for (c = 0; c < ROM_CHICAGO_COUNT; c++) {
        int i = ROM_CHICAGO_FIRST + c - fc;
        int owv, x0, x1, off, wid, y, x;

        if (rom_rd16(ow + 2 * i) == 0xFFFFU)
            i = lc - fc + 1;
        owv = (int)rom_rd16(ow + 2 * i);
        x0 = (int)rom_rd16(loc + 2 * i);
        x1 = (int)rom_rd16(loc + 2 * i + 2);
        off = (owv >> 8) + kern;
        wid = owv & 0xFF;
        if (wid > 16)
            wid = 16;
        width[c] = (uint8_t)wid;
        for (y = 0; y < 16; y++)
            bits[c][y] = 0;
        for (y = 0; y < h; y++) {
            uint16_t v = 0;
            for (x = x0; x < x1; x++) {
                int px = off + x - x0;
                uint8_t row = glyph_bits[y * rw * 2 + (x >> 3)];
                if (px >= 0 && px < 16 && (row & (uint8_t)(0x80U >> (x & 7))))
                    v |= (uint16_t)(0x8000U >> px);
            }
            bits[c][y] = v;
        }
    }
    return true;
}

bool rom_load_arrow(uint16_t ink[16], uint16_t mask[16],
                    int16_t *hotx, int16_t *hoty)
{
    const volatile uint8_t *r = (const volatile uint8_t *)MAC_ROM_BASE;
    uint32_t size = rom_bytes();
    uint32_t i;
    int row;
    /* Standard arrow lives in the ROM image, not as a CURS resource. */
    static const uint8_t pat[8] = {
        0x00, 0x00, 0x40, 0x00, 0x60, 0x00, 0x70, 0x00
    };

    if (size < 68UL)
        return false;
    for (i = 0; i + 68UL <= size; i++) {
        int match = 1;
        int b;
        for (b = 0; b < 8; b++) {
            if (r[i + (uint32_t)b] != pat[b]) {
                match = 0;
                break;
            }
        }
        if (!match)
            continue;
        for (row = 0; row < 16; row++) {
            ink[row] = rom_rd16(r + i + (uint32_t)row * 2U);
            mask[row] = rom_rd16(r + i + 32U + (uint32_t)row * 2U);
        }
        if (hoty)
            *hoty = rom_rdi16(r + i + 64U);
        if (hotx)
            *hotx = rom_rdi16(r + i + 66U);
        return mask[0] != 0;
    }
    return false;
}
