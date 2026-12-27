/* /bin/rmdir — the crisp OS coreutil */
#include <stdio.h>
#include <unistd.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "rmdir")) return 0;
    if (argc < 2) { printf("usage: rmdir <dir>...\n"); return 1; }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        if (rmdir(argv[i]) != 0) { printf("rmdir: %s: failed\n", argv[i]); rc = 1; }
    }
    return rc;
}
