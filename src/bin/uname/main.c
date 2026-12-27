/* /bin/uname — the crisp OS coreutil */
#include <stdio.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "uname")) return 0;
    printf("the crisp 0.1.0-alpha m68k macintosh\n");
    return 0;
}
