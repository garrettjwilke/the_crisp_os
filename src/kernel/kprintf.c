/*
 * the crisp kernel — formatted kernel output & panic
 */
#include <stdarg.h>
#include "crisp.h"
#include "proc.h"
#include "radius.h"

void kputc(char c)
{
    fb_console_putc(c);
}

void kputs(const char *s)
{
    fb_console_puts(s);
}

extern int crisp_u32_to_dec_asm(uint32_t u, char *buf_rev);

static void print_uint(uint32_t val, uint32_t base, int width, char pad, bool upper)
{
    char buf[16];
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;

    if (base == 10U) {
        n = crisp_u32_to_dec_asm(val, buf);
    } else if (base == 16U) {
        if (val == 0) {
            buf[n++] = '0';
        } else {
            while (val) {
                buf[n++] = digits[val & 15U];
                val >>= 4;
            }
        }
    } else if (val == 0) {
        buf[n++] = '0';
    } else {
        while (val) {
            buf[n++] = digits[val % base];
            val /= base;
        }
    }
    while (n < width)
        buf[n++] = pad;
    while (n > 0)
        kputc(buf[--n]);
}

void kprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);

    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            kputc(*fmt);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0;
        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        if (*fmt == 'l')
            fmt++;

        switch (*fmt) {
        case 'c':
            kputc((char)va_arg(ap, int));
            break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            kputs(s ? s : "(null)");
            break;
        }
        case 'd':
        case 'i': {
            int32_t v = va_arg(ap, int32_t);
            if (v < 0) {
                kputc('-');
                print_uint((uint32_t)(-v), 10, width > 0 ? width - 1 : 0, pad, false);
            } else {
                print_uint((uint32_t)v, 10, width, pad, false);
            }
            break;
        }
        case 'u':
            print_uint(va_arg(ap, uint32_t), 10, width, pad, false);
            break;
        case 'x':
            print_uint(va_arg(ap, uint32_t), 16, width, pad, false);
            break;
        case 'X':
            print_uint(va_arg(ap, uint32_t), 16, width, pad, true);
            break;
        case 'p':
            kputs("0x");
            print_uint((uint32_t)(uintptr_t)va_arg(ap, void *), 16, 8, '0', false);
            break;
        case '%':
            kputc('%');
            break;
        default:
            kputc('%');
            kputc(*fmt);
            break;
        }
    }

    va_end(ap);
}

void panic(const char *msg)
{
    irq_disable();
    if (boot_splash_active())
        boot_splash_end();
    else if (fb_console_is_suspended())
        fb_console_resume();
    kprintf("\n*** the crisp kernel panic: %s ***\n", msg);
    for (;;)
        __asm__ __volatile__("stop #0x2700");
}

void exception_handler(uint32_t *frame, uint32_t vec)
{
    uint16_t sr = 0x2000;
    uint32_t pc = 0;
    uint32_t fault_addr = 0;
    proc_t *cur = proc_current();
    int group0;

    irq_disable();

    /* 68000 bus/address errors use a 14-byte frame, not SR/PC. Reading the
     * first word as SR made every such fault look like user mode and hid
     * the faulting PC. Apps currently run in supervisor mode, so a PID
     * check is what keeps one crashing process from halting the machine. */
    group0 = (!arch_is_68020() && (vec == 2 || vec == 3));
    if (frame && group0) {
        uint16_t *w = (uint16_t *)frame;
        fault_addr = ((uint32_t)w[1] << 16) | w[2];
        sr = w[4];
        pc = ((uint32_t)w[5] << 16) | w[6];
    } else if (frame) {
        sr = *(uint16_t *)frame;
        pc = *(uint32_t *)((uint16_t *)frame + 1);
    }

    if (boot_splash_active())
        boot_splash_end();
    else if (fb_console_is_suspended())
        fb_console_resume();

    kprintf("\n*** the crisp exception (vector %u) ***\n", vec);
    kprintf("  PC=0x%08x SR=0x%04x", pc, sr);
    if (group0)
        kprintf(" fault=0x%08x", fault_addr);
    kprintf("\n");
    if (cur)
        kprintf("  PID %u (%s)\n", cur->pid, cur->name);

    if (cur && cur->pid != 0) {
        kprintf("  killing PID %u (%s)\n", cur->pid, cur->name);
        proc_exit(128 + (int)vec);
    }

    for (;;)
        __asm__ __volatile__("stop #0x2700");
}
