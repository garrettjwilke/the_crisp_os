/* /bin/wc — the crisp OS coreutil */
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "wc")) return 0;
    int fd = STDIN_FILENO;
    const char *name = NULL;
    if (argc >= 2) {
        name = argv[1];
        fd = open(name, O_RDONLY);
        if (fd < 0) { printf("wc: %s: not found\n", name); return 1; }
    }
    unsigned lines = 0, words = 0, bytes = 0;
    int in_word = 0;
    char ch;
    while (read(fd, &ch, 1) == 1) {
        unsigned char c = (unsigned char)ch;
        bytes++;
        if (c == '\n') lines++;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') in_word = 0;
        else if (!in_word) { in_word = 1; words++; }
    }
    if (fd != STDIN_FILENO) close(fd);
    if (name) printf("%6u %6u %6u %s\n", lines, words, bytes, name);
    else printf("%6u %6u %6u\n", lines, words, bytes);
    return 0;
}
