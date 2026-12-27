/* /bin/rm — the crisp OS coreutil */
#include <stdio.h>
#include <unistd.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "rm")) return 0;
    if (argc < 2) { printf("usage: rm <file>...\n"); return 1; }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        if (unlink(argv[i]) != 0) { printf("rm: %s: failed\n", argv[i]); rc = 1; }
    }
    return rc;
}
