/*
 * the crisp kernel — Phase 0 early interactive console shell
 */
#include "crisp.h"

#define LINE_MAX 128

static bool str_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a++ != *b++)
            return false;
    }
    return *a == '\0' && *b == '\0';
}

static bool str_starts(const char *s, const char *prefix)
{
    while (*prefix) {
        if (*s++ != *prefix++)
            return false;
    }
    return true;
}

static uint32_t parse_hex(const char *s)
{
    uint32_t v = 0;
    while (*s == ' ')
        s++;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    while (*s && *s != ' ') {
        char c = *s++;
        v <<= 4;
        if (c >= '0' && c <= '9')
            v |= (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f')
            v |= (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            v |= (uint32_t)(c - 'A' + 10);
        else
            break;
    }
    return v;
}

static void cmd_info(const boot_info_t *bi, const fb_info_t *fb)
{
    uint32_t kbytes = (uint32_t)(_kernel_end - _kernel_start);
    uint32_t free_bytes = (uint32_t)(bi->scrn_base - (uint32_t)(uintptr_t)_kernel_end);
    const char *model = (bi->rom_version == MAC_ROM_VER_PLUS) ? "Macintosh Plus"
                      : (bi->rom_version == MAC_ROM_VER_SE)   ? "Macintosh SE / Classic"
                                                              : "Macintosh 68k";

    kprintf("the crisp OS %s (the crisp kernel)\n", CRISP_VERSION);
    kprintf("  machine:   %s (ROM 0x%04x, %s)\n",
            model, bi->rom_version,
            bi->rom_version == MAC_ROM_VER_PLUS ? "VIA kbd" : "ADB kbd");
    kprintf("  ram total: %u KB (MemTop 0x%08x)\n", bi->memtop >> 10, bi->memtop);
    kprintf("  kernel:    %u bytes (%p .. %p)\n", kbytes, _kernel_start, _kernel_end);
    kprintf("  free ram:  %u KB (~%u.%u MB)\n",
            free_bytes >> 10, free_bytes >> 20,
            ((free_bytes & 0xFFFFFU) * 10U) >> 20);
    kprintf("  display:   %ux%u 1-bit @ %p (stride %u)\n",
            fb->width, fb->height, fb->base, fb->stride);
    kprintf("  uptime:    %u s (%u VBL ticks)\n", via_get_seconds(), via_get_ticks());
}

static void cmd_mem(const char *args)
{
    uint32_t addr = parse_hex(args);
    uint32_t len = 64;

    while (*args == ' ')
        args++;
    while (*args && *args != ' ')
        args++;
    while (*args == ' ')
        args++;
    if (*args)
        len = parse_hex(args);
    if (len == 0 || len > 512)
        len = 64;

    for (uint32_t off = 0; off < len; off += 16) {
        kprintf("%08x: ", addr + off);
        for (uint32_t i = 0; i < 16; i++) {
            if (off + i < len)
                kprintf("%02x ", MMIO8(addr + off + i));
            else
                kputs("   ");
        }
        kputs(" ");
        for (uint32_t i = 0; i < 16 && off + i < len; i++) {
            uint8_t b = MMIO8(addr + off + i);
            kputc((b >= 0x20 && b <= 0x7E) ? (char)b : '.');
        }
        kputc('\n');
    }
}

static void cmd_reboot(void)
{
    kputs("rebooting...\n");
    irq_disable();
    __asm__ __volatile__(
        "reset\n\t"
        "movea.l 0x00400004,%%a0\n\t"
        "jmp (%%a0)\n\t"
        ::: "a0"
    );
}

static void read_line(char *buf, size_t max_len)
{
    size_t len = 0;
    fb_console_set_cursor(true);

    for (;;) {
        char c = kbd_getc();
        if (c == '\r' || c == '\n') {
            fb_console_set_cursor(false);
            kputc('\n');
            buf[len] = '\0';
            return;
        }
        if (c == '\b' || c == 0x7F) {
            if (len > 0) {
                len--;
                kputc('\b');
            }
        } else if (c == 0x15) { /* Ctrl-U: clear line */
            while (len > 0) {
                len--;
                kputc('\b');
            }
        } else if (c >= 0x20 && c <= 0x7E && len + 1 < max_len) {
            buf[len++] = c;
            kputc(c);
        }
    }
}

void shell_early_run(const boot_info_t *bi, const fb_info_t *fb)
{
    char line[LINE_MAX];

    kputs("Type 'help' for available commands.\n\n");

    for (;;) {
        kputs("the crisp# ");
        read_line(line, sizeof(line));

        const char *cmd = line;
        while (*cmd == ' ')
            cmd++;

        if (*cmd == '\0')
            continue;

        if (str_eq(cmd, "help")) {
            kputs("the crisp early console commands:\n");
            kputs("  help              show this help\n");
            kputs("  info              system, memory, and display info\n");
            kputs("  ticks             show VIA 60Hz VBL ticks and uptime\n");
            kputs("  mem <hex> [len]   dump memory bytes (default 64 bytes)\n");
            kputs("  clear             clear console screen\n");
            kputs("  reboot            reset Macintosh\n");
        } else if (str_eq(cmd, "info")) {
            cmd_info(bi, fb);
        } else if (str_eq(cmd, "ticks")) {
            kprintf("vbl_ticks=%u  seconds=%u\n", via_get_ticks(), via_get_seconds());
        } else if (str_starts(cmd, "mem ")) {
            cmd_mem(cmd + 4);
        } else if (str_eq(cmd, "clear")) {
            fb_console_clear();
        } else if (str_eq(cmd, "reboot")) {
            cmd_reboot();
        } else {
            kprintf("unknown command: %s (try 'help')\n", cmd);
        }
    }
}
