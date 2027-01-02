/* /bin/sort — sort lines of text files */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static int g_rev;
static int g_num;
static int g_uniq;
static int g_fold;

static int cmp_line(const char *a, const char *b)
{
    int r;
    if (g_num) {
        long la = strtol(a, NULL, 10);
        long lb = strtol(b, NULL, 10);
        r = (la < lb) ? -1 : (la > lb ? 1 : strcmp(a, b));
    } else if (g_fold) {
        while (*a && *b) {
            int ca = tolower((unsigned char)*a++);
            int cb = tolower((unsigned char)*b++);
            if (ca != cb) { r = ca - cb; goto done; }
        }
        r = (unsigned char)*a - (unsigned char)*b;
    } else {
        r = strcmp(a, b);
    }
done:
    return g_rev ? -r : r;
}

static void sort_lines(char **arr, int n)
{
    for (int i = 1; i < n; i++) {
        char *key = arr[i];
        int j = i - 1;
        while (j >= 0 && cmp_line(arr[j], key) > 0) {
            arr[j + 1] = arr[j];
            j--;
        }
        arr[j + 1] = key;
    }
}

static void read_fp(FILE *fp, char ***lines, int *n, int *cap)
{
    char buf[512];
    while (fgets(buf, sizeof(buf), fp)) {
        size_t len = strlen(buf);
        while (len && (buf[len - 1] == '\n' || buf[len - 1] == '\r'))
            buf[--len] = '\0';
        if (*n >= *cap) {
            int ncap = *cap ? (*cap * 2) : 64;
            char **nl = (char **)realloc(*lines, (size_t)ncap * sizeof(char *));
            if (!nl) break;
            *lines = nl;
            *cap = ncap;
        }
        (*lines)[(*n)++] = strdup(buf);
    }
}

int main(int argc, char **argv)
{
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        for (const char *p = argv[i] + 1; *p; p++) {
            if (*p == 'r') g_rev = 1;
            else if (*p == 'n') g_num = 1;
            else if (*p == 'u') g_uniq = 1;
            else if (*p == 'f') g_fold = 1;
        }
        i++;
    }

    char **lines = NULL;
    int n = 0, cap = 0;
    if (i >= argc) {
        read_fp(stdin, &lines, &n, &cap);
    } else {
        for (; i < argc; i++) {
            FILE *fp = fopen(argv[i], "r");
            if (!fp) { printf("sort: cannot open %s\n", argv[i]); continue; }
            read_fp(fp, &lines, &n, &cap);
            fclose(fp);
        }
    }

    sort_lines(lines, n);
    for (int k = 0; k < n; k++) {
        if (g_uniq && k > 0 && cmp_line(lines[k - 1], lines[k]) == 0)
            continue;
        puts(lines[k]);
    }
    for (int k = 0; k < n; k++)
        free(lines[k]);
    free(lines);
    return 0;
}
