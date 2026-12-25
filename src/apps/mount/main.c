/* /bin/mount — the crisp OS coreutil */
#include <stdio.h>
#include <sys/stat.h>
#include "syscall.h"
#include <crisp_help.h>

extern int32_t sys_call2(uint32_t num, uint32_t a1, uint32_t a2);

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "mount")) return 0;
    if (argc < 3) {
        char list[512];
        if (sys_call2(SYS_MOUNTLIST, (uint32_t)(uintptr_t)list, sizeof(list)) >= 0)
            fputs(list, stdout);
        return 0;
    }
    const char *fstype = (argc >= 4) ? argv[3] : NULL;
    if (mount(argv[1], argv[2], fstype) != 0) {
        printf("mount: failed to mount %s on %s\n", argv[1], argv[2]);
        return 1;
    }
    printf("mounted %s on %s\n", argv[1], argv[2]);
    return 0;
}
