/* /bin/mem — the crisp OS coreutil */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "mem")) return 0;
    if (argc < 2) { printf("usage: mem <hexaddr> [len]\n"); return 1; }
    uint32_t addr = (uint32_t)strtoul(argv[1], NULL, 16);
    uint32_t len = (argc >= 3) ? (uint32_t)strtoul(argv[2], NULL, 16) : 64U;
    if (len == 0 || len > 512) len = 64;
    for (uint32_t off = 0; off < len; off += 16) {
        printf("%08x: ", addr + off);
        for (uint32_t i = 0; i < 16; i++) {
            if (off + i < len) printf("%02x ", *(volatile uint8_t *)(uintptr_t)(addr + off + i));
            else printf("   ");
        }
        putchar(' ');
        for (uint32_t i = 0; i < 16 && off + i < len; i++) {
            uint8_t b = *(volatile uint8_t *)(uintptr_t)(addr + off + i);
            putchar((b >= 0x20 && b <= 0x7E) ? (char)b : '.');
        }
        putchar('\n');
    }
    return 0;
}
