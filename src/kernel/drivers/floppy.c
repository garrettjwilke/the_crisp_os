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

#define IWM_BASE 0x00DFE1FFUL
#define IWM_RD(n) MMIO8(IWM_BASE + ((uint32_t)(n) << 9))
#define IWM_WR(n) MMIO8(IWM_BASE + ((uint32_t)(n) << 9))

#define SONY_DIRTN     0x0
#define SONY_CISTN     0x1
#define SONY_STEP      0x2
#define SONY_MOTORON   0x4
#define SONY_TK0       0x5
#define SONY_READY     0xD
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

static uint8_t iwm_status(void)
{
    IWM_RD(12); /* Q6 off */
    IWM_RD(14); /* Q7 off */
    return IWM_RD(13); /* Q6 on -> status */
}

static void iwm_delay(void)
{
    for (volatile int i = 0; i < 400; i++)
        ;
}

static void iwm_enable(int on)
{
    IWM_RD(on ? 9 : 8);
    iwm_delay();
}

static void iwm_sel(int sel)
{
    /* VIA PA5 is the Sony SEL line (head / register bit 0). */
    uint8_t ora = VIA_ORA;
    if (sel)
        ora |= 0x20;
    else
        ora &= (uint8_t)~0x20;
    VIA_ORA = ora;
    iwm_delay();
}

static void iwm_select(int drive)
{
    /* VIA PA4 selects the second internal drive on SE/Classic. */
    uint8_t ora = VIA_ORA;
    if (drive)
        ora |= 0x10;
    else
        ora &= (uint8_t)~0x10;
    VIA_ORA = ora;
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
    iwm_set_reg(reg);
    return (iwm_status() & 0x80) ? 1 : 0;
}

static void iwm_write_reg(int reg)
{
    iwm_set_reg(reg);
    iwm_strobe();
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

static int iwm_wait_sense(int reg, int want, uint32_t ticks)
{
    uint32_t t0 = via_get_ticks();
    uint32_t spins = 0;

    /* Bound both VBL ticks and a spin cap. Tick waits keep the rest of
     * the machine alive; the spin cap still exits if VBL is stalled. */
    while ((via_get_ticks() - t0) < ticks && spins++ < 80000U) {
        if (iwm_sense_reg(reg) == want)
            return 0;
    }
    return -1;
}

static int iwm_wait_ready(void)
{
    /* Sony spin-up is well under two seconds. */
    return iwm_wait_sense(SONY_READY, 0, 90U);
}

static void floppy_motor_off(void)
{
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
    if (iwm_wait_ready() != 0) {
        iwm_motor(0);
        return -1;
    }
    g_motor_drive = drive;
    return 0;
}

static void floppy_track_drop(void)
{
    g_trk_valid = 0;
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

    if (cap > TRACK_CAPTURE)
        cap = TRACK_CAPTURE;
    for (i = 0; i + 8 <= cap; i++) {
        if (decode_addr_hdr(i, cap, hdr))
            return 1;
    }
    return 0;
}

static void floppy_mark_unreadable(int drive)
{
    if (drive >= 0 && drive < 2)
        g_unreadable[drive] = 1;
    floppy_track_drop();
}

static int capture_track(int drive, int cyl, int side)
{
    uint16_t sr;

    if (g_unreadable[drive])
        return -1;
    if (g_trk_valid && g_trk_drive == drive &&
        g_trk_cyl == cyl && g_trk_side == side)
        return 0;
    gcr_init();
    sr = irq_save();
    iwm_data_mode();
    if (floppy_iwm_capture(g_track_raw, TRACK_SAMPLE) != 0) {
        irq_restore(sr);
        /* No GCR stream: blank or unformatted media. Cache that until
         * the disk leaves the drive so later probes return immediately. */
        floppy_mark_unreadable(drive);
        return -1;
    }
    irq_restore(sr);
    if (!track_has_valid_header(TRACK_SAMPLE)) {
        floppy_mark_unreadable(drive);
        return -1;
    }
    sr = irq_save();
    iwm_data_mode();
    if (floppy_iwm_capture(g_track_raw, TRACK_CAPTURE) != 0) {
        irq_restore(sr);
        floppy_mark_unreadable(drive);
        return -1;
    }
    irq_restore(sr);
    if (!track_has_valid_header(TRACK_CAPTURE)) {
        floppy_mark_unreadable(drive);
        return -1;
    }
    g_trk_drive = drive;
    g_trk_cyl = cyl;
    g_trk_side = side;
    g_trk_valid = 1;
    return 0;
}

static int read_sector(int want_sect, uint8_t *out)
{
    uint8_t raw[524];
    uint8_t enc[704]; /* even size keeps later 68000 stack slots aligned */
    int i;

    for (i = 0; i + 8 < TRACK_CAPTURE; i++) {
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

        for (j = i + 8; j + 707 < TRACK_CAPTURE && j < i + 80; j++) {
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
    if (drive < 0 || drive > 1 || !g_fd_drive[drive])
        return 0;
    iwm_select(drive);
    iwm_enable(1);
    IWM_RD(10); /* internal connector; PA4 selects the second SE drive */
    /* Sony CISTN: sense bit high means the slot is empty. */
    return iwm_sense_reg(SONY_CISTN) ? 0 : 1;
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
    kmemset(g_fd_drive, 0, sizeof(g_fd_drive));
    kmemset(g_fd_blk, 0, sizeof(g_fd_blk));
    kmemset(g_cyl_known, 0, sizeof(g_cyl_known));
    kmemset(g_unreadable, 0, sizeof(g_unreadable));
    VIA_DDRA = (uint8_t)(VIA_DDRA | 0x30U); /* PA4 drive select, PA5 SEL */
    IWM_RD(10); /* internal connector */
    iwm_phase(3, 0);
    iwm_set_mode(0x17);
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
}

int floppy_drive_present(int drive)
{
    return (drive >= 0 && drive < 2 && g_fd_drive[drive]) ? 1 : 0;
}

int floppy_present(int drive)
{
    int media;

    if (!floppy_drive_present(drive))
        return 0;
    media = floppy_media_sense(drive);
    if (!media)
        floppy_media_gone(drive);
    return media;
}

blk_dev_t *floppy_blk(int drive)
{
    if (!floppy_drive_present(drive))
        return NULL;
    return &g_fd_blk[drive];
}

int floppy_read(int drive, uint32_t lba, void *buf)
{
    int cyl, side, sect, rc;

    if (!floppy_present(drive) || !buf || lba >= 1600U)
        return -1;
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
        return -1;
    }
    if (step_to(drive, cyl) != 0) {
        kprintf("floppy: fd%d seek %d failed (cyl %d)\n", drive, cyl, g_cyl[drive]);
        floppy_motor_off();
        floppy_drop_cache(drive);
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
        return -1;
    }
    rc = read_sector(sect, g_sec_cache[drive]);
    if (rc != 0) {
        floppy_drop_cache(drive);
        return -1;
    }
    g_sec_lba[drive] = lba;
    kmemcpy(buf, g_sec_cache[drive], 512);
    return 0;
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

        val = (o + 2 < 524) ? tag_and_data[o + 2] : 0;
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
}

static int write_track_raw(void)
{
    int i;
    IWM_RD(12);
    IWM_RD(15); /* Q7 on = write */
    for (i = 0; i < TRACK_CAPTURE; i++) {
        uint32_t spins = 0;
        while (((IWM_RD(14) & 0x80) == 0) && spins++ < 20000U)
            ;
        IWM_WR(13) = (uint8_t)(g_track_raw[i] | 0x80);
    }
    IWM_RD(14);
    return 0;
}

int floppy_write(int drive, uint32_t lba, const void *buf)
{
    int cyl, side, sect;
    uint8_t raw[524];
    uint8_t enc[704];
    uint16_t sr;
    int i, patched = 0;

    if (!floppy_present(drive) || !buf || lba >= g_fd_blk[drive].num_sectors)
        return -1;
    /* Blank media cannot be patched in place; fail without another capture. */
    if (g_unreadable[drive])
        return -1;
    if (lba_to_chs(lba, &cyl, &side, &sect) != 0)
        return -1;
    iwm_select(drive);
    iwm_enable(1);
    if (floppy_motor_on(drive) != 0)
        return -1;
    if (step_to(drive, cyl) != 0) {
        floppy_motor_off();
        return -1;
    }
    iwm_sel(side);
    floppy_track_drop();
    gcr_init();
    sr = irq_save();
    iwm_data_mode();
    if (floppy_iwm_capture(g_track_raw, TRACK_CAPTURE) != 0) {
        irq_restore(sr);
        floppy_mark_unreadable(drive);
        floppy_motor_off();
        return -1;
    }
    irq_restore(sr);
    if (!track_has_valid_header(TRACK_CAPTURE)) {
        floppy_mark_unreadable(drive);
        floppy_motor_off();
        return -1;
    }

    kmemset(raw, 0, 12);
    kmemcpy(raw + 12, buf, 512);
    encode_sector_data(raw, enc);

    for (i = 0; i + 8 < TRACK_CAPTURE; i++) {
        uint8_t hdr[6];
        int ok = 1, j;
        if (g_track_raw[i] != 0xD5 || g_track_raw[i + 1] != 0xAA ||
            g_track_raw[i + 2] != 0x96)
            continue;
        for (j = 0; j < 5; j++) {
            if (gcr_decode_nibble(g_track_raw[i + 3 + j], &hdr[j]) != 0)
                ok = 0;
        }
        if (!ok || (hdr[1] & 0x1F) != (sect & 0x1F))
            continue;
        for (j = i + 8; j + 707 < TRACK_CAPTURE && j < i + 80; j++) {
            uint8_t id;
            int k;
            if (g_track_raw[j] != 0xD5 || g_track_raw[j + 1] != 0xAA ||
                g_track_raw[j + 2] != 0xAD)
                continue;
            if (gcr_decode_nibble(g_track_raw[j + 3], &id) != 0 ||
                (id & 0x1F) != (sect & 0x1F))
                break;
            for (k = 0; k < 703; k++)
                g_track_raw[j + 4 + k] = enc[k];
            patched = 1;
            break;
        }
        if (patched)
            break;
    }
    if (!patched) {
        return -1;
    }
    sr = irq_save();
    write_track_raw();
    irq_restore(sr);
    kmemcpy(g_sec_cache[drive], buf, 512);
    g_sec_lba[drive] = lba;
    g_trk_drive = drive;
    g_trk_cyl = cyl;
    g_trk_side = side;
    g_trk_valid = 1;
    return 0;
}

int floppy_eject(int drive)
{
    if (!floppy_drive_present(drive))
        return -1;
    iwm_select(drive);
    iwm_enable(1);
    iwm_write_reg(SONY_EJECT);
    floppy_media_gone(drive);
    g_cyl_known[drive] = 0;
    return 0;
}
