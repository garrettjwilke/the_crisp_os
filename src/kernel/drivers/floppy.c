/*
 * the crisp kernel — Macintosh IWM 800K GCR floppy driver
 *
 * /dev/fd0 is the internal drive and /dev/fd1 the external one.
 * Sectors are captured per track side and kept decoded in a small cache
 * of recently used track sides.
 * Every write lays down a freshly encoded track side and verifies it.
 */
#include "crisp.h"
#include "floppy.h"
#include "kalloc.h"
#include "kstring.h"
#include "proc.h"
#include "radius.h"

#define IWM_BASE 0x00DFE1FFUL
#define IWM(n)   MMIO8(IWM_BASE + ((uint32_t)(n) << 9))

enum {
    CA0_L, CA0_H, CA1_L, CA1_H, CA2_L, CA2_H, STRB_L, STRB_H,
    DRV_OFF, DRV_ON, DRV_INT, DRV_EXT, Q6_L, Q6_H, Q7_L, Q7_H
};

/* Drive registers, numbered CA2:CA1:CA0:SEL. Sense lines are active low. */
#define R_STEP_IN    0x0
#define R_DISK       0x1
#define R_STEP       0x2
#define R_WPROT      0x3
#define R_MOTOR_ON   0x4
#define R_TRACK0     0x5
#define R_STEP_OUT   0x8
#define R_DATA0      0x8
#define R_DATA1      0x9
#define R_SUPER      0xA
#define R_GCR        0xB
#define R_MOTOR_OFF  0xC
#define R_READY      0xD
#define R_INSTALLED  0xE
#define R_EJECT      0xE

#define NDRV        2
#define NTRACK      80
#define MAXSEC      12
#define FMT_800K    0x22
#define SEC_BYTES   752
#define WBUF_BYTES  (MAXSEC * SEC_BYTES + 32)
#define SLOT_BYTES  716
#define READ_PASSES 10
#define WRITE_TRIES 6
#define IDLE_TICKS  120U
#define NPARK       7      /* cached track sides besides the active one */

typedef struct {
    uint8_t **map;
    int32_t   want;
    int32_t   headers;
    int32_t   bytes;
    uint8_t   last[8];
    uint32_t  spare;
    uint32_t  copied;
} iwm_capture_t;

int floppy_iwm_capture(iwm_capture_t *req);
int floppy_iwm_write(const uint8_t *src, int len, int reps);
int floppy_gcr_decode(const uint8_t *in, uint8_t *out, const uint8_t *tab, uint8_t *sums);

static const uint8_t g_enc[64] = {
    0x96, 0x97, 0x9A, 0x9B, 0x9D, 0x9E, 0x9F, 0xA6,
    0xA7, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF, 0xB2, 0xB3,
    0xB4, 0xB5, 0xB6, 0xB7, 0xB9, 0xBA, 0xBB, 0xBC,
    0xBD, 0xBE, 0xBF, 0xCB, 0xCD, 0xCE, 0xCF, 0xD3,
    0xD6, 0xD7, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE,
    0xDF, 0xE5, 0xE6, 0xE7, 0xE9, 0xEA, 0xEB, 0xEC,
    0xED, 0xEE, 0xEF, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6,
    0xF7, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF
};
static const uint8_t g_sync[6] = { 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF };

typedef struct {
    uint8_t cache[MAXSEC * 512];
    uint8_t verify[MAXSEC * 512];
    uint8_t wbuf[WBUF_BYTES];
    uint8_t dec[524];
    uint8_t *map[256];
} fd_bufs_t;

typedef struct {
    blk_dev_t blk;
    uint8_t   installed;
    uint8_t   superdrive;
    uint8_t   media;
    uint8_t   wprot;
    uint8_t   streak;      /* consecutive samples that disagree */
    uint8_t   formatting;
    int16_t   track;
    uint32_t  gen;
    uint32_t  sensed;
    uint8_t   fresh[NTRACK * 2 / 8];  /* tracks written during a format */
} fd_drive_t;

static fd_drive_t g_drv[NDRV];
static fd_bufs_t *g_buf;
static fd_stats_t g_st;
static uint8_t g_dec[256];
static uint8_t g_mode, g_rom_mode, g_last_fmt;
static int g_busy;
static int g_sel = -1;
static int g_motor = -1;
static uint32_t g_last_io;
static int g_ignore;
static int g_lost;         /* a flush failed and nobody was told yet */

static int g_c_drv = -1, g_c_trk, g_c_side;
static uint16_t g_c_valid, g_c_dirty, g_c_bad;
static int g_c_err;

/* Filesystems alternate between metadata and data tracks, so recently
 * used track sides stay cached, dirty data included, until a sync. */
typedef struct {
    int      drv, trk, side, err;
    uint16_t valid, dirty, bad;
    uint32_t used;
    uint8_t  data[MAXSEC * 512];
} fd_park_t;

static fd_park_t *g_park[NPARK];
static int g_npark;
static uint32_t g_clock;

static void lock(void)   { preempt_disable(); g_busy++; }
static void unlock(void) { g_busy--; preempt_enable(); }

static int nsec(int trk) { return MAXSEC - trk / 16; }
static uint16_t all_secs(int trk) { return (uint16_t)((1U << nsec(trk)) - 1U); }

static int popcount(uint16_t m)
{
    int n = 0;
    for (; m; m &= (uint16_t)(m - 1))
        n++;
    return n;
}

static void fail(int kind, int trk, int side)
{
    g_st.fail_kind = kind;
    g_st.fail_track = trk;
    g_st.fail_side = side;
}

/* ---- drive control ---- */

static void iwm(int line) { (void)IWM(line); }

static void set_reg(int r)
{
    uint16_t sr;

    /* Raise CA0 and CA1 first so the lines never pass through an
     * unintended command address. */
    iwm(CA0_H);
    iwm(CA1_H);
    iwm((r & 8) ? CA2_H : CA2_L);
    sr = irq_save();
    if (r & 1)
        VIA_ORA = (uint8_t)(VIA_ORA | 0x20U);
    else
        VIA_ORA = (uint8_t)(VIA_ORA & 0xDFU);
    irq_restore(sr);
    if (!(r & 2))
        iwm(CA0_L);
    if (!(r & 4))
        iwm(CA1_L);
}

static int sense(int r)
{
    uint8_t v;

    set_reg(r);
    via_delay_us(5);
    iwm(Q6_H);
    v = IWM(Q7_L);
    iwm(Q6_L);
    return (v & 0x80U) ? 1 : 0;
}

static void command(int r)
{
    set_reg(r);
    via_delay_us(5);
    iwm(STRB_H);
    via_delay_us(2);
    iwm(STRB_L);
}

static int wait_sense(int r, int want, int ms)
{
    int i;

    set_reg(r);
    via_delay_us(5);
    iwm(Q6_H);
    for (i = 0; i <= ms * 10; i++) {
        if (((IWM(Q7_L) & 0x80U) ? 1 : 0) == want) {
            iwm(Q6_L);
            return 0;
        }
        via_delay_us(100);
    }
    iwm(Q6_L);
    return -1;
}

static void select_drive(int d)
{
    iwm(Q7_L);
    iwm(Q6_L);
    iwm(d ? DRV_EXT : DRV_INT);
    iwm(DRV_ON);
    if (g_sel != d)
        via_delay_us(50);
    g_sel = d;
}

static void deselect(void)
{
    iwm(DRV_OFF);
    g_sel = -1;
}

static void motor_off(void)
{
    if (g_motor >= 0) {
        select_drive(g_motor);
        command(R_MOTOR_OFF);
        g_motor = -1;
    }
    deselect();
}

static void cache_clear(void)
{
    g_c_drv = -1;
    g_c_valid = g_c_dirty = g_c_bad = 0;
    g_c_err = 0;
}

static void cache_drop(void)
{
    int i;

    cache_clear();
    for (i = 0; i < g_npark; i++)
        g_park[i]->drv = -1;
}

static int cache_has(int d, int dirty_only)
{
    int i;

    if (g_c_drv == d && (!dirty_only || g_c_dirty))
        return 1;
    for (i = 0; i < g_npark; i++) {
        if (g_park[i]->drv == d && (!dirty_only || g_park[i]->dirty))
            return 1;
    }
    return 0;
}

static void bufs_drop_all(void)
{
    if (!g_buf)
        return;
    cache_drop();
    while (g_npark)
        kfree(g_park[--g_npark]);
    kfree(g_buf);
    g_buf = NULL;
}

static void bufs_release(void)
{
    int i, any = 0;

    if (!g_buf)
        return;
    for (i = 0; i < NDRV; i++) {
        if (g_drv[i].media)
            any = 1;
    }
    if (!any)
        bufs_drop_all();
}

static void media_set(int d, int in)
{
    fd_drive_t *f = &g_drv[d];

    f->streak = 0;
    if (f->media == in)
        return;
    f->media = (uint8_t)in;
    f->gen++;
    f->track = -1;
    f->wprot = 0;
    f->formatting = 0;
    if (cache_has(d, 0)) {
        cache_drop();
        g_lost = 0;
    }
    if (!in) {
        if (g_motor == d)
            motor_off();
        bufs_release();
    }
}

/* One short look at the disk-in line. An active drive stays enabled. */
static int sense_media(int d)
{
    int in;

    g_st.senses++;
    g_drv[d].sensed = via_get_ticks();
    if (g_motor >= 0 && g_motor != d)
        return g_drv[d].media;
    select_drive(d);
    in = !sense(R_DISK);
    if (g_motor < 0) {
        if (in) {
            int wp = !sense(R_WPROT);
            deselect();
            return wp ? 3 : 1;
        }
        deselect();
    } else if (in) {
        return g_drv[d].wprot ? 3 : 1;
    }
    return 0;
}

static int sample(int d, int debounce)
{
    fd_drive_t *f = &g_drv[d];
    int s = sense_media(d);
    int in = s ? 1 : 0;

    if (in != f->media) {
        if (debounce && ++f->streak < 2)
            return f->media;
        media_set(d, in);
    } else {
        f->streak = 0;
    }
    if (in)
        f->wprot = (s & 2) ? 1 : 0;
    return f->media;
}

static int drive_start(int d)
{
    fd_drive_t *f = &g_drv[d];

    if (g_motor >= 0 && g_motor != d)
        motor_off();
    select_drive(d);
    if (sense(R_DISK)) {
        media_set(d, 0);
        deselect();
        fail(FD_FAIL_NODISK, -1, -1);
        return FD_ENOMEDIA;
    }
    media_set(d, 1);
    f->wprot = sense(R_WPROT) ? 0 : 1;
    g_last_io = via_get_ticks();
    if (g_motor != d || sense(R_MOTOR_ON)) {
        if (f->superdrive && sense(R_GCR))
            command(R_GCR);
        command(R_MOTOR_ON);
        g_motor = d;
        g_st.motor_starts++;
        via_delay_ms(20);
        if (wait_sense(R_READY, 0, 2000) != 0)
            g_st.ready_timeouts++;
        via_delay_ms(100);
        g_last_io = via_get_ticks();
    }
    return FD_OK;
}

static int step_once(void)
{
    command(R_STEP);
    g_st.steps++;
    /* Right after the strobe the line can still show the previous step
     * as finished, so wait for this one to begin. */
    (void)wait_sense(R_STEP, 0, 2);
    return wait_sense(R_STEP, 1, 50);
}

static int seek(int d, int trk)
{
    fd_drive_t *f = &g_drv[d];
    int n, moved = 0;

    if (f->track < 0) {
        g_st.recals++;
        command(R_STEP_OUT);
        for (n = 0; n < 2 * NTRACK && sense(R_TRACK0); n++) {
            if (step_once() != 0)
                goto err;
            moved = 1;
        }
        if (sense(R_TRACK0))
            goto err;
        f->track = 0;
    }
    n = trk - f->track;
    if (n) {
        command(n > 0 ? R_STEP_IN : R_STEP_OUT);
        if (n < 0)
            n = -n;
        moved = 1;
        while (n--) {
            if (step_once() != 0)
                goto err;
        }
        f->track = (int16_t)trk;
    }
    if (moved && wait_sense(R_READY, 0, 1000) != 0)
        g_st.ready_timeouts++;
    return FD_OK;
err:
    f->track = -1;
    g_st.seek_errors++;
    fail(FD_FAIL_SEEK, trk, -1);
    return FD_EIO;
}

static int position(int d, int trk, int side)
{
    int rc = drive_start(d);

    if (rc == FD_OK)
        rc = seek(d, trk);
    if (rc == FD_OK)
        set_reg(side ? R_DATA1 : R_DATA0);
    return rc;
}

/* ---- GCR ---- */

static int decode_field(const uint8_t *p, uint8_t *out)
{
    uint8_t sum[4], rec[3];
    uint8_t e0, e1, e2, e3;

    if (floppy_gcr_decode(p, g_buf->dec, g_dec, sum) != 0) {
        g_st.bad_gcr++;
        return -1;
    }
    p += 699;
    e0 = g_dec[p[0]]; e1 = g_dec[p[1]]; e2 = g_dec[p[2]]; e3 = g_dec[p[3]];
    if ((e0 | e1 | e2 | e3) & 0x80) {
        g_st.bad_gcr++;
        return -1;
    }
    rec[0] = (uint8_t)(((e0 << 2) & 0xC0) | e1);
    rec[1] = (uint8_t)(((e0 << 4) & 0xC0) | e2);
    rec[2] = (uint8_t)(((e0 << 6) & 0xC0) | e3);
    if (rec[0] != sum[0] || rec[1] != sum[1] || rec[2] != sum[2]) {
        g_st.bad_sum++;
        return -1;
    }
    if (p[4] != 0xDE || p[5] != 0xAA) {
        g_st.bad_trailer++;
        return -1;
    }
    kmemcpy(out, g_buf->dec + 12, 512);
    return 0;
}

static uint8_t *put_sync(uint8_t *p, int groups)
{
    while (groups--) {
        kmemcpy(p, g_sync, 6);
        p += 6;
    }
    return p;
}

static uint8_t *put3(uint8_t *p, uint8_t a, uint8_t b, uint8_t c)
{
    p[0] = a; p[1] = b; p[2] = c;
    return p + 3;
}

static uint8_t *put_group(uint8_t *p, uint8_t a, uint8_t b, uint8_t c)
{
    p[0] = g_enc[((a >> 2) & 0x30) | ((b >> 4) & 0x0C) | (c >> 6)];
    p[1] = g_enc[a & 0x3F];
    p[2] = g_enc[b & 0x3F];
    p[3] = g_enc[c & 0x3F];
    return p + 4;
}

static uint8_t *encode_sector(uint8_t *p, int trk, int side, int sec, const uint8_t *data)
{
    uint8_t *raw = g_buf->dec;
    uint8_t sb = (uint8_t)(((trk >> 6) & 1) | (side ? 0x20 : 0));
    uint16_t a = 0, b = 0, c = 0;
    int i;

    kmemset(raw, 0, 12);
    kmemcpy(raw + 12, data, 512);

    p = put_sync(p, 4);
    p = put3(p, 0xD5, 0xAA, 0x96);
    p = put3(p, g_enc[trk & 0x3F], g_enc[sec], g_enc[sb]);
    *p++ = g_enc[FMT_800K];
    *p++ = g_enc[(trk ^ sec ^ sb ^ FMT_800K) & 0x3F];
    p = put3(p, 0xDE, 0xAA, 0xFF);
    p = put_sync(p, 1);
    p = put3(p, 0xD5, 0xAA, 0xAD);
    *p++ = g_enc[sec];

    for (i = 0; i < 175; i++, raw += 3) {
        uint8_t x = raw[0], y = raw[1], z = 0;
        uint16_t carry;

        c = (uint16_t)(((c << 1) | (c >> 7)) & 0xFF);
        x ^= (uint8_t)c;
        a = (uint16_t)(a + raw[0] + (c & 1));
        carry = a >> 8;
        a &= 0xFF;
        y ^= (uint8_t)a;
        b = (uint16_t)(b + raw[1] + carry);
        carry = b >> 8;
        b &= 0xFF;
        if (i == 174) {
            p = put_group(p, x, y, 0) - 1;
            break;
        }
        z = (uint8_t)(raw[2] ^ b);
        c = (uint16_t)((c + raw[2] + carry) & 0xFF);
        p = put_group(p, x, y, z);
    }
    p = put_group(p, (uint8_t)a, (uint8_t)b, (uint8_t)c);
    p = put3(p, 0xDE, 0xAA, 0xFF);
    *p++ = 0xFF;
    return p;
}

/* ---- transfers ---- */

/* Returns the header's sector, or -1. */
static int parse_header(const uint8_t *h, int *trk, int *side, int *fmt)
{
    uint8_t t = g_dec[h[0]], s = g_dec[h[1]], sd = g_dec[h[2]];
    uint8_t f = g_dec[h[3]], k = g_dec[h[4]];

    if ((t | s | sd | f | k) & 0x80 || ((t ^ s ^ sd ^ f) & 0x3F) != k || h[5] != 0xDE)
        return -1;
    *trk = t | ((sd & 1) << 6);
    *side = (sd >> 5) & 1;
    *fmt = f;
    return s;
}

static int capture(iwm_capture_t *req)
{
    uint16_t sr = irq_save();
    uint32_t cs = radius_cache_suspend();
    int rc = floppy_iwm_capture(req);

    radius_cache_resume(cs);
    via_credit_ticks((uint32_t)req->bytes * 13U);
    irq_restore(sr);
    g_st.passes++;
    g_st.spare_polls += req->spare;
    g_st.spare_bytes += req->copied;
    return rc;
}

static int transmit(const uint8_t *src, int len, int reps)
{
    uint16_t sr = irq_save();
    uint32_t cs = radius_cache_suspend();
    int rc = floppy_iwm_write(src, len, reps);

    radius_cache_resume(cs);
    via_credit_ticks((uint32_t)(len * reps) * 13U);
    irq_restore(sr);
    if (rc == 1)
        g_st.write_stalls++;
    else if (rc == 2)
        g_st.underruns++;
    return rc;
}

/* Reads the sectors in `want` into dst. *got receives those that arrived. */
static int read_track(int d, int trk, int side, uint16_t want, uint8_t *dst,
                      uint16_t *got, int passes)
{
    int ns = nsec(trk);
    int pass, k, empty = 0, seen = 0, wrong = 0;
    uint16_t have = 0;
    int rc;

    *got = 0;
    rc = position(d, trk, side);
    if (rc != FD_OK)
        return rc;

    for (pass = 0; pass < passes && have != want; pass++) {
        iwm_capture_t req;
        uint16_t todo = (uint16_t)(want & ~have);
        int ht = -1, hs = -1, hf = 0, elsewhere = 0;

        if (pass)
            g_st.read_retries++;
        kmemset(g_buf->map, 0, sizeof(g_buf->map));
        for (k = 0; k < ns; k++) {
            if (todo & (1U << k))
                g_buf->map[g_enc[k]] = g_buf->wbuf + k * SLOT_BYTES;
        }
        kmemset(&req, 0, sizeof(req));
        req.map = g_buf->map;
        req.want = popcount(todo);
        req.headers = 2 * ns + 4;
        set_reg(side ? R_DATA1 : R_DATA0);
        rc = capture(&req);

        if (rc == 1)
            g_st.no_data++;
        else if (rc == 2)
            g_st.no_mark++;

        if (parse_header(req.last, &ht, &hs, &hf) >= 0) {
            seen = 1;
            g_st.seen_track = ht;
            g_st.seen_side = hs;
            g_last_fmt = (uint8_t)hf;
            if (ht != trk || hs != side)
                elsewhere = 1;
        }

        for (k = 0; k < ns && !elsewhere; k++) {
            const uint8_t *sl = g_buf->wbuf + k * SLOT_BYTES;
            int s;

            if (!(todo & (1U << k)))
                continue;
            if (g_buf->map[g_enc[k]]) {
                if (seen)
                    g_st.missed++;
                continue;
            }
            s = parse_header(sl, &ht, &hs, &hf);
            if (s != k) {
                g_st.bad_header++;
                continue;
            }
            seen = 1;
            g_last_fmt = (uint8_t)hf;
            if (ht != trk || hs != side) {
                g_st.seen_track = ht;
                g_st.seen_side = hs;
                elsewhere = 1;
                break;
            }
            if (g_dec[sl[7]] != k) {
                g_st.bad_header++;
                continue;
            }
            if (decode_field(sl + 8, dst + k * 512) == 0)
                have |= (uint16_t)(1U << k);
        }
        *got = have;

        if (elsewhere) {
            g_st.wrong_track++;
            if (++wrong > 2)
                break;
            g_drv[d].track = -1;
            rc = position(d, trk, side);
            if (rc != FD_OK)
                return rc;
            continue;
        }
        if (!seen) {
            if (sense(R_DISK)) {
                media_set(d, 0);
                fail(FD_FAIL_NODISK, trk, side);
                return FD_ENOMEDIA;
            }
            /* Three passes without one valid header: blank media. */
            if (++empty >= 3) {
                g_st.blank_tracks++;
                fail(FD_FAIL_BLANK, trk, side);
                return FD_EBLANK;
            }
        }
    }
    g_last_io = via_get_ticks();
    if (have == want)
        return FD_OK;
    g_st.read_errors++;
    fail(FD_FAIL_READ, trk, side);
    return FD_EIO;
}

static int write_track(int d, int trk, int side, const uint8_t *src)
{
    int ns = nsec(trk);
    int erase = (ns * SEC_BYTES * 112 / 100) / 12;  /* sync groups per half */
    uint8_t order[MAXSEC];
    int k, slot, tries, rc, kind = FD_FAIL_VERIFY;

    rc = position(d, trk, side);
    if (rc != FD_OK)
        return rc;
    if (g_drv[d].wprot) {
        fail(FD_FAIL_WPROT, trk, side);
        return FD_EROFS;
    }
    for (k = 0, slot = 0; k < ns; k++) {   /* 2:1 interleave */
        order[slot] = (uint8_t)k;
        slot += 2;
        if (slot >= ns)
            slot = 1;
    }

    for (tries = 0; tries < WRITE_TRIES; tries++) {
        uint16_t got;

        set_reg(side ? R_DATA1 : R_DATA0);
        put_sync(g_buf->wbuf, 64);
        if (transmit(g_buf->wbuf, 384, erase / 32 + 1)) {
            kind = FD_FAIL_WRITE;
            continue;
        }
        {
            uint8_t *p = put_sync(g_buf->wbuf, 1);
            for (k = 0; k < ns; k++)
                p = encode_sector(p, trk, side, order[k], src + order[k] * 512);
            p = put_sync(p, 2);
            *p++ = 0xFF;
            *p++ = 0xFF;
            if (transmit(g_buf->wbuf, (int)(p - g_buf->wbuf), 1)) {
                kind = FD_FAIL_WRITE;
                continue;
            }
        }
        rc = read_track(d, trk, side, all_secs(trk), g_buf->verify, &got, 4);
        if (rc == FD_ENOMEDIA)
            return rc;
        if (rc == FD_OK && kmemcmp(g_buf->verify, src, (size_t)ns * 512U) == 0) {
            g_st.writes++;
            return FD_OK;
        }
        g_st.verify_fails++;
        kind = FD_FAIL_VERIFY;
    }
    g_st.write_errors++;
    fail(kind, trk, side);
    kprintf("floppy: fd%d write failed on track %d side %d\n", d, trk, side);
    return FD_EIO;
}

/* ---- cache ---- */

static int bufs_get(void)
{
    kalloc_stats_t ks;

    if (g_buf)
        return FD_OK;
    g_buf = (fd_bufs_t *)kmalloc(sizeof(fd_bufs_t));
    if (!g_buf)
        return FD_EIO;
    kalloc_get_stats(&ks);
    while (g_npark < (ks.free_bytes > 1024UL * 1024UL ? NPARK : 2)) {
        fd_park_t *p = (fd_park_t *)kmalloc(sizeof(fd_park_t));
        if (!p)
            break;
        p->drv = -1;
        g_park[g_npark++] = p;
    }
    return FD_OK;
}

static int fresh_get(int d, int trk, int side)
{
    int i = trk * 2 + side;
    return (g_drv[d].fresh[i >> 3] >> (i & 7)) & 1;
}

static int flush_one(void)
{
    uint16_t all, got;
    int rc = FD_OK;

    if (g_c_drv < 0 || !g_c_dirty)
        return FD_OK;
    all = all_secs(g_c_trk);
    if (g_c_valid != all) {
        rc = read_track(g_c_drv, g_c_trk, g_c_side, (uint16_t)(all & ~g_c_valid),
                        g_buf->cache, &got, READ_PASSES);
        if (g_c_drv < 0)
            return rc;
        g_c_valid |= got;
        if (rc == FD_EBLANK && (!g_c_bad || g_c_err == FD_EBLANK)) {
            /* A track left blank by a quick format is created now. */
            int k;
            for (k = 0; k < nsec(g_c_trk); k++) {
                if (!(g_c_valid & (1U << k)))
                    kmemset(g_buf->cache + k * 512, 0, 512);
            }
            g_c_valid = all;
            rc = FD_OK;
        } else if (rc == FD_EBLANK) {
            rc = FD_EIO;
        }
    }
    if (rc == FD_OK)
        rc = write_track(g_c_drv, g_c_trk, g_c_side, g_buf->cache);
    if (rc == FD_OK) {
        int i = g_c_trk * 2 + g_c_side;
        g_c_dirty = 0;
        g_c_bad = 0;
        if (g_drv[g_c_drv].formatting)
            g_drv[g_c_drv].fresh[i >> 3] |= (uint8_t)(1U << (i & 7));
    }
    g_last_io = via_get_ticks();
    return rc;
}

/* Exchange the active track with a parked one. */
static void cache_swap(fd_park_t *p)
{
    uint32_t *a = (uint32_t *)g_buf->cache, *b = (uint32_t *)p->data;
    int i, t;
    uint16_t m;

    for (i = 0; i < MAXSEC * 512 / 4; i++) {
        uint32_t w = a[i];
        a[i] = b[i];
        b[i] = w;
    }
#define SWAP(x, y, tmp) do { tmp = x; x = y; y = tmp; } while (0)
    SWAP(g_c_drv, p->drv, t);
    SWAP(g_c_trk, p->trk, t);
    SWAP(g_c_side, p->side, t);
    SWAP(g_c_err, p->err, t);
    SWAP(g_c_valid, p->valid, m);
    SWAP(g_c_dirty, p->dirty, m);
    SWAP(g_c_bad, p->bad, m);
#undef SWAP
    p->used = ++g_clock;
}

/* Write every dirty track, in disk order. */
static int flush(void)
{
    int i, rc;

    for (;;) {
        fd_park_t *next = NULL;
        for (i = 0; i < g_npark; i++) {
            fd_park_t *p = g_park[i];
            if (p->drv >= 0 && p->dirty &&
                (!next || p->trk * 2 + p->side < next->trk * 2 + next->side))
                next = p;
        }
        if (g_c_drv >= 0 && g_c_dirty &&
            (!next || g_c_trk * 2 + g_c_side < next->trk * 2 + next->side)) {
            rc = flush_one();
        } else if (next) {
            cache_swap(next);
            rc = flush_one();
        } else {
            return FD_OK;
        }
        if (rc != FD_OK)
            return rc;
    }
}

static int cache_use(int d, int trk, int side)
{
    fd_park_t *victim = NULL;
    int i, rc = bufs_get();

    if (rc != FD_OK)
        return rc;
    if (g_c_drv == d && g_c_trk == trk && g_c_side == side)
        return FD_OK;
    for (i = 0; i < g_npark; i++) {
        fd_park_t *p = g_park[i];
        if (p->drv == d && p->trk == trk && p->side == side) {
            cache_swap(p);
            return FD_OK;
        }
        if (!victim || (victim->drv >= 0 && (p->drv < 0 || p->used < victim->used)))
            victim = p;
    }
    if (victim && g_c_drv >= 0)
        cache_swap(victim);
    rc = flush_one();
    if (rc != FD_OK) {
        g_lost = 1;
        return rc;
    }
    if (bufs_get() != FD_OK)
        return FD_EIO;
    cache_clear();
    g_c_drv = d;
    g_c_trk = trk;
    g_c_side = side;
    if (g_drv[d].formatting && !fresh_get(d, trk, side)) {
        kmemset(g_buf->cache, 0, sizeof(g_buf->cache));
        g_c_valid = all_secs(trk);
    }
    return FD_OK;
}

static void geometry(uint32_t lba, int *trk, int *side, int *sec)
{
    int zone = 0;
    uint32_t spt = MAXSEC;

    while (lba >= 32U * spt) {
        lba -= 32U * spt;
        zone++;
        spt--;
    }
    *trk = zone * 16 + (int)(lba / (2U * spt));
    *side = (int)((lba / spt) & 1U);
    *sec = (int)(lba % spt);
}

/* ---- public interface ---- */

int floppy_drive_present(int d)
{
    return (d >= 0 && d < NDRV && g_drv[d].installed) ? 1 : 0;
}

int floppy_index(const blk_dev_t *dev)
{
    int d;

    for (d = 0; d < NDRV; d++) {
        if (dev == &g_drv[d].blk)
            return d;
    }
    return -1;
}

blk_dev_t *floppy_blk(int d)
{
    return floppy_drive_present(d) ? &g_drv[d].blk : NULL;
}

uint32_t floppy_generation(int d) { return floppy_drive_present(d) ? g_drv[d].gen : 0; }
int floppy_write_protected(int d) { return floppy_drive_present(d) ? g_drv[d].wprot : 0; }
int floppy_busy(void) { return g_busy; }

static int presence(int d, int mode)
{
    int in;

    if (!floppy_drive_present(d))
        return 0;
    if (g_busy)
        return g_drv[d].media;
    if (mode == 0 && (via_get_ticks() - g_drv[d].sensed) < 30U)
        return g_drv[d].media;
    lock();
    in = sample(d, mode != 1);
    unlock();
    return in;
}

int floppy_present(int d) { return presence(d, 0); }
int floppy_refresh(int d) { return presence(d, 1); }
int floppy_poll(int d)    { return presence(d, 2); }

void floppy_init(void)
{
    int d, i;
    uint8_t m;

    kmemset(g_dec, 0xFF, sizeof(g_dec));
    for (i = 0; i < 64; i++)
        g_dec[g_enc[i]] = (uint8_t)i;
    g_st.fail_track = g_st.fail_side = g_st.seen_track = g_st.seen_side = -1;

    VIA_DDRA = (uint8_t)(VIA_DDRA | 0x20U);
    iwm(STRB_L);
    deselect();
    iwm(Q6_H);
    m = (uint8_t)(IWM(Q7_L) & 0x1FU);
    iwm(Q6_L);
    g_rom_mode = m;
    g_mode = m;
    /* The Mac ROM uses latched asynchronous mode (0x17). */
    if ((m & 0x13U) != 0x13U) {
        g_mode = 0x1F;
        iwm(Q6_H);
        IWM(Q7_H) = g_mode;
        iwm(Q7_L);
        iwm(Q6_L);
    }

    for (d = 0; d < NDRV; d++) {
        fd_drive_t *f = &g_drv[d];

        f->track = -1;
        select_drive(d);
        f->installed = !sense(R_INSTALLED);
        if (!f->installed && d == 0) {
            via_delay_ms(10);
            f->installed = !sense(R_INSTALLED);
        }
        if (f->installed) {
            command(R_MOTOR_OFF);
            f->superdrive = (uint8_t)sense(R_SUPER);
            f->blk.name[0] = 'f';
            f->blk.name[1] = 'd';
            f->blk.name[2] = (char)('0' + d);
            f->blk.name[3] = '\0';
            kstrcpy(f->blk.vendor, "Sony 800K floppy");
            f->blk.present = true;
            f->blk.num_sectors = 1600U;
            f->blk.scsi_id = 0xFF;
            f->blk.image_fd = -1;
            f->blk.removable = 1;
            kprintf("floppy: /dev/fd%d ready (IWM mode %02x)\n", d, g_mode);
        }
        deselect();
        if (f->installed)
            sample(d, 0);
    }
}

int floppy_read(int d, uint32_t lba, void *buf)
{
    int trk, side, sec, rc;
    uint16_t bit, got;

    if (!floppy_drive_present(d) || !buf || lba >= 1600U)
        return FD_EIO;
    geometry(lba, &trk, &side, &sec);
    bit = (uint16_t)(1U << sec);
    lock();
    if (!g_drv[d].media && !sample(d, 0)) {
        unlock();
        return FD_ENOMEDIA;
    }
    rc = cache_use(d, trk, side);
    if (rc == FD_OK && !(g_c_valid & bit)) {
        if (g_c_bad & bit) {
            rc = g_c_err;
        } else {
            uint16_t want = (uint16_t)(all_secs(trk) & ~g_c_valid);
            rc = read_track(d, trk, side, want, g_buf->cache, &got, READ_PASSES);
            if (g_c_drv == d) {
                g_c_valid |= got;
                if (rc == FD_EBLANK || (rc == FD_EIO && g_st.fail_kind == FD_FAIL_READ)) {
                    /* Remember the outcome while this track is cached. */
                    g_c_bad = (uint16_t)(want & ~got);
                    g_c_err = rc;
                }
                if (g_c_valid & bit)
                    rc = FD_OK;
            }
        }
    }
    if (rc == FD_OK)
        kmemcpy(buf, g_buf->cache + sec * 512, 512);
    unlock();
    return rc;
}

/* Block-layer read. A quick format leaves data tracks blank, and
 * filesystems may read a newly allocated block there before writing it. */
int floppy_bread(int d, uint32_t lba, void *buf)
{
    int rc = floppy_read(d, lba, buf);

    if (rc == FD_EBLANK && lba >= MAXSEC) {
        kmemset(buf, 0, 512);
        return FD_OK;
    }
    return rc;
}

int floppy_write(int d, uint32_t lba, const void *buf)
{
    int trk, side, sec, rc;
    uint16_t bit;

    if (!floppy_drive_present(d) || !buf || lba >= 1600U)
        return FD_EIO;
    if (g_ignore)
        return FD_OK;
    geometry(lba, &trk, &side, &sec);
    bit = (uint16_t)(1U << sec);
    lock();
    if (!g_drv[d].media && !sample(d, 0)) {
        unlock();
        return FD_ENOMEDIA;
    }
    rc = cache_use(d, trk, side);
    if (rc == FD_OK) {
        uint8_t *slot = g_buf->cache + sec * 512;
        if ((g_c_valid & bit) && kmemcmp(slot, buf, 512) == 0) {
            /* Unchanged. A fresh format track still has to be written. */
            if (g_drv[d].formatting && !fresh_get(d, trk, side))
                g_c_dirty |= bit;
        } else if (g_drv[d].wprot) {
            fail(FD_FAIL_WPROT, trk, side);
            rc = FD_EROFS;
        } else {
            kmemcpy(slot, buf, 512);
            g_c_valid |= bit;
            g_c_dirty |= bit;
        }
    }
    unlock();
    return rc;
}

int floppy_sync(void)
{
    int rc;

    if (g_ignore || (!g_lost && !cache_has(0, 1) && !cache_has(1, 1)))
        return FD_OK;
    lock();
    rc = flush();
    if (rc == FD_OK && g_lost)
        rc = FD_EIO;
    g_lost = 0;
    unlock();
    return rc;
}

void floppy_ignore_writes(int on) { g_ignore = on; }

void floppy_discard(void)
{
    lock();
    cache_drop();
    g_lost = 0;
    unlock();
}

void floppy_format_mode(int d, int on)
{
    if (!floppy_drive_present(d))
        return;
    lock();
    if (on) {
        if (cache_has(d, 0))
            cache_drop();
        g_lost = 0;
        kmemset(g_drv[d].fresh, 0, sizeof(g_drv[d].fresh));
    } else if (cache_has(d, 0)) {
        cache_drop();
    }
    g_drv[d].formatting = (uint8_t)(on ? 1 : 0);
    unlock();
}

int floppy_eject(int d, int force)
{
    int rc = FD_OK;

    if (!floppy_drive_present(d))
        return FD_EIO;
    lock();
    if (cache_has(d, 0)) {
        rc = force ? FD_OK : flush();
        if (rc != FD_OK && rc != FD_ENOMEDIA) {
            unlock();
            return rc;
        }
        rc = FD_OK;
        cache_drop();
        g_lost = 0;
    }
    motor_off();
    select_drive(d);
    if (!sense(R_DISK)) {
        command(R_MOTOR_OFF);
        set_reg(R_EJECT);
        via_delay_us(5);
        iwm(STRB_H);
        via_delay_ms(750);
        iwm(STRB_L);
        via_delay_ms(250);
        if (wait_sense(R_DISK, 1, 1500) != 0) {
            g_st.eject_errors++;
            fail(FD_FAIL_EJECT, -1, -1);
            rc = FD_EIO;
        } else {
            g_st.ejects++;
        }
    }
    deselect();
    if (rc == FD_OK)
        media_set(d, 0);
    g_drv[d].track = -1;
    unlock();
    return rc;
}

void floppy_idle(void)
{
    if (g_motor < 0 || g_busy)
        return;
    if ((via_get_ticks() - g_last_io) < IDLE_TICKS)
        return;
    lock();
    int rc = flush();
    if (rc != FD_OK)
        g_lost = 1;
    motor_off();
    if (rc == FD_OK)
        bufs_drop_all();
    unlock();
}

/* ---- diagnostics ---- */

static uint32_t crc_add(uint32_t crc, const uint8_t *p, int n)
{
    while (n--) {
        int b;
        crc ^= *p++;
        for (b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0xEDB88320UL & (0U - (crc & 1U)));
    }
    return crc;
}

static void fill_status(int d, fd_status_t *s)
{
    fd_drive_t *f = &g_drv[d];
    int r;

    kmemset(s, 0, sizeof(*s));
    s->drive = (uint8_t)d;
    s->installed = f->installed;
    s->iwm_mode = g_mode;
    s->rom_mode = g_rom_mode;
    s->radius = radius_is_present() ? 1 : 0;
    s->via_ora = VIA_ORA;
    s->via_ddra = VIA_DDRA;
    if (g_motor >= 0 && g_motor != d)
        motor_off();
    if (f->installed)
        sample(d, 0);
    select_drive(d);
    for (r = 0; r < 16; r++) {
        if (sense(r))
            s->sense |= (uint16_t)(1U << r);
    }
    if (g_motor < 0)
        deselect();
    s->disk_in = (s->sense & (1U << R_DISK)) ? 0 : 1;
    s->write_protected = (s->sense & (1U << R_WPROT)) ? 0 : 1;
    s->motor_on = (s->sense & (1U << R_MOTOR_ON)) ? 0 : 1;
    s->dirty = (uint8_t)cache_has(d, 1);
    s->generation = f->gen;
    s->track = f->track;
}

static int diag_track(fd_diag_t *q)
{
    int d = q->drive, trk = q->track, side = q->side;
    int ns, k, i, rc;
    uint16_t got = 0;

    if (trk >= NTRACK || side > 1)
        return FD_EIO;
    ns = nsec(trk);
    q->sectors = (uint8_t)ns;
    rc = bufs_get();
    if (rc == FD_OK)
        rc = flush();
    if (rc != FD_OK)
        return rc;
    cache_drop();

    if (q->op == FDDIAG_WRITE) {
        if (q->arg != FDDIAG_WRITE_KEY)
            return FD_EIO;
        for (k = 0; k < ns; k++) {
            for (i = 0; i < 512; i++)
                g_buf->cache[k * 512 + i] = (uint8_t)(i * 7 + k * 31 + trk + side);
        }
        rc = write_track(d, trk, side, g_buf->cache);
        if (rc != FD_OK || !g_buf)
            return rc ? rc : FD_EIO;
    }
    g_last_fmt = 0;
    rc = read_track(d, trk, side, all_secs(trk), g_buf->cache, &got, READ_PASSES);
    if (!g_buf)
        return rc;
    q->result = got;
    q->format = g_last_fmt;
    q->crc = 0xFFFFFFFFUL;
    for (k = 0; k < ns; k++) {
        if (got & (1U << k))
            q->crc = crc_add(q->crc, g_buf->cache + k * 512, 512);
    }
    q->crc = ~q->crc;
    if (got & 1U)
        kmemcpy(q->head, g_buf->cache, 16);
    return rc;
}

int floppy_diag(fd_diag_t *q, void *out)
{
    uint32_t t0 = via_get_ticks();
    int d, rc = FD_OK;

    if (!q || q->drive >= NDRV)
        return -1;
    d = q->drive;
    q->result = q->crc = 0;
    kmemset(q->head, 0, sizeof(q->head));
    lock();
    switch (q->op) {
    case FDDIAG_STATUS:
        if (out) fill_status(d, (fd_status_t *)out); else rc = FD_EIO;
        break;
    case FDDIAG_STATS:
        if (out) kmemcpy(out, &g_st, sizeof(g_st)); else rc = FD_EIO;
        break;
    case FDDIAG_RESET:
        kmemset(&g_st, 0, sizeof(g_st));
        g_st.fail_track = g_st.fail_side = g_st.seen_track = g_st.seen_side = -1;
        break;
    case FDDIAG_MOTOROFF:
        rc = flush();
        motor_off();
        break;
    default:
        if (!g_drv[d].installed) {
            rc = FD_EIO;
        } else if (q->op == FDDIAG_SENSE) {
            uint32_t i;
            for (i = 0; i < q->arg && i < 1000U; i++)
                q->result += (uint32_t)sample(d, 0);
        } else if (q->op == FDDIAG_SEEK) {
            rc = q->track < NTRACK ? position(d, q->track, 0) : FD_EIO;
            q->result = (uint32_t)g_drv[d].track;
        } else if (q->op == FDDIAG_READ || q->op == FDDIAG_WRITE) {
            rc = diag_track(q);
        } else {
            rc = FD_EIO;
        }
    }
    if (g_motor >= 0)
        g_last_io = via_get_ticks();
    unlock();
    q->ticks = via_get_ticks() - t0;
    q->rc = rc;
    return 0;
}
