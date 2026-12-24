/*
 * /bin/free — display live the crisp OS memory usage via TRAP #0 SYS_MEMINFO
 */
#include "../libc/crisp_user.h"

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    sys_meminfo_t mi;
    if (meminfo(&mi) != 0) {
        puts("free: SYS_MEMINFO failed\n");
        return 1;
    }
    printf("              total       used       free   allocs\n");
    printf("Mem (KB):  %8u   %8u   %8u   %6u\n",
           mi.total_bytes >> 10,
           mi.used_bytes >> 10,
           mi.free_bytes >> 10,
           mi.alloc_count);
    return 0;
}
