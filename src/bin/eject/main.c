/* /bin/eject — unmount and eject a volume */
#include <stdio.h>
#include <string.h>
#include <crisp_disk.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    vol_info_t vols[16];
    const char *target;
    int n, i, rc, force = 0;

    if (crisp_maybe_help(argc, argv, "eject"))
        return 0;
    if (argc >= 3 && !strcmp(argv[1], "-f"))
        force = 1;
    if (argc < 2 + force) {
        printf("usage: eject [-f] <mountpoint|device>\n");
        return 1;
    }
    target = argv[1 + force];
    n = vol_list(vols, 16);
    for (i = 0; i < n; i++) {
        if (!strcmp(vols[i].dev, target)) {
            target = vols[i].path;
            break;
        }
    }
    rc = disk_eject(target, force);
    if (rc == 0)
        return 0;
    printf("eject: %s\n", disk_eject_error(rc));
    if (rc == DISK_E_FLUSH)
        printf("Use 'eject -f %s' to eject anyway.\n", argv[1]);
    return 1;
}
