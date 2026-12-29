/*
 * the crisp kernel — Macintosh IWM/SWIM 800K floppy driver
 *
 * Exposes /dev/fd0 and /dev/fd1. Talks to the IWM via Q6/Q7 handshake,
 * seeks Sony tracks, and decodes 800K GCR sectors into 512-byte LBAs.
 * Drive nodes stay present when the slot is empty; floppy_present()
 * reports whether a disk is actually in the drive.
 */
#include "crisp.h"
#include "floppy.h"
#include "kstring.h"
#include "proc.h"

#define IWM_BASE 0x00DFE1FFUL
#define IWM_RD(n) MMIO8(IWM_BASE + ((uint32_t)(n) << 9))
#define IWM_WR(n) MMIO8(IWM_BASE + ((uint32_t)(n) << 9))

#define SONY_DIRTN     0x0
#define SONY_CISTN     0x1
#define SONY_STEP      0x2
#define SONY_WRTPRT    0x3
#define SONY_MOTORON   0x4
#define SONY_TK0       0x5
#define SONY_READY     0xD
#define SONY_INSTALLED 0xE
#define SONY_EJECT     0xE
#define SONY_MOTOROFF  0xC

static bool g_fd_drive[2];
static uint8_t g_sec_cache[2][512];
static uint32_t g_sec_lba[2] = { 0xFFFFFFFFU, 0xFFFFFFFFU };
static int g_cyl[2];
static int g_cyl_known[2];
static uint8_t g_gcr_dec[256];
static int g_gcr_ready;
static blk_dev_t g_fd_blk[2];
static int g_motor_drive = -1;
static int g_unreadable[2];
static int g_trk_drive = -1;
static int g_trk_cyl = -1;
static int g_trk_side = -1;
static int g_trk_valid;
static int g_trk_len;
static int g_trk_dirty;
static uint8_t g_saved_sec[12][512];
static uint8_t g_saved_have[12];
static int g_fd_busy;
static int g_media_cached[2];
static int g_media_known[2];
static uint32_t g_media_when[2];
static int g_read_blocked[2];
static int g_mac_plus;

static void floppy_io_begin(void)
{
    preempt_disable();
    g_fd_busy++;
}

static void floppy_io_end(void)
{
    if (g_fd_busy > 0)
        g_fd_busy--;
    preempt_enable();
}

/* 6-and-2 encoding table: 6 logical bits to one on-disk GCR byte. */
static const uint8_t g_gcr_enc[64] = {
    0x96, 0x97, 0x9A, 0x9B, 0x9D, 0x9E, 0x9F, 0xA6,
    0xA7, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF, 0xB2, 0xB3,
    0xB4, 0xB5, 0xB6, 0xB7, 0xB9, 0xBA, 0xBB, 0xBC,
    0xBD, 0xBE, 0xBF, 0xCB, 0xCD, 0xCE, 0xCF, 0xD3,
    0xD6, 0xD7, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE,
    0xDF, 0xE5, 0xE6, 0xE7, 0xE9, 0xEA, 0xEB, 0xEC,
    0xED, 0xEE, 0xEF, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6,
    0xF7, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF
};

static void iwm_phase(int phase, int on)
{
    IWM_RD(phase * 2 + (on ? 1 : 0));
}

/* Desktop VBL draws the cursor and polls the mouse. Those IRQs must not
 * land in the middle of an IWM/VIA handshake: kernel boot senses with the
 * cursor off, then the GUI turns it on and the same sense starts failing. */
static uint16_t iwm_hw_lock(void)
{
    return irq_save();
}

static void iwm_hw_unlock(uint16_t sr)
{
    irq_restore(sr);
}

static uint8_t iwm_status(void)
{
    uint8_t st;
    uint16_t sr = iwm_hw_lock();

    /* Apple/NetBSD: Q7 off, Q6 on, then the Sony sense bit is the q7L
     * read. The Q6H access only enters status mode; it does not return
     * the drive register. Reading Q6H made an empty slot look occupied. */
    IWM_RD(14); /* Q7 off */
    IWM_RD(13); /* Q6 on */
    st = IWM_RD(14); /* Q7 off -> status */
    IWM_RD(12); /* Q6 off so later IWM users see a known state */
    iwm_hw_unlock(sr);
    return st;
}

static void iwm_delay(void)
{
    for (volatile int i = 0; i < 400; i++)
        ;
}

static void iwm_settle(void)
{
    /* Real Sony sense lines need a short settle after the address changes.
     * Snow is instant; hardware is not. */
    for (volatile int i = 0; i < 80; i++)
        ;
}

static void iwm_keep_overlay_off(void)
{
    uint16_t sr;

    /* Mac Plus PA4 is ROM overlay. Leaving it high maps ROM over the
     * kernel at 0x1000 and freezes the machine. */
    if (!g_mac_plus)
        return;
    sr = iwm_hw_lock();
    VIA_ORA = (uint8_t)(VIA_ORA & (uint8_t)~0x10U);
    iwm_hw_unlock(sr);
}

static void iwm_enable(int on)
{
    uint16_t sr = iwm_hw_lock();

    IWM_RD(on ? 9 : 8);
    iwm_hw_unlock(sr);
    iwm_delay();
}

static void iwm_sel(int sel)
{
    uint16_t sr = iwm_hw_lock();
    /* VIA PA5 is the Sony SEL line (head / register bit 0). */
    uint8_t ora = VIA_ORA;
    if (sel)
        ora |= 0x20;
    else
        ora &= (uint8_t)~0x20;
    VIA_ORA = ora;
    iwm_hw_unlock(sr);
    iwm_delay();
}

static void iwm_select(int drive)
{
    uint16_t sr = iwm_hw_lock();

    if (g_mac_plus) {
        /* Plus: PA4 is overlay, not drive select. IWM SELECT picks the
         * internal (fd0) or external (fd1) connector. */
        iwm_keep_overlay_off();
        IWM_RD(drive ? 11 : 10);
    } else {
        /* SE/Classic: PA4 selects the second internal drive. */
        uint8_t ora = VIA_ORA;
        if (drive)
            ora |= 0x10;
        else
            ora &= (uint8_t)~0x10;
        VIA_ORA = ora;
        IWM_RD(10);
    }
    iwm_hw_unlock(sr);
    iwm_delay();
}

static void iwm_set_reg(int reg)
{
    iwm_phase(0, (reg & 0x2) ? 1 : 0);
    iwm_phase(1, (reg & 0x4) ? 1 : 0);
    iwm_phase(2, (reg & 0x8) ? 1 : 0);
    iwm_sel(reg & 0x1);
}

static void iwm_strobe(void)
{
    /* Drive registers latch on the rising edge of LSTRB. */
    iwm_phase(3, 0);
    iwm_delay();
    iwm_phase(3, 1);
    iwm_delay();
    iwm_phase(3, 0);
    iwm_delay();
}

static int iwm_sense_reg(int reg)
{
    uint16_t sr = iwm_hw_lock();
    int v;

    iwm_set_reg(reg);
    iwm_settle();
    v = (iwm_status() & 0x80) ? 1 : 0;
    iwm_hw_unlock(sr);
    return v;
}

static void iwm_write_reg(int reg)
{
    uint16_t sr = iwm_hw_lock();

    iwm_set_reg(reg);
    iwm_strobe();
    iwm_hw_unlock(sr);
}

static void iwm_set_mode(uint8_t mode)
{
    iwm_enable(0);
    IWM_RD(13); /* Q6 on */
    IWM_RD(15); /* Q7 on */
    IWM_WR(15) = mode;
    IWM_RD(14); /* Q7 off */
    IWM_RD(12); /* Q6 off */
}

static void iwm_motor(int on)
{
    iwm_enable(1);
    iwm_write_reg(on ? SONY_MOTORON : SONY_MOTOROFF);
}

static int iwm_disk_in(void)
{
    return iwm_sense_reg(SONY_CISTN) == 0;
}

static int iwm_wait_sense(int reg, int want, uint32_t ticks)
{
    uint32_t t0 = via_get_ticks();
    uint32_t spins = 0;

    /* Bound both VBL ticks and a spin cap. Tick waits keep the rest of
     * the machine alive; the spin cap still exits if VBL is stalled. */
    while ((via_get_ticks() - t0) < ticks && spins++ < 80000U) {
        if (reg != SONY_CISTN && !iwm_disk_in())
            return -1;
        if (iwm_sense_reg(reg) == want)
            return 0;
    }
    return -1;
}

static int iwm_wait_ready(void)
{
    uint32_t t0 = via_get_ticks();
    uint32_t spins = 0;

    /* Sony spin-up is well under two seconds. An empty slot never
     * becomes ready, and CSTIN goes high as soon as the disk is gone. */
    while ((via_get_ticks() - t0) < 90U && spins++ < 80000U) {
        if (iwm_sense_reg(SONY_CISTN) != 0)
            return -1;
        if (iwm_sense_reg(SONY_READY) == 0)
            return 0;
    }
    return -1;
}

static int floppy_track_flush(void);
static int patch_track_sector(int want_sect, const uint8_t *buf);
static int extract_revolution(int cyl);
static int read_sector(int want_sect, uint8_t *out);
static int floppy_media_sense(int drive);
static void floppy_media_gone(int drive);

static void floppy_motor_off(void)
{
    floppy_track_flush();
    if (g_motor_drive >= 0) {
        iwm_select(g_motor_drive);
        iwm_motor(0);
        g_motor_drive = -1;
    }
}

static int floppy_motor_on(int drive)
{
    if (g_motor_drive == drive)
        return 0;
    floppy_motor_off();
    iwm_select(drive);
    iwm_enable(1);
    iwm_motor(1);
    /* Sense drops ENABLE. Put the drive back on before waiting for READY. */
    if (!floppy_media_sense(drive)) {
        iwm_select(drive);
        iwm_enable(1);
        iwm_motor(0);
        /* An empty or unready slot must not be retried every desktop poll. */
        if (drive >= 0 && drive < 2)
            g_read_blocked[drive] = 1;
        return -1;
    }
    iwm_select(drive);
    iwm_enable(1);
    if (iwm_wait_ready() != 0) {
        iwm_motor(0);
        /* An empty or unready slot must not be retried every desktop poll. */
        if (drive >= 0 && drive < 2)
            g_read_blocked[drive] = 1;
        return -1;
    }
    g_motor_drive = drive;
    return 0;
}

static int g_trk_flush_err;

static void floppy_track_drop(void)
{
    if (floppy_track_flush() != 0)
        g_trk_flush_err = 1;
    g_trk_valid = 0;
    g_trk_dirty = 0;
    g_trk_drive = -1;
    g_trk_cyl = -1;
    g_trk_side = -1;
}

static void iwm_data_mode(void)
{
    /* Leave status/handshake and select the data register. Once Q6 and Q7
     * are both off, further Q6L accesses read data; repeating the mode
     * switch would consume a ready byte. */
    IWM_RD(14); /* Q7 off */
    IWM_RD(12); /* Q6 off */
}

int floppy_iwm_capture(uint8_t *dst, int nbytes);
int floppy_iwm_write(const uint8_t *src, int nbytes);

#define TRACK_CAPTURE 16384
/* One 800K revolution is about 9K GCR bytes. A shorter sample is enough
 * to decide that a blank or noisy disk has no Macintosh address headers. */
#define TRACK_SAMPLE 12288
static uint8_t g_track_raw[TRACK_CAPTURE];

static void gcr_init(void)
{
    if (g_gcr_ready)
        return;
    kmemset(g_gcr_dec, 0xFF, sizeof(g_gcr_dec));
    for (int i = 0; i < 64; i++)
        g_gcr_dec[g_gcr_enc[i]] = (uint8_t)i;
    g_gcr_ready = 1;
}

static int gcr_decode_nibble(uint8_t disk, uint8_t *out)
{
    uint8_t v = g_gcr_dec[disk];
    if (v == 0xFF)
        return -1;
    *out = v;
    return 0;
}

/* 800K geometry: 80 cylinders, 2 sides, variable sectors/track */
static int lba_to_chs(uint32_t lba, int *cyl, int *side, int *sect)
{
    static const uint8_t spt[5] = { 12, 11, 10, 9, 8 };
    uint32_t remain = lba;
    for (int c = 0; c < 80; c++) {
        int n = spt[c / 16];
        for (int s = 0; s < 2; s++) {
            if (remain < (uint32_t)n) {
                *cyl = c;
                *side = s;
                *sect = (int)remain;
                return 0;
            }
            remain -= (uint32_t)n;
        }
    }
    return -1;
}

static int iwm_step_once(void)
{
    iwm_write_reg(SONY_STEP);
    /* A Sony step finishes in about 12 ms. Eight ticks is a wide margin. */
    if (iwm_wait_sense(SONY_STEP, 1, 8U) == 0)
        return 0;
    kprintf("floppy: step timeout st=%02x step=%d cistn=%d tk0=%d\n",
            iwm_status(), iwm_sense_reg(SONY_STEP),
            iwm_sense_reg(SONY_CISTN), iwm_sense_reg(SONY_TK0));
    return -1;
}

static void iwm_set_dir(int toward_zero)
{
    /* TRACKDN = CA2, TRACKUP = all lines low. */
    iwm_write_reg(toward_zero ? 0x8 : 0x0);
}

static int iwm_recal(int drive)
{
    int steps;

    iwm_set_dir(1);
    for (steps = 0; steps < 80; steps++) {
        if (iwm_sense_reg(SONY_TK0) == 0) {
            g_cyl[drive] = 0;
            g_cyl_known[drive] = 1;
            return 0;
        }
        if (iwm_sense_reg(SONY_CISTN) != 0)
            return -1;
        if (iwm_step_once() != 0)
            return -1;
    }
    if (iwm_sense_reg(SONY_TK0) == 0) {
        g_cyl[drive] = 0;
        g_cyl_known[drive] = 1;
        return 0;
    }
    kprintf("floppy: fd%d recal failed tk0=%d\n", drive, iwm_sense_reg(SONY_TK0));
    return -1;
}

static int step_to(int drive, int cyl)
{
    if (!g_cyl_known[drive] && iwm_recal(drive) != 0)
        return -1;
    while (g_cyl[drive] != cyl) {
        int toward_zero = (cyl < g_cyl[drive]);
        iwm_set_dir(toward_zero);
        if (iwm_step_once() != 0)
            return -1;
        g_cyl[drive] += toward_zero ? -1 : 1;
    }
    return 0;
}

static int decode_sector_data(const uint8_t *enc, uint8_t *tag_and_data)
{
    uint8_t b1[175];
    uint8_t b2[175];
    uint8_t b3[175];
    uint32_t c1 = 0, c2 = 0, c3 = 0;
    int idx = 0;
    int out = 0;

    for (int i = 0; i <= 174; i++) {
        uint8_t w4 = enc[idx++];
        uint8_t w1 = enc[idx++];
        uint8_t w2 = enc[idx++];
        uint8_t w3 = (i != 174) ? enc[idx++] : 0;
        b1[i] = (uint8_t)((w1 & 0x3F) | ((w4 << 2) & 0xC0));
        b2[i] = (uint8_t)((w2 & 0x3F) | ((w4 << 4) & 0xC0));
        b3[i] = (uint8_t)((w3 & 0x3F) | ((w4 << 6) & 0xC0));
    }

    for (int j = 0; j <= 174; j++) {
        uint8_t val;

        c1 = (c1 & 0xFFU) << 1;
        if (c1 & 0x100U)
            c1 += 1;

        val = (uint8_t)(b1[j] ^ (uint8_t)c1);
        tag_and_data[out++] = val;
        c3 += val;
        if (c1 & 0x100U) {
            c3 += 1;
            c1 &= 0xFFU;
        }

        val = (uint8_t)(b2[j] ^ (uint8_t)c3);
        tag_and_data[out++] = val;
        c2 += val;
        if (c3 > 0xFFU) {
            c2 += 1;
            c3 &= 0xFFU;
        }

        if (out >= 524)
            break;

        val = (uint8_t)(b3[j] ^ (uint8_t)c2);
        tag_and_data[out++] = val;
        c1 += val;
        if (c2 > 0xFFU) {
            c1 += 1;
            c2 &= 0xFFU;
        }
    }
    return (out >= 524) ? 0 : -1;
}

/* Address field after D5 AA 96: track, sector, side, format, checksum.
 * All five bytes are 6-and-2 GCR. Noise almost never yields a valid header. */
static int decode_addr_hdr(int i, int cap, uint8_t hdr[5])
{
    int j;
    uint8_t sum;

    if (i < 0 || i + 8 > cap)
        return 0;
    if (g_track_raw[i] != 0xD5 || g_track_raw[i + 1] != 0xAA ||
        g_track_raw[i + 2] != 0x96)
        return 0;
    for (j = 0; j < 5; j++) {
        if (gcr_decode_nibble(g_track_raw[i + 3 + j], &hdr[j]) != 0)
            return 0;
    }
    sum = (uint8_t)(hdr[0] ^ hdr[1] ^ hdr[2] ^ hdr[3]);
    if (sum != hdr[4])
        return 0;
    if ((hdr[1] & 0x1F) > 11)
        return 0;
    return 1;
}

static int track_has_valid_header(int cap)
{
    int i;
    uint8_t hdr[6]; /* even-sized so the 68000 stack pointer stays aligned */

    int found = 0;

    if (cap > TRACK_CAPTURE)
        cap = TRACK_CAPTURE;
    for (i = 0; i + 8 <= cap; i++) {
        if (decode_addr_hdr(i, cap, hdr)) {
            found++;
            if (found >= 3)
                return 1;
            i += 8;
        }
    }
    return 0;
}

static void floppy_mark_unreadable(int drive)
{
    if (drive >= 0 && drive < 2)
        g_unreadable[drive] = 1;
    floppy_track_drop();
}

static int capture_bytes(int nbytes)
{
    uint16_t sr;
    int rc;

    sr = irq_save();
    iwm_data_mode();
    rc = floppy_iwm_capture(g_track_raw, nbytes);
    irq_restore(sr);
    return rc;
}

static int capture_track(int drive, int cyl, int side)
{
    if (g_unreadable[drive])
        return -1;
    if (g_trk_valid && g_trk_drive == drive &&
        g_trk_cyl == cyl && g_trk_side == side)
        return 0;
    floppy_track_drop();
    /* Sense-register reads reuse SEL as the Sony address bit. Restore
     * the requested head before every capture. */
    iwm_select(drive);
    iwm_enable(1);
    if (!iwm_disk_in()) {
        floppy_media_gone(drive);
        g_media_known[drive] = 1;
        g_media_cached[drive] = 0;
        return -1;
    }
    if (step_to(drive, cyl) != 0)
        return -1;
    iwm_sel(side);
    gcr_init();
    if (capture_bytes(TRACK_SAMPLE) != 0) {
        /* Empty slot: the drive can click without a disk. Do not cache
         * that as blank media that later asks to be formatted. */
        if (!floppy_media_sense(drive)) {
            floppy_media_gone(drive);
            g_media_known[drive] = 1;
            g_media_cached[drive] = 0;
            return -1;
        }
        /* No GCR stream: blank or unformatted media. Cache that until
         * the disk leaves the drive so later probes return immediately. */
        floppy_mark_unreadable(drive);
        return -1;
    }
    if (!track_has_valid_header(TRACK_SAMPLE)) {
        floppy_mark_unreadable(drive);
        return -1;
    }
    if (capture_bytes(TRACK_CAPTURE) != 0) {
        floppy_mark_unreadable(drive);
        return -1;
    }
    if (!track_has_valid_header(TRACK_CAPTURE)) {
        floppy_mark_unreadable(drive);
        return -1;
    }
    g_trk_drive = drive;
    g_trk_cyl = cyl;
    g_trk_side = side;
    g_trk_valid = 1;
    g_trk_dirty = 0;
    g_trk_len = TRACK_CAPTURE;
    if (extract_revolution(cyl) != 0) {
        floppy_mark_unreadable(drive);
        return -1;
    }
    {
        uint8_t hdr[6];
        int i, trk = -1, sd = -1;

        for (i = 0; i + 8 <= g_trk_len; i++) {
            if (!decode_addr_hdr(i, g_trk_len, hdr))
                continue;
            trk = (hdr[0] & 0x3F) | ((hdr[2] & 1) << 6);
            sd = (hdr[2] >> 5) & 1;
            break;
        }
        if (trk != cyl || sd != side) {
            g_cyl_known[drive] = 0;
            g_trk_valid = 0;
            return -1;
        }
    }
    return 0;
}

static int track_nbytes(int cyl)
{
    static const int bits[5] = { 74640, 68240, 62200, 55980, 49760 };
    int sg = cyl / 16;

    if (sg < 0 || sg > 4)
        return 9330;
    return bits[sg] / 8;
}

static int read_sector(int want_sect, uint8_t *out)
{
    uint8_t raw[524];
    uint8_t enc[704]; /* even size keeps later 68000 stack slots aligned */
    int i;

    int cap = (g_trk_len > 0) ? g_trk_len : TRACK_CAPTURE;

    for (i = 0; i + 8 < cap; i++) {
        uint8_t hdr[6];
        int ok = 1;
        int j;

        if (g_track_raw[i] != 0xD5 || g_track_raw[i + 1] != 0xAA ||
            g_track_raw[i + 2] != 0x96)
            continue;
        for (j = 0; j < 5; j++) {
            if (gcr_decode_nibble(g_track_raw[i + 3 + j], &hdr[j]) != 0)
                ok = 0;
        }
        if (!ok || (hdr[1] & 0x1F) != (want_sect & 0x1F))
            continue;
        if ((uint8_t)(hdr[0] ^ hdr[1] ^ hdr[2] ^ hdr[3]) != hdr[4])
            continue;

        for (j = i + 8; j + 707 < cap && j < i + 80; j++) {
            uint8_t id;
            int k;
            int decoded = 1;

            if (g_track_raw[j] != 0xD5 || g_track_raw[j + 1] != 0xAA ||
                g_track_raw[j + 2] != 0xAD)
                continue;
            if (gcr_decode_nibble(g_track_raw[j + 3], &id) != 0 ||
                (id & 0x1F) != (want_sect & 0x1F))
                break;
            for (k = 0; k < 703; k++) {
                if (gcr_decode_nibble(g_track_raw[j + 4 + k], &enc[k]) != 0) {
                    decoded = 0;
                    break;
                }
            }
            if (!decoded || decode_sector_data(enc, raw) != 0)
                continue;
            kmemcpy(out, raw + 12, 512);
            return 0;
        }
    }
    return -1;
}

static int floppy_media_sense(int drive)
{
    int i;
    int present = 0;

    if (drive < 0 || drive > 1 || !g_fd_drive[drive])
        return 0;
    iwm_select(drive);
    iwm_enable(1);
    iwm_settle();
    /* No drive on this connector: do not treat a floating CSTIN as a disk. */
    if (iwm_sense_reg(SONY_INSTALLED) != 0)
        goto out;
    /* Sony CISTN: 0 only when a disk is in the drive. Every sample must
     * agree, otherwise an empty slot can look occupied for one poll. */
    for (i = 0; i < 5; i++) {
        if (iwm_sense_reg(SONY_CISTN) != 0)
            goto out;
        iwm_settle();
    }
    present = 1;
out:
    iwm_select(0);
    iwm_enable(0);
    iwm_keep_overlay_off();
    return present;
}

static void floppy_block_reads(int drive)
{
    if (drive >= 0 && drive < 2)
        g_read_blocked[drive] = 1;
}

static void floppy_drop_cache(int drive)
{
    g_sec_lba[drive] = 0xFFFFFFFFU;
    if (g_trk_drive == drive)
        floppy_track_drop();
}

static void floppy_media_gone(int drive)
{
    floppy_drop_cache(drive);
    if (drive >= 0 && drive < 2)
        g_unreadable[drive] = 0;
    if (g_motor_drive == drive)
        floppy_motor_off();
}

void floppy_init(void)
{
    const boot_info_t *bi = (const boot_info_t *)BOOT_INFO_ADDR;

    kmemset(g_fd_drive, 0, sizeof(g_fd_drive));
    kmemset(g_fd_blk, 0, sizeof(g_fd_blk));
    kmemset(g_cyl_known, 0, sizeof(g_cyl_known));
    kmemset(g_unreadable, 0, sizeof(g_unreadable));
    kmemset(g_read_blocked, 0, sizeof(g_read_blocked));
    kmemset(g_media_when, 0, sizeof(g_media_when));
    g_mac_plus = (bi->magic == BOOT_INFO_MAGIC &&
                  bi->rom_version == MAC_ROM_VER_PLUS) ? 1 : 0;
    if (g_mac_plus) {
        VIA_DDRA = (uint8_t)(VIA_DDRA | 0x20U); /* PA5 SEL; PA4 stays overlay */
        iwm_keep_overlay_off();
    } else {
        VIA_DDRA = (uint8_t)(VIA_DDRA | 0x30U); /* PA4 drive select, PA5 SEL */
    }
    iwm_phase(3, 0);
    iwm_set_mode(0x1F);
    iwm_select(0);
    iwm_enable(1);
    gcr_init();
    for (int d = 0; d < 2; d++) {
        iwm_select(d);
        g_fd_drive[d] = true; /* drive node exists even if the slot is empty */
        kstrcpy(g_fd_blk[d].name, d ? "fd1" : "fd0");
        g_fd_blk[d].present = true;
        g_fd_blk[d].num_sectors = 1600U;
        g_fd_blk[d].scsi_id = 0xFF;
        kstrcpy(g_fd_blk[d].vendor, "Sony 800K floppy");
        kprintf("floppy: /dev/fd%d ready (IWM/SWIM 800K)\n", d);
    }
    iwm_select(0);
    iwm_enable(0);
    iwm_keep_overlay_off();
}

int floppy_drive_present(int drive)
{
    return (drive >= 0 && drive < 2 && g_fd_drive[drive]) ? 1 : 0;
}

static int floppy_sense_now(int drive)
{
    int media;

    /* One noisy "inserted" sample must not invent a disk in an empty slot. */
    media = floppy_media_sense(drive);
    if (media && !floppy_media_sense(drive))
        media = 0;
    if (!media)
        g_read_blocked[drive] = 0;
    else if (g_read_blocked[drive])
        media = 0;
    g_media_known[drive] = 1;
    g_media_cached[drive] = media;
    g_media_when[drive] = via_get_ticks();
    if (!media)
        floppy_media_gone(drive);
    return media;
}

int floppy_refresh(int drive)
{
    if (!floppy_drive_present(drive))
        return 0;
    if (g_fd_busy) {
        if (g_media_known[drive])
            return g_media_cached[drive];
        return 0;
    }
    return floppy_sense_now(drive);
}

int floppy_present(int drive)
{
    if (!floppy_drive_present(drive))
        return 0;
    /* Desktop polling must not touch the IWM while a read or write owns it. */
    if (g_fd_busy) {
        if (g_media_known[drive])
            return g_media_cached[drive];
        return 0;
    }
    if (g_read_blocked[drive]) {
        g_media_known[drive] = 1;
        g_media_cached[drive] = 0;
        g_media_when[drive] = via_get_ticks();
        return 0;
    }
    if (g_media_known[drive]) {
        /* An empty slot stays quiet. Rechecking it selects the drive and
         * sounds like a read even when no disk is inserted. */
        if (!g_media_cached[drive])
            return 0;
        if ((via_get_ticks() - g_media_when[drive]) < 30U)
            return g_media_cached[drive];
    }
    return floppy_sense_now(drive);
}

blk_dev_t *floppy_blk(int drive)
{
    if (!floppy_drive_present(drive))
        return NULL;
    return &g_fd_blk[drive];
}

static int floppy_read_locked(int drive, uint32_t lba, void *buf)
{
    int cyl, side, sect, rc;

    if (!buf || lba >= 1600U)
        return -1;
    /* Presence polling must stay cheap. A sector read starts the motor,
     * so refuse immediately when the slot is empty. */
    if (g_read_blocked[drive])
        return -1;
    if (!floppy_media_sense(drive)) {
        floppy_media_gone(drive);
        g_media_known[drive] = 1;
        g_media_cached[drive] = 0;
        g_read_blocked[drive] = 0;
        return -1;
    }
    g_media_known[drive] = 1;
    g_media_cached[drive] = 1;
    if (g_unreadable[drive])
        return -1;
    if (g_sec_lba[drive] == lba) {
        kmemcpy(buf, g_sec_cache[drive], 512);
        return 0;
    }
    if (lba_to_chs(lba, &cyl, &side, &sect) != 0)
        return -1;
    iwm_select(drive);
    iwm_enable(1);
    if (floppy_motor_on(drive) != 0) {
        kprintf("floppy: fd%d motor not ready\n", drive);
        if (!floppy_media_sense(drive)) {
            floppy_media_gone(drive);
            g_media_known[drive] = 1;
            g_media_cached[drive] = 0;
        }
        return -1;
    }
    if (step_to(drive, cyl) != 0) {
        kprintf("floppy: fd%d seek %d failed (cyl %d)\n", drive, cyl, g_cyl[drive]);
        floppy_motor_off();
        floppy_drop_cache(drive);
        floppy_block_reads(drive);
        return -1;
    }
    if (iwm_wait_ready() != 0) {
        kprintf("floppy: fd%d not ready after seek\n", drive);
        floppy_motor_off();
        return -1;
    }
    iwm_sel(side); /* SEL is the 800K side/head select */
    if (capture_track(drive, cyl, side) != 0) {
        floppy_drop_cache(drive);
        floppy_motor_off();
        return -1;
    }
    rc = read_sector(sect, g_sec_cache[drive]);
    if (rc != 0) {
        floppy_drop_cache(drive);
        if (capture_track(drive, cyl, side) != 0) {
            floppy_motor_off();
            return -1;
        }
        rc = read_sector(sect, g_sec_cache[drive]);
        if (rc != 0) {
            floppy_drop_cache(drive);
            floppy_motor_off();
            return -1;
        }
    }
    g_sec_lba[drive] = lba;
    kmemcpy(buf, g_sec_cache[drive], 512);
    return 0;
}

int floppy_read(int drive, uint32_t lba, void *buf)
{
    int rc;

    floppy_io_begin();
    rc = floppy_read_locked(drive, lba, buf);
    floppy_io_end();
    return rc;
}

static void encode_sector_data(const uint8_t *tag_and_data, uint8_t *enc)
{
    uint8_t b1[175];
    uint8_t b2[175];
    uint8_t b3[175];
    uint32_t c1 = 0, c2 = 0, c3 = 0;
    int j, idx = 0;

    for (j = 0; j <= 174; j++) {
        uint8_t val;
        int o = j * 3;

        c1 = (c1 & 0xFFU) << 1;
        if (c1 & 0x100U)
            c1 += 1;
        val = (o < 524) ? tag_and_data[o] : 0;
        b1[j] = (uint8_t)(val ^ (uint8_t)c1);
        c3 += val;
        if (c1 & 0x100U) {
            c3 += 1;
            c1 &= 0xFFU;
        }

        val = (o + 1 < 524) ? tag_and_data[o + 1] : 0;
        b2[j] = (uint8_t)(val ^ (uint8_t)c3);
        c2 += val;
        if (c3 > 0xFFU) {
            c2 += 1;
            c3 &= 0xFFU;
        }

        /* 524 bytes is 174 full triples plus two leftover bytes. The last
         * triple has no third data byte, matching the Macintosh encoder. */
        if (j == 174) {
            b3[j] = 0;
            break;
        }
        val = tag_and_data[o + 2];
        b3[j] = (uint8_t)(val ^ (uint8_t)c2);
        c1 += val;
        if (c2 > 0xFFU) {
            c1 += 1;
            c2 &= 0xFFU;
        }
    }

    for (j = 0; j <= 174; j++) {
        uint8_t w4 = (uint8_t)(((b1[j] >> 2) & 0x30) | ((b2[j] >> 4) & 0x0C) | ((b3[j] >> 6) & 0x03));
        enc[idx++] = g_gcr_enc[w4];
        enc[idx++] = g_gcr_enc[b1[j] & 0x3F];
        enc[idx++] = g_gcr_enc[b2[j] & 0x3F];
        if (j != 174)
            enc[idx++] = g_gcr_enc[b3[j] & 0x3F];
    }

    /* Four trailing 6-bit checksum bytes complete the 703-byte data field. */
    {
        uint8_t c4 = (uint8_t)(((c1 & 0xC0U) >> 6) | ((c2 & 0xC0U) >> 4) |
                               ((c3 & 0xC0U) >> 2));
        enc[idx++] = g_gcr_enc[c4 & 0x3F];
        enc[idx++] = g_gcr_enc[c3 & 0x3F];
        enc[idx++] = g_gcr_enc[c2 & 0x3F];
        enc[idx++] = g_gcr_enc[c1 & 0x3F];
    }
}

static int track_put(int pos, uint8_t b)
{
    if (pos < 0 || pos >= TRACK_CAPTURE)
        return pos;
    g_track_raw[pos] = b;
    return pos + 1;
}

static int track_put_sync(int pos, int n)
{
    static const uint8_t sync[6] = { 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF };
    int i, j;

    for (i = 0; i < n; i++) {
        for (j = 0; j < 6; j++)
            pos = track_put(pos, sync[j]);
    }
    return pos;
}

static int track_put_slip(int pos)
{
    pos = track_put(pos, 0xDE);
    pos = track_put(pos, 0xAA);
    pos = track_put(pos, 0xFF);
    return track_put(pos, 0xFF);
}

/* Build a complete 800K GCR track so blank media can be formatted. */
static int build_mac_track(int cyl, int side)
{
    static const uint8_t spt[5] = { 12, 11, 10, 9, 8 };
    static const uint8_t interleave[5][12] = {
        { 0, 6, 1, 7, 2, 8, 3, 9, 4, 10, 5, 11 },
        { 0, 6, 1, 7, 2, 8, 3, 9, 4, 10, 5, 0 },
        { 0, 5, 1, 6, 2, 7, 3, 8, 4, 9, 0, 0 },
        { 0, 5, 1, 6, 2, 7, 3, 8, 4, 0, 0, 0 },
        { 0, 4, 1, 5, 2, 6, 3, 7, 0, 0, 0, 0 }
    };
    uint8_t raw[524];
    uint8_t enc[704];
    int sg = cyl / 16;
    int n, i, pos = 0;

    if (sg < 0 || sg > 4)
        return -1;
    gcr_init();
    kmemset(raw, 0, sizeof(raw));
    n = spt[sg];
    for (i = 0; i < n; i++) {
        int sect = interleave[sg][i];
        uint8_t sum;
        uint8_t sidebits = (uint8_t)(((side & 1) << 5) | ((cyl >> 6) & 1));
        int k;

        pos = track_put_sync(pos, 6);
        pos = track_put(pos, 0xD5);
        pos = track_put(pos, 0xAA);
        pos = track_put(pos, 0x96);
        pos = track_put(pos, g_gcr_enc[cyl & 0x3F]);
        pos = track_put(pos, g_gcr_enc[sect & 0x1F]);
        pos = track_put(pos, g_gcr_enc[sidebits & 0x3F]);
        pos = track_put(pos, g_gcr_enc[0x22]);
        sum = (uint8_t)((cyl & 0x3F) ^ (sect & 0x1F) ^ (sidebits & 0x3F) ^ 0x22);
        pos = track_put(pos, g_gcr_enc[sum & 0x3F]);
        pos = track_put_slip(pos);

        pos = track_put_sync(pos, 1);
        pos = track_put(pos, 0xD5);
        pos = track_put(pos, 0xAA);
        pos = track_put(pos, 0xAD);
        pos = track_put(pos, g_gcr_enc[sect & 0x1F]);
        encode_sector_data(raw, enc);
        for (k = 0; k < 703; k++)
            pos = track_put(pos, enc[k]);
        pos = track_put_slip(pos);
        if (pos >= TRACK_CAPTURE)
            return -1;
    }
    /* Pad to one physical revolution so the write does not wrap and
     * overwrite the first sector headers. */
    while (pos < track_nbytes(cyl))
        pos = track_put(pos, 0xFF);
    g_trk_len = pos;
    return 0;
}

/* Copy one physical revolution out of a longer capture so a rewrite
 * does not wrap and destroy the first headers. */
static int extract_revolution(int cyl)
{
    static uint8_t tmp[TRACK_CAPTURE];
    int n = track_nbytes(cyl);
    int max_start, start = -1, i;
    uint8_t hdr[6];

    if (n <= 0 || n > TRACK_CAPTURE)
        return -1;
    max_start = TRACK_CAPTURE - n;
    /* A header near the end of the capture does not leave a full
     * revolution in the buffer. Keep scanning until one fits.
     * Only accept a repeated header near the physical track length.
     * An earlier false match shortens the rewrite and leaves a gap. */
    for (i = 0; i <= max_start; i++) {
        if (decode_addr_hdr(i, TRACK_CAPTURE, hdr)) {
            int j;
            int expect = n;
            start = i;
            for (j = i + expect - 80; j + 8 < TRACK_CAPTURE &&
                 j <= i + expect + 80; j++) {
                uint8_t hdr2[6];
                if (j < i + 64)
                    continue;
                if (!decode_addr_hdr(j, TRACK_CAPTURE, hdr2))
                    continue;
                if (hdr2[0] == hdr[0] && hdr2[1] == hdr[1] &&
                    hdr2[2] == hdr[2]) {
                    n = j - i;
                    break;
                }
            }
            break;
        }
    }
    if (start < 0 || start + n > TRACK_CAPTURE)
        return -1;
    for (i = 0; i < n; i++)
        tmp[i] = g_track_raw[start + i];
    kmemcpy(g_track_raw, tmp, (uint32_t)n);
    if (n < TRACK_CAPTURE)
        kmemset(g_track_raw + n, 0, (uint32_t)(TRACK_CAPTURE - n));
    g_trk_len = n;
    return 0;
}

static int patch_track_sector(int want_sect, const uint8_t *buf)
{
    uint8_t raw[524];
    uint8_t enc[704];
    int i, patched = 0;

    kmemset(raw, 0, 12);
    kmemcpy(raw + 12, buf, 512);
    encode_sector_data(raw, enc);

    for (i = 0; i + 8 < g_trk_len; i++) {
        uint8_t hdr[6];
        int ok = 1, j;

        if (g_track_raw[i] != 0xD5 || g_track_raw[i + 1] != 0xAA ||
            g_track_raw[i + 2] != 0x96)
            continue;
        for (j = 0; j < 5; j++) {
            if (gcr_decode_nibble(g_track_raw[i + 3 + j], &hdr[j]) != 0)
                ok = 0;
        }
        if (!ok || (hdr[1] & 0x1F) != (want_sect & 0x1F))
            continue;
        for (j = i + 8; j + 707 < g_trk_len && j < i + 80; j++) {
            uint8_t id;
            int k;

            if (g_track_raw[j] != 0xD5 || g_track_raw[j + 1] != 0xAA ||
                g_track_raw[j + 2] != 0xAD)
                continue;
            if (gcr_decode_nibble(g_track_raw[j + 3], &id) != 0 ||
                (id & 0x1F) != (want_sect & 0x1F))
                break;
            for (k = 0; k < 703; k++)
                g_track_raw[j + 4 + k] = enc[k];
            patched = 1;
            break;
        }
        if (patched)
            break;
    }
    return patched ? 0 : -1;
}

static int write_track_raw(void)
{
    int n = track_nbytes(g_trk_cyl);
    int i;

    if (n <= 0 || n > TRACK_CAPTURE)
        n = (g_trk_len > 0) ? g_trk_len : TRACK_CAPTURE;
    /* Always write one physical revolution. A short rewrite leaves a
     * gap of old bytes and the next capture loses a sector. */
    if (g_trk_len < n) {
        for (i = g_trk_len; i < n; i++)
            g_track_raw[i] = 0xFF;
        g_trk_len = n;
    } else if (g_trk_len > n) {
        g_trk_len = n;
    }
    iwm_enable(1);
    return floppy_iwm_write(g_track_raw, n);
}

static int floppy_track_flush(void)
{
    uint16_t sr;
    int drive, cyl, side;
    int wr;

    if (!g_trk_valid || !g_trk_dirty)
        return 0;
    drive = g_trk_drive;
    cyl = g_trk_cyl;
    side = g_trk_side;
    if (drive < 0 || drive > 1)
        return -1;
    iwm_select(drive);
    iwm_enable(1);
    if (floppy_motor_on(drive) != 0)
        return -1;
    if (step_to(drive, cyl) != 0)
        return -1;
    if (iwm_wait_ready() != 0)
        return -1;
    if (iwm_sense_reg(SONY_WRTPRT) == 0) {
        kprintf("floppy: fd%d is write-protected\n", drive);
        return -1;
    }
    iwm_sel(side);
    sr = irq_save();
    wr = write_track_raw();
    irq_restore(sr);
    if (wr != 0) {
        kprintf("floppy: fd%d write cyl %d side %d timed out\n",
                drive, cyl, side);
        return -1;
    }
    g_trk_dirty = 0;
    /* Read the track back so a failed write cannot hide in the cache. */
    g_trk_valid = 0;
    iwm_sel(side);
    if (capture_track(drive, cyl, side) != 0) {
        kprintf("floppy: fd%d write verify cyl %d side %d failed\n",
                drive, cyl, side);
        return -1;
    }
    {
        static const uint8_t spt[5] = { 12, 11, 10, 9, 8 };
        int nsec = spt[cyl / 16];
        int sect;
        uint8_t tmp[512];

        for (sect = 0; sect < nsec; sect++) {
            if (read_sector(sect, tmp) != 0)
                return -1;
        }
    }
    return 0;
}

static int floppy_write_locked(int drive, uint32_t lba, const void *buf)
{
    int cyl, side, sect;
    int have_track = 0;

    if (!floppy_refresh(drive) || !buf || lba >= g_fd_blk[drive].num_sectors)
        return -1;
    if (lba_to_chs(lba, &cyl, &side, &sect) != 0)
        return -1;
    iwm_select(drive);
    iwm_enable(1);
    if (floppy_motor_on(drive) != 0) {
        kprintf("floppy: fd%d motor failed for write\n", drive);
        return -1;
    }
    if (step_to(drive, cyl) != 0) {
        kprintf("floppy: fd%d seek %d failed for write\n", drive, cyl);
        floppy_motor_off();
        return -1;
    }
    if (iwm_wait_ready() != 0) {
        kprintf("floppy: fd%d not ready for write\n", drive);
        floppy_motor_off();
        return -1;
    }
    iwm_sel(side);
    gcr_init();

    if (g_trk_valid && g_trk_drive == drive &&
        g_trk_cyl == cyl && g_trk_side == side)
        have_track = 1;
    if (!have_track) {
        floppy_track_drop();
        if (g_unreadable[drive]) {
            /* Probe already decided this disk has no Macintosh headers. */
            if (build_mac_track(cyl, side) != 0) {
                floppy_motor_off();
                return -1;
            }
            have_track = 1;
        } else {
            if (capture_track(drive, cyl, side) == 0) {
                have_track = 1;
            } else {
                /* Blank or unreadable media: lay down a fresh Macintosh track. */
                if (build_mac_track(cyl, side) != 0) {
                    floppy_motor_off();
                    return -1;
                }
                have_track = 1;
            }
        }
    }
    if (have_track && patch_track_sector(sect, (const uint8_t *)buf) != 0) {
        int nsec = 12;
        int i;

        /* Keep every sector we can still read, then rewrite the track.
         * Rebuilding from zeros would erase the volume header on track 0. */
        if (cyl >= 16)
            nsec = 11;
        if (cyl >= 32)
            nsec = 10;
        if (cyl >= 48)
            nsec = 9;
        if (cyl >= 64)
            nsec = 8;
        kmemset(g_saved_have, 0, sizeof(g_saved_have));
        for (i = 0; i < nsec; i++) {
            if (i == sect)
                continue;
            if (read_sector(i, g_saved_sec[i]) != 0) {
                floppy_motor_off();
                return -1;
            }
            g_saved_have[i] = 1;
        }
        if (build_mac_track(cyl, side) != 0) {
            floppy_motor_off();
            return -1;
        }
        for (i = 0; i < nsec; i++) {
            if (g_saved_have[i] &&
                patch_track_sector(i, g_saved_sec[i]) != 0) {
                floppy_motor_off();
                return -1;
            }
        }
        if (patch_track_sector(sect, (const uint8_t *)buf) != 0) {
            floppy_motor_off();
            return -1;
        }
    } else if (!have_track) {
        floppy_motor_off();
        return -1;
    }
    if (drive >= 0 && drive < 2)
        g_unreadable[drive] = 0;
    kmemcpy(g_sec_cache[drive], buf, 512);
    g_sec_lba[drive] = lba;
    g_trk_drive = drive;
    g_trk_cyl = cyl;
    g_trk_side = side;
    g_trk_valid = 1;
    g_trk_dirty = 1;
    return 0;
}

int floppy_write(int drive, uint32_t lba, const void *buf)
{
    int rc;

    floppy_io_begin();
    rc = floppy_write_locked(drive, lba, buf);
    floppy_io_end();
    return rc;
}

int floppy_sync(void)
{
    int rc;

    floppy_io_begin();
    rc = floppy_track_flush();
    if (g_trk_flush_err) {
        g_trk_flush_err = 0;
        rc = -1;
    }
    floppy_io_end();
    return rc;
}

int floppy_eject(int drive)
{
    if (!floppy_drive_present(drive))
        return -1;
    floppy_io_begin();
    floppy_track_flush();
    iwm_select(drive);
    iwm_enable(1);
    iwm_write_reg(SONY_EJECT);
    floppy_media_gone(drive);
    g_cyl_known[drive] = 0;
    if (drive >= 0 && drive < 2) {
        g_media_known[drive] = 1;
        g_media_cached[drive] = 0;
        g_read_blocked[drive] = 0;
    }
    floppy_io_end();
    return 0;
}
