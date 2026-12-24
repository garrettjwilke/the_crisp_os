/*
 * /bin/crisp-hwtest — the crisp OS hardware, cache, FPU, memory & scheduler test suite
 *
 * Adapts to detected hardware (MC68000, MC68020, Radius Accelerator 16, MC68881 FPU)
 * and writes a detailed PASS/FAIL/SKIP report to ~/crisp-hwtest.log for real-hardware
 * verification.
 */
#include <crisp_user.h>

extern int32_t sys_call1(uint32_t num, uint32_t a1);

static FILE *g_log;
static char  g_log_path[128];
static int   g_pass, g_fail, g_skip;

static void log_open(void)
{
    const char *hm = getenv("HOME_MOUNTED");
    int home_ok = (hm && strcmp(hm, "1") == 0);
    const char *home = home_ok ? getenv("HOME") : NULL;
    if (home_ok && home && home[0])
        snprintf(g_log_path, sizeof(g_log_path), "%s/crisp-hwtest.log", home);
    else
        strcpy(g_log_path, "/tmp/crisp-hwtest.log");

    g_log = fopen(g_log_path, "w");
    g_pass = g_fail = g_skip = 0;
}

static void log_close(void)
{
    if (g_log) {
        fclose(g_log);
        g_log = NULL;
    }
}

static void log_line(const char *s)
{
    puts(s);
    if (g_log) {
        fputs(s, g_log);
        fputc('\n', g_log);
    }
}

static void log_result(const char *status, const char *name, const char *detail)
{
    char line[160];
    snprintf(line, sizeof(line), "[%s] %-22s %s", status, name, detail ? detail : "");
    log_line(line);
    if (strcmp(status, "PASS") == 0) g_pass++;
    else if (strcmp(status, "FAIL") == 0) g_fail++;
    else g_skip++;
}

/* ---- Test 1: CPU & Hardware Detection ---- */
static void test_hw_detect(sys_hwinfo_t *hw)
{
    char buf[96];
    if (sys_call1(SYS_HWINFO, (uint32_t)(uintptr_t)hw) != 0) {
        log_result("FAIL", "SYS_HWINFO", "syscall failed");
        return;
    }
    snprintf(buf, sizeof(buf), "%s, ROM 0x%04x, %u KB RAM",
             hw->is_68020 ? "MC68020" : "MC68000",
             (uint32_t)hw->rom_version, hw->memtop >> 10);
    log_result("PASS", "CPU & ROM Detect", buf);

    if (hw->radius_present) {
        snprintf(buf, sizeof(buf), "%s (ROM %s, 32KB SRAM %s)",
                 hw->board_name, hw->rom_date, hw->sram_active ? "ON" : "OFF");
        log_result("PASS", "Radius Accel 16", buf);
    } else if (hw->is_68020) {
        log_result("SKIP", "Radius Accel 16", "68020 active, no Radius ROM at 0xC80000");
    } else {
        log_result("SKIP", "Radius Accel 16", "running on stock MC68000");
    }
}

/* ---- Test 2: 68020 I-Cache & Radius 32 KB External SRAM Cache ---- */
static void test_caches(const sys_hwinfo_t *hw)
{
    if (!hw->is_68020) {
        log_result("SKIP", "68020 I-Cache", "requires MC68020");
        log_result("SKIP", "Radius 32KB SRAM", "requires Radius Accelerator 16");
        return;
    }

    sys_cache_bench_t cb;
    if (sys_call1(SYS_CACHE_BENCH, (uint32_t)(uintptr_t)&cb) != 0) {
        log_result("FAIL", "Cache Bench", "SYS_CACHE_BENCH failed");
        return;
    }

    char buf[96];
    snprintf(buf, sizeof(buf), "OFF=%u ticks, ON=%u ticks",
             cb.icache_off_ticks, cb.icache_on_ticks);
    log_result(cb.icache_on_ticks <= cb.icache_off_ticks ? "PASS" : "FAIL",
               "68020 I-Cache", buf);

    if (hw->radius_present) {
        snprintf(buf, sizeof(buf), "OFF=%u ticks, ON=%u ticks, integrity=%s",
                 cb.sram_off_ticks, cb.sram_on_ticks,
                 cb.sram_integrity_ok ? "OK" : "BAD");
        log_result((cb.sram_integrity_ok && cb.sram_on_ticks <= cb.sram_off_ticks) ? "PASS" : "FAIL",
                   "Radius 32KB SRAM", buf);
    } else {
        log_result("SKIP", "Radius 32KB SRAM", "no Radius board detected");
    }
}

/* ---- Test 3: MC68881 FPU Hardware Test ---- */
static void test_fpu(const sys_hwinfo_t *hw)
{
    if (!hw->has_fpu) {
        log_result("SKIP", "MC68881 FPU", "no FPU detected");
        return;
    }
    sys_fpu_test_t ft;
    if (sys_call1(SYS_FPU_TEST, (uint32_t)(uintptr_t)&ft) != 0 || !ft.fpu_present) {
        log_result("FAIL", "MC68881 FPU", "SYS_FPU_TEST failed");
        return;
    }
    char buf[96];
    snprintf(buf, sizeof(buf), "3*7+4=%d (%s), sqrt(144)=%d (%s)",
             ft.add_mul_val, ft.add_mul_ok ? "ok" : "ERR",
             ft.sqrt_val, ft.sqrt_ok ? "ok" : "ERR");
    log_result((ft.add_mul_ok && ft.sqrt_ok) ? "PASS" : "FAIL", "MC68881 FPU", buf);
}

/* ---- Test 4: Memory Allocator, Slabs & Zero-Leak Test ---- */
static void test_memory(void)
{
    sys_meminfo_t before, after;
    meminfo(&before);

    /* 1. Slab pool stress: 32 x 48-byte + 16 x 96-byte allocations */
    void *ptrs[48];
    int slab_ok = 1;
    for (int i = 0; i < 32; i++) {
        ptrs[i] = malloc(48);
        if (!ptrs[i]) { slab_ok = 0; break; }
        memset(ptrs[i], i + 1, 48);
    }
    for (int i = 32; i < 48; i++) {
        ptrs[i] = malloc(96);
        if (!ptrs[i]) { slab_ok = 0; break; }
        memset(ptrs[i], i + 1, 96);
    }
    for (int i = 0; i < 48; i++) {
        if (ptrs[i]) {
            uint8_t *p = (uint8_t *)ptrs[i];
            if (p[0] != (uint8_t)(i + 1) || p[47] != (uint8_t)(i + 1))
                slab_ok = 0;
            free(ptrs[i]);
        }
    }
    log_result(slab_ok ? "PASS" : "FAIL", "Slab Allocator", "32x48B + 16x96B pattern OK");

    /* 2. Large heap 64 KB pattern test + leak check */
    uint32_t *big = (uint32_t *)malloc(65536U);
    int big_ok = (big != NULL);
    if (big) {
        for (uint32_t i = 0; i < 16384U; i++)
            big[i] = 0x5A000000UL ^ i;
        for (uint32_t i = 0; i < 16384U; i++) {
            if (big[i] != (0x5A000000UL ^ i)) { big_ok = 0; break; }
        }
        free(big);
    }
    meminfo(&after);
    int no_leak = (before.free_bytes == after.free_bytes);
    char buf[96];
    snprintf(buf, sizeof(buf), "64KB=%s, free before=%uKB after=%uKB",
             big_ok ? "OK" : "ERR", before.free_bytes >> 10, after.free_bytes >> 10);
    log_result((big_ok && no_leak) ? "PASS" : "FAIL", "Heap & Zero-Leak", buf);
}

/* ---- Test 5: Preemptive Scheduler, Timer & Child Spawn ---- */
static void test_scheduler(void)
{
    uint32_t t0 = get_ticks();
    sleep_ticks(12); /* ~200 ms at 60 Hz */
    uint32_t dt = get_ticks() - t0;
    char buf[96];
    snprintf(buf, sizeof(buf), "sleep(12) elapsed %u ticks", dt);
    log_result((dt >= 11 && dt <= 20) ? "PASS" : "FAIL", "VIA 60Hz Sleep", buf);

    /* Spawn child process and verify exit + zero leaked RAM */
    sys_meminfo_t m0, m1;
    meminfo(&m0);
    char *cargv[2] = { "free", NULL };
    int rc = crisp_spawnp("free", 1, cargv, 1);
    meminfo(&m1);
    snprintf(buf, sizeof(buf), "spawn(free) rc=%d, free delta=%dB",
             rc, (int32_t)(m1.free_bytes - m0.free_bytes));
    log_result((rc == 0 && m0.free_bytes == m1.free_bytes) ? "PASS" : "FAIL",
               "Spawn & PID Reclaim", buf);
}

/* ---- Test 6: SCSI & crispfs Read/Write Integrity ---- */
static void test_storage(void)
{
    const char *tf = "/tmp/.hwtest.dat";
    const char *msg = "the crisp hardware test 0123456789ABCDEF\n";
    FILE *fp = fopen(tf, "w");
    if (!fp) {
        log_result("FAIL", "SCSI / crispfs R/W", "cannot create /tmp/.hwtest.dat");
        return;
    }
    fputs(msg, fp);
    fclose(fp);

    char rbuf[64];
    memset(rbuf, 0, sizeof(rbuf));
    fp = fopen(tf, "r");
    if (!fp) {
        log_result("FAIL", "SCSI / crispfs R/W", "cannot reopen /tmp/.hwtest.dat");
        return;
    }
    fgets(rbuf, sizeof(rbuf), fp);
    fclose(fp);
    unlink(tf);

    int ok = (strcmp(rbuf, msg) == 0);
    log_result(ok ? "PASS" : "FAIL", "SCSI / crispfs R/W", ok ? "write/read/unlink verified" : "data mismatch");
}

/* ---- Test 7: DaynaPORT / DHCP / ICMP / DNS / TCP / Wi-Fi ---- */
static uint16_t hw_icmp_cksum(const uint8_t *p, int len)
{
    uint32_t sum = 0;
    while (len > 1) {
        sum += ((uint16_t)p[0] << 8) | p[1];
        p += 2;
        len -= 2;
    }
    if (len)
        sum += (uint16_t)p[0] << 8;
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

static int hw_ping(uint32_t dst)
{
    int fd = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
    if (fd < 0)
        return -1;
    uint8_t pkt[16];
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 8;
    pkt[5] = 1;
    pkt[7] = 1;
    uint16_t c = hw_icmp_cksum(pkt, 16);
    pkt[2] = (uint8_t)(c >> 8);
    pkt[3] = (uint8_t)c;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = dst;
    if (sendto(fd, pkt, 16, 0, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        close(fd);
        return -1;
    }
    int ok = -1;
    if (sock_poll(fd, 120) > 0) {
        uint8_t rx[128];
        int n = recvfrom(fd, rx, sizeof(rx), 0, NULL, NULL);
        if (n >= 8 && rx[0] == 0)
            ok = 0;
    }
    close(fd);
    return ok;
}

static void test_network(void)
{
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    if (net_info(&inf) != 0 || !inf.present) {
        log_result("SKIP", "DaynaPORT probe", "no SCSI/Link adapter");
        log_result("SKIP", "Link / DHCP", "no adapter");
        log_result("SKIP", "ICMP ping gateway", "no adapter");
        log_result("SKIP", "DNS lookup", "no adapter");
        log_result("SKIP", "TCP connect", "no adapter");
        log_result("SKIP", "BlueSCSI Wi-Fi", "no adapter");
        return;
    }

    char buf[96];
    snprintf(buf, sizeof(buf), "ID %u MAC %02x:%02x:%02x:%02x:%02x:%02x",
             inf.scsi_id, inf.mac[0], inf.mac[1], inf.mac[2],
             inf.mac[3], inf.mac[4], inf.mac[5]);
    log_result("PASS", "DaynaPORT probe", buf);

    if (inf.ip == 0) {
        char iface[128], method[16], address[32], netmask[32], gateway[32], dns[32];
        crisp_config_path("network/interfaces", iface, sizeof(iface));
        method[0] = '\0';
        crisp_config_get(iface, "method", method, sizeof(method));
        if (method[0] && strcmp(method, "static") == 0) {
            sys_netif_cfg_t cfg;
            memset(&cfg, 0, sizeof(cfg));
            cfg.up = 1;
            crisp_config_get(iface, "address", address, sizeof(address));
            crisp_config_get(iface, "netmask", netmask, sizeof(netmask));
            crisp_config_get(iface, "gateway", gateway, sizeof(gateway));
            crisp_config_get(iface, "dns", dns, sizeof(dns));
            net_parse_ip(address, &cfg.ip);
            net_parse_ip(netmask[0] ? netmask : "255.255.255.0", &cfg.netmask);
            net_parse_ip(gateway, &cfg.gateway);
            net_parse_ip(dns[0] ? dns : gateway, &cfg.dns);
            if (net_cfg(&cfg) != 0) {
                log_result("FAIL", "Link / DHCP", "static config failed");
                log_result("SKIP", "ICMP ping gateway", "no address");
                log_result("SKIP", "DNS lookup", "no address");
                log_result("SKIP", "TCP connect", "no address");
                goto wifi;
            }
        } else if (net_dhcp_start() != 0 || net_dhcp_wait(300) != 0) {
            log_result("FAIL", "Link / DHCP", "DHCP did not bind");
            log_result("SKIP", "ICMP ping gateway", "no address");
            log_result("SKIP", "DNS lookup", "no address");
            log_result("SKIP", "TCP connect", "no address");
            goto wifi;
        }
        net_info(&inf);
    }
    char ip[16], gw[16];
    net_format_ip(inf.ip, ip, sizeof(ip));
    net_format_ip(inf.gateway, gw, sizeof(gw));
    snprintf(buf, sizeof(buf), "up inet %s gw %s", ip, gw);
    log_result(inf.ip ? "PASS" : "FAIL", "Link / DHCP", buf);

    uint32_t ping_dst = inf.gateway ? inf.gateway : 0x0A000001UL;
    if (hw_ping(ping_dst) == 0) {
        net_format_ip(ping_dst, gw, sizeof(gw));
        snprintf(buf, sizeof(buf), "echo reply from %s", gw);
        log_result("PASS", "ICMP ping gateway", buf);
    } else {
        log_result("FAIL", "ICMP ping gateway", "no echo reply");
    }

    uint32_t dip = 0;
    if (net_dns("example.com", &dip) == 0) {
        char sip[16];
        net_format_ip(dip, sip, sizeof(sip));
        snprintf(buf, sizeof(buf), "example.com -> %s", sip);
        log_result("PASS", "DNS lookup", buf);

        int fd = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = 80;
        sa.sin_addr.s_addr = dip;
        if (fd >= 0 && connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0) {
            log_result("PASS", "TCP connect", "example.com:80");
            close(fd);
        } else {
            if (fd >= 0) close(fd);
            log_result("FAIL", "TCP connect", "example.com:80 failed");
        }
    } else {
        log_result("FAIL", "DNS lookup", "example.com failed");
        log_result("SKIP", "TCP connect", "DNS failed");
    }

wifi:
    if (!inf.wifi) {
        log_result("SKIP", "BlueSCSI Wi-Fi", "no Wi-Fi radio (Snow)");
        return;
    }
    sys_wifi_ap_t w;
    memset(&w, 0, sizeof(w));
    if (net_wifi_info(&w) == 0 && w.ssid[0]) {
        snprintf(buf, sizeof(buf), "associated '%s' rssi %d", w.ssid, w.rssi);
        log_result("PASS", "BlueSCSI Wi-Fi", buf);
    } else {
        log_result("FAIL", "BlueSCSI Wi-Fi", "not associated (net wifi join)");
    }
}

static void run_all_tests(void)
{
    sys_hwinfo_t hw;
    memset(&hw, 0, sizeof(hw));

    log_open();
    log_line("=== the crisp OS hardware test report ===");
    test_hw_detect(&hw);
    test_caches(&hw);
    test_fpu(&hw);
    test_memory();
    test_scheduler();
    test_storage();
    test_network();

    char summary[96];
    snprintf(summary, sizeof(summary),
             "=== Done: %d PASS, %d FAIL, %d SKIP ===", g_pass, g_fail, g_skip);
    log_line(summary);
    log_close();
    printf("Saved detailed log to: %s\n", g_log_path);
}

static void view_log(void)
{
    const char *hm = getenv("HOME_MOUNTED");
    const char *home = getenv("HOME");
    char path[128];
    if (hm && strcmp(hm, "1") == 0 && home && home[0])
        snprintf(path, sizeof(path), "%s/crisp-hwtest.log", home);
    else
        strcpy(path, "/tmp/crisp-hwtest.log");

    FILE *fp = fopen(path, "r");
    if (!fp) {
        printf("No log found yet at %s (run tests first).\n", path);
        return;
    }
    printf("\n--- %s ---\n", path);
    char line[160];
    while (fgets(line, sizeof(line), fp))
        fputs(line, stdout);
    fclose(fp);
}

int main(int argc, char **argv)
{
    if (argc >= 2 && (strcmp(argv[1], "--all") == 0 || strcmp(argv[1], "-a") == 0)) {
        run_all_tests();
        return g_fail ? 1 : 0;
    }

    sys_hwinfo_t hw;
    memset(&hw, 0, sizeof(hw));
    sys_call1(SYS_HWINFO, (uint32_t)(uintptr_t)&hw);

    char sub[48];
    snprintf(sub, sizeof(sub), "%s%s%s",
             hw.is_68020 ? "MC68020" : "MC68000",
             hw.radius_present ? " + Radius 16" : "",
             hw.has_fpu ? " + 68881" : "");

    tui_item_t items[10];
    tui_item_set(&items[0], "Run ALL tests", "save ~/crisp-hwtest.log", 1);
    tui_item_set(&items[1], "CPU, ROM & Radius", NULL, 1);
    tui_item_set(&items[2], "68020 I-Cache & SRAM", NULL, 1);
    tui_item_set(&items[3], "MC68881 FPU", NULL, 1);
    tui_item_set(&items[4], "Memory allocator", NULL, 1);
    tui_item_set(&items[5], "Scheduler & spawn", NULL, 1);
    tui_item_set(&items[6], "SCSI & crispfs", NULL, 1);
    tui_item_set(&items[7], "DaynaPORT networking", NULL, 1);
    tui_item_set(&items[8], "View saved log", NULL, 1);
    tui_item_set(&items[9], "Quit", NULL, 1);

    int sel = 0;
    tui_init();
    for (;;) {
        sel = tui_menu("crisp-hwtest", sub, items, 10, sel < 0 ? 0 : sel);
        if (sel < 0 || sel == 9)
            break;
        tui_shutdown();
        if (sel == 0) run_all_tests();
        else if (sel == 1) { g_log = NULL; test_hw_detect(&hw); }
        else if (sel == 2) { g_log = NULL; test_caches(&hw); }
        else if (sel == 3) { g_log = NULL; test_fpu(&hw); }
        else if (sel == 4) { g_log = NULL; test_memory(); }
        else if (sel == 5) { g_log = NULL; test_scheduler(); }
        else if (sel == 6) { g_log = NULL; test_storage(); }
        else if (sel == 7) { g_log = NULL; test_network(); }
        else if (sel == 8) view_log();
        {
            char wait[8];
            crisp_readline("Press Enter to return to the menu...", wait, sizeof(wait), NULL);
        }
        tui_init();
    }
    tui_shutdown();
    return 0;
}
