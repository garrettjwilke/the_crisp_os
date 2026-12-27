/* /bin/df — the crisp OS coreutil */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "syscall.h"
#include <crisp_help.h>

extern int32_t sys_call2(uint32_t num, uint32_t a1, uint32_t a2);

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "df")) return 0;
    char list[512];
    if (sys_call2(SYS_MOUNTLIST, (uint32_t)(uintptr_t)list, sizeof(list)) < 0)
        return 1;
    printf("Filesystem    Mounted on    Total KB   Free KB\n");
    char *p = list;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        char *sp1 = strchr(p, ' ');
        if (sp1) {
            *sp1 = '\0';
            char *mp = sp1 + 1;
            char *sp2 = strchr(mp, ' ');
            if (sp2) *sp2 = '\0';
            struct statfs sf;
            if (statfs(mp, &sf) == 0)
                printf("%s  %s  %u KB  %u KB\n", sf.f_fsname, mp, sf.f_blocks >> 1, sf.f_bfree >> 1);
        }
        if (!nl) break;
        p = nl + 1;
    }
    return 0;
}
