/* /bin/mv — the crisp OS coreutil */
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "mv")) return 0;
    if (argc < 3) { printf("usage: mv <src> <dst>\n"); return 1; }
    if (rename(argv[1], argv[2]) == 0) return 0;
    int src = open(argv[1], O_RDONLY);
    if (src < 0) { printf("mv: cannot open %s\n", argv[1]); return 1; }
    int dst = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC);
    if (dst < 0) { close(src); printf("mv: cannot create %s\n", argv[2]); return 1; }
    char buf[256];
    ssize_t n;
    while ((n = read(src, buf, sizeof(buf))) > 0)
        write(dst, buf, (size_t)n);
    close(src); close(dst);
    if (unlink(argv[1]) != 0) { printf("mv: failed to remove %s\n", argv[1]); return 1; }
    return 0;
}
