/*
 * the crisp kernel — compact freestanding RFC 1951 raw DEFLATE decompressor
 *
 * Used at boot to inflate CRDZ-compressed RAM disk images from 800K floppies.
 * Zero dynamic allocation and zero static BSS (~2.4 KB stack usage).
 */
#include "inflate.h"
#include "kstring.h"

#define MAXBITS   15
#define MAXLCODES 286
#define MAXDCODES 30
#define MAXCODES  (MAXLCODES + MAXDCODES)
#define FIXLCODES 288
#define FASTBITS  9
#define FASTSIZE  (1U << FASTBITS)
#define FASTMASK  (FASTSIZE - 1U)

struct khuff {
    int16_t  count[MAXBITS + 1];
    int16_t  symbol[FIXLCODES];
    uint16_t look[FASTSIZE]; /* 0 = miss; else (len << 9) | symbol */
};

struct kinf_state {
    const uint8_t *in;
    size_t   in_len;
    size_t   in_pos;
    uint8_t *out;
    size_t   out_cap;
    size_t   out_pos;
    uint32_t bitbuf;
    int      bitcnt;
};

static void fill_bits(struct kinf_state *s, int need)
{
    while (s->bitcnt < need && s->in_pos < s->in_len) {
        s->bitbuf |= (uint32_t)s->in[s->in_pos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    while (s->bitcnt <= 24 && s->in_pos < s->in_len) {
        s->bitbuf |= (uint32_t)s->in[s->in_pos++] << s->bitcnt;
        s->bitcnt += 8;
    }
}

static int get_bits(struct kinf_state *s, int need)
{
    uint32_t val;
    if (s->bitcnt < need) {
        fill_bits(s, need);
        if (s->bitcnt < need)
            return -1;
    }
    val = s->bitbuf & ((1U << need) - 1U);
    s->bitbuf >>= need;
    s->bitcnt -= need;
    return (int)val;
}

static uint16_t rev_bits(uint16_t v, int len)
{
    uint16_t r = 0;
    while (len-- > 0) {
        r = (uint16_t)((r << 1) | (v & 1U));
        v >>= 1;
    }
    return r;
}

static int huff_build(struct khuff *h, const int16_t *lengths, int n)
{
    int16_t offs[MAXBITS + 1];
    int i, left, len;

    kmemset(h->count, 0, sizeof(h->count));
    kmemset(h->look, 0, sizeof(h->look));

    for (i = 0; i < n; i++) {
        if (lengths[i] < 0 || lengths[i] > MAXBITS)
            return -1;
        h->count[lengths[i]]++;
    }
    if (h->count[0] == n)
        return 0;

    left = 1;
    for (len = 1; len <= MAXBITS; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0)
            return -2;
    }

    offs[1] = 0;
    for (len = 1; len < MAXBITS; len++)
        offs[len + 1] = (int16_t)(offs[len] + h->count[len]);

    for (i = 0; i < n; i++) {
        if (lengths[i] != 0)
            h->symbol[offs[lengths[i]]++] = (int16_t)i;
    }

    /* Populate 8-bit fast lookup table for codes with length <= FASTBITS */
    {
        uint16_t code = 0;
        int idx = 0;
        for (len = 1; len <= FASTBITS; len++) {
            int cnt = h->count[len];
            while (cnt-- > 0) {
                uint16_t sym = (uint16_t)h->symbol[idx++];
                uint16_t rev = rev_bits(code, len);
                uint16_t entry = (uint16_t)(((uint16_t)len << 9) | sym);
                uint16_t step = (uint16_t)(1U << len);
                uint16_t j;
                for (j = rev; j < FASTSIZE; j = (uint16_t)(j + step))
                    h->look[j] = entry;
                code++;
            }
            code <<= 1;
        }
    }
    return 0;
}

static int huff_decode(struct kinf_state *s, const struct khuff *h)
{
    int len, code, first, index, count;

    if (s->bitcnt < MAXBITS)
        fill_bits(s, MAXBITS);

    if (s->bitcnt > 0) {
        uint16_t entry = h->look[s->bitbuf & FASTMASK];
        if (entry != 0) {
            int elen = (int)(entry >> 9);
            if (elen <= s->bitcnt) {
                s->bitbuf >>= elen;
                s->bitcnt -= elen;
                return (int)(entry & 0x1FFU);
            }
        }
    }

    code = 0;
    first = 0;
    index = 0;
    for (len = 1; len <= MAXBITS; len++) {
        int b = get_bits(s, 1);
        if (b < 0)
            return -1;
        code |= b;
        count = h->count[len];
        if (code - count < first)
            return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static int decode_stored(struct kinf_state *s)
{
    uint16_t len, nlen;

    /* Discard remaining bits in current byte */
    s->bitbuf >>= (s->bitcnt & 7);
    s->bitcnt &= ~7;

    {
        int b0 = get_bits(s, 8);
        int b1 = get_bits(s, 8);
        int b2 = get_bits(s, 8);
        int b3 = get_bits(s, 8);
        if (b0 < 0 || b1 < 0 || b2 < 0 || b3 < 0)
            return -1;
        len  = (uint16_t)(b0 | (b1 << 8));
        nlen = (uint16_t)(b2 | (b3 << 8));
    }
    if ((uint16_t)(len ^ 0xFFFFU) != nlen)
        return -2;
    if (s->out_pos + len > s->out_cap)
        return -3;

    /* Drain any buffered whole bytes first */
    while (len > 0 && s->bitcnt >= 8) {
        s->out[s->out_pos++] = (uint8_t)(s->bitbuf & 0xFFU);
        s->bitbuf >>= 8;
        s->bitcnt -= 8;
        len--;
    }
    if (len > 0) {
        if (s->in_pos + len > s->in_len)
            return -4;
        kmemcpy(s->out + s->out_pos, s->in + s->in_pos, len);
        s->in_pos += len;
        s->out_pos += len;
    }
    return 0;
}

static int decode_codes(struct kinf_state *s,
                        const struct khuff *lencode,
                        const struct khuff *distcode)
{
    static const uint16_t lens[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static const uint8_t lext[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static const uint16_t dists[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
        8193, 12289, 16385, 24577
    };
    static const uint8_t dext[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };

    const uint8_t *in_p = s->in + s->in_pos;
    const uint8_t *in_end = s->in + s->in_len;
    uint8_t *out_p = s->out + s->out_pos;
    uint8_t *out_end = s->out + s->out_cap;
    uint32_t bitbuf = s->bitbuf;
    int bitcnt = s->bitcnt;
    const uint16_t *ltab = lencode->look;
    const uint16_t *dtab = distcode->look;

#define REFILL() do { \
        while (bitcnt <= 24 && in_p < in_end) { \
            bitbuf |= (uint32_t)(*in_p++) << bitcnt; \
            bitcnt += 8; \
        } \
    } while (0)

    for (;;) {
        int sym;
        uint16_t entry;

        if (bitcnt < 15)
            REFILL();
        entry = ltab[bitbuf & FASTMASK];
        if (entry != 0 && (int)(entry >> 9) <= bitcnt) {
            int elen = (int)(entry >> 9);
            bitbuf >>= elen;
            bitcnt -= elen;
            sym = (int)(entry & 0x1FFU);
        } else {
            s->in_pos = (size_t)(in_p - s->in);
            s->bitbuf = bitbuf;
            s->bitcnt = bitcnt;
            sym = huff_decode(s, lencode);
            in_p = s->in + s->in_pos;
            bitbuf = s->bitbuf;
            bitcnt = s->bitcnt;
            if (sym < 0)
                return -1;
        }

        if (sym < 256) {
            if (out_p >= out_end)
                return -2;
            *out_p++ = (uint8_t)sym;
        } else if (sym == 256) {
            s->in_pos = (size_t)(in_p - s->in);
            s->out_pos = (size_t)(out_p - s->out);
            s->bitbuf = bitbuf;
            s->bitcnt = bitcnt;
            return 0;
        } else {
            int lidx = sym - 257;
            int dsym;
            size_t len, dist;

            if (lidx < 0 || lidx >= 29)
                return -3;
            len = lens[lidx];
            if (lext[lidx] > 0) {
                int eb = lext[lidx];
                if (bitcnt < eb) {
                    REFILL();
                    if (bitcnt < eb)
                        return -4;
                }
                len += (size_t)(bitbuf & ((1U << eb) - 1U));
                bitbuf >>= eb;
                bitcnt -= eb;
            }

            if (bitcnt < 15)
                REFILL();
            entry = dtab[bitbuf & FASTMASK];
            if (entry != 0 && (int)(entry >> 9) <= bitcnt) {
                int elen = (int)(entry >> 9);
                bitbuf >>= elen;
                bitcnt -= elen;
                dsym = (int)(entry & 0x1FFU);
            } else {
                s->in_pos = (size_t)(in_p - s->in);
                s->bitbuf = bitbuf;
                s->bitcnt = bitcnt;
                dsym = huff_decode(s, distcode);
                in_p = s->in + s->in_pos;
                bitbuf = s->bitbuf;
                bitcnt = s->bitcnt;
            }
            if (dsym < 0 || dsym >= 30)
                return -5;
            dist = dists[dsym];
            if (dext[dsym] > 0) {
                int eb = dext[dsym];
                if (bitcnt < eb) {
                    REFILL();
                    if (bitcnt < eb)
                        return -6;
                }
                dist += (size_t)(bitbuf & ((1U << eb) - 1U));
                bitbuf >>= eb;
                bitcnt -= eb;
            }

            if (dist > (size_t)(out_p - s->out) || (size_t)(out_end - out_p) < len)
                return -7;

            {
                const uint8_t *src = out_p - dist;
                size_t n = len;
                while (n-- > 0)
                    *out_p++ = *src++;
            }
        }
    }
#undef REFILL
}

static int decode_fixed(struct kinf_state *s,
                        struct khuff *lencode,
                        struct khuff *distcode)
{
    int16_t lengths[FIXLCODES];
    int i;

    for (i = 0; i < 144; i++) lengths[i] = 8;
    for (; i < 256; i++)      lengths[i] = 9;
    for (; i < 280; i++)      lengths[i] = 7;
    for (; i < FIXLCODES; i++) lengths[i] = 8;
    if (huff_build(lencode, lengths, FIXLCODES) != 0)
        return -1;

    for (i = 0; i < MAXDCODES; i++) lengths[i] = 5;
    if (huff_build(distcode, lengths, MAXDCODES) != 0)
        return -2;

    return decode_codes(s, lencode, distcode);
}

static int decode_dynamic(struct kinf_state *s,
                          struct khuff *lencode,
                          struct khuff *distcode)
{
    static const uint8_t order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    int16_t lengths[MAXCODES];
    int nlen, ndist, ncode, i;

    nlen  = get_bits(s, 5);
    ndist = get_bits(s, 5);
    ncode = get_bits(s, 4);
    if (nlen < 0 || ndist < 0 || ncode < 0)
        return -1;
    nlen += 257;
    ndist += 1;
    ncode += 4;
    if (nlen > MAXLCODES || ndist > MAXDCODES)
        return -2;

    kmemset(lengths, 0, sizeof(lengths));
    for (i = 0; i < ncode; i++) {
        int v = get_bits(s, 3);
        if (v < 0)
            return -3;
        lengths[order[i]] = (int16_t)v;
    }
    if (huff_build(lencode, lengths, 19) != 0)
        return -4;

    i = 0;
    while (i < nlen + ndist) {
        int sym = huff_decode(s, lencode);
        if (sym < 0)
            return -5;
        if (sym < 16) {
            lengths[i++] = (int16_t)sym;
        } else {
            int rep = 0;
            int16_t val = 0;
            if (sym == 16) {
                if (i == 0)
                    return -6;
                val = lengths[i - 1];
                rep = get_bits(s, 2);
                if (rep < 0) return -7;
                rep += 3;
            } else if (sym == 17) {
                rep = get_bits(s, 3);
                if (rep < 0) return -8;
                rep += 3;
            } else {
                rep = get_bits(s, 7);
                if (rep < 0) return -9;
                rep += 11;
            }
            if (i + rep > nlen + ndist)
                return -10;
            while (rep-- > 0)
                lengths[i++] = val;
        }
    }

    if (lengths[256] == 0)
        return -11;
    if (huff_build(lencode, lengths, nlen) != 0)
        return -12;
    if (huff_build(distcode, lengths + nlen, ndist) != 0)
        return -13;

    return decode_codes(s, lencode, distcode);
}

int k_inflate(const uint8_t *src, size_t src_len,
              uint8_t *dst, size_t dst_cap, size_t *out_len)
{
    struct kinf_state s;
    struct khuff lencode;
    struct khuff distcode;
    int last, type, rc;

    if (!src || !dst)
        return -1;

    kmemset(&s, 0, sizeof(s));
    s.in = src;
    s.in_len = src_len;
    s.out = dst;
    s.out_cap = dst_cap;

    do {
        last = get_bits(&s, 1);
        type = get_bits(&s, 2);
        if (last < 0 || type < 0)
            return -2;
        if (type == 0)
            rc = decode_stored(&s);
        else if (type == 1)
            rc = decode_fixed(&s, &lencode, &distcode);
        else if (type == 2)
            rc = decode_dynamic(&s, &lencode, &distcode);
        else
            rc = -3;
        if (rc != 0)
            return rc;
    } while (!last);

    if (out_len)
        *out_len = s.out_pos;
    return 0;
}
