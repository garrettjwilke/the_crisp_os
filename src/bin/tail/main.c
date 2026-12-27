/* /bin/tail — the crisp OS coreutil */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "tail")) return 0;
    unsigned want = 10;
    const char *file = NULL;
    if (argc == 2) {
        if (argv[1][0] >= '0' && argv[1][0] <= '9') want = (unsigned)atoi(argv[1]);
        else file = argv[1];
    } else if (argc >= 3) {
        want = (unsigned)atoi(argv[1]);
        file = argv[2];
    }
    int fd = STDIN_FILENO;
    if (file) {
        fd = open(file, O_RDONLY);
        if (fd < 0) { printf("tail: %s: not found\n", file); return 1; }
    }
    char buf[2048];
    unsigned len = 0;
    char c;
    while (len < sizeof(buf) && read(fd, &c, 1) == 1)
        buf[len++] = c;
    if (fd != STDIN_FILENO) close(fd);
    unsigned count = 0, pos = len;
    if (pos > 0 && buf[pos - 1] == '\n') pos--;
    while (pos > 0) {
        if (buf[pos - 1] == '\n' && ++count >= want) break;
        pos--;
    }
    fwrite(buf + pos, 1, len - pos, stdout);
    return 0;
}
