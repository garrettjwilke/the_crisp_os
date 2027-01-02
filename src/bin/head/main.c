/* /bin/head — the crisp OS coreutil */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "head")) return 0;
    unsigned max_lines = 10;
    const char *file = NULL;
    int i = 1;
    if (i < argc && strcmp(argv[i], "-n") == 0 && i + 1 < argc) {
        max_lines = (unsigned)atoi(argv[i + 1]);
        i += 2;
    } else if (i < argc && argv[i][0] == '-' && argv[i][1] == 'n' && argv[i][2]) {
        max_lines = (unsigned)atoi(argv[i] + 2);
        i++;
    } else if (i < argc && argv[i][0] == '-' && argv[i][1] >= '0' && argv[i][1] <= '9') {
        max_lines = (unsigned)atoi(argv[i] + 1);
        i++;
    } else if (i < argc && argv[i][0] >= '0' && argv[i][0] <= '9') {
        max_lines = (unsigned)atoi(argv[i]);
        i++;
    }
    if (i < argc)
        file = argv[i];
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
