/* /bin/chmod — the crisp OS coreutil */
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "chmod")) return 0;
    if (argc < 3) { printf("usage: chmod <octal> <path>\n"); return 1; }
    uint32_t mode = (uint32_t)strtoul(argv[1], NULL, 8);
    if (chmod(argv[2], mode) != 0) { printf("chmod: %s: failed\n", argv[2]); return 1; }
    return 0;
}
