/* /bin/ls — the crisp OS coreutil */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <crisp_help.h>

typedef struct {
    char    *name;
    uint32_t size;
    uint16_t mode;
} ls_ent_t;

static void sort_ents(ls_ent_t *ents, int n)
{
    for (int i = 1; i < n; i++) {
        ls_ent_t key = ents[i];
        int j = i - 1;
        while (j >= 0 && strcmp(ents[j].name, key.name) > 0) {
            ents[j + 1] = ents[j];
            j--;
        }
        ents[j + 1] = key;
    }
}

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "ls")) return 0;
    int long_fmt = 0, show_all = 0, one_col = 0;
    const char *path = ".";
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1] != '\0') {
            for (const char *f = argv[i] + 1; *f; f++) {
                if (*f == 'l') long_fmt = 1;
                else if (*f == 'a') show_all = 1;
                else if (*f == '1') one_col = 1;
            }
        } else {
            path = argv[i];
        }
    }

    struct stat st;
    if (stat(path, &st) == 0 && !S_ISDIR(st.st_mode)) {
        if (long_fmt) printf("- %7lu  %s\n", (unsigned long)st.st_size, path);
        else printf("%s\n", path);
        return 0;
    }

    DIR *d = opendir(path);
    if (!d) { printf("ls: %s: not found\n", path); return 1; }

    int cap = 64, n = 0;
    ls_ent_t *ents = (ls_ent_t *)malloc((size_t)cap * sizeof(ls_ent_t));
    if (!ents) { closedir(d); return 1; }

    struct dirent *ent;
    size_t max_len = 0;
    while ((ent = readdir(d)) != NULL) {
        if (!show_all && ent->d_name[0] == '.') continue;
        if (n >= cap) {
            cap *= 2;
            ls_ent_t *ne = (ls_ent_t *)realloc(ents, (size_t)cap * sizeof(ls_ent_t));
            if (!ne) break;
            ents = ne;
        }
        size_t nlen = strlen(ent->d_name);
        int is_dir = S_ISDIR(ent->d_mode);
        char *label = (char *)malloc(nlen + (is_dir ? 2U : 1U));
        if (!label) break;
        memcpy(label, ent->d_name, nlen);
        if (is_dir) { label[nlen] = '/'; label[nlen + 1] = '\0'; nlen++; }
        else label[nlen] = '\0';
        ents[n].name = label;
        ents[n].size = ent->d_size;
        ents[n].mode = ent->d_mode;
        if (nlen > max_len) max_len = nlen;
        n++;
    }
    closedir(d);

    sort_ents(ents, n);

    if (long_fmt) {
        for (int i = 0; i < n; i++) {
            uint16_t m = ents[i].mode;
            char t = S_ISDIR(m) ? 'd' : S_ISCHR(m) ? 'c' : S_ISBLK(m) ? 'b' : S_ISLNK(m) ? 'l' : '-';
            printf("%c %7lu  %s\n", t, (unsigned long)ents[i].size, ents[i].name);
        }
    } else if (one_col) {
        for (int i = 0; i < n; i++)
            puts(ents[i].name);
    } else if (n > 0) {
        int term_w = 64;
        struct winsize ws;
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col >= 20)
            term_w = (int)ws.ws_col;
        int col_w = (int)max_len + 2;
        int cols = term_w / col_w;
        if (cols < 1) cols = 1;
        int rows = (n + cols - 1) / cols;
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++) {
                int idx = c * rows + r;
                if (idx >= n) continue;
                int last_in_row = ((c + 1) * rows + r >= n);
                fputs(ents[idx].name, stdout);
                if (!last_in_row) {
                    int pad = col_w - (int)strlen(ents[idx].name);
                    while (pad-- > 0) putchar(' ');
                }
            }
            putchar('\n');
        }
    }

    for (int i = 0; i < n; i++)
        free(ents[i].name);
    free(ents);
    return 0;
}
