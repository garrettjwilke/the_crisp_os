/* /bin/mkdir — the crisp OS coreutil */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <crisp_help.h>

static int mkdir_parents(const char *path)
{
    char buf[256];
    size_t len;
    char *p;
    struct stat st;

    if (!path || !path[0])
        return -1;
    len = strlen(path);
    if (len >= sizeof(buf))
        return -1;
    memcpy(buf, path, len + 1);
    while (len > 1 && buf[len - 1] == '/')
        buf[--len] = '\0';

    p = buf;
    if (*p == '/')
        p++;
    for (; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(buf, 0755) != 0) {
                if (stat(buf, &st) != 0 || !S_ISDIR(st.st_mode))
                    return -1;
            }
            *p = '/';
        }
    }
    if (mkdir(buf, 0755) != 0) {
        if (stat(buf, &st) != 0 || !S_ISDIR(st.st_mode))
            return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    int parents = 0;
    int i = 1;
    int rc = 0;

    if (crisp_maybe_help(argc, argv, "mkdir")) return 0;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (strcmp(argv[i], "--") == 0) {
            i++;
            break;
        }
        if (strcmp(argv[i], "-p") == 0) {
            parents = 1;
            i++;
        } else {
            printf("mkdir: unknown option %s\n", argv[i]);
            return 1;
        }
    }
    if (i >= argc) {
        printf("usage: mkdir [-p] <dir>...\n");
        return 1;
    }
    for (; i < argc; i++) {
        int err = parents ? mkdir_parents(argv[i]) : mkdir(argv[i], 0755);
        if (err != 0) {
            printf("mkdir: %s: failed\n", argv[i]);
            rc = 1;
        }
    }
    return rc;
}
