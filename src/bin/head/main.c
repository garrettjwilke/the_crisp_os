/* /bin/head — the crisp OS coreutil */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "head")) return 0;
    unsigned max_lines = 10;
    const char *file = NULL;
    if (argc == 2) {
        if (argv[1][0] >= '0' && argv[1][0] <= '9') max_lines = (unsigned)atoi(argv[1]);
        else file = argv[1];
    } else if (argc >= 3) {
        max_lines = (unsigned)atoi(argv[1]);
        file = argv[2];
    }
    int fd = STDIN_FILENO;
    if (file) {
        fd = open(file, O_RDONLY);
        if (fd < 0) { printf("head: %s: not found\n", file); return 1; }
    }
    unsigned lines = 0;
    char c;
    while (lines < max_lines && read(fd, &c, 1) == 1) {
        putchar(c);
        if (c == '\n') lines++;
    }
    if (fd != STDIN_FILENO) close(fd);
    return 0;
}
