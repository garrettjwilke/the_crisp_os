/*
 * the crisp kernel — read FONT resources and the standard arrow from Mac ROM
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

bool rom_probe_font(int16_t res_id, rom_font_metrics_t *out)
{
    const volatile uint8_t *r = (const volatile uint8_t *)MAC_ROM_BASE;
    const volatile uint8_t *f = rom_resource("FONT", res_id);
    uint32_t size = rom_bytes();
    int fc, lc, wmax, h, asc, desc, lead, rw;
    const volatile uint8_t *glyph_bits;
    const volatile uint8_t *loc;
    const volatile uint8_t *ow;

    if (!f || !out)
        return false;
    fc = (int)rom_rd16(f + 2);
    lc = (int)rom_rd16(f + 4);
    wmax = (int)rom_rd16(f + 6);
    h = (int)rom_rd16(f + 14);
    asc = (int)rom_rd16(f + 18);
    desc = (int)rom_rd16(f + 20);
    lead = (int)rom_rd16(f + 22);
    rw = (int)rom_rd16(f + 24);
    if (fc > ROM_FONT_FIRST || lc < ROM_FONT_FIRST + ROM_FONT_COUNT - 1)
        return false;
    if (h < 1 || h > 32 || rw < 1)
        return false;

    glyph_bits = f + 26;
    loc = glyph_bits + (uint32_t)rw * 2U * (uint32_t)h;
    ow = loc + 2 * (lc - fc + 3);
    if ((uint32_t)(ow - r) + 2UL * (uint32_t)(lc - fc + 3) > size)
        return false;

    if (wmax < 1)
        wmax = 8;
    if (wmax > 24)
        wmax = 24;
    if (asc < 1 || asc > h)
        asc = h - 2;
    if (desc > h)
        desc = h - asc;
    if (lead > 8)
        lead = 1;

    out->height = (uint8_t)h;
    out->ascent = (uint8_t)asc;
    out->descent = (uint8_t)desc;
    out->leading = (uint8_t)(lead ? lead : 1);
    out->max_width = (uint8_t)wmax;
    out->row_bytes = (uint8_t)((wmax + 7) >> 3);
    return true;
}

bool rom_load_font(int16_t res_id, uint8_t *advance_out, uint8_t *bitmap_out,
                   uint8_t row_bytes, uint8_t height)
{
    const volatile uint8_t *r = (const volatile uint8_t *)MAC_ROM_BASE;
    const volatile uint8_t *f = rom_resource("FONT", res_id);
    uint32_t size = rom_bytes();
    int fc, lc, h, rw, kern, max_px;
    const volatile uint8_t *glyph_bits;
    const volatile uint8_t *loc;
    const volatile uint8_t *ow;
    int c;

    if (!f || !advance_out || !bitmap_out || row_bytes < 1 || row_bytes > 3)
        return false;
    fc = (int)rom_rd16(f + 2);
    lc = (int)rom_rd16(f + 4);
    kern = (int)rom_rdi16(f + 8);
    h = (int)rom_rd16(f + 14);
    rw = (int)rom_rd16(f + 24);
    if (fc > ROM_FONT_FIRST || lc < ROM_FONT_FIRST + ROM_FONT_COUNT - 1)
        return false;
    if (h != (int)height || rw < 1)
        return false;

    glyph_bits = f + 26;
    loc = glyph_bits + (uint32_t)rw * 2U * (uint32_t)h;
    ow = loc + 2 * (lc - fc + 3);
    if ((uint32_t)(ow - r) + 2UL * (uint32_t)(lc - fc + 3) > size)
        return false;

    max_px = (int)row_bytes * 8;
    kmemset(bitmap_out, 0, (size_t)ROM_FONT_COUNT * (size_t)height * (size_t)row_bytes);

    for (c = 0; c < ROM_FONT_COUNT; c++) {
        int i = ROM_FONT_FIRST + c - fc;
        int owv, x0, x1, off, wid, y, x;
        uint8_t *gbase = bitmap_out + (size_t)c * (size_t)height * (size_t)row_bytes;

        if (rom_rd16(ow + 2 * i) == 0xFFFFU)
            i = lc - fc + 1;
        owv = (int)rom_rd16(ow + 2 * i);
        x0 = (int)rom_rd16(loc + 2 * i);
        x1 = (int)rom_rd16(loc + 2 * i + 2);
        off = (owv >> 8) + kern;
        wid = owv & 0xFF;
        if (wid > max_px)
            wid = max_px;
        advance_out[c] = (uint8_t)wid;
        for (y = 0; y < h; y++) {
            uint8_t *dst_row = gbase + (size_t)y * (size_t)row_bytes;
            for (x = x0; x < x1; x++) {
                int px = off + x - x0;
                uint8_t row = glyph_bits[y * rw * 2 + (x >> 3)];
                if (px >= 0 && px < max_px && (row & (uint8_t)(0x80U >> (x & 7))))
                    dst_row[px >> 3] |= (uint8_t)(0x80U >> (px & 7));
            }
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
    static uint32_t cached_off;
    static int cached; /* 0 unknown, 1 found, -1 missing */
    /* Standard arrow lives in the ROM image, not as a CURS resource. */
    static const uint8_t pat[8] = {
        0x00, 0x00, 0x40, 0x00, 0x60, 0x00, 0x70, 0x00
    };

    if (size < 68UL)
        return false;
    if (cached < 0)
        return false;
    if (cached > 0) {
        i = cached_off;
        goto copy;
    }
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
        cached_off = i;
        cached = 1;
        goto copy;
    }
    cached = -1;
    return false;

copy:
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

bool rom_load_curs(int16_t id, uint16_t ink[16], uint16_t mask[16],
                   int16_t *hotx, int16_t *hoty)
{
    const volatile uint8_t *c = rom_resource("CURS", id);
    int row;
    if (!c || !ink || !mask)
        return false;
    for (row = 0; row < 16; row++) {
        ink[row] = rom_rd16(c + (uint32_t)row * 2U);
        mask[row] = rom_rd16(c + 32U + (uint32_t)row * 2U);
    }
    if (hoty)
        *hoty = rom_rdi16(c + 64U);
    if (hotx)
        *hotx = rom_rdi16(c + 66U);
    return mask[0] != 0 || ink[0] != 0;
}
