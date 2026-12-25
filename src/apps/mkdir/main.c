/* /bin/mkdir — the crisp OS coreutil */
#include <stdio.h>
#include <sys/stat.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "mkdir")) return 0;
    if (argc < 2) { printf("usage: mkdir <dir>...\n"); return 1; }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        if (mkdir(argv[i], 0755) != 0) { printf("mkdir: %s: failed\n", argv[i]); rc = 1; }
    }
    return rc;
}
