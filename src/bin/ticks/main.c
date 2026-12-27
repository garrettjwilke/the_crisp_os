/* /bin/ticks — the crisp OS coreutil */
#include <stdio.h>
#include <crisp_user.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "ticks")) return 0;
    uint32_t t = get_ticks();
    printf("vbl_ticks=%u  seconds=%u\n", t, t / 60U);
    return 0;
}
