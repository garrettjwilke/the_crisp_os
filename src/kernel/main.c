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
#include "inflate.h"
#include "netif.h"
#include "gui.h"
#include "floppy.h"
#include "disk.h"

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
                if (!vfs_is_mounted(mp) && blk_find(dev)) {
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

static bool home_on_root_enabled(void)
{
    int fd = vfs_open("/home/.crisp_home_ready", O_RDONLY);
    if (fd >= 0) {
        vfs_close(fd);
        return true;
    }
    return false;
}

/* Returns true when /home is ready (mounted or unified root) with no user yet. */
static bool init_home_and_xdg(void)
{
    char user[32];
    bool has_home_mount = vfs_is_mounted("/home") || home_on_root_enabled();
    bool has_user = load_home_user(user, sizeof(user));

    if (!has_home_mount && !has_user) {
        env_set("HOME_MOUNTED", "0");
        env_set("USER", "the crisp");
        env_set("HOME", "/");
        if (arch_is_68020())
            env_set("PATH", "/bin020:/bin:/apps/bin020:/apps/bin:/usr/bin:/mnt/bin");
        else
            env_set("PATH", "/bin:/apps/bin:/usr/bin:/mnt/bin");
        kputs("home:   NOT MOUNTED (attach HD50_the_crisp_home.hda on SCSI ID 5)\n");
        return false;
    }

    if (!has_user) {
        /* Fresh home disk: give the GUI setup app a temporary /home env. */
        env_set("HOME_MOUNTED", "1");
        env_set("USER", "");
        env_set("HOME", "/home");
        env_set("XDG_CONFIG_HOME", "/home/.config");
        env_set("XDG_DATA_HOME", "/home/.local/share");
        env_set("XDG_CACHE_HOME", "/home/.cache");
        if (arch_is_68020())
            env_set("PATH", "/bin020:/bin:/apps/bin020:/apps/bin:/usr/bin:/mnt/bin");
        else
            env_set("PATH", "/bin:/apps/bin:/usr/bin:/mnt/bin");
        vfs_chdir("/home");
        return true;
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
    kprintf("home:   user '%s' -> %s (%s)\n", user, home,
            vfs_is_mounted("/home") ? "HD50 dedicated" : "unified rootfs");
    return false;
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
    const char *hm;
    char path[96];
    char buf[768];
    char val[8];
    int fd, n;
    size_t hlen;

    hm = env_get("HOME_MOUNTED");
    if (!hm || hm[0] != '1')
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

    bool quiet_boot = !(bi->magic == BOOT_INFO_MAGIC &&
                        (bi->boot_flags & BOOT_FLAG_VERBOSE));

    if (quiet_boot)
        fb_console_init_quiet(&fb);
    else
        fb_console_init(&fb);

    kputs("========================================================\n");
    kprintf("  the crisp OS %s  |  the crisp kernel (m68k)\n", CRISP_VERSION);
#ifdef CRISP_DEBUG
    kputs("  DEBUG build: symbols kept, -Og, CRISP_DEBUG\n");
#endif
    kputs("========================================================\n");

    uint32_t kbytes = (uint32_t)(_kernel_end - _kernel_start);
    uint32_t heap_end = (uint32_t)(uintptr_t)fb.base - 0x0400UL;
    uint8_t *ramdisk_base = NULL;
    uint32_t ramdisk_size = 0;

    if (bi->magic == BOOT_INFO_MAGIC && bi->ramdisk_addr != 0 && bi->ramdisk_size >= 16U) {
        const uint8_t *rd_src = (const uint8_t *)(uintptr_t)bi->ramdisk_addr;
        uint32_t avail = heap_end - (uint32_t)(uintptr_t)_kernel_end;

        if (rd_src[0] == 'C' && rd_src[1] == 'R' && rd_src[2] == 'D' && rd_src[3] == 'Z') {
            uint32_t uncomp_size = ((uint32_t)rd_src[4] << 24) | ((uint32_t)rd_src[5] << 16) |
                                   ((uint32_t)rd_src[6] << 8)  | (uint32_t)rd_src[7];
            uint32_t comp_size   = ((uint32_t)rd_src[8] << 24) | ((uint32_t)rd_src[9] << 16) |
                                   ((uint32_t)rd_src[10] << 8) | (uint32_t)rd_src[11];
            uint32_t comp_tmp    = ((uint32_t)(uintptr_t)_kernel_end + 4095UL) & ~4095UL;
            uint32_t rd_dst      = (heap_end - uncomp_size) & ~511UL;

            if (uncomp_size >= 512U && uncomp_size < avail &&
                comp_size > 0 && 16U + comp_size <= bi->ramdisk_size &&
                comp_tmp + comp_size <= rd_dst) {
                size_t out_len = 0;
                kprintf("ramdisk: decompressing %u KB -> %u KB...\n",
                        comp_size >> 10, uncomp_size >> 10);
                kmemmove((void *)(uintptr_t)comp_tmp, rd_src + 16, comp_size);
                if (k_inflate((const uint8_t *)(uintptr_t)comp_tmp, comp_size,
                              (uint8_t *)(uintptr_t)rd_dst, uncomp_size, &out_len) == 0 &&
                    out_len == uncomp_size) {
                    ramdisk_base = (uint8_t *)(uintptr_t)rd_dst;
                    ramdisk_size = uncomp_size;
                    heap_end = rd_dst;
                } else {
                    kputs("ramdisk: decompression FAILED!\n");
                }
            }
        } else if (bi->ramdisk_size < avail) {
            uint32_t rd_dst = (heap_end - bi->ramdisk_size) & ~511UL;
            if (rd_dst > (uint32_t)(uintptr_t)_kernel_end + 0x40000UL) {
                kmemmove((void *)(uintptr_t)rd_dst, rd_src, bi->ramdisk_size);
                ramdisk_base = (uint8_t *)(uintptr_t)rd_dst;
                ramdisk_size = bi->ramdisk_size;
                heap_end = rd_dst;
            }
        }
    }

    uint32_t heap_size = heap_end - (uint32_t)(uintptr_t)_kernel_end;
    kalloc_init(_kernel_end, heap_size);
    fb_console_attach_back();
    proc_init();
    env_init();

    /* Draw the quiet boot loading screen as early as possible (before VIA/ADB) */
    gfx_init(&fb);
    boot_splash_begin(quiet_boot);
    boot_splash_step(15, "Starting hardware...");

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
    mouse_init(use_adb);
    cursor_init();
    snd_init();
    ipc_init();
    ui_kernel_init();
    irq_enable();

    boot_splash_step(30, "Scanning SCSI bus...");
    scsi_init();
    if (ramdisk_base && ramdisk_size >= 512U) {
        if (blk_register_ramdisk("root", ramdisk_base, ramdisk_size / 512U) == 0) {
            kprintf("ramdisk: /dev/root (%u KB in RAM @ %p)\n",
                    ramdisk_size >> 10, ramdisk_base);
        }
    }
    boot_splash_step(45, "Initializing devices...");
    floppy_init();
    net_init();
    boot_splash_step(60, "Mounting root filesystem...");
    kbd_late_probe();
    vfs_init();

    if (vfs_mount("root", "/", "crispfs") == 0)
        kputs("vfs:    mounted the crisp filesystem (crispfs) on /\n");
    else
        kputs("vfs:    warning: no crispfs root partition found\n");

    if (vfs_mount(NULL, "/dev", "devfs") == 0)
        kputs("vfs:    mounted devfs on /dev\n");

    /* Multi-OS graphical boot picker (skipped on floppy ramdisk boots) */
    if (!ramdisk_base) {
        int bfd = vfs_open("/bin/crisp-boot", O_RDONLY);
        if (bfd >= 0) {
            char *bargv[2] = { "/bin/crisp-boot", NULL };
            vfs_close(bfd);
            proc_spawn("/bin/crisp-boot", 1, bargv, true);
        }
    }

    /* Auto-mount disks listed in /etc/mounts (e.g. HD40_the_crisp_home.hda -> /home) */
    boot_splash_step(75, "Mounting disks...");
    mount_from_etc_mounts();
    vfs_mkdir("/media");
    disk_automount_fixed();

    /* Initialize user home directory & XDG env. A fresh home disk gets the
     * graphical first-boot username prompt before we continue to the session. */
    if (init_home_and_xdg()) {
        char *guargv[2] = { "/bin/crisp-setup", NULL };
        int grc = proc_spawn("/bin/crisp-setup", 1, guargv, true);
        if (grc < 0 || init_home_and_xdg()) {
            char *clargv[2] = { "/bin/setup", NULL };
            boot_splash_end();
            proc_spawn("/bin/setup", 1, clargv, true);
            (void)init_home_and_xdg();
        }
    }

    /* Boot-time startup script */
    {
        int rcfd = vfs_open("/etc/rc", O_RDONLY);
        if (rcfd >= 0) {
            vfs_close(rcfd);
            boot_splash_step(88, "Running startup script...");
            kputs("init:   running /etc/rc\n");
            char *rc_argv[2] = { "/bin/sh", "/etc/rc" };
            proc_spawn("/bin/sh", 2, rc_argv, true);
        }
    }

    if (boot_desktop_wanted()) {
        const char *desk = desktop_bin_path();
        char *desk_argv[1];
        int rc;

        boot_splash_step(100, "Starting desktop...");
        boot_splash_handoff();
        kprintf("init:   starting %s\n", desk);
        desk_argv[0] = (char *)desk;
        rc = proc_spawn(desk, 1, desk_argv, true);
        if (fb_console_is_suspended())
            fb_console_resume();
        if (rc < 0)
            kprintf("init: desktop failed (%d); falling back to shell\n", rc);
        else
            kprintf("init: desktop exited (%d); starting shell\n", rc);
    } else {
        boot_splash_end();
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
