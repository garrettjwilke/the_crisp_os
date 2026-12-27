/* /bin/grep — the crisp OS coreutil */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <crisp_help.h>

static int grep_fd(int fd, const char *pat)
{
    char line[160];
    int n = 0, matched = 0;
    char ch;
    while (read(fd, &ch, 1) == 1) {
        if (ch == '\n' || n + 1 >= (int)sizeof(line)) {
            line[n] = '\0';
            if (strstr(line, pat)) { printf("%s\n", line); matched = 1; }
            n = 0;
            if (ch != '\n' && n + 1 < (int)sizeof(line)) line[n++] = ch;
        } else {
            line[n++] = ch;
        }
    }
    if (n) {
        line[n] = '\0';
        if (strstr(line, pat)) { printf("%s\n", line); matched = 1; }
    }
    return matched ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "grep")) return 0;
    if (argc < 2) { printf("usage: grep <pattern> [file]\n"); return 1; }
    if (argc < 3) return grep_fd(STDIN_FILENO, argv[1]);
    int fd = open(argv[2], O_RDONLY);
    if (fd < 0) { printf("grep: %s: not found\n", argv[2]); return 1; }
    int rc = grep_fd(fd, argv[1]);
    close(fd);
    return rc;
}
