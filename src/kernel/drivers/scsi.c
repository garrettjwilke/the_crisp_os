/*
 * the crisp kernel — Mac Plus / SE / Classic NCR 5380 SCSI block driver
 *
 * Driven directly via memory-mapped 5380 registers at 0x580000 and
 * pseudo-DMA DACK at 0x580260 (read) / 0x580201 (write).
 * Scans SCSI IDs 0..6 at boot, parses Apple Partition Maps to expose
 * the crisp filesystem root partition, and provides 512-byte sector I/O.
 */
#include "crisp.h"
#include "blk.h"
#include "floppy.h"
#include "proc.h"
#include "kstring.h"
#include "net.h"
#include "vfs.h"

/* NCR 5380 registers */
#define S_RD(r)   (*(volatile uint8_t *)(0x00580000UL + ((uint32_t)(r) << 4)))
#define S_WR(r)   (*(volatile uint8_t *)(0x00580001UL + ((uint32_t)(r) << 4)))
#define DACK_RD   (*(volatile uint8_t *)0x00580260UL)
#define DACK_WR   (*(volatile uint8_t *)0x00580201UL)

#define R_CSD 0
#define R_ICR 1
#define R_MR  2
#define R_TCR 3
#define R_CSB 4
#define R_BSR 5
#define R_RPIR 7

#define W_ODR  0
#define W_ICR  1
#define W_MR   2
#define W_TCR  3
#define W_SER  4
#define W_SDS  5
#define W_SDIR 7

#define ICR_DBUS 0x01
#define ICR_SEL  0x04
#define ICR_BSY  0x08
#define ICR_ACK  0x10
#define ICR_LA   0x20
#define ICR_AIP  0x40
#define ICR_RST  0x80

#define MR_ARB   0x01
#define MR_DMA   0x02

#define TCR_IO   0x01
#define TCR_CD   0x02
#define TCR_MSG  0x04

#define CSB_SEL   0x02
#define CSB_PHASE 0x1C
#define CSB_REQ   0x20
#define CSB_BSY   0x40

#define BSR_PM   0x08
#define BSR_DRQ  0x40

#define PH_DATA_OUT 0
#define PH_DATA_IN  TCR_IO
#define PH_COMMAND  TCR_CD
#define PH_STATUS   (TCR_CD | TCR_IO)
#define PH_MSG_OUT  (TCR_MSG | TCR_CD)
#define PH_MSG_IN   (TCR_MSG | TCR_CD | TCR_IO)

#define HOST_ID 7

static blk_dev_t g_devs[BLK_MAX_DEVS];
static int       g_dev_count;

/* 128-sector (64 KB) 2-way set-associative LRU block cache (64 sets x 2 ways) */
#define BCACHE_SETS  64
#define BCACHE_SLOTS (BCACHE_SETS * 2)
typedef struct {
    bool     valid;
    uint8_t  scsi_id;
    uint32_t abs_lba;
    uint32_t age;
    uint8_t  data[512];
} bcache_slot_t;

static bcache_slot_t g_bcache[BCACHE_SLOTS];
static uint32_t      g_bcache_clock;

static inline int bcache_set_base(uint8_t scsi_id, uint32_t abs_lba)
{
    return (int)(((abs_lba ^ (uint32_t)scsi_id) & (BCACHE_SETS - 1U)) << 1);
}

static bcache_slot_t *bcache_lookup(uint8_t scsi_id, uint32_t abs_lba)
{
    int base = bcache_set_base(scsi_id, abs_lba);
    bcache_slot_t *s0 = &g_bcache[base];
    if (s0->valid && s0->scsi_id == scsi_id && s0->abs_lba == abs_lba) {
        s0->age = ++g_bcache_clock;
        return s0;
    }
    bcache_slot_t *s1 = &g_bcache[base + 1];
    if (s1->valid && s1->scsi_id == scsi_id && s1->abs_lba == abs_lba) {
        s1->age = ++g_bcache_clock;
        return s1;
    }
    return NULL;
}

static bcache_slot_t *bcache_alloc(uint8_t scsi_id, uint32_t abs_lba)
{
    int base = bcache_set_base(scsi_id, abs_lba);
    bcache_slot_t *s0 = &g_bcache[base];
    bcache_slot_t *s1 = &g_bcache[base + 1];
    bcache_slot_t *v;
    if (!s0->valid)
        v = s0;
    else if (!s1->valid)
        v = s1;
    else
        v = (s0->age <= s1->age) ? s0 : s1;
    v->valid = true;
    v->scsi_id = scsi_id;
    v->abs_lba = abs_lba;
    v->age = ++g_bcache_clock;
    return v;
}

/* ~1 us delay loop calibrated for 7.83 MHz 68000 */
static inline void scsi_udelay(uint32_t us)
{
    while (us--) {
        __asm__ __volatile__("nop; nop; nop");
    }
}

static int scsi_wait(int reg, uint8_t mask, uint8_t want, uint32_t iters)
{
    while (iters--) {
        if ((S_RD(reg) & mask) == want)
            return 0;
    }
    return -1;
}

static void scsi_release(void)
{
    S_WR(W_ICR) = 0;
    S_WR(W_MR)  = 0;
    S_WR(W_TCR) = 0;
    S_WR(W_ODR) = 0;
    (void)S_RD(R_RPIR);
}

static uint8_t g_in_scsi_xfer;
static uint32_t g_scsi_prof_sel_us;
static uint32_t g_scsi_prof_in_us;
static uint32_t g_scsi_prof_out_us;

static void scsi_reset(void)
{
    g_net_stats.scsi_bus_resets++;
    net_dbg_event(NET_EV_SCSI_RESET, g_in_scsi_xfer, 0);
    S_WR(W_MR)  = 0;
    S_WR(W_ICR) = ICR_RST;
    scsi_udelay(50);
    S_WR(W_ICR) = 0;
    (void)S_RD(R_RPIR);
    /* Wait ~100 ms (6 VIA ticks if IRQ active, else delay loop) */
    uint32_t t0 = via_get_ticks();
    uint32_t spins = 0;
    while ((via_get_ticks() - t0) < 6 && spins < 200000U) {
        spins++;
        __asm__ __volatile__("nop; nop; nop");
    }
}

static int scsi_bus_free(void)
{
    for (uint32_t n = 0; n < 200000; n++) {
        if (!(S_RD(R_CSB) & (CSB_BSY | CSB_SEL)))
            return 0;
    }
    scsi_reset();
    return 0;
}

static int scsi_select(uint8_t id)
{
    for (int tries = 0; tries < 8; tries++) {
        scsi_bus_free();
        uint16_t sr = irq_save();
        if (!(S_RD(R_CSB) & (CSB_BSY | CSB_SEL))) {
            S_WR(W_ODR) = (uint8_t)(1U << HOST_ID);
            S_WR(W_MR)  = 0;
            S_WR(W_MR)  = MR_ARB;
            if (scsi_wait(R_ICR, ICR_AIP, ICR_AIP, 200) == 0) {
                scsi_udelay(4);
                if (!(S_RD(R_ICR) & ICR_LA)) {
                    S_WR(W_TCR) = 0;
                    S_WR(W_ICR) = ICR_BSY | ICR_SEL;
                    S_WR(W_ODR) = (uint8_t)((1U << HOST_ID) | (1U << id));
                    S_WR(W_ICR) = ICR_BSY | ICR_SEL | ICR_DBUS;
                    S_WR(W_MR)  = 0;
                    S_WR(W_SER) = 0;
                    S_WR(W_ICR) = ICR_SEL | ICR_DBUS;
                    irq_restore(sr);

                    if (scsi_wait(R_CSB, CSB_BSY, CSB_BSY, 15000) != 0) {
                        scsi_release();
                        return -1;
                    }
                    S_WR(W_ICR) = 0;
                    return 0;
                }
            }
            S_WR(W_MR) = 0;
        }
        irq_restore(sr);
        scsi_udelay(50);
    }
    return -1;
}

static int scsi_byte_out(uint8_t b)
{
    S_WR(W_ODR) = b;
    S_WR(W_ICR) = ICR_DBUS;
    S_WR(W_ICR) = ICR_DBUS | ICR_ACK;
    if (scsi_wait(R_CSB, CSB_REQ, 0, 100000) != 0)
        return -1;
    S_WR(W_ICR) = 0;
    return 0;
}

static int scsi_byte_in(uint8_t *b)
{
    *b = S_RD(R_CSD);
    S_WR(W_ICR) = ICR_ACK;
    if (scsi_wait(R_CSB, CSB_REQ, 0, 100000) != 0)
        return -1;
    S_WR(W_ICR) = 0;
    return 0;
}

static int scsi_req_phase(uint32_t max_ticks)
{
    uint32_t t0 = via_get_ticks();
    uint32_t spins = 0;
    for (;;) {
        uint8_t csb = S_RD(R_CSB);
        if (!(csb & CSB_BSY))
            return -2; /* bus free */
        if (csb & CSB_REQ)
            return (int)((csb & CSB_PHASE) >> 2);
        if ((++spins & 0x3FFU) == 0) {
            if ((via_get_ticks() - t0) >= max_ticks)
                return -1;
            /* Fallback if VIA interrupts are disabled during early boot */
            if (spins >= 2000000U)
                return -1;
        }
    }
}

static int pdma_wait(void)
{
    for (uint32_t n = 0; n < 100000; n++) {
        if (S_RD(R_BSR) & BSR_DRQ)
            return 0;
        uint8_t csb = S_RD(R_CSB);
        if (!(csb & CSB_BSY) ||
            ((csb & CSB_REQ) && !(S_RD(R_BSR) & (BSR_PM | BSR_DRQ))))
            return -1;
    }
    return -1;
}

/* Fast pseudo-DMA transfer for 512-byte sector multiples */
static int scsi_pdma_sectors(uint8_t *p, uint32_t bytes, bool out)
{
    int err = 0;
    uint16_t sr = irq_save();
    if (out) {
        S_WR(W_TCR) = PH_DATA_OUT;
        S_WR(W_MR)  = MR_DMA;
        S_WR(W_ICR) = ICR_DBUS;
        S_WR(W_SDS) = 0;
    } else {
        S_WR(W_TCR) = PH_DATA_IN;
        S_WR(W_MR)  = MR_DMA;
        S_WR(W_SDIR) = 0;
    }
    irq_restore(sr);

    if (out) {
        volatile uint8_t *bsr = &S_RD(R_BSR);
        volatile uint8_t *dack = &DACK_WR;
        /* 16-byte unrolled pseudo-DMA: checks DRQ once per 16 bytes instead of
         * every byte, cutting 7.83 MHz NCR5380 BSR bus reads by 16x. */
        while (bytes >= 16U) {
            if (!(*bsr & BSR_DRQ) && (err = pdma_wait()) != 0)
                goto stop;
            __asm__ __volatile__(
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                : "+a"(p)
                : "a"(dack)
                : "memory", "cc");
            bytes -= 16U;
        }
        while (bytes > 0) {
            if (!(*bsr & BSR_DRQ) && (err = pdma_wait()) != 0)
                goto stop;
            *dack = *p++;
            bytes--;
        }
        for (uint32_t k = 0; k < 5000; k++) {
            if ((S_RD(R_BSR) & BSR_DRQ) || !(S_RD(R_CSB) & CSB_BSY) ||
                !(S_RD(R_BSR) & BSR_PM))
                break;
        }
    } else {
        volatile uint8_t *bsr = &S_RD(R_BSR);
        volatile uint8_t *dack = &DACK_RD;
        while (bytes >= 512) {
            if (!(*bsr & BSR_DRQ) && (err = pdma_wait()) != 0)
                goto stop;
            uint32_t cnt = 31; /* 32 x 16 = 512 bytes unrolled */
            __asm__ __volatile__(
                "1:\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "move.b (%2),(%0)+\n\t"
                "dbra %1,1b\n\t"
                : "+a"(p), "+d"(cnt)
                : "a"(dack)
                : "memory", "cc");
            bytes -= 512;
        }
    }

stop:
    sr = irq_save();
    S_WR(W_MR)  = 0;
    S_WR(W_ICR) = 0;
    irq_restore(sr);
    return err;
}

/* Fast PIO DATA_IN loop: stay in tight register loop while phase == PH_DATA_IN */
static int scsi_pio_in(uint8_t *buf, uint32_t len, uint32_t *n_io)
{
    volatile uint8_t *csb_r = &S_RD(R_CSB);
    volatile uint8_t *csd_r = &S_RD(R_CSD);
    volatile uint8_t *icr_w = &S_WR(W_ICR);
    uint32_t n = *n_io;

    for (;;) {
        uint8_t csb = *csb_r;
        if (!(csb & CSB_REQ)) {
            uint32_t spins = 0;
            uint32_t t0 = 0;
            while (!((csb = *csb_r) & CSB_REQ)) {
                if (!(csb & CSB_BSY)) {
                    *n_io = n;
                    return 0;
                }
                if ((++spins & 0x3FFU) == 0) {
                    if (spins == 0x400U)
                        t0 = via_get_ticks();
                    else if ((via_get_ticks() - t0) >= 180U || spins >= 2000000U) {
                        *n_io = n;
                        return -1;
                    }
                }
            }
        }
        if (((csb & CSB_PHASE) >> 2) != PH_DATA_IN) {
            *n_io = n;
            return 0;
        }
        uint8_t b = *csd_r;
        *icr_w = ICR_ACK;
        if (buf && n < len)
            buf[n++] = b;
        else
            n++;
        if (*csb_r & CSB_REQ) {
            uint32_t w = 100000;
            while ((*csb_r & CSB_REQ) && --w)
                ;
            if (!w) {
                *icr_w = 0;
                *n_io = n;
                return -1;
            }
        }
        *icr_w = 0;
    }
}

/* Fast PIO DATA_OUT loop: stay in tight register loop while phase == PH_DATA_OUT */
static int scsi_pio_out(const uint8_t *buf, uint32_t len, uint32_t *n_io)
{
    volatile uint8_t *csb_r = &S_RD(R_CSB);
    volatile uint8_t *odr_w = &S_WR(W_ODR);
    volatile uint8_t *icr_w = &S_WR(W_ICR);
    uint32_t n = *n_io;

    for (;;) {
        uint8_t csb = *csb_r;
        if (!(csb & CSB_REQ)) {
            uint32_t spins = 0;
            uint32_t t0 = 0;
            while (!((csb = *csb_r) & CSB_REQ)) {
                if (!(csb & CSB_BSY)) {
                    *n_io = n;
                    return 0;
                }
                if ((++spins & 0x3FFU) == 0) {
                    if (spins == 0x400U)
                        t0 = via_get_ticks();
                    else if ((via_get_ticks() - t0) >= 180U || spins >= 2000000U) {
                        *n_io = n;
                        return -1;
                    }
                }
            }
        }
        if (((csb & CSB_PHASE) >> 2) != PH_DATA_OUT) {
            *n_io = n;
            return 0;
        }
        *odr_w = (buf && n < len) ? buf[n] : 0;
        n++;
        *icr_w = ICR_DBUS;
        *icr_w = ICR_DBUS | ICR_ACK;
        if (*csb_r & CSB_REQ) {
            uint32_t w = 100000;
            while ((*csb_r & CSB_REQ) && --w)
                ;
            if (!w) {
                *icr_w = 0;
                *n_io = n;
                return -1;
            }
        }
        *icr_w = 0;
    }
}

/* Variable-length pseudo-DMA DATA_IN (stops cleanly on phase mismatch / bus free) */
static int scsi_pdma_in_var(uint8_t *buf, uint32_t cap, uint32_t *n_io)
{
    volatile uint8_t *bsr_r  = &S_RD(R_BSR);
    volatile uint8_t *csb_r  = &S_RD(R_CSB);
    volatile uint8_t *dack_r = &DACK_RD;
    uint32_t n = *n_io;
    int err = 0;

    uint16_t sr = irq_save();
    S_WR(W_TCR)  = PH_DATA_IN;
    S_WR(W_MR)   = MR_DMA;
    S_WR(W_SDIR) = 0;
    irq_restore(sr);

    for (;;) {
        uint8_t bsr = *bsr_r;
        if (bsr & BSR_DRQ) {
            if (buf && n < cap) {
                uint32_t rem = cap - n;
                if (rem > 65536U)
                    rem = 65536U;
                uint32_t rem_m1 = rem - 1U;
                uint8_t *dst = buf + n;
                uint32_t left = 0;
                __asm__ __volatile__(
                    "1:\n\t"
                    "btst   #6,(%2)\n\t"
                    "beq.s  2f\n\t"
                    "move.b (%3),(%0)+\n\t"
                    "dbra   %1,1b\n\t"
                    "moveq  #0,%4\n\t"
                    "bra.s  3f\n"
                    "2:\n\t"
                    "addq.w #1,%1\n\t"
                    "moveq  #0,%4\n\t"
                    "move.w %1,%4\n"
                    "3:\n\t"
                    : "+a"(dst), "+d"(rem_m1), "+a"(bsr_r), "+a"(dack_r), "=d"(left)
                    :
                    : "memory", "cc");
                n += (rem - left);
            } else {
                while (*bsr_r & BSR_DRQ) {
                    (void)*dack_r;
                    n++;
                }
            }
            continue;
        }
        uint32_t spins = 0;
        uint32_t t0 = 0;
        for (;;) {
            bsr = *bsr_r;
            if (bsr & BSR_DRQ)
                break;
            uint8_t csb = *csb_r;
            if (!(csb & CSB_BSY))
                goto done;
            if ((csb & CSB_REQ) && !(bsr & (BSR_PM | BSR_DRQ)))
                goto done;
            if ((++spins & 0x3FFU) == 0) {
                if (spins == 0x400U)
                    t0 = via_get_ticks();
                else if ((via_get_ticks() - t0) >= 180U || spins >= 2000000U) {
                    err = -1;
                    goto done;
                }
            }
        }
    }

done:
    sr = irq_save();
    S_WR(W_MR)  = 0;
    S_WR(W_ICR) = 0;
    irq_restore(sr);
    *n_io = n;
    return err;
}

/* Wait for DRQ during DATA_IN PDMA; returns 1=DRQ, 0=phase done, -1=timeout */
static int pdma_in_wait(volatile uint8_t *bsr_r, volatile uint8_t *csb_r)
{
    uint32_t spins = 0;
    uint32_t t0 = 0;
    for (;;) {
        uint8_t bsr = *bsr_r;
        if (bsr & BSR_DRQ)
            return 1;
        uint8_t csb = *csb_r;
        if (!(csb & CSB_BSY))
            return 0;
        if ((csb & CSB_REQ) && !(bsr & (BSR_PM | BSR_DRQ)))
            return 0;
        if ((++spins & 0x3FFU) == 0) {
            if (spins == 0x400U)
                t0 = via_get_ticks();
            else if ((via_get_ticks() - t0) >= 180U || spins >= 2000000U)
                return -1;
        }
    }
}

/* Length-aware 16-byte unrolled PDMA for DaynaPORT READ(6) frames */
static int scsi_pdma_in_dayna(uint8_t *buf, uint32_t cap, uint32_t *n_io)
{
    volatile uint8_t *bsr_r  = &S_RD(R_BSR);
    volatile uint8_t *csb_r  = &S_RD(R_CSB);
    volatile uint8_t *dack_r = &DACK_RD;
    uint32_t n = *n_io;
    int err = 0;

    uint16_t sr = irq_save();
    S_WR(W_TCR)  = PH_DATA_IN;
    S_WR(W_MR)   = MR_DMA;
    S_WR(W_SDIR) = 0;
    irq_restore(sr);

    while (n + 6U <= cap) {
        uint8_t *hdr = buf + n;
        for (int i = 0; i < 6; i++) {
            if (!(*bsr_r & BSR_DRQ)) {
                int w = pdma_in_wait(bsr_r, csb_r);
                if (w <= 0) {
                    if (w < 0) err = -1;
                    goto done;
                }
            }
            hdr[i] = *dack_r;
            n++;
        }
        uint16_t plen = (uint16_t)(((uint16_t)hdr[0] << 8) | hdr[1]);
        uint8_t flags = hdr[5];
        if (plen == 0)
            break;
        if (n + (uint32_t)plen > cap) {
            /* Drain overflow safely */
            while (n < cap) {
                if (!(*bsr_r & BSR_DRQ)) {
                    int w = pdma_in_wait(bsr_r, csb_r);
                    if (w <= 0) {
                        if (w < 0) err = -1;
                        goto done;
                    }
                }
                buf[n++] = *dack_r;
            }
            break;
        }
        uint8_t *dst = buf + n;
        uint32_t rem = plen;
        while (rem >= 16U) {
            if (!(*bsr_r & BSR_DRQ)) {
                int w = pdma_in_wait(bsr_r, csb_r);
                if (w <= 0) {
                    if (w < 0) err = -1;
                    goto done;
                }
            }
            __asm__ __volatile__(
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                "move.b (%1),(%0)+\n\t"
                : "+a"(dst)
                : "a"(dack_r)
                : "memory", "cc");
            rem -= 16U;
            n += 16U;
        }
        while (rem > 0) {
            if (!(*bsr_r & BSR_DRQ)) {
                int w = pdma_in_wait(bsr_r, csb_r);
                if (w <= 0) {
                    if (w < 0) err = -1;
                    goto done;
                }
            }
            *dst++ = *dack_r;
            rem--;
            n++;
        }
        if ((flags & 0x10U) == 0)
            break;
    }

done:
    sr = irq_save();
    S_WR(W_MR)  = 0;
    S_WR(W_ICR) = 0;
    irq_restore(sr);
    *n_io = n;
    return err;
}

/* Multi-packet DaynaPORT WRITE(6) PDMA (cdb[5] != 0): respects per-packet
 * boundaries where BlueSCSI calls platform_network_send() between frames. */
static int scsi_pdma_out_dayna_multi(const uint8_t *buf, uint32_t len, uint32_t *n_io)
{
    volatile uint8_t *bsr = &S_RD(R_BSR);
    volatile uint8_t *dack = &DACK_WR;
    int err = 0;
    uint32_t pos = *n_io;

    uint16_t sr = irq_save();
    S_WR(W_TCR) = PH_DATA_OUT;
    S_WR(W_MR)  = MR_DMA;
    S_WR(W_ICR) = ICR_DBUS;
    S_WR(W_SDS) = 0;
    irq_restore(sr);

    while (pos + 4U <= len) {
        uint16_t flen = (uint16_t)(((uint16_t)buf[pos] << 8) | buf[pos + 1]);
        /* Send 4-byte packet length header (or 0-length terminator) */
        for (int i = 0; i < 4; i++) {
            if (!(*bsr & BSR_DRQ) && (err = pdma_wait()) != 0)
                goto stop;
            *dack = buf[pos++];
        }
        if (flen == 0)
            break;
        if (pos + (uint32_t)flen > len) {
            err = -1;
            goto stop;
        }
        const uint8_t *p = buf + pos;
        uint32_t rem = flen;
        while (rem >= 16U) {
            if (!(*bsr & BSR_DRQ) && (err = pdma_wait()) != 0)
                goto stop;
            __asm__ __volatile__(
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                "move.b (%0)+,(%1)\n\t"
                : "+a"(p)
                : "a"(dack)
                : "memory", "cc");
            rem -= 16U;
            pos += 16U;
        }
        while (rem > 0) {
            if (!(*bsr & BSR_DRQ) && (err = pdma_wait()) != 0)
                goto stop;
            *dack = *p++;
            rem--;
            pos++;
        }
    }
    for (uint32_t k = 0; k < 5000; k++) {
        if ((S_RD(R_BSR) & BSR_DRQ) || !(S_RD(R_CSB) & CSB_BSY) ||
            !(S_RD(R_BSR) & BSR_PM))
            break;
    }

stop:
    sr = irq_save();
    S_WR(W_MR)  = 0;
    S_WR(W_ICR) = 0;
    irq_restore(sr);
    *n_io = pos;
    return err;
}

/* Variable-length pseudo-DMA DATA_OUT for DaynaPORT TX frames */
static int scsi_pdma_out_var(const uint8_t *buf, uint32_t len, uint32_t *n_io)
{
    uint32_t n = *n_io;
    if (!buf || n >= len)
        return scsi_pio_out(buf, len, n_io);
    int r = scsi_pdma_sectors((uint8_t *)(buf + n), len - n, true);
    *n_io = len;
    return r;
}

static int scsi_cmd_ex(uint8_t id, const uint8_t *cdb, int clen,
                       uint8_t *buf, uint32_t len, bool out, bool use_pdma,
                       uint32_t *got)
{
    uint16_t t_sel = g_in_scsi_xfer ? via_t1_count() : 0;
    if (scsi_select(id) != 0) {
        if (g_in_scsi_xfer) {
            g_scsi_prof_sel_us += via_t1_elapsed_us(t_sel);
            g_net_stats.scsi_select_fails++;
            net_dbg_event(NET_EV_SCSI_SEL_FAIL, id, cdb ? cdb[0] : 0);
        }
        return -1;
    }
    if (g_in_scsi_xfer)
        g_scsi_prof_sel_us += via_t1_elapsed_us(t_sel);

    int ci = 0;
    uint32_t n = 0;
    int status = -1;
    uint8_t b;

    for (;;) {
        int ph = scsi_req_phase(180); /* 3 seconds at 60 Hz, CPU-speed independent */
        if (ph == -2)
            break; /* bus free -> done */
        if (ph < 0) {
            if (g_in_scsi_xfer) {
                g_net_stats.scsi_phase_timeouts++;
                net_dbg_event(NET_EV_SCSI_TIMEOUT, id, (uint16_t)n);
            }
            goto fail;
        }

        S_WR(W_TCR) = (uint8_t)ph;
        int r = 0;
        switch (ph) {
        case PH_COMMAND:
            r = scsi_byte_out(ci < clen ? cdb[ci++] : 0);
            break;
        case PH_DATA_IN: {
            uint16_t t_in = g_in_scsi_xfer ? via_t1_count() : 0;
            if (use_pdma && !out && n == 0 && len >= 512 && (len & 511) == 0) {
                r = scsi_pdma_sectors(buf, len, false);
                n = len;
            } else if (!out && buf && n == 0 && cdb && cdb[0] == 0x08 && len >= 64) {
                r = scsi_pdma_in_dayna(buf, len, &n);
            } else if (!out && buf && len >= 32) {
                r = scsi_pdma_in_var(buf, len, &n);
            } else {
                r = scsi_pio_in(out ? NULL : buf, out ? 0 : len, &n);
            }
            if (g_in_scsi_xfer)
                g_scsi_prof_in_us += via_t1_elapsed_us(t_in);
            break;
        }
        case PH_DATA_OUT: {
            uint16_t t_out = g_in_scsi_xfer ? via_t1_count() : 0;
            if (use_pdma && out && n == 0 && len >= 512 && (len & 511) == 0) {
                r = scsi_pdma_sectors(buf, len, true);
                n = len;
            } else if (out && buf && n == 0 && cdb && cdb[0] == 0x0A && clen >= 6 && cdb[5] != 0) {
                r = scsi_pdma_out_dayna_multi(buf, len, &n);
            } else if (out && buf && len >= 32) {
                r = scsi_pdma_out_var(buf, len, &n);
            } else {
                r = scsi_pio_out(out ? buf : NULL, out ? len : 0, &n);
            }
            if (g_in_scsi_xfer)
                g_scsi_prof_out_us += via_t1_elapsed_us(t_out);
            break;
        }
        case PH_STATUS:
            r = scsi_byte_in(&b);
            status = b;
            break;
        case PH_MSG_OUT:
            r = scsi_byte_out(0x08);
            break;
        case PH_MSG_IN:
            r = scsi_byte_in(&b);
            break;
        default:
            r = -1;
            break;
        }
        if (r != 0)
            goto fail;
    }

    scsi_release();
    if (got)
        *got = (n < len || !buf) ? n : len;
    return status;

fail:
    scsi_reset();
    return -1;
}

static int scsi_cmd(uint8_t id, const uint8_t *cdb, int clen,
                    uint8_t *buf, uint32_t len, bool out, bool use_pdma)
{
    return scsi_cmd_ex(id, cdb, clen, buf, len, out, use_pdma, NULL);
}

int scsi_xfer(uint8_t id, const uint8_t *cdb, int clen,
              void *buf, uint32_t len, int out, uint32_t *got)
{
    uint32_t xgot = 0;
    uint32_t t0 = via_get_ticks();
    uint16_t t_all = via_t1_count();
    g_scsi_prof_sel_us = 0;
    g_scsi_prof_in_us  = 0;
    g_scsi_prof_out_us = 0;
    g_in_scsi_xfer = 1;
    int st = scsi_cmd_ex(id, cdb, clen, (uint8_t *)buf, len, out ? true : false,
                         false, &xgot);
    g_in_scsi_xfer = 0;
    uint32_t dt = via_get_ticks() - t0;
    uint32_t tot_us = via_t1_elapsed_us(t_all);
    uint32_t accounted = g_scsi_prof_sel_us + g_scsi_prof_in_us + g_scsi_prof_out_us;
    g_net_stats.scsi_sel_us      += g_scsi_prof_sel_us;
    g_net_stats.scsi_data_in_us  += g_scsi_prof_in_us;
    g_net_stats.scsi_data_out_us += g_scsi_prof_out_us;
    g_net_stats.scsi_wait_us     += (tot_us > accounted) ? (tot_us - accounted) : 0;
    g_net_stats.scsi_xfer_calls++;
    g_net_stats.scsi_xfer_ticks_total += dt;
    if (dt > g_net_stats.scsi_xfer_ticks_max)
        g_net_stats.scsi_xfer_ticks_max = dt;
    if (out)
        g_net_stats.scsi_bytes_out += xgot;
    else
        g_net_stats.scsi_bytes_in += xgot;
    if (got)
        *got = xgot;
    return st;
}

int scsi_inquiry(uint8_t id, uint8_t *inq, uint32_t len)
{
    uint8_t cdb[6] = { 0x12, 0, 0, 0, 0, 0 };
    if (!inq || len == 0)
        return -1;
    if (len > 255)
        len = 255;
    cdb[4] = (uint8_t)len;
    kmemset(inq, 0, len);
    return scsi_cmd(id, cdb, 6, inq, len, false, false);
}

static uint32_t read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static void scsi_clear_sense(uint8_t id)
{
    uint8_t sense[18];
    uint8_t cdb[6] = { 0x03, 0, 0, 0, 18, 0 }; /* REQUEST SENSE */
    scsi_cmd(id, cdb, 6, sense, sizeof(sense), false, false);
}

static int scsi_blk_cmd(uint8_t id, const uint8_t *cdb, int clen,
                        uint8_t *buf, uint32_t len, bool out)
{
    for (int tries = 0; tries < 3; tries++) {
        int st = scsi_cmd(id, cdb, clen, buf, len, out, true);
        if (st == 0)
            return 0;
        if (st == 0x02) /* CHECK CONDITION (e.g. UNIT ATTENTION after bus reset) */
            scsi_clear_sense(id);
    }
    return -1;
}

int blk_read(blk_dev_t *dev, uint32_t lba, uint32_t count, void *buf)
{
    if (!dev || !dev->present || count == 0)
        return -1;
    if (lba + count > dev->num_sectors)
        return -1;

    if (dev->ram_base) {
        kmemcpy(buf, dev->ram_base + lba * 512U, count * 512U);
        return 0;
    }

    if (dev->image && dev->image_fd >= 0) {
        uint8_t bounce[512];
        uint8_t *dst = (uint8_t *)buf;
        uint32_t i;
        for (i = 0; i < count; i++) {
            /* Nested crispfs I/O restores g_sec_buf on leave, so copy the
             * sector into the caller buffer only after that restore. */
            crispfs_io_enter();
            if (vfs_lseek(dev->image_fd, (int32_t)((lba + i) * 512U), SEEK_SET) < 0 ||
                vfs_read(dev->image_fd, bounce, 512) != 512) {
                crispfs_io_leave();
                return -1;
            }
            crispfs_io_leave();
            kmemcpy(dst + i * 512U, bounce, 512);
        }
        return 0;
    }

    if (dev->scsi_id == 0xFF) {
        uint8_t *dst = (uint8_t *)buf;
        int drive = (dev->name[2] == '1') ? 1 : 0;
        for (uint32_t i = 0; i < count; i++) {
            if (floppy_bread(drive, lba + i, dst + i * 512U) != 0)
                return -1;
        }
        return 0;
    }

    uint8_t *dst = (uint8_t *)buf;
    uint32_t abs_lba = dev->start_lba + lba;

    preempt_disable();

    /* Cache-aware path for sector-sized metadata reads and the <=32-sector
     * coalesced runs crispfs uses for file data (including app binaries).
     * Cached sectors are copied directly; misses are coalesced into one
     * READ(10) and populate the LRU cache so re-launches hit RAM. */
    if (count <= 32U) {
        while (count > 0) {
            bcache_slot_t *hit = bcache_lookup(dev->scsi_id, abs_lba);
            if (hit) {
                kmemcpy(dst, hit->data, 512);
                dst += 512;
                abs_lba++;
                count--;
                continue;
            }
            uint32_t run = 1;
            while (run < count &&
                   !bcache_lookup(dev->scsi_id, abs_lba + run))
                run++;
            {
                uint8_t cdb[10];
                kmemset(cdb, 0, sizeof(cdb));
                cdb[0] = 0x28; /* READ(10) */
                cdb[2] = (uint8_t)(abs_lba >> 24);
                cdb[3] = (uint8_t)(abs_lba >> 16);
                cdb[4] = (uint8_t)(abs_lba >> 8);
                cdb[5] = (uint8_t)(abs_lba);
                cdb[7] = (uint8_t)(run >> 8);
                cdb[8] = (uint8_t)(run);
                if (scsi_blk_cmd(dev->scsi_id, cdb, 10, dst, run * 512U, false) != 0) {
                    preempt_enable();
                    return -1;
                }
            }
            for (uint32_t s = 0; s < run; s++) {
                bcache_slot_t *slot = bcache_alloc(dev->scsi_id, abs_lba + s);
                kmemcpy(slot->data, dst + s * 512U, 512);
            }
            abs_lba += run;
            dst += run * 512U;
            count -= run;
        }
        preempt_enable();
        return 0;
    }

    while (count > 0) {
        uint32_t chunk = (count > 128) ? 128 : count;
        uint8_t cdb[10];
        kmemset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x28; /* READ(10) */
        cdb[2] = (uint8_t)(abs_lba >> 24);
        cdb[3] = (uint8_t)(abs_lba >> 16);
        cdb[4] = (uint8_t)(abs_lba >> 8);
        cdb[5] = (uint8_t)(abs_lba);
        cdb[7] = (uint8_t)(chunk >> 8);
        cdb[8] = (uint8_t)(chunk);

        if (scsi_blk_cmd(dev->scsi_id, cdb, 10, dst, chunk * 512U, false) != 0) {
            preempt_enable();
            return -1;
        }
        abs_lba += chunk;
        dst += chunk * 512U;
        count -= chunk;
    }
    preempt_enable();
    return 0;
}

int blk_write(blk_dev_t *dev, uint32_t lba, uint32_t count, const void *buf)
{
    if (!dev || !dev->present || count == 0)
        return -1;
    if (lba + count > dev->num_sectors)
        return -1;

    if (dev->ram_base) {
        kmemcpy(dev->ram_base + lba * 512U, buf, count * 512U);
        return 0;
    }

    if (dev->image && dev->image_fd >= 0) {
        uint8_t bounce[512];
        const uint8_t *src = (const uint8_t *)buf;
        uint32_t i;
        crispfs_io_enter();
        for (i = 0; i < count; i++) {
            kmemcpy(bounce, src + i * 512U, 512);
            if (vfs_lseek(dev->image_fd, (int32_t)((lba + i) * 512U), SEEK_SET) < 0 ||
                vfs_write(dev->image_fd, bounce, 512) != 512) {
                crispfs_io_leave();
                return -1;
            }
        }
        crispfs_io_leave();
        return 0;
    }

    if (dev->scsi_id == 0xFF) {
        const uint8_t *src = (const uint8_t *)buf;
        int drive = (dev->name[2] == '1') ? 1 : 0;
        for (uint32_t i = 0; i < count; i++) {
            if (floppy_write(drive, lba + i, src + i * 512U) != 0)
                return -1;
        }
        return 0;
    }

    const uint8_t *src = (const uint8_t *)buf;
    uint32_t abs_lba = dev->start_lba + lba;

    preempt_disable();
    while (count > 0) {
        uint32_t chunk = (count > 128) ? 128 : count;
        uint8_t cdb[10];
        kmemset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x2A; /* WRITE(10) */
        cdb[2] = (uint8_t)(abs_lba >> 24);
        cdb[3] = (uint8_t)(abs_lba >> 16);
        cdb[4] = (uint8_t)(abs_lba >> 8);
        cdb[5] = (uint8_t)(abs_lba);
        cdb[7] = (uint8_t)(chunk >> 8);
        cdb[8] = (uint8_t)(chunk);

        int st = scsi_blk_cmd(dev->scsi_id, cdb, 10, (uint8_t *)src, chunk * 512U, true);
        if (st != 0) {
            preempt_enable();
            return -1;
        }

        /* Write-through update for any cached sectors */
        for (uint32_t s = 0; s < chunk; s++) {
            bcache_slot_t *hit = bcache_lookup(dev->scsi_id, abs_lba + s);
            if (hit)
                kmemcpy(hit->data, src + s * 512U, 512);
        }

        abs_lba += chunk;
        src += chunk * 512U;
        count -= chunk;
    }
    preempt_enable();
    return 0;
}

static void scan_apm_partitions(blk_dev_t *parent)
{
    static uint8_t sec[512];
    if (blk_read(parent, 0, 1, sec) != 0)
        return;
    /* Check Driver Descriptor Map 'ER' */
    if (sec[0] != 'E' || sec[1] != 'R')
        return;

    /* Read APM entry 1 to get partition count */
    if (blk_read(parent, 1, 1, sec) != 0)
        return;
    if (sec[0] != 'P' || sec[1] != 'M')
        return;

    uint32_t pcount = read_be32(sec + 4);
    if (pcount > 16)
        pcount = 16;

    for (uint32_t i = 1; i <= pcount && g_dev_count < BLK_MAX_DEVS; i++) {
        if (blk_read(parent, i, 1, sec) != 0)
            break;
        if (sec[0] != 'P' || sec[1] != 'M')
            break;

        const char *pname = (const char *)(sec + 16);
        const char *ptype = (const char *)(sec + 48);
        if (kstrncmp(ptype, "Crisp_Root", 10) == 0 ||
            kstrncmp(ptype, "Apple_UNIX_SVR2", 15) == 0) {
            uint32_t pstart = read_be32(sec + 8);
            uint32_t psize  = read_be32(sec + 12);
            blk_dev_t *part = &g_devs[g_dev_count++];
            kmemset(part, 0, sizeof(*part));
            kstrcpy(part->name, "root");
            part->scsi_id = parent->scsi_id;
            part->present = true;
            part->start_lba = pstart;
            part->num_sectors = psize;
            kstrcpy(part->vendor, "the crisp root");
            kprintf("scsi:   found root partition on %s @ LBA %u (%u KB)\n",
                    parent->name, pstart, psize >> 1);
        } else if (kstrncmp(ptype, "Apple_HFS", 9) == 0 &&
                   kstrncmp(pname, "the crisp boot", 14) == 0) {
            uint32_t pstart = read_be32(sec + 8);
            uint32_t psize  = read_be32(sec + 12);
            blk_dev_t *part = &g_devs[g_dev_count++];
            kmemset(part, 0, sizeof(*part));
            kstrcpy(part->name, "boot");
            part->scsi_id = parent->scsi_id;
            part->present = true;
            part->start_lba = pstart;
            part->num_sectors = psize;
            kstrcpy(part->vendor, "the crisp boot");
            kprintf("scsi:   found boot partition on %s @ LBA %u (%u KB)\n",
                    parent->name, pstart, psize >> 1);
        }
    }
}

void scsi_init(void)
{
    static uint8_t inq[36];
    static uint8_t cap[8];
    g_dev_count = 0;

    scsi_release();

    for (uint8_t id = 0; id < 7 && g_dev_count < BLK_MAX_DEVS; id++) {
        uint8_t cdb_inq[6] = { 0x12, 0, 0, 0, 36, 0 }; /* INQUIRY */
        kmemset(inq, 0, sizeof(inq));
        int st = scsi_cmd(id, cdb_inq, 6, inq, sizeof(inq), false, false);
        if (st != 0)
            continue;

        /* Only register direct-access block devices (type 0) */
        if ((inq[0] & 0x1F) != 0)
            continue;

        uint8_t cdb_cap[10];
        kmemset(cdb_cap, 0, sizeof(cdb_cap));
        cdb_cap[0] = 0x25; /* READ CAPACITY(10) */
        kmemset(cap, 0, sizeof(cap));
        uint32_t sectors = 0;
        if (scsi_cmd(id, cdb_cap, 10, cap, 8, false, false) == 0) {
            sectors = read_be32(cap) + 1U;
        }

        blk_dev_t *d = &g_devs[g_dev_count++];
        kmemset(d, 0, sizeof(*d));
        d->name[0] = 's';
        d->name[1] = 'd';
        d->name[2] = (char)('0' + id);
        d->name[3] = '\0';
        d->scsi_id = id;
        d->present = true;
        d->start_lba = 0;
        d->num_sectors = sectors;

        /* Copy trimmed vendor + product string */
        int j = 0;
        for (int i = 8; i < 32 && j < 26; i++) {
            char c = (char)inq[i];
            if (c >= 0x20 && c <= 0x7E)
                d->vendor[j++] = c;
        }
        while (j > 0 && d->vendor[j - 1] == ' ')
            j--;
        d->vendor[j] = '\0';

        kprintf("scsi:   /dev/%s (ID %u): %s (%u KB)\n",
                d->name, id, d->vendor[0] ? d->vendor : "SCSI Disk",
                sectors >> 1);

        scan_apm_partitions(d);
    }
}

int blk_register_ramdisk(const char *name, void *base, uint32_t num_sectors)
{
    if (!name || !name[0] || !base || num_sectors == 0)
        return -1;
    if (g_dev_count >= BLK_MAX_DEVS)
        return -1;

    /* If a SCSI partition already claimed this name (e.g. "root"), rename it
     * so the floppy's self-contained RAM disk takes precedence. */
    blk_dev_t *existing = blk_find(name);
    if (existing && kstrcmp(name, "root") == 0)
        kstrcpy(existing->name, "hdroot");

    blk_dev_t *d = &g_devs[g_dev_count++];
    kmemset(d, 0, sizeof(*d));
    kstrncpy(d->name, name, sizeof(d->name) - 1);
    d->present = true;
    d->num_sectors = num_sectors;
    d->ram_base = (uint8_t *)base;
    kstrcpy(d->vendor, "the crisp RAM disk");
    return 0;
}

int blk_register_image(const char *name, int fd, uint32_t num_sectors, int removable)
{
    blk_dev_t *d;
    if (!name || !name[0] || fd < 0 || num_sectors == 0)
        return -1;
    if (g_dev_count >= BLK_MAX_DEVS)
        return -1;
    if (blk_find(name))
        return -1;
    d = &g_devs[g_dev_count++];
    kmemset(d, 0, sizeof(*d));
    kstrncpy(d->name, name, sizeof(d->name) - 1);
    d->present = true;
    d->num_sectors = num_sectors;
    d->scsi_id = 0xFE;
    d->image_fd = fd;
    d->image = 1;
    d->removable = removable ? 1 : 0;
    kstrcpy(d->vendor, "Disk image");
    return 0;
}

int blk_unregister(const char *name)
{
    int i;
    if (!name)
        return -1;
    for (i = 0; i < g_dev_count; i++) {
        if (kstrcmp(g_devs[i].name, name) == 0) {
            if (g_devs[i].image && g_devs[i].image_fd >= 0)
                vfs_close(g_devs[i].image_fd);
            g_devs[i].present = false;
            g_devs[i].name[0] = '\0';
            return 0;
        }
    }
    return -1;
}

int blk_count(void)
{
    return g_dev_count;
}

blk_dev_t *blk_get(int index)
{
    if (index < 0 || index >= g_dev_count)
        return NULL;
    return &g_devs[index];
}

blk_dev_t *blk_find(const char *name)
{
    if (!name)
        return NULL;
    if (kstrncmp(name, "/dev/", 5) == 0)
        name += 5;
    for (int i = 0; i < g_dev_count; i++) {
        if (kstrcmp(g_devs[i].name, name) == 0)
            return &g_devs[i];
    }
    if (kstrcmp(name, "fd0") == 0)
        return floppy_blk(0);
    if (kstrcmp(name, "fd1") == 0)
        return floppy_blk(1);
    return NULL;
}
