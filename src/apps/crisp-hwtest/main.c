/*
 * /bin/crisp-hwtest — the crisp OS hardware, cache, FPU, memory & scheduler test suite
 *
 * Adapts to detected hardware (MC68000, MC68020, Radius Accelerator 16, MC68881 FPU)
 * and writes a detailed PASS/FAIL/SKIP report to ~/crisp-hwtest.log for real-hardware
 * verification.
 */
#include <crisp_user.h>
#include <crisp_tty.h>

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

    char choice[16];
    for (;;) {
        fputs("\n\x1b[7m the crisp-hwtest ", stdout);
        printf("(%s%s%s) ",
               hw.is_68020 ? "MC68020" : "MC68000",
               hw.radius_present ? " + Radius 16" : "",
               hw.has_fpu ? " + 68881" : "");
        fputs("\x1b[0m\n", stdout);
        puts("  1) Run ALL tests & save log to ~/crisp-hwtest.log");
        puts("  2) CPU, ROM & Radius hardware detection");
        puts("  3) 68020 I-Cache & Radius 32 KB SRAM cache test");
        puts("  4) MC68881 FPU hardware test");
        puts("  5) Memory allocator, slabs & zero-leak test");
        puts("  6) Preemptive scheduler, 60Hz timer & spawn test");
        puts("  7) SCSI & crispfs read/write test");
        puts("  8) View saved ~/crisp-hwtest.log");
        puts("  0) Quit");

        if (crisp_readline("select [0-8]: ", choice, sizeof(choice), NULL) < 0)
            break;

        if (choice[0] == '0' || choice[0] == 'q') break;
        else if (choice[0] == '1') run_all_tests();
        else if (choice[0] == '2') { g_log = NULL; test_hw_detect(&hw); }
        else if (choice[0] == '3') { g_log = NULL; test_caches(&hw); }
        else if (choice[0] == '4') { g_log = NULL; test_fpu(&hw); }
        else if (choice[0] == '5') { g_log = NULL; test_memory(); }
        else if (choice[0] == '6') { g_log = NULL; test_scheduler(); }
        else if (choice[0] == '7') { g_log = NULL; test_storage(); }
        else if (choice[0] == '8') view_log();
    }
    return 0;
}
