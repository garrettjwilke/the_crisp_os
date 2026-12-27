/* /bin/sleep — the crisp OS coreutil */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "sleep")) return 0;
    if (argc < 2) { printf("usage: sleep <seconds>\n"); return 1; }
    sleep((unsigned)atoi(argv[1]));
    return 0;
}
