/* /bin/date — the crisp OS coreutil */
#include <stdio.h>
#include <time.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "date")) return 0;
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    char buf[64];
    if (!tm || strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", tm) == 0)
        return 1;
    printf("%s\n", buf);
    return 0;
}
