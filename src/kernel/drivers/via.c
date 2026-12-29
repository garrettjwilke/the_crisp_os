/*
 * the crisp kernel — 6522 VIA timer & interrupt dispatcher
 *
 * Uses CA1 (60.15 Hz vertical blanking) as the system heartbeat and
 * dispatches VIA Shift Register (keyboard/ADB) and Timer 2 interrupts.
 */
#include "crisp.h"
#include "proc.h"
#include "gui.h"

static volatile uint32_t g_vbl_ticks;
static volatile uint32_t g_seconds;
static volatile bool     g_vbl_fired;
static uint32_t          g_boot_unix;

bool via_consume_vbl(void)
{
    if (!g_vbl_fired)
        return false;
    g_vbl_fired = false;
    return true;
}

void via_init(void)
{
    /* Mask all VIA interrupts and clear pending flags */
    VIA_IER = 0x7F;
    VIA_IFR = 0x7F;

    g_vbl_ticks = 0;
    g_seconds = 0;
    g_vbl_fired = false;

    /* Classic Mac Time global at 0x020C: seconds since 1904-01-01 */
    uint32_t mac = MMIO32(0x020CUL);
    if (mac > 2082844800UL)
        g_boot_unix = mac - 2082844800UL;
    else
        g_boot_unix = 1767225600UL; /* 2026-01-01 fallback */

    /* Timer 1 free-runs over its full range as a clock for short delays.
     * Its interrupt stays off and PB7 output stays disabled. */
    VIA_ACR = (uint8_t)((VIA_ACR & 0x3FU) | 0x40U);
    VIA_T1LL = 0xFF;
    VIA_T1CH = 0xFF;

    /* Enable CA1 (VBL, 60.15 Hz) and CA2 (1-second RTC) */
    VIA_IER = VIA_IER_SET | VIA_INT_CA1 | VIA_INT_CA2;
}

void via_irq_handler(void)
{
    uint8_t ifr = VIA_IFR & VIA_IER & 0x7F;
    if (!ifr)
        return;

    /* Service VIA Shift Register (ADB/kbd) BEFORE VBL polling, matching real Mac SE hardware */
    if (ifr & VIA_INT_SR) {
        kbd_via_sr_irq();
    }
    if (ifr & VIA_INT_CA1) {
        VIA_IFR = VIA_INT_CA1;
        g_vbl_ticks++;
        g_vbl_fired = true;
        mouse_poll_tick();
        ui_vbl_busy_tick();
        cursor_vbl();
        snd_vbl();
        kbd_poll_tick();
    }
    if (ifr & VIA_INT_CA2) {
        VIA_IFR = VIA_INT_CA2;
        g_seconds++;
    }
    if (ifr & VIA_INT_T2) {
        (void)VIA_T2CL; /* clears T2 flag */
        kbd_via_t2_irq();
    }
    if (ifr & VIA_INT_T1) {
        (void)VIA_T1CL; /* clears T1 flag */
    }
}

uint32_t via_get_ticks(void)
{
    return g_vbl_ticks;
}

/* Timer 1 counts down at 783.36 kHz and wraps about every 83 ms. */
uint16_t via_t1_count(void)
{
    uint8_t hi, lo, hi2;

    do {
        hi = VIA_T1CH;
        lo = VIA_T1CL;
        hi2 = VIA_T1CH;
    } while (hi != hi2);
    return (uint16_t)(((uint16_t)hi << 8) | lo);
}

static void via_delay_counts(uint16_t counts)
{
    uint16_t start = via_t1_count();

    while ((uint16_t)(start - via_t1_count()) < counts)
        ;
}

void via_delay_us(uint32_t us)
{
    while (us > 20000U) {
        via_delay_counts(15668U);
        us -= 20000U;
    }
    /* 0.783 counts per microsecond, rounded up. */
    via_delay_counts((uint16_t)(((us * 201U) >> 8) + 1U));
}

void via_delay_ms(uint32_t ms)
{
    while (ms >= 20U) {
        via_delay_counts(15668U);
        ms -= 20U;
    }
    if (ms)
        via_delay_counts((uint16_t)(ms * 783U));
}

/* Add VBL ticks that passed while interrupts were masked. One pending
 * VBL is still delivered when interrupts come back on. */
void via_credit_ticks(uint32_t t1_counts)
{
    uint32_t ticks = t1_counts / 13024U;

    if (ticks > 1U)
        g_vbl_ticks += ticks - 1U;
}

uint32_t via_get_seconds(void)
{
    return g_seconds;
}

uint32_t rtc_unix_time(void)
{
    return g_boot_unix + g_seconds;
}

void rtc_set_unix_time(uint32_t unix_time)
{
    g_boot_unix = unix_time - g_seconds;
    /* Classic Mac Time global: seconds since 1904-01-01 */
    MMIO32(0x020CUL) = unix_time + 2082844800UL;
}
