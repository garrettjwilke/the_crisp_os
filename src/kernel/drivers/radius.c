/*
 * the crisp kernel — MC68020 & Radius Accelerator 16 driver
 *
 * Uses raw 68020/68881 opcodes for probes so the exact same C source compiles
 * cleanly for both -m68000 and -m68020 builds.
 */
#include "crisp.h"
#include "radius.h"
#include "kstring.h"
#include "kalloc.h"

static bool g_is_020;
static bool g_radius_present;
static bool g_has_fpu;
static bool g_sram_enabled;
static char g_board_name[36];
static char g_rom_date[12];

/* Raw movec %cacr, %d0 (0x4E7A 0x0002) and movec %d0, %cacr (0x4E7B 0x0002) */
static inline uint32_t cacr_read(void)
{
    register uint32_t v __asm__("d0");
    __asm__ __volatile__(".short 0x4E7A, 0x0002" : "=d"(v));
    return v;
}

static inline void cacr_write(uint32_t val)
{
    register uint32_t v __asm__("d0") = val;
    __asm__ __volatile__(".short 0x4E7B, 0x0002" : : "d"(v) : "memory");
}

/* Safe MC68020 probe: attempt movec %cacr catching Illegal Instruction (Vec 4) */
static bool __attribute__((noinline)) probe_68020(void)
{
    volatile uint32_t *vec4 = (volatile uint32_t *)0x00000010UL;
    uint32_t old_vec4 = *vec4;
    int ok = 0;

    __asm__ __volatile__(
        "   move.l  %%sp, %%a1\n"
        "   lea     1f(%%pc), %%a0\n"
        "   move.l  %%a0, (%1)\n"
        "   .short  0x4E7A, 0x0002\n"   /* movec %cacr, %d0 */
        "   moveq   #1, %0\n"
        "   bra.s   2f\n"
        "1: move.l  %%a1, %%sp\n"
        "   moveq   #0, %0\n"
        "2:\n"
        : "=&d"(ok)
        : "a"(vec4)
        : "d0", "a0", "a1", "memory", "cc"
    );

    *vec4 = old_vec4;
    return ok != 0;
}

/* Safe 32-bit read catching Bus Error (Vec 2) */
static bool __attribute__((noinline)) safe_read32(uint32_t addr, uint32_t *out)
{
    volatile uint32_t *vec2 = (volatile uint32_t *)0x00000008UL;
    uint32_t old_vec2 = *vec2;
    uint32_t val = 0;
    int ok = 0;

    __asm__ __volatile__(
        "   move.l  %%sp, %%a1\n"
        "   lea     1f(%%pc), %%a0\n"
        "   move.l  %%a0, (%3)\n"
        "   move.l  (%2), %0\n"
        "   moveq   #1, %1\n"
        "   bra.s   2f\n"
        "1: move.l  %%a1, %%sp\n"
        "   moveq   #0, %1\n"
        "2:\n"
        : "=d"(val), "=d"(ok)
        : "a"(addr), "a"(vec2)
        : "a0", "a1", "memory", "cc"
    );

    *vec2 = old_vec2;
    if (ok)
        *out = val;
    return ok != 0;
}

/* Safe MC68881 FPU probe catching Line-F (Vec 11) and Coprocessor Protocol (Vec 13) */
static bool __attribute__((noinline)) probe_fpu(void)
{
    volatile uint32_t *vec11 = (volatile uint32_t *)0x0000002CUL;
    volatile uint32_t *vec13 = (volatile uint32_t *)0x00000034UL;
    uint32_t old11 = *vec11, old13 = *vec13;
    int found = 0;

    __asm__ __volatile__(
        "   move.l  %%sp, %%a1\n"
        "   lea     1f(%%pc), %%a0\n"
        "   move.l  %%a0, (%1)\n"
        "   move.l  %%a0, (%2)\n"
        "   moveq   #-1, %%d0\n"
        "   .short  0xF200, 0x4000\n"   /* fmove.l %d0, %fp0 */
        "   .short  0xF201, 0x6000\n"   /* fmove.l %fp0, %d1 */
        "   addq.l  #1, %%d1\n"
        "   bne.s   1f\n"
        "   moveq   #1, %0\n"
        "   bra.s   2f\n"
        "1: move.l  %%a1, %%sp\n"
        "   moveq   #0, %0\n"
        "2:\n"
        : "=&d"(found)
        : "a"(vec11), "a"(vec13)
        : "d0", "d1", "a0", "a1", "memory", "cc"
    );

    *vec11 = old11;
    *vec13 = old13;
    return found != 0;
}

static void copy_pstr(char *dst, size_t max, uint32_t addr)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)addr;
    size_t len = p[0];
    if (len >= max) len = max - 1;
    for (size_t i = 0; i < len; i++) {
        uint8_t c = p[1 + i];
        dst[i] = (c >= 0x20 && c <= 0x7E) ? (char)c : ' ';
    }
    while (len > 0 && dst[len - 1] == ' ')
        len--;
    dst[len] = '\0';
}

/* Enable Radius 32 KB external SRAM cache and prime tags via 256 KB read */
static void radius_sram_enable_prime(void)
{
    uint16_t sr = irq_save();
    MMIO8(RADIUS_CACHE_REG) = 0xFF;
    volatile uint32_t *p = (volatile uint32_t *)0x00000000UL;
    for (uint32_t i = 0; i < 65536U; i++)
        (void)p[i];
    g_sram_enabled = true;
    irq_restore(sr);
}

void radius_init(void)
{
    g_is_020 = probe_68020();
    g_radius_present = false;
    g_has_fpu = false;
    g_sram_enabled = false;
    g_board_name[0] = '\0';
    g_rom_date[0] = '\0';

    if (!g_is_020)
        return;

    /* Probe Radius Accelerator 16 ROM at 0xC80000 */
    uint32_t magic = 0, id = 0;
    if (safe_read32(RADIUS_ROM_BASE, &magic) && magic == RADIUS_ROM_MAGIC &&
        safe_read32(RADIUS_ROM_BASE + 8, &id) && (id & RADIUS_ROM_ID_MASK) == RADIUS_ROM_ID_RA) {
        g_radius_present = true;
        const volatile uint8_t *dp = (const volatile uint8_t *)(RADIUS_ROM_BASE + 0x0E);
        for (int i = 0; i < 8; i++)
            g_rom_date[i] = (dp[i] >= 0x20 && dp[i] <= 0x7E) ? (char)dp[i] : ' ';
        g_rom_date[8] = '\0';
        copy_pstr(g_board_name, sizeof(g_board_name), RADIUS_ROM_BASE + 0x36);
    }

    g_has_fpu = probe_fpu();
    if (g_has_fpu) {
        /* Reset FPU to clean NULL state frame after probe_fpu() touched fp0. */
        static const uint32_t fpu_null_frame = 0;
        register const uint32_t *fp __asm__("a0") = &fpu_null_frame;
        __asm__ __volatile__(".short 0xF350" : : "a"(fp) : "memory");
    }

    /* Enable 32 KB external SRAM cache (if Radius board present) + 68020 I-cache */
    if (g_radius_present)
        radius_sram_enable_prime();
    cacr_write(M68020_CACR_E | M68020_CACR_C);
}

void arch_icache_flush(void)
{
    if (!g_is_020)
        return;
    uint32_t v = cacr_read();
    cacr_write(v | M68020_CACR_C);
}

void radius_prepare_reset(void)
{
    if (g_radius_present) {
        (void)MMIO8(RADIUS_CACHE_REG); /* read disables SRAM cache */
        g_sram_enabled = false;
    }
    if (g_is_020)
        cacr_write(M68020_CACR_C);
}

/* The Radius ROM turns both caches off around IWM transfers. Call with
 * interrupts masked. Does nothing on a machine without the board. */
uint32_t radius_cache_suspend(void)
{
    uint32_t state;

    if (!g_radius_present)
        return 0;
    state = cacr_read() & 0xFFU;
    cacr_write(state & ~M68020_CACR_E);
    if (g_sram_enabled) {
        (void)MMIO8(RADIUS_CACHE_REG);
        state |= 0x100U;
    }
    return state | 0x200U;
}

void radius_cache_resume(uint32_t state)
{
    if (!(state & 0x200U))
        return;
    if (state & 0x100U)
        radius_sram_enable_prime();
    cacr_write((state & 0xFFU) | M68020_CACR_C);
}

bool        arch_is_68020(void)     { return g_is_020; }
bool        radius_is_present(void) { return g_radius_present; }
bool        radius_has_fpu(void)    { return g_has_fpu; }
bool        radius_sram_active(void){ return g_sram_enabled; }
const char *radius_board_name(void) { return g_board_name[0] ? g_board_name : "Radius Accelerator 16"; }
const char *radius_rom_date(void)   { return g_rom_date[0] ? g_rom_date : "unknown"; }

/* Tight memory + ALU loop used to compare cache OFF vs ON (in VBL ticks) */
static uint32_t __attribute__((noinline)) bench_hot_loop(volatile uint32_t *buf, uint32_t words)
{
    uint32_t t0 = via_get_ticks();
    uint32_t sum = 0;
    for (int pass = 0; pass < 32; pass++) {
        for (uint32_t i = 0; i < words; i++) {
            buf[i] = i ^ (uint32_t)pass;
            sum += buf[i];
        }
    }
    (void)sum;
    return via_get_ticks() - t0;
}

void radius_run_cache_bench(sys_cache_bench_t *out)
{
    uint32_t *test_buf;
    kmemset(out, 0, sizeof(*out));
    if (!g_is_020)
        return;

    /* 8 KB working set fits inside the 32 KB Radius SRAM cache. */
    test_buf = (uint32_t *)kmalloc(2048U * sizeof(uint32_t));
    if (!test_buf)
        return;

    /* 1. 68020 on-chip I-cache OFF vs ON */
    cacr_write(M68020_CACR_C); /* disable + clear */
    out->icache_off_ticks = bench_hot_loop(test_buf, 2048);

    cacr_write(M68020_CACR_E | M68020_CACR_C); /* enable + clear */
    out->icache_on_ticks = bench_hot_loop(test_buf, 2048);

    /* 2. Radius 32 KB external SRAM cache OFF vs ON + data integrity */
    if (g_radius_present) {
        (void)MMIO8(RADIUS_CACHE_REG); /* disable SRAM */
        g_sram_enabled = false;
        out->sram_off_ticks = bench_hot_loop(test_buf, 2048);

        radius_sram_enable_prime();
        out->sram_on_ticks = bench_hot_loop(test_buf, 2048);

        /* Verify write/read integrity with SRAM cache active */
        bool ok = true;
        for (uint32_t i = 0; i < 2048; i++)
            test_buf[i] = 0xA5000000UL ^ (i * 2654435761UL);
        for (uint32_t i = 0; i < 2048; i++) {
            if (test_buf[i] != (0xA5000000UL ^ (i * 2654435761UL))) {
                ok = false;
                break;
            }
        }
        out->sram_integrity_ok = ok ? 1 : 0;
    }
    kfree(test_buf);
}

void radius_run_fpu_test(sys_fpu_test_t *out)
{
    kmemset(out, 0, sizeof(*out));
    out->fpu_present = g_has_fpu ? 1 : 0;
    if (!g_has_fpu)
        return;

    /* Test 1: 3 * 7 + 4 = 25 using raw MC68881 opcodes
     *   fmove.l %d0, %fp0   (0xF200, 0x4000)
     *   fmul.l  %d1, %fp0   (0xF201, 0x4023)
     *   fadd.l  %d2, %fp0   (0xF202, 0x4022)
     *   fmove.l %fp0, %d0   (0xF200, 0x6000)
     */
    register int32_t d0 __asm__("d0") = 3;
    register int32_t d1 __asm__("d1") = 7;
    register int32_t d2 __asm__("d2") = 4;
    __asm__ __volatile__(
        ".short 0xF200, 0x4000\n\t"
        ".short 0xF201, 0x4023\n\t"
        ".short 0xF202, 0x4022\n\t"
        ".short 0xF200, 0x6000\n\t"
        : "+d"(d0) : "d"(d1), "d"(d2) : "cc"
    );
    out->add_mul_val = d0;
    out->add_mul_ok = (d0 == 25) ? 1 : 0;

    /* Test 2: fsqrt.l #144 -> %fp0 -> 12
     *   fsqrt.l %d0, %fp0   (0xF200, 0x4004)
     *   fmove.l %fp0, %d0   (0xF200, 0x6000)
     */
    d0 = 144;
    __asm__ __volatile__(
        ".short 0xF200, 0x4004\n\t"
        ".short 0xF200, 0x6000\n\t"
        : "+d"(d0) : : "cc"
    );
    out->sqrt_val = d0;
    out->sqrt_ok = (d0 == 12) ? 1 : 0;
}
