/*
 * the crisp kernel — main entry point
 */
#include "crisp.h"
#include "blk.h"
#include "vfs.h"
#include "kalloc.h"
#include "proc.h"
#include "env.h"

void kmain(void)
{
    const boot_info_t *bi = (const boot_info_t *)BOOT_INFO_ADDR;

    scc_init();

    fb_info_t fb;
    if (bi->magic == BOOT_INFO_MAGIC && bi->scrn_base != 0)
        fb.base = (uint8_t *)(uintptr_t)bi->scrn_base;
    else
        fb.base = (uint8_t *)(uintptr_t)(MIN_MEMTOP - 0x5900UL);
    fb.width  = MAC_FB_WIDTH;
    fb.height = MAC_FB_HEIGHT;
    fb.stride = MAC_FB_STRIDE;

    fb_console_init(&fb);

    kputs("========================================================\n");
    kprintf("  the crisp OS %s  |  the crisp kernel (m68k)\n", CRISP_VERSION);
    kputs("========================================================\n");

    uint32_t kbytes = (uint32_t)(_kernel_end - _kernel_start);
    uint32_t heap_end = (uint32_t)(uintptr_t)fb.base - 0x4000UL;
    uint32_t heap_size = heap_end - (uint32_t)(uintptr_t)_kernel_end;
    kalloc_init(_kernel_end, heap_size);
    proc_init();
    env_init();

    bool use_adb = (bi->rom_version != MAC_ROM_VER_PLUS);

    kprintf("kernel: %u bytes @ %p | heap: %u KB\n",
            kbytes, _kernel_start, heap_size >> 10);

    via_init();
    kbd_init(use_adb);
    irq_enable();

    /* Phase 1: SCSI bus scan & VFS mount */
    scsi_init();
    vfs_init();

    if (vfs_mount("root", "/", "crispfs") == 0) {
        kputs("vfs:    mounted the crisp filesystem (crispfs) on /\n");
    } else {
        kputs("vfs:    warning: no crispfs root partition found\n");
    }

    if (vfs_mount(NULL, "/dev", "devfs") == 0) {
        kputs("vfs:    mounted devfs on /dev\n");
    }

    /* Show /etc/motd if present on root filesystem */
    int fd = vfs_open("/etc/motd", O_RDONLY);
    if (fd >= 0) {
        char buf[256];
        int n;
        kputc('\n');
        while ((n = vfs_read(fd, buf, sizeof(buf) - 1)) > 0) {
            buf[n] = '\0';
            kputs(buf);
        }
        vfs_close(fd);
    }

    kputs("\nType 'help' for commands (supports |, >, >>).\n\n");
    shell_run(bi, &fb);
}
