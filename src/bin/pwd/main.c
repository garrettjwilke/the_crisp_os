/* /bin/pwd — the crisp OS coreutil */
#include <stdio.h>
#include <unistd.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "pwd")) return 0;
    char buf[512];
    if (!getcwd(buf, sizeof(buf))) return 1;
    printf("%s\n", buf);
    return 0;
}
