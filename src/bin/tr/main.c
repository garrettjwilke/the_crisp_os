/* /bin/tr — translate, squeeze, or delete characters */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int expand_set(const char *s, unsigned char *out, int cap)
{
    int n = 0;
    while (*s && n < cap) {
        if (s[0] == '\\' && s[1]) {
            s++;
            unsigned char c = (unsigned char)*s++;
            if (c == 'n') c = '\n';
            else if (c == 't') c = '\t';
            else if (c == 'r') c = '\r';
            out[n++] = c;
        } else if (s[1] == '-' && s[2]) {
            unsigned char a = (unsigned char)s[0];
            unsigned char b = (unsigned char)s[2];
            s += 3;
            for (unsigned int c = a; c <= b && n < cap; c++)
                out[n++] = (unsigned char)c;
        } else {
            out[n++] = (unsigned char)*s++;
        }
    }
    return n;
}

int main(int argc, char **argv)
{
    int opt_d = 0, opt_s = 0, i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        for (const char *p = argv[i] + 1; *p; p++) {
            if (*p == 'd') opt_d = 1;
            else if (*p == 's') opt_s = 1;
        }
        i++;
    }
    if (i >= argc || (!opt_d && !opt_s && i + 1 >= argc)) {
        puts("usage: tr [-d] [-s] set1 [set2]");
        return 1;
    }

    unsigned char s1[256], s2[256];
    int n1 = expand_set(argv[i], s1, 256);
    int n2 = (i + 1 < argc) ? expand_set(argv[i + 1], s2, 256) : 0;

    unsigned char map[256];
    unsigned char del[256];
    unsigned char sqz[256];
    for (int k = 0; k < 256; k++) {
        map[k] = (unsigned char)k;
        del[k] = 0;
        sqz[k] = 0;
    }
    if (opt_d) {
        for (int k = 0; k < n1; k++) del[s1[k]] = 1;
        if (opt_s && n2 > 0)
            for (int k = 0; k < n2; k++) sqz[s2[k]] = 1;
    } else if (n2 > 0) {
        for (int k = 0; k < n1; k++) {
            unsigned char rep = (k < n2) ? s2[k] : s2[n2 - 1];
            map[s1[k]] = rep;
            if (opt_s) sqz[rep] = 1;
        }
    } else if (opt_s) {
        for (int k = 0; k < n1; k++) sqz[s1[k]] = 1;
    }

    int c, prev = -1;
    while ((c = getchar()) != EOF) {
        unsigned char uc = (unsigned char)c;
        if (opt_d && del[uc])
            continue;
        uc = map[uc];
        if (opt_s && sqz[uc] && prev == (int)uc)
            continue;
        putchar(uc);
        prev = (int)uc;
    }
    return 0;
}
