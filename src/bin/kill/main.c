/* /bin/kill — the crisp OS coreutil */
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "kill")) return 0;
    if (argc < 2) { printf("usage: kill <pid>\n"); return 1; }
    int pid = atoi(argv[1]);
    if (kill(pid, SIGTERM) != 0) { printf("kill: no such pid %d\n", pid); return 1; }
    printf("killed pid %d\n", pid);
    return 0;
}
