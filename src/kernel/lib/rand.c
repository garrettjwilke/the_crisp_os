/*
 * the crisp kernel — ChaCha20 CSPRNG (/dev/urandom & SYS_GETRANDOM)
 */
#include "crisp.h"
#include "rand.h"
#include "proc.h"
#include "kstring.h"

static uint32_t g_key[8];
static uint32_t g_counter;
static uint8_t  g_seeded;

static uint32_t rotl32(uint32_t v, int n)
{
    return (v << n) | (v >> (32 - n));
}

static void qround(uint32_t x[16], int a, int b, int c, int d)
{
    x[a] += x[b]; x[d] = rotl32(x[d] ^ x[a], 16);
    x[c] += x[d]; x[b] = rotl32(x[b] ^ x[c], 12);
    x[a] += x[b]; x[d] = rotl32(x[d] ^ x[a], 8);
    x[c] += x[d]; x[b] = rotl32(x[b] ^ x[c], 7);
}

static void chacha20_block(uint32_t out[16], const uint32_t key[8], uint32_t ctr, uint32_t n0, uint32_t n1)
{
    uint32_t x[16];
    int i;

    x[0] = 0x61707865UL;
    x[1] = 0x3320646eUL;
    x[2] = 0x79622d32UL;
    x[3] = 0x6b206574UL;
    for (i = 0; i < 8; i++)
        x[4 + i] = key[i];
    x[12] = ctr;
    x[13] = n0;
    x[14] = n1;
    x[15] = ctr ^ 0xA5A55A5AUL;

    for (i = 0; i < 16; i++)
        out[i] = x[i];

    for (i = 0; i < 10; i++) {
        qround(x, 0, 4,  8, 12);
        qround(x, 1, 5,  9, 13);
        qround(x, 2, 6, 10, 14);
        qround(x, 3, 7, 11, 15);
        qround(x, 0, 5, 10, 15);
        qround(x, 1, 6, 11, 12);
        qround(x, 2, 7,  8, 13);
        qround(x, 3, 4,  9, 14);
    }

    for (i = 0; i < 16; i++)
        out[i] += x[i];
}

static void krand_reseed_from_hw(void)
{
    uint32_t blk[16];
    uint32_t t = via_get_ticks();
    uint32_t r = rtc_unix_time();
    proc_t *cur = proc_current();
    uint32_t p = cur ? ((uint32_t)cur->pid << 16) ^ cur->ticks : 0x13579BDFUL;
    int i;

    g_key[0] ^= t;
    g_key[1] ^= r;
    g_key[2] ^= p;
    g_key[3] ^= (uint32_t)(uintptr_t)&blk;
    g_counter++;
    chacha20_block(blk, g_key, g_counter++, t, r ^ p);
    for (i = 0; i < 8; i++)
        g_key[i] ^= blk[i];
    g_seeded = 1;
}

void krand_mix(uint32_t v)
{
    uint32_t idx = (g_counter++) & 7U;
    g_key[idx] ^= v + 0x9E3779B9UL;
    g_key[(idx + 3U) & 7U] = rotl32(g_key[(idx + 3U) & 7U] ^ v, 11);
}

void krand_bytes(void *out, size_t len)
{
    uint8_t *dst = (uint8_t *)out;
    uint32_t blk[16];
    int i;

    if (!dst || len == 0)
        return;
    if (!g_seeded)
        krand_reseed_from_hw();
    else
        krand_mix(via_get_ticks() ^ rtc_unix_time());

    while (len > 0) {
        size_t take = len > 64 ? 64 : len;
        chacha20_block(blk, g_key, g_counter++, via_get_ticks(), rtc_unix_time());
        kmemcpy(dst, blk, take);
        dst += take;
        len -= take;
    }
    /* Fast key erasure (forward secrecy) */
    chacha20_block(blk, g_key, g_counter++, via_get_ticks(), 0x55AA33CCUL);
    for (i = 0; i < 8; i++)
        g_key[i] = blk[i];
    kmemset(blk, 0, sizeof(blk));
}
