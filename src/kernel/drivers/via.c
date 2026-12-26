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
