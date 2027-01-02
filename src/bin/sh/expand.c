/*
 * /bin/sh — quote-aware word splitting, parameter/command/arithmetic/tilde/glob expansion
 */
#include "sh.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <ctype.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <crisp_tty.h>

int sh_is_name_char(int c)
{
    return isalnum((unsigned char)c) || c == '_';
}

int sh_is_valid_name(const char *s, size_t len)
{
    if (!s || len == 0)
        return 0;
    if (!isalpha((unsigned char)s[0]) && s[0] != '_')
        return 0;
    for (size_t i = 1; i < len; i++) {
        if (!sh_is_name_char((unsigned char)s[i]))
            return 0;
    }
    return 1;
}

void sh_strip_comment(char *buf)
{
    int sq = 0, dq = 0;
    for (size_t i = 0; buf[i]; i++) {
        char c = buf[i];
        if (!sq && c == '\\' && buf[i + 1]) {
            i++;
            continue;
        }
        if (!dq && c == '\'') {
            sq = !sq;
            continue;
        }
        if (!sq && c == '"') {
            dq = !dq;
            continue;
        }
        if (!sq && !dq && c == '#') {
            if (i == 0 || buf[i - 1] == ' ' || buf[i - 1] == '\t' ||
                buf[i - 1] == ';' || buf[i - 1] == '|' || buf[i - 1] == '&') {
                buf[i] = '\0';
                return;
            }
        }
    }
}

void sh_expand_tilde(const char *in, char *out, size_t cap)
{
    const char *home = getenv("HOME");
    if (!home)
        home = "/";

    if (in[0] == '~' && (in[1] == '\0' || in[1] == '/')) {
        snprintf(out, cap, "%s%s", home, in + 1);
        return;
    }

    const char *eq = strchr(in, '=');
    if (eq && eq > in && sh_is_valid_name(in, (size_t)(eq - in))) {
        size_t pos = 0;
        size_t hlen = strlen(home);
        const char *p = in;
        while (p <= eq && pos + 1 < cap)
            out[pos++] = *p++;
        while (*p && pos + 1 < cap) {
            if (*p == '~' && (p == eq + 1 || p[-1] == ':') &&
                (p[1] == '\0' || p[1] == '/' || p[1] == ':')) {
                for (size_t i = 0; i < hlen && pos + 1 < cap; i++)
                    out[pos++] = home[i];
                p++;
            } else {
                out[pos++] = *p++;
            }
        }
        out[pos] = '\0';
        return;
    }

    strncpy(out, in, cap - 1);
    out[cap - 1] = '\0';
}

int sh_glob_match(const char *pat, const char *str)
{
    while (*pat) {
        if (*pat == '*') {
            pat++;
            if (!*pat)
                return 1;
            while (*str) {
                if (sh_glob_match(pat, str))
                    return 1;
                str++;
            }
            return sh_glob_match(pat, str);
        }
        if (*pat == '?') {
            if (!*str)
                return 0;
            pat++;
            str++;
            continue;
        }
        if (*pat == '[') {
            const char *p = pat + 1;
            int neg = 0, matched = 0;
            if (!*str)
                return 0;
            if (*p == '!' || *p == '^') {
                neg = 1;
                p++;
            }
            while (*p && *p != ']') {
                if (p[1] == '-' && p[2] && p[2] != ']') {
                    if ((unsigned char)*str >= (unsigned char)p[0] &&
                        (unsigned char)*str <= (unsigned char)p[2])
                        matched = 1;
                    p += 3;
                } else {
                    if (*str == *p)
                        matched = 1;
                    p++;
                }
            }
            if (*p == ']') {
                if (neg)
                    matched = !matched;
                if (!matched)
                    return 0;
                pat = p + 1;
                str++;
                continue;
            }
        }
        if (*pat != *str)
            return 0;
        pat++;
        str++;
    }
    return *str == '\0';
}

static int has_glob_chars(const char *s)
{
    for (const char *p = s; *p; p++) {
        if (*p == '*' || *p == '?')
            return 1;
        if (*p == '[' && strchr(p + 1, ']') != NULL)
            return 1;
    }
    return 0;
}

int sh_expand_glob(const char *word, char out[][512], int max)
{
    if (!has_glob_chars(word)) {
        strncpy(out[0], word, 511);
        out[0][511] = '\0';
        return 1;
    }

    char dir[512];
    const char *base = word;
    const char *slash = strrchr(word, '/');
    if (slash) {
        size_t n = (size_t)(slash - word);
        if (n == 0) {
            dir[0] = '/';
            dir[1] = '\0';
        } else {
            if (n >= sizeof(dir))
                n = sizeof(dir) - 1;
            memcpy(dir, word, n);
            dir[n] = '\0';
        }
        base = slash + 1;
    } else {
        strcpy(dir, ".");
    }

    DIR *d = opendir(dir);
    if (!d) {
        strncpy(out[0], word, 511);
        out[0][511] = '\0';
        return 1;
    }

    int n = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && n < max) {
        if (ent->d_name[0] == '.' && base[0] != '.')
            continue;
        if (sh_glob_match(base, ent->d_name)) {
            if (slash) {
                if (strcmp(dir, "/") == 0)
                    snprintf(out[n], 512, "/%s", ent->d_name);
                else if (strcmp(dir, ".") == 0)
                    snprintf(out[n], 512, "./%s", ent->d_name);
                else
                    snprintf(out[n], 512, "%s/%s", dir, ent->d_name);
            } else {
                strncpy(out[n], ent->d_name, 511);
                out[n][511] = '\0';
            }
            n++;
        }
    }
    closedir(d);

    if (n == 0) {
        strncpy(out[0], word, 511);
        out[0][511] = '\0';
        return 1;
    }

    /* Sort glob matches alphabetically (insertion sort) */
    for (int i = 1; i < n; i++) {
        char tmp[512];
        strcpy(tmp, out[i]);
        int j = i - 1;
        while (j >= 0 && strcmp(out[j], tmp) > 0) {
            strcpy(out[j + 1], out[j]);
            j--;
        }
        strcpy(out[j + 1], tmp);
    }
    return n;
}

int sh_capture_cmd(const char *cmd, char *out, size_t cap)
{
    if (!cap)
        return 0;
    out[0] = '\0';

    /* In-process capture via kernel pipe (zero disk I/O, sees shell functions,
     * local variables, aliases, and $0..$9). */
    int p[2];
    if (pipe(p) == 0) {
        fflush(stdout);
        int saved = dup(STDOUT_FILENO);
        dup2(p[1], STDOUT_FILENO);
        close(p[1]);

        sh_run_string(cmd);
        fflush(stdout);

        dup2(saved, STDOUT_FILENO);
        close(saved);

        size_t n = 0;
        ssize_t got = read(p[0], out, cap - 1);
        close(p[0]);
        if (got > 0) {
            for (ssize_t i = 0; i < got; i++) {
                char c = out[i];
                if (c == '\r') continue;
                if (c == '\n') c = ' ';
                out[n++] = c;
            }
        }
        out[n] = '\0';
        while (n > 0 && out[n - 1] == ' ')
            out[--n] = '\0';
        return 0;
    }
    return -1;
}

/* ---- Recursive-descent integer arithmetic evaluator ($(( ... ))) ---- */

typedef struct {
    const char *p;
} arith_t;

static void arith_skip(arith_t *a)
{
    while (*a->p == ' ' || *a->p == '\t' || *a->p == '\n')
        a->p++;
}

static int32_t arith_or(arith_t *a);

static int32_t arith_primary(arith_t *a)
{
    arith_skip(a);
    if (*a->p == '(') {
        a->p++;
        int32_t v = arith_or(a);
        arith_skip(a);
        if (*a->p == ')')
            a->p++;
        return v;
    }
    if (*a->p == '$')
        a->p++;
    if (isdigit((unsigned char)*a->p)) {
        char *end = NULL;
        long v = strtol(a->p, &end, 0);
        if (end && end > a->p)
            a->p = end;
        return (int32_t)v;
    }
    if (isalpha((unsigned char)*a->p) || *a->p == '_') {
        char name[64];
        size_t n = 0;
        while (*a->p && sh_is_name_char((unsigned char)*a->p) && n + 1 < sizeof(name))
            name[n++] = *a->p++;
        name[n] = '\0';
        const char *val = sh_var_get(name);
        return val ? (int32_t)strtol(val, NULL, 0) : 0;
    }
    return 0;
}

static int32_t arith_unary(arith_t *a)
{
    arith_skip(a);
    if (*a->p == '+') { a->p++; return arith_unary(a); }
    if (*a->p == '-') { a->p++; return -arith_unary(a); }
    if (*a->p == '!') { a->p++; return !arith_unary(a); }
    if (*a->p == '~') { a->p++; return ~arith_unary(a); }
    return arith_primary(a);
}

static int32_t arith_mul(arith_t *a)
{
    int32_t v = arith_unary(a);
    for (;;) {
        arith_skip(a);
        char op = *a->p;
        if (op != '*' && op != '/' && op != '%')
            break;
        a->p++;
        int32_t r = arith_unary(a);
        if (op == '*') v *= r;
        else if (op == '/') v = (r != 0) ? (v / r) : 0;
        else v = (r != 0) ? (v % r) : 0;
    }
    return v;
}

static int32_t arith_add(arith_t *a)
{
    int32_t v = arith_mul(a);
    for (;;) {
        arith_skip(a);
        char op = *a->p;
        if (op != '+' && op != '-')
            break;
        a->p++;
        int32_t r = arith_mul(a);
        v = (op == '+') ? (v + r) : (v - r);
    }
    return v;
}

static int32_t arith_rel(arith_t *a)
{
    int32_t v = arith_add(a);
    for (;;) {
        arith_skip(a);
        if (a->p[0] == '<' && a->p[1] == '=') { a->p += 2; v = (v <= arith_add(a)); }
        else if (a->p[0] == '>' && a->p[1] == '=') { a->p += 2; v = (v >= arith_add(a)); }
        else if (a->p[0] == '<') { a->p++; v = (v < arith_add(a)); }
        else if (a->p[0] == '>') { a->p++; v = (v > arith_add(a)); }
        else break;
    }
    return v;
}

static int32_t arith_eq(arith_t *a)
{
    int32_t v = arith_rel(a);
    for (;;) {
        arith_skip(a);
        if (a->p[0] == '=' && a->p[1] == '=') { a->p += 2; v = (v == arith_rel(a)); }
        else if (a->p[0] == '!' && a->p[1] == '=') { a->p += 2; v = (v != arith_rel(a)); }
        else break;
    }
    return v;
}

static int32_t arith_and(arith_t *a)
{
    int32_t v = arith_eq(a);
    for (;;) {
        arith_skip(a);
        if (a->p[0] == '&' && a->p[1] == '&') {
            a->p += 2;
            int32_t r = arith_eq(a);
            v = (v && r);
        } else {
            break;
        }
    }
    return v;
}

static int32_t arith_or(arith_t *a)
{
    int32_t v = arith_and(a);
    for (;;) {
        arith_skip(a);
        if (a->p[0] == '|' && a->p[1] == '|') {
            a->p += 2;
            int32_t r = arith_and(a);
            v = (v || r);
        } else {
            break;
        }
    }
    return v;
}

int32_t sh_arith_eval(const char *expr)
{
    arith_t a;
    a.p = expr ? expr : "";
    return arith_or(&a);
}

/* ---- Variable / parameter lookup ---- */

static const char *lookup_var(const char *name, char *tmp, size_t tmpcap)
{
    if (!name || !name[0])
        return "";
    if (name[1] == '\0') {
        if (name[0] == '?') {
            snprintf(tmp, tmpcap, "%d", g_last_status);
            return tmp;
        }
        if (name[0] == '$') {
            snprintf(tmp, tmpcap, "%d", (int)getpid());
            return tmp;
        }
        if (name[0] == '#') {
            snprintf(tmp, tmpcap, "%d", sh_pos_argc());
            return tmp;
        }
        if (name[0] == '0')
            return sh_pos_arg0();
        if (name[0] >= '1' && name[0] <= '9') {
            const char *v = sh_pos_get(name[0] - '0');
            return v ? v : "";
        }
        if (name[0] == '@' || name[0] == '*') {
            sh_pos_join(tmp, tmpcap, ' ');
            return tmp;
        }
    }
    const char *v = sh_var_get(name);
    return v ? v : NULL;
}

static void append_str(char *out, size_t *pos, size_t cap, const char *s)
{
    if (!s)
        return;
    while (*s && *pos + 1 < cap)
        out[(*pos)++] = *s++;
}

static void expand_dollar(const char **pp, char *out, size_t *pos, size_t cap)
{
    const char *p = *pp + 1; /* skip '$' */

    /* Arithmetic expansion: $(( ... )) */
    if (p[0] == '(' && p[1] == '(') {
        p += 2;
        char expr[256];
        size_t en = 0;
        int depth = 1;
        while (*p && depth > 0) {
            if (p[0] == '(' && p[1] == '(') {
                depth++;
                if (en + 2 < sizeof(expr)) { expr[en++] = '('; expr[en++] = '('; }
                p += 2;
            } else if (p[0] == ')' && p[1] == ')') {
                depth--;
                p += 2;
                if (depth > 0 && en + 2 < sizeof(expr)) { expr[en++] = ')'; expr[en++] = ')'; }
            } else {
                if (en + 1 < sizeof(expr))
                    expr[en++] = *p;
                p++;
            }
        }
        expr[en] = '\0';
        char expanded[256];
        sh_expand_word(expr, expanded, sizeof(expanded), NULL, NULL);
        char nb[24];
        snprintf(nb, sizeof(nb), "%ld", (long)sh_arith_eval(expanded));
        append_str(out, pos, cap, nb);
        *pp = p;
        return;
    }

    /* Command substitution: $( ... ) */
    if (p[0] == '(') {
        p++;
        char inner[512];
        size_t n = 0;
        int depth = 1;
        int sq = 0, dq = 0;
        while (*p && depth > 0) {
            if (!dq && *p == '\'') sq = !sq;
            else if (!sq && *p == '"') dq = !dq;
            else if (!sq && !dq) {
                if (*p == '(') depth++;
                else if (*p == ')') {
                    depth--;
                    if (depth == 0) { p++; break; }
                }
            }
            if (n + 1 < sizeof(inner))
                inner[n++] = *p;
            p++;
        }
        inner[n] = '\0';
        char got[512];
        sh_capture_cmd(inner, got, sizeof(got));
        append_str(out, pos, cap, got);
        *pp = p;
        return;
    }

    /* Braced parameter expansion: ${...} */
    if (*p == '{') {
        p++;
        int want_len = 0;
        if (*p == '#' && p[1] != '}' && p[1] != '\0') {
            want_len = 1;
            p++;
        }
        char key[64];
        size_t kn = 0;
        if (*p == '?' || *p == '$' || *p == '#' || *p == '@' || *p == '*' ||
            isdigit((unsigned char)*p)) {
            key[kn++] = *p++;
            while (isdigit((unsigned char)key[0]) && isdigit((unsigned char)*p) && kn + 1 < sizeof(key))
                key[kn++] = *p++;
        } else {
            while (*p && sh_is_name_char((unsigned char)*p) && kn + 1 < sizeof(key))
                key[kn++] = *p++;
        }
        key[kn] = '\0';

        /* Extract optional operator + operand up to matching '}' */
        char op[3] = { 0, 0, 0 };
        char arg[256];
        size_t an = 0;
        if (*p && *p != '}') {
            if ((*p == ':' && (p[1] == '-' || p[1] == '=' || p[1] == '+')) ||
                (*p == '%' && p[1] == '%') || (*p == '#' && p[1] == '#')) {
                op[0] = p[0];
                op[1] = p[1];
                p += 2;
            } else if (*p == '-' || *p == '=' || *p == '+' || *p == '%' || *p == '#') {
                op[0] = *p++;
            }
            int depth = 1;
            while (*p && depth > 0) {
                if (*p == '{') depth++;
                else if (*p == '}') {
                    depth--;
                    if (depth == 0) { p++; break; }
                }
                if (an + 1 < sizeof(arg))
                    arg[an++] = *p;
                p++;
            }
        } else if (*p == '}') {
            p++;
        }
        arg[an] = '\0';

        char tmp[256];
        const char *val = lookup_var(key, tmp, sizeof(tmp));
        if (want_len) {
            char nb[16];
            snprintf(nb, sizeof(nb), "%u", (unsigned)(val ? strlen(val) : 0));
            append_str(out, pos, cap, nb);
            *pp = p;
            return;
        }

        if (op[0] == '\0') {
            append_str(out, pos, cap, val);
        } else if (strcmp(op, ":-") == 0 || strcmp(op, "-") == 0) {
            int use_def = (op[0] == ':') ? (!val || !val[0]) : (val == NULL);
            if (use_def) {
                char exp[256];
                sh_expand_word(arg, exp, sizeof(exp), NULL, NULL);
                append_str(out, pos, cap, exp);
            } else {
                append_str(out, pos, cap, val);
            }
        } else if (strcmp(op, ":=") == 0 || strcmp(op, "=") == 0) {
            int use_def = (op[0] == ':') ? (!val || !val[0]) : (val == NULL);
            if (use_def) {
                char exp[256];
                sh_expand_word(arg, exp, sizeof(exp), NULL, NULL);
                if (sh_is_valid_name(key, strlen(key)))
                    sh_var_set(key, exp);
                append_str(out, pos, cap, exp);
            } else {
                append_str(out, pos, cap, val);
            }
        } else if (strcmp(op, ":+") == 0 || strcmp(op, "+") == 0) {
            int use_alt = (op[0] == ':') ? (val && val[0]) : (val != NULL);
            if (use_alt) {
                char exp[256];
                sh_expand_word(arg, exp, sizeof(exp), NULL, NULL);
                append_str(out, pos, cap, exp);
            }
        } else if (op[0] == '%') {
            /* Strip shortest (or longest %%) matching suffix */
            if (val) {
                size_t vlen = strlen(val);
                size_t cut = vlen;
                char pat[256];
                sh_expand_word(arg, pat, sizeof(pat), NULL, NULL);
                if (op[1] == '%') {
                    for (size_t i = 0; i <= vlen; i++) {
                        if (sh_glob_match(pat, val + i)) { cut = i; break; }
                    }
                } else {
                    for (size_t i = vlen + 1; i > 0; i--) {
                        if (sh_glob_match(pat, val + (i - 1))) { cut = i - 1; break; }
                    }
                }
                for (size_t i = 0; i < cut && *pos + 1 < cap; i++)
                    out[(*pos)++] = val[i];
            }
        } else if (op[0] == '#') {
            /* Strip shortest (or longest ##) matching prefix */
            if (val) {
                size_t vlen = strlen(val);
                size_t cut = 0;
                char pat[256];
                char prefix[256];
                sh_expand_word(arg, pat, sizeof(pat), NULL, NULL);
                if (op[1] == '#') {
                    for (size_t i = vlen; i > 0; i--) {
                        size_t cl = i < sizeof(prefix) - 1 ? i : sizeof(prefix) - 1;
                        memcpy(prefix, val, cl);
                        prefix[cl] = '\0';
                        if (sh_glob_match(pat, prefix)) { cut = i; break; }
                    }
                } else {
                    for (size_t i = 0; i <= vlen; i++) {
                        size_t cl = i < sizeof(prefix) - 1 ? i : sizeof(prefix) - 1;
                        memcpy(prefix, val, cl);
                        prefix[cl] = '\0';
                        if (sh_glob_match(pat, prefix)) { cut = i; break; }
                    }
                }
                append_str(out, pos, cap, val + cut);
            }
        }
        *pp = p;
        return;
    }

    /* Special single-char variable: $?, $$, $#, $0-$9, $@, $* */
    if (*p == '?' || *p == '$' || *p == '#' || *p == '@' || *p == '*' ||
        isdigit((unsigned char)*p)) {
        char key[2] = { *p++, '\0' };
        char tmp[256];
        const char *val = lookup_var(key, tmp, sizeof(tmp));
        append_str(out, pos, cap, val);
        *pp = p;
        return;
    }

    /* Normal $NAME */
    if (isalpha((unsigned char)*p) || *p == '_') {
        char key[64];
        size_t kn = 0;
        while (*p && sh_is_name_char((unsigned char)*p) && kn + 1 < sizeof(key))
            key[kn++] = *p++;
        key[kn] = '\0';
        const char *val = sh_var_get(key);
        append_str(out, pos, cap, val);
        *pp = p;
        return;
    }

    /* Literal '$' */
    if (*pos + 1 < cap)
        out[(*pos)++] = '$';
    *pp = p;
}

void sh_expand_word(const char *in, char *out, size_t cap, int *had_quotes, int *has_glob)
{
    size_t pos = 0;
    int sq = 0, dq = 0, quoted = 0, glob = 0;
    const char *p = in;

    if (!cap)
        return;

    /* Tilde expansion only applies to unquoted leading ~ or NAME=~... */
    char til_buf[512];
    if (in[0] == '~' || (strchr(in, '=') && strchr(in, '~'))) {
        /* Only expand tilde if the ~ itself isn't quoted */
        int lead_quoted = (in[0] == '\'' || in[0] == '"' || in[0] == '\\');
        if (!lead_quoted) {
            sh_expand_tilde(in, til_buf, sizeof(til_buf));
            p = til_buf;
        }
    }

    while (*p && pos + 1 < cap) {
        if (!dq && *p == '\'') {
            sq = !sq;
            quoted = 1;
            p++;
            continue;
        }
        if (!sq && *p == '"') {
            dq = !dq;
            quoted = 1;
            p++;
            continue;
        }
        if (!sq && *p == '\\' && p[1]) {
            if (!dq || p[1] == '"' || p[1] == '\\' || p[1] == '$' || p[1] == '`') {
                quoted = 1;
                p++;
                out[pos++] = *p++;
                continue;
            }
        }
        if (!sq && *p == '$') {
            size_t before = pos;
            expand_dollar(&p, out, &pos, cap);
            if (!dq) {
                for (size_t k = before; k < pos; k++) {
                    if (out[k] == '*' || out[k] == '?')
                        glob = 1;
                    else if (out[k] == '[') {
                        for (size_t m = k + 1; m < pos; m++) {
                            if (out[m] == ']') { glob = 1; break; }
                        }
                    }
                }
            }
            continue;
        }
        if (!sq && *p == '`') {
            p++;
            char inner[512];
            size_t n = 0;
            while (*p && *p != '`') {
                if (*p == '\\' && (p[1] == '`' || p[1] == '\\' || p[1] == '$'))
                    p++;
                if (n + 1 < sizeof(inner))
                    inner[n++] = *p;
                p++;
            }
            if (*p == '`')
                p++;
            inner[n] = '\0';
            char got[512];
            sh_capture_cmd(inner, got, sizeof(got));
            append_str(out, &pos, cap, got);
            continue;
        }
        if (!sq && !dq && (*p == '*' || *p == '?' || (*p == '[' && strchr(p + 1, ']') != NULL)))
            glob = 1;
        out[pos++] = *p++;
    }
    out[pos] = '\0';
    if (had_quotes)
        *had_quotes = quoted;
    if (has_glob)
        *has_glob = glob;
}

/* Split a single pipeline stage into raw words, preserving quotes and
 * separating redirection operators (<, >, >>, 2>, 2>>, 2>&1, &>) even
 * when adjacent to words with no spaces. */
int sh_split_words(const char *in, char **out_words, int max_words)
{
    int count = 0;
    const char *p = in;

    while (*p && count < max_words) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;

        /* Standalone redirection operators */
        if (p[0] == '2' && p[1] == '>' && p[2] == '&' && p[3] == '1') {
            out_words[count++] = strdup("2>&1");
            p += 4;
            continue;
        }
        if (p[0] == '2' && p[1] == '>' && p[2] == '>') {
            out_words[count++] = strdup("2>>");
            p += 3;
            continue;
        }
        if (p[0] == '2' && p[1] == '>') {
            out_words[count++] = strdup("2>");
            p += 2;
            continue;
        }
        if (p[0] == '&' && p[1] == '>') {
            out_words[count++] = strdup("&>");
            p += 2;
            continue;
        }
        if (p[0] == '>' && p[1] == '>') {
            out_words[count++] = strdup(">>");
            p += 2;
            continue;
        }
        if (p[0] == '>' || p[0] == '<') {
            char op[2] = { p[0], '\0' };
            out_words[count++] = strdup(op);
            p++;
            continue;
        }

        const char *start = p;
        int sq = 0, dq = 0, paren = 0, bt = 0;
        while (*p) {
            if (!sq && *p == '\\' && p[1]) {
                p += 2;
                continue;
            }
            if (!dq && !bt && *p == '\'') {
                sq = !sq;
                p++;
                continue;
            }
            if (!sq && !bt && *p == '"') {
                dq = !dq;
                p++;
                continue;
            }
            if (!sq && *p == '`') {
                bt = !bt;
                p++;
                continue;
            }
            if (!sq && p[0] == '$' && p[1] == '(') {
                paren++;
                p += 2;
                continue;
            }
            if (!sq && paren > 0) {
                if (*p == '(') paren++;
                else if (*p == ')') paren--;
                p++;
                continue;
            }
            if (!sq && !dq && !bt && paren == 0) {
                if (*p == ' ' || *p == '\t' || *p == '<' || *p == '>')
                    break;
                if (p[0] == '&' && p[1] == '>')
                    break;
            }
            p++;
        }

        size_t len = (size_t)(p - start);
        char *w = (char *)malloc(len + 1);
        if (!w)
            break;
        memcpy(w, start, len);
        w[len] = '\0';
        out_words[count++] = w;
    }
    return count;
}

void sh_free_words(char **words, int n)
{
    for (int i = 0; i < n; i++) {
        free(words[i]);
        words[i] = NULL;
    }
}
