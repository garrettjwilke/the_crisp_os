/*
 * the crisp kernel — Zilog 8530 SCC serial driver (Channel A = modem port)
 */
#include "crisp.h"
#include "radius.h"

static inline void scc_delay(void)
{
    if (arch_is_68020()) {
        /* Bus-paced delay via motherboard VIA read (>1.1 us for 8530 PCLK recovery) */
        (void)VIA_IFR;
    } else {
        __asm__ __volatile__("nop; nop");
    }
}

static void scc_write(uint8_t ch_ctl, uint8_t reg, uint8_t val)
{
    if (reg) {
        SCC_WR(ch_ctl) = reg;
        scc_delay();
    }
    SCC_WR(ch_ctl) = val;
    scc_delay();
}

static uint8_t scc_rr0(uint8_t ch_ctl)
{
    uint8_t v = SCC_RD(ch_ctl);
    scc_delay();
    return v;
}

void scc_init(void)
{
    (void)scc_rr0(SCC_A_CTL);
    scc_write(SCC_A_CTL, 9, 0xC0);  /* hardware reset both channels */
    scc_delay(); scc_delay(); scc_delay(); scc_delay();

    /* Silence channel B */
    scc_write(SCC_B_CTL, 1, 0x00);
    scc_write(SCC_B_CTL, 15, 0x00);

    /* Channel A: 9600 baud (tc=10 at 3.672 MHz PCLK), 8N1 */
    scc_write(SCC_A_CTL, 4, 0x44);  /* x16 clock, 1 stop bit, no parity */
    scc_write(SCC_A_CTL, 3, 0xC0);  /* Rx 8 bits, disabled */
    scc_write(SCC_A_CTL, 5, 0xE2);  /* DTR, Tx 8 bits, RTS, disabled */
    scc_write(SCC_A_CTL, 10, 0x00); /* NRZ */
    scc_write(SCC_A_CTL, 11, 0x50); /* Rx/Tx clock from BRG */
    scc_write(SCC_A_CTL, 14, 0x00); /* BRG off, source RTxC */
    scc_write(SCC_A_CTL, 12, 10);   /* 9600 baud low byte */
    scc_write(SCC_A_CTL, 13, 0);    /* 9600 baud high byte */
    scc_write(SCC_A_CTL, 14, 0x01); /* BRG on */
    scc_write(SCC_A_CTL, 3, 0xC1);  /* Rx enable */
    scc_write(SCC_A_CTL, 5, 0xEA);  /* Tx enable */
    scc_write(SCC_A_CTL, 1, 0x00);  /* polled for Phase 0 */
    scc_write(SCC_A_CTL, 15, 0x00);
    scc_write(SCC_A_CTL, 0, 0x10);
    scc_write(SCC_A_CTL, 0, 0x10);
}

void scc_putc(char c)
{
    if (c == '\n')
        scc_putc('\r');
    /* Bounded wait so boot never hangs if SCC is unattached */
    for (int i = 0; i < 4000; i++) {
        if (scc_rr0(SCC_A_CTL) & 0x04) {
            SCC_WR(SCC_A_DATA) = (uint8_t)c;
            scc_delay();
            return;
        }
    }
}

int scc_getc_poll(void)
{
    if (!(scc_rr0(SCC_A_CTL) & 0x01))
        return -1;
    uint8_t c = SCC_RD(SCC_A_DATA);
    scc_delay();
    return (int)c;
}

void scc_irq_handler(void)
{
    /* Clear any stray SCC status interrupts */
    scc_write(SCC_A_CTL, 0, 0x10);
    scc_write(SCC_B_CTL, 0, 0x10);
}
