/* /bin/diff — compare two text files line by line */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char **load_lines(const char *path, int *out_n)
{
    FILE *fp = fopen(path, "r");
    if (!fp) {
        printf("diff: cannot open %s\n", path);
        return NULL;
    }
    int cap = 64, n = 0;
    char **arr = (char **)malloc((size_t)cap * sizeof(char *));
    char buf[512];
    while (arr && fgets(buf, sizeof(buf), fp)) {
        size_t len = strlen(buf);
        while (len && (buf[len - 1] == '\n' || buf[len - 1] == '\r'))
            buf[--len] = '\0';
        if (n >= cap) {
            cap *= 2;
            char **na = (char **)realloc(arr, (size_t)cap * sizeof(char *));
            if (!na) break;
            arr = na;
        }
        arr[n++] = strdup(buf);
    }
    fclose(fp);
    *out_n = n;
    return arr;
}

int main(int argc, char **argv)
{
    int brief = 0, unified = 0, i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        for (const char *p = argv[i] + 1; *p; p++) {
            if (*p == 'q') brief = 1;
            else if (*p == 'u') unified = 1;
        }
        i++;
    }
    if (i + 1 >= argc) {
        puts("usage: diff [-q|-u] file1 file2");
        return 2;
    }
    const char *f1 = argv[i], *f2 = argv[i + 1];
    int n1 = 0, n2 = 0;
    char **a = load_lines(f1, &n1);
    char **b = load_lines(f2, &n2);
    if (!a || !b) {
        free(a); free(b);
        return 2;
    }

    int diffs = 0;
    int maxn = n1 > n2 ? n1 : n2;
    int header_printed = 0;
    for (int k = 0; k < maxn; k++) {
        int same = (k < n1 && k < n2 && strcmp(a[k], b[k]) == 0);
        if (!same) {
            diffs++;
            if (brief) break;
            if (unified && !header_printed) {
                printf("--- %s\n+++ %s\n", f1, f2);
                header_printed = 1;
            }
            if (k < n1)
                printf("%s%s\n", unified ? "-" : "< ", a[k]);
            if (k < n2)
                printf("%s%s\n", unified ? "+" : "> ", b[k]);
        }
    }
    if (brief && diffs)
        printf("Files %s and %s differ\n", f1, f2);

    for (int k = 0; k < n1; k++) free(a[k]);
    for (int k = 0; k < n2; k++) free(b[k]);
    free(a); free(b);
    return diffs ? 1 : 0;
}
