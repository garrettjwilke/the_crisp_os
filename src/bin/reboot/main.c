/* /bin/reboot — the crisp OS coreutil */
#include <stdio.h>
#include "syscall.h"
#include <crisp_help.h>

extern int32_t sys_call0(uint32_t num);

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "reboot")) return 0;
    printf("unmounting disks and rebooting...\n");
    sys_call0(SYS_REBOOT);
    return 0;
}
