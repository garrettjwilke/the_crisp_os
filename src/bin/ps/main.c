/* /bin/ps — the crisp OS coreutil */
#include <stdio.h>
#include "syscall.h"
#include <crisp_help.h>

extern int32_t sys_call2(uint32_t num, uint32_t a1, uint32_t a2);

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "ps")) return 0;
    char buf[512];
    if (sys_call2(SYS_PROCLIST, (uint32_t)(uintptr_t)buf, sizeof(buf)) < 0)
        return 1;
    printf("PID NAME\n%s", buf);
    return 0;
}
