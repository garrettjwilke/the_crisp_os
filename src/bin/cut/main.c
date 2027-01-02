/* /bin/cut — remove sections from each line of files */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int match_spec(const char *spec, int idx)
{
    const char *p = spec;
    while (*p) {
        char *end = NULL;
        int a = (int)strtol(p, &end, 10);
        int b = a;
        if (end && *end == '-') {
            p = end + 1;
            if (*p && *p != ',')
                b = (int)strtol(p, &end, 10);
            else
                b = 999999;
        }
        if (idx >= a && idx <= b)
            return 1;
        if (!end || !*end)
            break;
        p = (*end == ',') ? (end + 1) : end;
    }
    return 0;
}

static void cut_fp(FILE *fp, char delim, const char *fspec, const char *cspec)
{
    char buf[512];
    while (fgets(buf, sizeof(buf), fp)) {
        size_t len = strlen(buf);
        while (len && (buf[len - 1] == '\n' || buf[len - 1] == '\r'))
            buf[--len] = '\0';
        if (cspec) {
            for (size_t i = 0; i < len; i++) {
                if (match_spec(cspec, (int)i + 1))
                    putchar(buf[i]);
            }
            putchar('\n');
        } else if (fspec) {
            int field = 1, printed = 0;
            char *p = buf;
            for (;;) {
                char *sep = strchr(p, delim);
                if (sep) *sep = '\0';
                if (match_spec(fspec, field)) {
                    if (printed++) putchar(delim);
                    fputs(p, stdout);
                }
                if (!sep) break;
                p = sep + 1;
                field++;
            }
            putchar('\n');
        }
    }
}

int main(int argc, char **argv)
{
    char delim = '\t';
    const char *fspec = NULL;
    const char *cspec = NULL;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (argv[i][1] == 'd') {
            delim = argv[i][2] ? argv[i][2] : ((i + 1 < argc) ? argv[++i][0] : '\t');
        } else if (argv[i][1] == 'f') {
            fspec = argv[i][2] ? (argv[i] + 2) : ((i + 1 < argc) ? argv[++i] : NULL);
        } else if (argv[i][1] == 'c') {
            cspec = argv[i][2] ? (argv[i] + 2) : ((i + 1 < argc) ? argv[++i] : NULL);
        }
        i++;
    }
    if (!fspec && !cspec) {
        puts("usage: cut [-d delim] -f list | -c list [file...]");
        return 1;
    }
    if (i >= argc) {
        cut_fp(stdin, delim, fspec, cspec);
    } else {
        for (; i < argc; i++) {
            FILE *fp = fopen(argv[i], "r");
            if (!fp) { printf("cut: cannot open %s\n", argv[i]); continue; }
            cut_fp(fp, delim, fspec, cspec);
            fclose(fp);
        }
    }
    return 0;
}
