/* /bin/eject — unmount and eject a volume */
#include <stdio.h>
#include <string.h>
#include <crisp_disk.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    vol_info_t vols[16];
    int n, i;

    if (crisp_maybe_help(argc, argv, "eject"))
        return 0;
    if (argc < 2) {
        printf("usage: eject <mountpoint|device>\n");
        return 1;
    }
    if (vol_eject(argv[1]) == 0)
        return 0;
    n = vol_list(vols, 16);
    for (i = 0; i < n; i++) {
        if (!strcmp(vols[i].dev, argv[1]) || !strcmp(vols[i].path, argv[1])) {
            if (vol_eject(vols[i].path) == 0)
                return 0;
        }
    }
    printf("eject: failed\n");
    return 1;
}
