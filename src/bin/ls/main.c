/* /bin/ls — the crisp OS coreutil */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "ls")) return 0;
    int long_fmt = 0, show_all = 0;
    const char *path = ".";
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-') {
            for (const char *f = argv[i] + 1; *f; f++) {
                if (*f == 'l') long_fmt = 1;
                if (*f == 'a') show_all = 1;
            }
        } else {
            path = argv[i];
        }
    }
    struct stat st;
    if (stat(path, &st) == 0 && !S_ISDIR(st.st_mode)) {
        if (long_fmt) printf("- %5u  %s\n", st.st_size, path);
        else printf("%s\n", path);
        return 0;
    }
    DIR *d = opendir(path);
    if (!d) { printf("ls: %s: not found\n", path); return 1; }
    struct dirent *ent;
    int shown = 0;
    while ((ent = readdir(d)) != NULL) {
        if (!show_all && ent->d_name[0] == '.') continue;
        if (long_fmt) {
            char t = S_ISDIR(ent->d_mode) ? 'd' : S_ISCHR(ent->d_mode) ? 'c' : S_ISBLK(ent->d_mode) ? 'b' : S_ISLNK(ent->d_mode) ? 'l' : '-';
            printf("%c %5u  %s%s\n", t, ent->d_size, ent->d_name, S_ISDIR(ent->d_mode) ? "/" : "");
        } else {
            printf("%s%s  ", ent->d_name, S_ISDIR(ent->d_mode) ? "/" : "");
        }
        shown++;
    }
    closedir(d);
    if (!long_fmt && shown) putchar('\n');
    return 0;
}
