/*
 * the crisp kernel — main entry point
 */
#include "crisp.h"
#include "blk.h"
#include "vfs.h"
#include "kalloc.h"
#include "proc.h"
#include "env.h"
#include "radius.h"
#include "kstring.h"
#include "netif.h"
#include "gui.h"
#include "floppy.h"

/* Parse /etc/mounts: simple lines of "<device> <mountpoint> [fstype]" */
static void mount_from_etc_mounts(void)
{
    int fd = vfs_open("/etc/mounts", O_RDONLY);
    if (fd < 0)
        return;

    char buf[1024];
    int n = vfs_read(fd, buf, sizeof(buf) - 1);
    vfs_close(fd);
    if (n <= 0)
        return;
    buf[n] = '\0';

    char *p = buf;
    while (*p) {
        char *nl = kstrchr(p, '\n');
        if (nl) *nl = '\0';

        /* Trim leading whitespace */
        while (*p == ' ' || *p == '\t' || *p == '\r')
            p++;

        if (*p && *p != '#') {
            char *dev = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\r') p++;
            if (*p) *p++ = '\0';
            while (*p == ' ' || *p == '\t') p++;

            char *mp = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\r') p++;
            if (*p) *p++ = '\0';
            while (*p == ' ' || *p == '\t') p++;

            char *fstype = NULL;
            if (*p && *p != '#' && *p != '\r') {
                fstype = p;
                while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '#') p++;
                *p = '\0';
                if (kstrcmp(fstype, "auto") == 0)
                    fstype = NULL;
            }

            if (dev[0] && mp[0]) {
                if (blk_find(dev)) {
                    vfs_mkdir(mp); /* ok if already exists */
                    if (vfs_mount(dev, mp, fstype) == 0) {
                        kprintf("mounts: %s -> %s (%s)\n",
                                dev, mp, fstype ? fstype : "auto");
                    } else {
                        kprintf("mounts: failed %s -> %s\n", dev, mp);
                    }
                }
            }
        }

        if (!nl)
            break;
        p = nl + 1;
    }
}

static bool load_home_user(char *user_out, size_t cap)
{
    int fd = vfs_open("/home/.crisp_user", O_RDONLY);
    if (fd < 0)
        return false;
    int n = vfs_read(fd, user_out, (uint32_t)(cap - 1));
    vfs_close(fd);
    if (n <= 0)
        return false;
    user_out[n] = '\0';
    while (n > 0 && (user_out[n - 1] == '\n' || user_out[n - 1] == '\r' || user_out[n - 1] == ' '))
        user_out[--n] = '\0';
    return n > 0;
}

static void init_home_and_xdg(void)
{
    if (!vfs_is_mounted("/home")) {
        env_set("HOME_MOUNTED", "0");
        env_set("USER", "the crisp");
        env_set("HOME", "/");
        if (arch_is_68020())
            env_set("PATH", "/bin020:/bin:/apps/bin020:/apps/bin:/usr/bin:/mnt/bin");
        kputs("home:   NOT MOUNTED (attach HD20_the_crisp_home.hda on SCSI ID 2)\n");
        return;
    }

    char user[32];
    if (!load_home_user(user, sizeof(user))) {
        /* Fresh home disk: run standalone /bin/setup CLI tool! */
        char *argv[2] = { "/bin/setup", NULL };
        proc_spawn("/bin/setup", 1, argv, true);
        if (!load_home_user(user, sizeof(user))) {
            kputs("home:   setup skipped; staying in /home\n");
            env_set("HOME_MOUNTED", "1");
            env_set("HOME", "/home");
            vfs_chdir("/home");
            return;
        }
    }

    char home[512], cfg[512], data[512], cache[512], path[512];
    kstrcpy(home, "/home/");
    kstrncpy(home + 6, user, sizeof(home) - 7);
    home[sizeof(home) - 1] = '\0';

    kstrcpy(cfg, home);   kstrcpy(cfg + kstrlen(cfg), "/.config");
    kstrcpy(data, home);  kstrcpy(data + kstrlen(data), "/.local/share");
    kstrcpy(cache, home); kstrcpy(cache + kstrlen(cache), "/.cache");
    kstrcpy(path, home);
    if (arch_is_68020())
        kstrcpy(path + kstrlen(path), "/.local/bin:/bin020:/bin:/apps/bin020:/apps/bin:/usr/bin:/mnt/bin");
    else
        kstrcpy(path + kstrlen(path), "/.local/bin:/bin:/apps/bin:/usr/bin:/mnt/bin");

    env_set("USER",            user);
    env_set("HOME",            home);
    env_set("HOME_MOUNTED",    "1");
    env_set("XDG_CONFIG_HOME", cfg);
    env_set("XDG_DATA_HOME",   data);
    env_set("XDG_CACHE_HOME",  cache);
    env_set("PATH",            path);

    if (vfs_chdir(home) != 0)
        vfs_chdir("/home");
    kprintf("home:   user '%s' -> %s (XDG ready)\n", user, home);
}

static int cfg_line_value(const char *buf, const char *key, char *out, size_t cap)
{
    const char *p = buf;
    size_t klen = kstrlen(key);

    if (!buf || !key || !out || cap == 0)
        return -1;
    out[0] = '\0';
    while (*p) {
        const char *nl = kstrchr(p, '\n');
        const char *line = p;
        size_t n;

        while (*line == ' ' || *line == '\t' || *line == '\r')
            line++;
        if (kstrncmp(line, key, klen) == 0 && line[klen] == '=') {
            const char *v = line + klen + 1;
            n = 0;
            while (v[n] && v[n] != '\n' && v[n] != '\r' && n + 1 < cap) {
                out[n] = v[n];
                n++;
            }
            out[n] = '\0';
            return 0;
        }
        if (!nl)
            break;
        p = nl + 1;
    }
    return -1;
}

static int boot_desktop_wanted(void)
{
    const char *home;
    char path[96];
    char buf[768];
    char val[8];
    int fd, n;
    size_t hlen;

    if (!vfs_is_mounted("/home"))
        return 0;
    home = env_get("HOME");
    if (!home || !home[0] || home[0] != '/')
        return 0;
    hlen = kstrlen(home);
    if (hlen + 22 >= sizeof(path))
        return 0;
    kstrcpy(path, home);
    kstrcpy(path + hlen, "/.config/desktop/prefs");

    fd = vfs_open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    n = vfs_read(fd, buf, sizeof(buf) - 1);
    vfs_close(fd);
    if (n <= 0)
        return 0;
    buf[n] = '\0';
    if (cfg_line_value(buf, "boot_desktop", val, sizeof(val)) != 0)
        return 0;
    return val[0] == '1';
}

static const char *desktop_bin_path(void)
{
    int fd;

    if (arch_is_68020()) {
        fd = vfs_open("/bin020/crisp-desktop", O_RDONLY);
        if (fd >= 0) {
            vfs_close(fd);
            return "/bin020/crisp-desktop";
        }
    }
    return "/bin/crisp-desktop";
}

void kmain(void)
{
    const boot_info_t *bi = (const boot_info_t *)BOOT_INFO_ADDR;

    /* Detect 68020, Radius Accelerator 16 (32 KB SRAM cache), and MC68881 FPU */
    radius_init();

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
#ifdef CRISP_DEBUG
    kputs("  DEBUG build: symbols kept, -Og, CRISP_DEBUG\n");
#endif
    kputs("========================================================\n");

    uint32_t kbytes = (uint32_t)(_kernel_end - _kernel_start);
    uint32_t heap_end = (uint32_t)(uintptr_t)fb.base - 0x4000UL;
    uint32_t heap_size = heap_end - (uint32_t)(uintptr_t)_kernel_end;
    kalloc_init(_kernel_end, heap_size);
    fb_console_attach_back();
    proc_init();
    env_init();

    bool use_adb = (bi->rom_version != MAC_ROM_VER_PLUS);

    kprintf("kernel: %u bytes @ %p | heap: %u KB\n",
            kbytes, _kernel_start, heap_size >> 10);
    if (arch_is_68020()) {
        kprintf("cpu:    MC68020 (I-cache ON%s%s)\n",
                radius_sram_active() ? ", Radius 32KB SRAM ON" : "",
                radius_has_fpu() ? ", MC68881 FPU" : "");
    } else {
        kputs("cpu:    MC68000 (7.83 MHz)\n");
    }

    via_init();
    kbd_init(use_adb);
    kprintf("kbd:    %s (ROM 0x%04x)\n",
            use_adb ? "ADB (Mac SE/Classic)" : "Mac Plus VIA",
            (uint32_t)bi->rom_version);
    gfx_init(&fb);
    mouse_init(use_adb);
    cursor_init();
    snd_init();
    ipc_init();
    ui_kernel_init();
    irq_enable();

    scsi_init();
    floppy_init();
    net_init();
    vfs_init();

    if (vfs_mount("root", "/", "crispfs") == 0)
        kputs("vfs:    mounted the crisp filesystem (crispfs) on /\n");
    else
        kputs("vfs:    warning: no crispfs root partition found\n");

    if (vfs_mount(NULL, "/dev", "devfs") == 0)
        kputs("vfs:    mounted devfs on /dev\n");

    /* Auto-mount disks listed in /etc/mounts (e.g. HD20_the_crisp_home.hda -> /home) */
    mount_from_etc_mounts();

    /* Initialize user home directory & XDG env (runs /bin/setup on fresh home disk) */
    init_home_and_xdg();

    /* Boot-time startup script */
    {
        int rcfd = vfs_open("/etc/rc", O_RDONLY);
        if (rcfd >= 0) {
            vfs_close(rcfd);
            kputs("init:   running /etc/rc\n");
            char *rc_argv[2] = { "/bin/sh", "/etc/rc" };
            proc_spawn("/bin/sh", 2, rc_argv, true);
        }
    }

    if (boot_desktop_wanted()) {
        const char *desk = desktop_bin_path();
        char *desk_argv[1];
        int rc;

        kprintf("init:   starting %s\n", desk);
        desk_argv[0] = (char *)desk;
        rc = proc_spawn(desk, 1, desk_argv, true);
        if (rc < 0)
            kprintf("init: desktop failed (%d); falling back to shell\n", rc);
        else
            kprintf("init: desktop exited (%d); starting shell\n", rc);
    } else {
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

        kputs("\nType 'help' for commands (see /etc/mounts for auto-mounts).\n\n");
    }

    /* PID 0 stays idle/init and respawns the login shell. */
    for (;;) {
        char *sh_argv[1] = { "/bin/sh" };
        int rc = proc_spawn("/bin/sh", 1, sh_argv, true);
        if (rc < 0) {
            kprintf("init: cannot spawn /bin/sh (%d)\n", rc);
            proc_sleep_ticks(60);
        } else {
            kprintf("init: /bin/sh exited (%d); respawning\n", rc);
        }
    }
}

void __attribute__((noreturn)) mach_reboot(void)
{
    preempt_disable();
    vfs_umount_all();
    irq_disable();
    radius_prepare_reset();

    /*
     * On real Macintosh Plus / SE / Classic hardware, executing the 68k
     * `reset` instruction from RAM asserts /RESET, which immediately
     * re-enables the ROM overlay at 0x000000..0x3FFFFF — yanking our own
     * RAM code out from under the CPU before the next instruction fetch.
     *
     * Scan ROM (0x00400000) for Apple's own in-ROM reset trampoline:
     *   4E70            reset
     *   2078 0004       movea.l 0x00000004.w, %a0
     *   4ED0            jmp (%a0)
     * (e.g. 0x00401E40 in Mac SE ROM).
     *
     * Mirror the ROM reset PC into RAM 0x00000004 beforehand so that
     * `movea.l 0x4.w, %a0` reads the right entry point whether ROM overlay
     * stays active (Mac Plus), is cleared by the 0x40xxxx instruction fetch
     * (Mac SE BBU), or is not emulated on `reset` (Snow).
     *
     * If not found, fall back to ROMBase + 0x0A (universal Mac cold-reset
     * entry) without executing `reset` from RAM.
     */
    uint32_t rom_pc = MMIO32(MAC_ROM_BASE + 0x04UL);
    MMIO32(0x00000004UL) = rom_pc;

    uint32_t target = MAC_ROM_BASE + 0x0AUL;
    const volatile uint16_t *rom = (const volatile uint16_t *)MAC_ROM_BASE;
    for (uint32_t i = 0; i < 65532U; i++) {
        if (rom[i]     == 0x4E70U &&
            rom[i + 1] == 0x2078U &&
            rom[i + 2] == 0x0004U &&
            rom[i + 3] == 0x4ED0U) {
            target = MAC_ROM_BASE + (i << 1);
            break;
        }
    }

    __asm__ __volatile__("jmp (%0)" : : "a"(target));
    __builtin_unreachable();
}

void __attribute__((noreturn)) mach_poweroff(void)
{
    static const char serial_msg[] =
        "\r\nthe crisp OS: all disks unmounted. It is now safe to turn off power.\r\n";
    fb_info_t *fb;

    preempt_disable();
    vfs_umount_all();

    cursor_enable(false);
    fb_console_suspend();

    fb = gfx_fb();
    if (fb && fb->base && fb->width && fb->height) {
        int bw = 310, bh = 74;
        int bx = ((int)fb->width - bw) / 2;
        int by = ((int)fb->height - bh) / 2;
        const char *l1 = "It is now safe to turn off";
        const char *l2 = "your Macintosh.";
        gfx_text_req_t req;
        int w1, w2;

        gfx_reset_clip();
        gfx_set_origin(0, 0);
        gfx_fill_rect(0, 0, fb->width, fb->height, GFX_PAT_GRAY);
        gfx_fill_rect(bx, by, bw, bh, GFX_PAT_WHITE);
        gfx_box(bx, by, bw, bh, GFX_BOX_DOUBLE, GFX_PAT_WHITE);

        kmemset(&req, 0, sizeof(req));
        req.font_id = UI_FONT_CHROME;
        req.len = -1;
        req.style = GFX_TEXT_NORMAL;
        req.text = l1;
        w1 = gfx_measure_text_ex(&req);
        req.x = (int16_t)(bx + (bw - w1) / 2);
        req.y = (int16_t)(by + 20);
        gfx_draw_text_ex(&req);

        req.text = l2;
        w2 = gfx_measure_text_ex(&req);
        req.x = (int16_t)(bx + (bw - w2) / 2);
        req.y = (int16_t)(by + 40);
        gfx_draw_text_ex(&req);
        gfx_present_all();
    }

    for (const char *p = serial_msg; *p; p++)
        scc_putc(*p);

    irq_disable();
    for (;;)
        __asm__ __volatile__("stop #0x2700");
}
