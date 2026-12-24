/*
 * the crisp kernel — main entry point
 */
#include "crisp.h"

void kmain(void)
{
    const boot_info_t *bi = (const boot_info_t *)BOOT_INFO_ADDR;

    /* Initialize serial console first for early diagnostics */
    scc_init();

    /* Configure framebuffer from boot_info_t (fallback to 4 MB Mac default) */
    fb_info_t fb;
    if (bi->magic == BOOT_INFO_MAGIC && bi->scrn_base != 0) {
        fb.base = (uint8_t *)(uintptr_t)bi->scrn_base;
    } else {
        fb.base = (uint8_t *)(uintptr_t)(MIN_MEMTOP - 0x5900UL);
    }
    fb.width  = MAC_FB_WIDTH;
    fb.height = MAC_FB_HEIGHT;
    fb.stride = MAC_FB_STRIDE;

    fb_console_init(&fb);

    kputs("========================================================\n");
    kprintf("  the crisp OS %s  |  the crisp kernel (m68k)\n", CRISP_VERSION);
    kputs("========================================================\n");

    if (bi->magic != BOOT_INFO_MAGIC) {
        kprintf("warning: boot_info magic mismatch (0x%08x)\n", bi->magic);
    }

    uint32_t kbytes = (uint32_t)(_kernel_end - _kernel_start);
    uint32_t free_kb = ((uint32_t)(uintptr_t)fb.base - (uint32_t)(uintptr_t)_kernel_end) >> 10;
    bool use_adb = (bi->rom_version != MAC_ROM_VER_PLUS);

    kprintf("kernel: %u bytes loaded @ %p | free ram: %u KB\n",
            kbytes, _kernel_start, free_kb);
    kprintf("rom:    0x%04x (%s) | display: %ux%u @ %p\n",
            bi->rom_version, use_adb ? "SE/Classic ADB" : "Plus VIA",
            fb.width, fb.height, fb.base);

    /* Bring up VIA heartbeat (60.15 Hz VBL) and keyboard */
    via_init();
    kbd_init(use_adb);

    /* Unmask 68000 interrupts — we are live! */
    irq_enable();

    kputs("via:    60Hz VBL timer + interrupts active\n");
    kputs("kbd:    ready\n\n");

    shell_early_run(bi, &fb);
}
