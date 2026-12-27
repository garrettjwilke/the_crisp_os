/* /bin/hexdump — the crisp OS coreutil */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "hexdump")) return 0;
    if (argc < 2) { printf("usage: hexdump <file> [bytes]\n"); return 1; }
    unsigned limit = (argc >= 3) ? (unsigned)atoi(argv[2]) : 128U;
    int fd = open(argv[1], O_RDONLY);
    if (fd < 0) { printf("hexdump: %s: not found\n", argv[1]); return 1; }
    unsigned char data[512];
    unsigned len = 0;
    while (len < sizeof(data) && len < limit) {
        ssize_t n = read(fd, data + len, 1);
        if (n <= 0) break;
        len++;
    }
    close(fd);
    if (len > limit) len = limit;
    for (unsigned off = 0; off < len; off += 16) {
        printf("%04x: ", off);
        for (unsigned i = 0; i < 16; i++) {
            if (off + i < len) printf("%02x ", data[off + i]);
            else printf("   ");
        }
        putchar(' ');
        for (unsigned i = 0; i < 16 && off + i < len; i++) {
            unsigned char b = data[off + i];
            putchar((b >= 0x20 && b <= 0x7E) ? (char)b : '.');
        }
        putchar('\n');
    }
    return 0;
}
