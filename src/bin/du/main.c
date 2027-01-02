/* /bin/du — estimate file and directory space usage */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>

static int g_summary;
static int g_human;

static void print_size(uint32_t bytes, const char *path)
{
    uint32_t kb = (bytes + 1023U) / 1024U;
    if (g_human) {
        if (bytes >= 1024U * 1024U)
            printf("%luM\t%s\n", (unsigned long)((bytes + 524288U) / (1024U * 1024U)), path);
        else if (bytes >= 1024U)
            printf("%luK\t%s\n", (unsigned long)kb, path);
        else
            printf("%luB\t%s\n", (unsigned long)bytes, path);
    } else {
        printf("%lu\t%s\n", (unsigned long)kb, path);
    }
}

static uint32_t walk_du(const char *path, int depth)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    if (!S_ISDIR(st.st_mode)) {
        if (depth == 0)
            print_size(st.st_size, path);
        return st.st_size;
    }

    uint32_t total = 0;
    DIR *d = opendir(path);
    if (d) {
        char *names[64];
        int n = 0;
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL && n < 64) {
            if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
                continue;
            names[n++] = strdup(ent->d_name);
        }
        closedir(d);
        for (int i = 0; i < n; i++) {
            char child[512];
            if (strcmp(path, "/") == 0)
                snprintf(child, sizeof(child), "/%s", names[i]);
            else
                snprintf(child, sizeof(child), "%s/%s", path, names[i]);
            total += walk_du(child, depth + 1);
            free(names[i]);
        }
    }
    if (!g_summary || depth == 0)
        print_size(total, path);
    return total;
}

int main(int argc, char **argv)
{
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        for (const char *p = argv[i] + 1; *p; p++) {
            if (*p == 's') g_summary = 1;
            else if (*p == 'h') g_human = 1;
        }
        i++;
    }
    if (i >= argc) {
        walk_du(".", 0);
    } else {
        for (; i < argc; i++)
            walk_du(argv[i], 0);
    }
    return 0;
}
