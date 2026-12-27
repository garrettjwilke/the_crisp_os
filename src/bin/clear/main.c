/* /bin/clear — the crisp OS coreutil */
#include <stdio.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "clear")) return 0;
    fputs("\x1b[2J\x1b[H", stdout);
    return 0;
}
