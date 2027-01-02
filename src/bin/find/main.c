/* /bin/find — search for files in a directory hierarchy */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>

static const char *g_name_pat;
static char g_type; /* 0 = any, 'f' = file, 'd' = dir */
static int  g_maxdepth = -1;

static int glob_match(const char *pat, const char *s)
{
    while (*pat) {
        if (*pat == '*') {
            pat++;
            if (!*pat) return 1;
            while (*s) {
                if (glob_match(pat, s)) return 1;
                s++;
            }
            return glob_match(pat, s);
        }
        if (*pat == '?') {
            if (!*s) return 0;
            pat++; s++;
            continue;
        }
        if (*pat != *s) return 0;
        pat++; s++;
    }
    return *s == '\0';
}

static const char *base_name(const char *path)
{
    const char *sl = strrchr(path, '/');
    return sl ? (sl + 1) : path;
}

static void walk(const char *path, int depth)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return;

    int is_dir = S_ISDIR(st.st_mode);
    int match_type = (!g_type) || (g_type == 'd' && is_dir) || (g_type == 'f' && !is_dir);
    int match_name = (!g_name_pat) || glob_match(g_name_pat, base_name(path));
    if (match_type && match_name)
        puts(path);

    if (!is_dir || (g_maxdepth >= 0 && depth >= g_maxdepth))
        return;

    DIR *d = opendir(path);
    if (!d)
        return;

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
        walk(child, depth + 1);
        free(names[i]);
    }
}

int main(int argc, char **argv)
{
    const char *root = ".";
    int i = 1;
    if (i < argc && argv[i][0] != '-') {
        root = argv[i++];
    }
    while (i < argc) {
        if (strcmp(argv[i], "-name") == 0 && i + 1 < argc) {
            g_name_pat = argv[++i];
        } else if (strcmp(argv[i], "-type") == 0 && i + 1 < argc) {
            g_type = argv[++i][0];
        } else if (strcmp(argv[i], "-maxdepth") == 0 && i + 1 < argc) {
            g_maxdepth = atoi(argv[++i]);
        } else {
            printf("find: unknown option '%s'\n", argv[i]);
            return 1;
        }
        i++;
    }
    walk(root, 0);
    return 0;
}
