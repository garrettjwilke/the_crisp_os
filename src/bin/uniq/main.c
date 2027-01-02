/* /bin/uniq — report or omit repeated adjacent lines */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static int eq_line(const char *a, const char *b, int icase)
{
    if (!icase)
        return strcmp(a, b) == 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a++) != tolower((unsigned char)*b++))
            return 0;
    }
    return *a == *b;
}

int main(int argc, char **argv)
{
    int opt_c = 0, opt_d = 0, opt_u = 0, opt_i = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        for (const char *p = argv[i] + 1; *p; p++) {
            if (*p == 'c') opt_c = 1;
            else if (*p == 'd') opt_d = 1;
            else if (*p == 'u') opt_u = 1;
            else if (*p == 'i') opt_i = 1;
        }
        i++;
    }

    FILE *fp = stdin;
    if (i < argc) {
        fp = fopen(argv[i], "r");
        if (!fp) { printf("uniq: cannot open %s\n", argv[i]); return 1; }
    }

    char prev[512], cur[512];
    int has_prev = 0;
    long count = 0;

    while (fgets(cur, sizeof(cur), fp)) {
        size_t len = strlen(cur);
        while (len && (cur[len - 1] == '\n' || cur[len - 1] == '\r'))
            cur[--len] = '\0';
        if (!has_prev) {
            strcpy(prev, cur);
            has_prev = 1;
            count = 1;
        } else if (eq_line(prev, cur, opt_i)) {
            count++;
        } else {
            int show = (!opt_d && !opt_u) || (opt_d && count > 1) || (opt_u && count == 1);
            if (show) {
                if (opt_c) printf("%4ld %s\n", count, prev);
                else puts(prev);
            }
            strcpy(prev, cur);
            count = 1;
        }
    }
    if (has_prev) {
        int show = (!opt_d && !opt_u) || (opt_d && count > 1) || (opt_u && count == 1);
        if (show) {
            if (opt_c) printf("%4ld %s\n", count, prev);
            else puts(prev);
        }
    }
    if (fp != stdin)
        fclose(fp);
    return 0;
}
