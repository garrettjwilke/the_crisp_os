/*
 * /bin/bench — quick 68k CPU & RAM throughput benchmark (standalone CRX1)
 */
#include "../libc/crisp_user.h"

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    puts("the crisp 68k benchmark (pid=");
    printf("%d)...\n", getpid());

    /* Integer loop benchmark */
    uint32_t t0 = get_ticks();
    volatile uint32_t acc = 0;
    for (uint32_t i = 0; i < 100000U; i++)
        acc += i;
    uint32_t dt_cpu = get_ticks() - t0;

    /* 64 KB heap alloc + fill benchmark */
    uint32_t t1 = get_ticks();
    uint32_t *buf = (uint32_t *)malloc(65536U);
    if (buf) {
        for (uint32_t i = 0; i < 16384U; i++)
            buf[i] = i;
        free(buf);
    }
    uint32_t dt_mem = get_ticks() - t1;

    printf("  100k int loop: %u VBL ticks\n", dt_cpu);
    printf("  64KB alloc+wr: %u VBL ticks\n", dt_mem);
    return 0;
}
