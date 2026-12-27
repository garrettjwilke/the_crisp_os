/* /bin/info — the crisp OS coreutil */
#include <stdio.h>
#include <crisp_user.h>
#include <crisp_help.h>

extern int32_t sys_call1(uint32_t num, uint32_t a1);

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "info")) return 0;
    sys_hwinfo_t hw;
    sys_meminfo_t mi;
    if (sys_call1(SYS_HWINFO, (uint32_t)(uintptr_t)&hw) != 0) return 1;
    meminfo(&mi);
    printf("the crisp OS 0.1.0-alpha (the crisp kernel)\n");
    printf("  board:     %s\n", hw.board_name);
    printf("  cpu:       %s\n", hw.is_68020 ? "MC68020" : "MC68000");
    printf("  ram total: %u KB\n", hw.memtop >> 10);
    printf("  heap free: %u KB\n", mi.free_bytes >> 10);
    return 0;
}
