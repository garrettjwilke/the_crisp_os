/* /bin/diskutil — list, probe, format, image, and eject disks */
#include <stdio.h>
#include <string.h>
#include <crisp_disk.h>
#include <crisp_help.h>

static void list_disks(void)
{
    disk_info_t disks[16];
    int n, i;

    n = disk_list(disks, 16);
    for (i = 0; i < n; i++) {
        char fs[12];
        fs[0] = '\0';
        if (disks[i].present)
            disk_probe(disks[i].name, fs, sizeof(fs));
        printf("%s  %lu sectors  %s  %s\n",
               disks[i].name,
               (unsigned long)disks[i].sectors,
               disks[i].present ? "present" : "empty",
               fs[0] ? fs : "-");
    }
}

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "diskutil"))
        return 0;
    if (argc < 2 || !strcmp(argv[1], "list")) {
        list_disks();
        return 0;
    }
    if (!strcmp(argv[1], "probe") && argc >= 3) {
        char fs[12];
        if (disk_probe(argv[2], fs, sizeof(fs)) != 0) {
            printf("diskutil: unknown format\n");
            return 1;
        }
        printf("%s\n", fs);
        return 0;
    }
    if (!strcmp(argv[1], "format") && argc >= 4) {
        const char *label = (argc >= 5) ? argv[4] : argv[2];
        if (disk_format(argv[2], argv[3], label) != 0) {
            printf("diskutil: format failed\n");
            return 1;
        }
        disk_automount();
        return 0;
    }
    if (!strcmp(argv[1], "rename") && argc >= 4) {
        if (disk_rename(argv[2], argv[3]) != 0) {
            printf("diskutil: rename failed\n");
            return 1;
        }
        return 0;
    }
    if (!strcmp(argv[1], "mount") && argc >= 3) {
        if (disk_mount(argv[2]) != 0) {
            printf("diskutil: mount failed\n");
            return 1;
        }
        return 0;
    }
    if (!strcmp(argv[1], "mount-image") && argc >= 3) {
        if (disk_image_attach(argv[2], argc >= 4 ? argv[3] : 0) != 0) {
            printf("diskutil: mount-image failed\n");
            return 1;
        }
        return 0;
    }
    if (!strcmp(argv[1], "write-image") && argc >= 4) {
        if (disk_image_write(argv[2], argv[3]) != 0) {
            printf("diskutil: write-image failed\n");
            return 1;
        }
        return 0;
    }
    if (!strcmp(argv[1], "read-image") && argc >= 4) {
        if (disk_image_read(argv[2], argv[3]) != 0) {
            printf("diskutil: read-image failed\n");
            return 1;
        }
        return 0;
    }
    if (!strcmp(argv[1], "eject") && argc >= 3) {
        int force = !strcmp(argv[2], "-f") && argc >= 4;
        int rc = disk_eject(argv[force ? 3 : 2], force);
        if (rc != 0) {
            printf("diskutil: %s\n", disk_eject_error(rc));
            if (rc == DISK_E_FLUSH)
                printf("Use 'diskutil eject -f %s' to eject anyway.\n", argv[2]);
            return 1;
        }
        return 0;
    }
    printf("usage: diskutil list|probe|format|rename|mount|mount-image|write-image|read-image|eject\n");
    return 1;
}
