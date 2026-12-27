/* /bin/poweroff — the crisp OS coreutil */
#include <stdio.h>
#include "syscall.h"
#include <crisp_help.h>

extern int32_t sys_call0(uint32_t num);

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "poweroff")) return 0;
    printf("unmounting disks and powering off...\n");
    sys_call0(SYS_POWEROFF);
    return 0;
}
