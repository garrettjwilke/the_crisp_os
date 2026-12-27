/* /bin/echo — the crisp OS coreutil */
#include <stdio.h>
#include <string.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "echo")) return 0;
    int nl = 1, start = 1;
    if (argc >= 2 && strcmp(argv[1], "-n") == 0) { nl = 0; start = 2; }
    for (int i = start; i < argc; i++) {
        if (i > start) putchar(' ');
        fputs(argv[i], stdout);
    }
    if (nl) putchar('\n');
    return 0;
}
