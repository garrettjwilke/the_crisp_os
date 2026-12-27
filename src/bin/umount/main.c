/* /bin/umount — the crisp OS coreutil */
#include <stdio.h>
#include <sys/stat.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "umount")) return 0;
    if (argc < 2 || umount(argv[1]) != 0) { printf("umount: failed\n"); return 1; }
    return 0;
}
