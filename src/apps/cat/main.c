/* /bin/cat — the crisp OS coreutil */
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <crisp_help.h>

static int dump_fd(int fd)
{
    char buf[256];
    ssize_t n;
    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        if (write(STDOUT_FILENO, buf, (size_t)n) != n) return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "cat")) return 0;
    if (argc < 2) return dump_fd(STDIN_FILENO);
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        int fd = open(argv[i], O_RDONLY);
        if (fd < 0) { printf("cat: %s: not found\n", argv[i]); rc = 1; continue; }
        dump_fd(fd);
        close(fd);
    }
    return rc;
}
