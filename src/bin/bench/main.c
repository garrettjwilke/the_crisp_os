/*
 * /bin/bench — 68k CPU, RAM, ASM string/mem, snprintf, TRAP #1 & crispfs benchmark
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <fcntl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    printf("the crisp 68k benchmark (pid=%d)...\n", getpid());

    /* 1. Integer loop */
    uint32_t t0 = get_ticks();
    volatile uint32_t acc = 0;
    for (uint32_t i = 0; i < 100000U; i++)
        acc += i;
    uint32_t dt_cpu = get_ticks() - t0;

    /* 2. 64 KB alloc + write */
    uint32_t t1 = get_ticks();
    uint8_t *buf = (uint8_t *)malloc(65536U);
    if (buf) {
        uint32_t *wbuf = (uint32_t *)buf;
        for (uint32_t i = 0; i < 16384U; i++)
            wbuf[i] = i;
    }
    uint32_t dt_mem = get_ticks() - t1;

    /* 3. memcpy / memset / memmove / memcmp */
    uint32_t dt_mc = 0, dt_ms = 0, dt_mm = 0, dt_cmp = 0, dt_small = 0;
    if (buf) {
        uint8_t *a = buf;
        uint8_t *b = buf + 32768U;

        uint32_t ts = get_ticks();
        for (int i = 0; i < 64; i++)
            memset(a, 0xA5, 32768U);
        dt_ms = get_ticks() - ts;

        ts = get_ticks();
        for (int i = 0; i < 64; i++)
            memcpy(b, a, 32768U);
        dt_mc = get_ticks() - ts;

        ts = get_ticks();
        for (int i = 0; i < 64; i++)
            memmove(a + 4, a, 32760U);
        dt_mm = get_ticks() - ts;

        ts = get_ticks();
        volatile int cmp_sum = 0;
        for (int i = 0; i < 64; i++)
            cmp_sum += memcmp(a, b, 32768U);
        dt_cmp = get_ticks() - ts;

        ts = get_ticks();
        for (int i = 0; i < 20000; i++)
            memcpy(b + (i & 14), a + (i & 14), 16U);
        dt_small = get_ticks() - ts;
    }

    /* 4. snprintf decimal & hex formatting */
    uint32_t t_fmt = get_ticks();
    char tmp[64];
    for (uint32_t i = 0; i < 2000U; i++)
        snprintf(tmp, sizeof(tmp), "%u %d %x", i * 12345U, -(int)i, i * 0x123U);
    uint32_t dt_fmt = get_ticks() - t_fmt;

    /* 5. TRAP #1 dispatch throughput */
    uint32_t t_trap = get_ticks();
    volatile int vsum = 0;
    for (int i = 0; i < 20000; i++)
        vsum += crisp_api_version();
    uint32_t dt_trap = get_ticks() - t_trap;

    /* 6. crispfs 32 KB write + read + unlink */
    uint32_t dt_fwr = 0, dt_frd = 0;
    if (buf) {
        int fd;
        uint32_t tf = get_ticks();
        fd = open("/tmp/.bench_io", O_CREAT | O_WRONLY | O_TRUNC, 0644);
        if (fd >= 0) {
            write(fd, buf, 32768U);
            close(fd);
        }
        dt_fwr = get_ticks() - tf;

        tf = get_ticks();
        fd = open("/tmp/.bench_io", O_RDONLY, 0);
        if (fd >= 0) {
            read(fd, buf + 32768U, 32768U);
            close(fd);
        }
        dt_frd = get_ticks() - tf;
        unlink("/tmp/.bench_io");
        free(buf);
    }

    printf("  100k int loop:   %u ticks\n", dt_cpu);
    printf("  64KB alloc+wr:   %u ticks\n", dt_mem);
    printf("  memset 64x32KB:  %u ticks\n", dt_ms);
    printf("  memcpy 64x32KB:  %u ticks\n", dt_mc);
    printf("  memmove 64x32KB: %u ticks\n", dt_mm);
    printf("  memcmp 64x32KB:  %u ticks\n", dt_cmp);
    printf("  memcpy 20kx16B:  %u ticks\n", dt_small);
    printf("  snprintf 2000x:  %u ticks\n", dt_fmt);
    printf("  TRAP#1 20000x:   %u ticks\n", dt_trap);
    printf("  crispfs 32KB wr: %u ticks\n", dt_fwr);
    printf("  crispfs 32KB rd: %u ticks\n", dt_frd);
    return 0;
}
