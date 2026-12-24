/*
 * /bin/hello — first standalone CRX1 userland executable for the crisp OS
 */
#include "../libc/crisp_user.h"

int main(int argc, char **argv)
{
    printf("hello from /bin/hello! (pid=%d, ticks=%u)\n", getpid(), get_ticks());
    if (argc > 1) {
        printf("  args:");
        for (int i = 1; i < argc; i++)
            printf(" [%s]", argv[i]);
        printf("\n");
    }
    return 0;
}
