/*
 * /bin/sh — the crisp OS POSIX-enough shell
 *
 * Interactive login shell and script interpreter:
 * quoting, tilde, globs, pipes, redirection, background jobs,
 * source/., alias, if/for/while, $(...), history, tab completion.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <dirent.h>
#include <ctype.h>
#include <signal.h>
#include <crisp_tty.h>
#include "syscall.h"

extern int32_t sys_call3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);

#define LINE_MAX  640
#define MAX_ARGS  24
#define MAX_PIPE  4
#define MAX_ALIAS 8
#define MAX_GLOB  16

static int g_last_status;
static char g_alias_n[MAX_ALIAS][16];
static char g_alias_v[MAX_ALIAS][64];
static int  g_alias_count;

static int run_script_file(const char *path);
static int exec_line(const char *raw);
static int exec_block(char lines[][LINE_MAX], int nlines, int *idx);
static void quote_split_prepare(const char *in, char *out, size_t cap);
static void restore_spaces(char *s);

static int is_name_char(int c)
{
    return isalnum(c) || c == '_';
}

static const char *alias_lookup(const char *name)
{
    for (int i = 0; i < g_alias_count; i++) {
        if (strcmp(g_alias_n[i], name) == 0)
            return g_alias_v[i];
    }
    return NULL;
}

static void expand_vars(const char *in, char *out, size_t cap, int dq)
{
    size_t pos = 0;
    while (*in && pos + 1 < cap) {
        if (*in == '\\' && in[1] && !dq) {
            in++;
            out[pos++] = *in++;
            continue;
        }
        if (*in == '$') {
            in++;
            if (*in == '?') {
                in++;
                char nb[12];
                snprintf(nb, sizeof(nb), "%d", g_last_status);
                for (const char *s = nb; *s && pos + 1 < cap; s++)
                    out[pos++] = *s;
                continue;
            }
            char key[24];
            size_t n = 0;
            int braced = (*in == '{');
            if (braced) in++;
            while (*in && n + 1 < sizeof(key) && is_name_char((unsigned char)*in))
                key[n++] = *in++;
            if (braced && *in == '}') in++;
            key[n] = '\0';
            const char *val = getenv(key);
            if (val) {
                while (*val && pos + 1 < cap)
                    out[pos++] = *val++;
            }
            continue;
        }
        out[pos++] = *in++;
    }
    out[pos] = '\0';
}

static int capture_cmd(const char *cmd, char *out, size_t cap)
{
    int p[2];
    if (pipe(p) != 0)
        return -1;
    int saved = dup(STDOUT_FILENO);
    dup2(p[1], STDOUT_FILENO);
    close(p[1]);
    char *argv[3];
    argv[0] = "sh";
    argv[1] = "-c";
    argv[2] = (char *)cmd;
    int pid = crisp_spawn("/bin/sh", 3, argv, 0);
    dup2(saved, STDOUT_FILENO);
    close(saved);
    size_t n = 0;
    char c;
    while (n + 1 < cap && read(p[0], &c, 1) == 1) {
        if (c == '\n')
            c = ' ';
        out[n++] = c;
    }
    out[n] = '\0';
    close(p[0]);
    if (pid > 0) {
        int st = 0;
        waitpid(pid, &st, 0);
    }
    while (n > 0 && out[n - 1] == ' ')
        out[--n] = '\0';
    return 0;
}

static void expand_subst(const char *in, char *out, size_t cap)
{
    size_t pos = 0;
    while (*in && pos + 1 < cap) {
        if (in[0] == '$' && in[1] == '(') {
            in += 2;
            char inner[LINE_MAX];
            size_t n = 0;
            int depth = 1;
            while (*in && depth && n + 1 < sizeof(inner)) {
                if (*in == '(') depth++;
                else if (*in == ')') {
                    depth--;
                    if (depth == 0) { in++; break; }
                }
                inner[n++] = *in++;
            }
            inner[n] = '\0';
            char got[LINE_MAX];
            capture_cmd(inner, got, sizeof(got));
            for (const char *s = got; *s && pos + 1 < cap; s++)
                out[pos++] = *s;
            continue;
        }
        out[pos++] = *in++;
    }
    out[pos] = '\0';
}

static void expand_tilde(const char *in, char *out, size_t cap)
{
    const char *home = getenv("HOME");
    if (!home)
        home = "/";

    /* Leading ~ or ~/... */
    if (in[0] == '~' && (in[1] == '\0' || in[1] == '/')) {
        snprintf(out, cap, "%s%s", home, in + 1);
        return;
    }

    /* Assignment NAME=VALUE: expand ~ right after '=' and after any ':' (e.g. PATH=~/scripts:$PATH) */
    const char *eq = strchr(in, '=');
    if (eq && eq > in) {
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

static int glob_match(const char *pat, const char *str)
{
    while (*pat) {
        if (*pat == '*') {
            pat++;
            if (!*pat) return 1;
            while (*str) {
                if (glob_match(pat, str)) return 1;
                str++;
            }
            return glob_match(pat, str);
        }
        if (*pat == '?') {
            if (!*str) return 0;
            pat++; str++;
            continue;
        }
        if (*pat != *str) return 0;
        pat++; str++;
    }
    return *str == '\0';
}

static int expand_glob(const char *word, char out[][512], int max)
{
    const char *star = strchr(word, '*');
    const char *q = strchr(word, '?');
    if (!star && !q) {
        strncpy(out[0], word, 511);
        out[0][511] = '\0';
        return 1;
    }
    char dir[512];
    const char *base = word;
    const char *slash = strrchr(word, '/');
    if (slash) {
        size_t n = (size_t)(slash - word);
        if (n == 0) { dir[0] = '/'; dir[1] = '\0'; }
        else {
            if (n >= sizeof(dir)) n = sizeof(dir) - 1;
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
        if (glob_match(base, ent->d_name)) {
            if (slash) {
                snprintf(out[n], 512, "%s/%s", dir[0] == '.' && dir[1] == '\0' ? "" : dir, ent->d_name);
                if (dir[0] == '.' && dir[1] == '\0')
                    strncpy(out[n], ent->d_name, 511);
            } else {
                strncpy(out[n], ent->d_name, 511);
            }
            out[n][511] = '\0';
            n++;
        }
    }
    closedir(d);
    if (n == 0) {
        strncpy(out[0], word, 511);
        out[0][511] = '\0';
        return 1;
    }
    return n;
}

static int tokenize(char *line, char **argv, int max)
{
    int argc = 0;
    char *p = line;
    while (*p && argc < max) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (*p) *p++ = '\0';
    }
    return argc;
}

static int builtin_test(int argc, char **argv)
{
    int end = argc;
    if (strcmp(argv[0], "[") == 0 && end > 1 && strcmp(argv[end - 1], "]") == 0)
        end--;
    int n = end - 1;
    if (n <= 0) return 1;
    if (n == 1) return argv[1][0] ? 0 : 1;
    if (n == 2) {
        struct stat st;
        if (strcmp(argv[1], "-f") == 0)
            return (stat(argv[2], &st) == 0 && S_ISREG(st.st_mode)) ? 0 : 1;
        if (strcmp(argv[1], "-d") == 0)
            return (stat(argv[2], &st) == 0 && S_ISDIR(st.st_mode)) ? 0 : 1;
        if (strcmp(argv[1], "-e") == 0)
            return (stat(argv[2], &st) == 0) ? 0 : 1;
        if (strcmp(argv[1], "-z") == 0)
            return argv[2][0] == '\0' ? 0 : 1;
        if (strcmp(argv[1], "-n") == 0)
            return argv[2][0] != '\0' ? 0 : 1;
    }
    if (n == 3) {
        if (strcmp(argv[2], "=") == 0 || strcmp(argv[2], "==") == 0)
            return strcmp(argv[1], argv[3]) == 0 ? 0 : 1;
        if (strcmp(argv[2], "!=") == 0)
            return strcmp(argv[1], argv[3]) != 0 ? 0 : 1;
    }
    return 1;
}

static int apply_redir(char **argv, int argc, int *saved0, int *saved1, int *saved2)
{
    *saved0 = *saved1 = *saved2 = -1;
    int outc = 0;
    char *kept[MAX_ARGS];
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "<") == 0 && i + 1 < argc) {
            int fd = open(argv[++i], O_RDONLY);
            if (fd < 0) { printf("sh: cannot open %s\n", argv[i]); return -1; }
            *saved0 = dup(STDIN_FILENO);
            dup2(fd, STDIN_FILENO);
            close(fd);
        } else if ((strcmp(argv[i], ">") == 0 || strcmp(argv[i], ">>") == 0) && i + 1 < argc) {
            int app = (argv[i][1] == '>');
            int fd = open(argv[++i], O_WRONLY | O_CREAT | (app ? O_APPEND : O_TRUNC));
            if (fd < 0) { printf("sh: cannot create %s\n", argv[i]); return -1; }
            if (app) lseek(fd, 0, SEEK_END);
            *saved1 = dup(STDOUT_FILENO);
            dup2(fd, STDOUT_FILENO);
            close(fd);
        } else if (strcmp(argv[i], "2>") == 0 && i + 1 < argc) {
            int fd = open(argv[++i], O_WRONLY | O_CREAT | O_TRUNC);
            if (fd < 0) { printf("sh: cannot create %s\n", argv[i]); return -1; }
            *saved2 = dup(STDERR_FILENO);
            dup2(fd, STDERR_FILENO);
            close(fd);
        } else if (strcmp(argv[i], "2>&1") == 0) {
            *saved2 = dup(STDERR_FILENO);
            dup2(STDOUT_FILENO, STDERR_FILENO);
        } else {
            kept[outc++] = argv[i];
        }
    }
    for (int i = 0; i < outc; i++)
        argv[i] = kept[i];
    argv[outc] = NULL;
    return outc;
}

static void restore_redir(int saved0, int saved1, int saved2)
{
    if (saved0 >= 0) { dup2(saved0, STDIN_FILENO); close(saved0); }
    if (saved1 >= 0) { dup2(saved1, STDOUT_FILENO); close(saved1); }
    if (saved2 >= 0) { dup2(saved2, STDERR_FILENO); close(saved2); }
}

static int run_builtin(int argc, char **argv)
{
    const char *c = argv[0];
    if (strcmp(c, "exit") == 0)
        exit(argc >= 2 ? atoi(argv[1]) : g_last_status);
    if (strcmp(c, "true") == 0) return 0;
    if (strcmp(c, "false") == 0) return 1;
    if (strcmp(c, "pwd") == 0) {
        char buf[512];
        if (getcwd(buf, sizeof(buf))) printf("%s\n", buf);
        return 0;
    }
    if (strcmp(c, "cd") == 0) {
        char tmp[512];
        const char *dir = (argc >= 2) ? argv[1] : getenv("HOME");
        if (!dir) dir = "/";
        expand_tilde(dir, tmp, sizeof(tmp));
        if (chdir(tmp) != 0) {
            printf("sh: cd: %s: no such directory\n", tmp);
            return 1;
        }
        return 0;
    }
    if (strcmp(c, "echo") == 0) {
        int nl = 1, start = 1;
        if (argc >= 2 && strcmp(argv[1], "-n") == 0) { nl = 0; start = 2; }
        for (int i = start; i < argc; i++) {
            if (i > start) putchar(' ');
            fputs(argv[i], stdout);
        }
        if (nl) putchar('\n');
        return 0;
    }
    if (strcmp(c, "export") == 0) {
        for (int i = 1; i < argc; i++) {
            char *eq = strchr(argv[i], '=');
            if (eq) {
                *eq = '\0';
                setenv(argv[i], eq + 1, 1);
            }
        }
        return 0;
    }
    if (strcmp(c, "unset") == 0) {
        for (int i = 1; i < argc; i++)
            unsetenv(argv[i]);
        return 0;
    }
    if (strcmp(c, "env") == 0) {
        char k[24], v[96];
        for (int i = 0; sys_call3(SYS_ENV_AT, (uint32_t)i, (uint32_t)(uintptr_t)k, (uint32_t)(uintptr_t)v) == 0; i++)
            printf("%s=%s\n", k, v);
        return 0;
    }
    if (strcmp(c, "test") == 0 || strcmp(c, "[") == 0)
        return builtin_test(argc, argv);
    if (strcmp(c, "help") == 0) {
        char *hargv[3];
        hargv[0] = "crisp-help";
        hargv[1] = (argc >= 2) ? argv[1] : NULL;
        hargv[2] = NULL;
        return crisp_spawnp("crisp-help", argc >= 2 ? 2 : 1, hargv, 1);
    }
    if (strcmp(c, "source") == 0 || strcmp(c, ".") == 0) {
        if (argc < 2) { printf("usage: source <file>\n"); return 1; }
        return run_script_file(argv[1]);
    }
    if (strcmp(c, "alias") == 0) {
        if (argc == 1) {
            for (int i = 0; i < g_alias_count; i++)
                printf("alias %s='%s'\n", g_alias_n[i], g_alias_v[i]);
            return 0;
        }
        for (int i = 1; i < argc; i++) {
            char *eq = strchr(argv[i], '=');
            if (!eq || g_alias_count >= MAX_ALIAS) continue;
            *eq = '\0';
            strncpy(g_alias_n[g_alias_count], argv[i], 15);
            strncpy(g_alias_v[g_alias_count], eq + 1, 63);
            g_alias_n[g_alias_count][15] = '\0';
            g_alias_v[g_alias_count][63] = '\0';
            g_alias_count++;
        }
        return 0;
    }
    if (strcmp(c, "unalias") == 0) {
        if (argc < 2) return 1;
        for (int i = 0; i < g_alias_count; i++) {
            if (strcmp(g_alias_n[i], argv[1]) == 0) {
                for (int j = i + 1; j < g_alias_count; j++) {
                    strcpy(g_alias_n[j - 1], g_alias_n[j]);
                    strcpy(g_alias_v[j - 1], g_alias_v[j]);
                }
                g_alias_count--;
                break;
            }
        }
        return 0;
    }
    if (strcmp(c, "read") == 0) {
        char buf[LINE_MAX];
        if (!fgets(buf, sizeof(buf), stdin)) return 1;
        size_t n = strlen(buf);
        while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = '\0';
        if (argc >= 2) setenv(argv[1], buf, 1);
        return 0;
    }
    return -1;
}

static int spawn_one(int argc, char **argv, int wait)
{
    int rc = run_builtin(argc, argv);
    if (rc >= 0)
        return rc;
    rc = crisp_spawnp(argv[0], argc, argv, wait);
    if (rc < 0) {
        printf("sh: %s: not found\n", argv[0]);
        return wait ? 127 : -1;
    }
    return rc;
}

static int run_pipeline(char *cmd, int background)
{
    char *stages[MAX_PIPE];
    int nstg = 0;
    char *p = cmd;
    stages[nstg++] = p;
    {
        int sq = 0, dq = 0;
        while (*p && nstg < MAX_PIPE) {
            if (!dq && *p == '\'') sq = !sq;
            else if (!sq && *p == '"') dq = !dq;
            else if (!sq && !dq && *p == '|' && p[1] != '|') {
                *p++ = '\0';
                stages[nstg++] = p;
                continue;
            }
            p++;
        }
    }

    int pipes[MAX_PIPE][2];
    for (int i = 0; i < MAX_PIPE; i++)
        pipes[i][0] = pipes[i][1] = -1;
    for (int i = 0; i < nstg - 1; i++) {
        if (pipe(pipes[i]) != 0) {
            printf("sh: pipe failed\n");
            return 1;
        }
    }

    int saved0 = dup(STDIN_FILENO);
    int saved1 = dup(STDOUT_FILENO);
    int last_rc = 0;
    int pids[MAX_PIPE];
    for (int i = 0; i < nstg; i++)
        pids[i] = -1;

    for (int s = 0; s < nstg; s++) {
        char quoted[LINE_MAX];
        char *rawv[MAX_ARGS];
        quote_split_prepare(stages[s], quoted, sizeof(quoted));
        int argc = tokenize(quoted, rawv, MAX_ARGS);
        char *argv[MAX_ARGS];
        for (int qi = 0; qi < argc; qi++) {
            restore_spaces(rawv[qi]);
            argv[qi] = rawv[qi];
        }
        if (argc == 0) continue;

        if (s == 0) {
            const char *al = alias_lookup(argv[0]);
            if (al) {
                char rebuilt[LINE_MAX];
                snprintf(rebuilt, sizeof(rebuilt), "%s", al);
                for (int i = 1; i < argc; i++) {
                    size_t n = strlen(rebuilt);
                    snprintf(rebuilt + n, sizeof(rebuilt) - n, " %s", argv[i]);
                }
                dup2(saved0, STDIN_FILENO);
                dup2(saved1, STDOUT_FILENO);
                close(saved0); close(saved1);
                for (int i = 0; i < nstg - 1; i++) { close(pipes[i][0]); close(pipes[i][1]); }
                return exec_line(rebuilt);
            }
        }

        /* Pipes first, then explicit redirects so `>` / `<` override the pipe. */
        if (s > 0)
            dup2(pipes[s - 1][0], STDIN_FILENO);
        else
            dup2(saved0, STDIN_FILENO);
        if (s < nstg - 1)
            dup2(pipes[s][1], STDOUT_FILENO);
        else
            dup2(saved1, STDOUT_FILENO);

        int r0, r1, r2;
        argc = apply_redir(argv, argc, &r0, &r1, &r2);
        if (argc < 0) {
            last_rc = 1;
            break;
        }

        /* Close raw pipe ends the child must not inherit. A reader that
         * still holds the write end will never see EOF. */
        if (s > 0 && pipes[s - 1][0] >= 0) {
            close(pipes[s - 1][0]);
            pipes[s - 1][0] = -1;
        }
        if (s < nstg - 1 && pipes[s][1] >= 0) {
            close(pipes[s][1]);
            pipes[s][1] = -1;
        }
        if (s > 0 && pipes[s - 1][1] >= 0) {
            close(pipes[s - 1][1]);
            pipes[s - 1][1] = -1;
        }

        int wait = (!background && s == nstg - 1);
        int rc = spawn_one(argc, argv, wait);
        restore_redir(r0, r1, r2);
        if (!wait && rc > 0)
            pids[s] = rc;
        last_rc = wait ? rc : 0;
    }

    for (int i = 0; i < nstg - 1; i++) {
        if (pipes[i][0] >= 0) close(pipes[i][0]);
        if (pipes[i][1] >= 0) close(pipes[i][1]);
    }

    dup2(saved0, STDIN_FILENO);
    dup2(saved1, STDOUT_FILENO);
    close(saved0);
    close(saved1);

    if (!background) {
        for (int i = 0; i < nstg - 1; i++) {
            if (pids[i] > 0) {
                int st = 0;
                waitpid(pids[i], &st, 0);
            }
        }
    } else if (pids[nstg - 1] > 0) {
        printf("[%d]\n", pids[nstg - 1]);
    } else {
        /* last stage may have been waited if nstg==1 and wait true; background forces wait false */
    }
    return last_rc;
}

static void quote_split_prepare(const char *in, char *out, size_t cap)
{
    /* Expand quotes into a tokenizable line, keeping spaces inside quotes as \x1f */
    size_t pos = 0;
    int sq = 0, dq = 0;
    while (*in && pos + 1 < cap) {
        char c = *in++;
        if (!sq && !dq && (c == ' ' || c == '\t')) {
            out[pos++] = ' ';
            continue;
        }
        if (!dq && c == '\'') { sq = !sq; continue; }
        if (!sq && c == '"') { dq = !dq; continue; }
        if (!sq && !dq && c == '\\' && *in) {
            out[pos++] = *in++;
            continue;
        }
        if ((sq || dq) && (c == ' ' || c == '\t'))
            out[pos++] = '\x1f';
        else
            out[pos++] = c;
    }
    out[pos] = '\0';
}

static void restore_spaces(char *s)
{
    for (; *s; s++)
        if (*s == '\x1f') *s = ' ';
}

static int run_simple_text(char *line, int background)
{
    char subst[LINE_MAX], vars[LINE_MAX], quoted[LINE_MAX];
    expand_subst(line, subst, sizeof(subst));

    /* Expand vars outside single quotes by a simple scan */
    {
        if (!strchr(subst, '\'') && !strchr(subst, '"'))
            expand_vars(subst, vars, sizeof(vars), 0);
        else {
            /* Quoted path: expand $ only in double quotes / unquoted */
            size_t p = 0;
            int sq = 0, dq = 0;
            const char *in = subst;
            while (*in && p + 1 < sizeof(vars)) {
                if (!dq && *in == '\'') { sq = !sq; vars[p++] = *in++; continue; }
                if (!sq && *in == '"') { dq = !dq; vars[p++] = *in++; continue; }
                if (!sq && *in == '$') {
                    char one[LINE_MAX];
                    const char *start = in;
                    in++;
                    if (*in == '?') in++;
                    else {
                        if (*in == '{') { in++; while (*in && *in != '}') in++; if (*in == '}') in++; }
                        else while (*in && is_name_char((unsigned char)*in)) in++;
                    }
                    size_t n = (size_t)(in - start);
                    char save = *in;
                    /* expand_vars needs the $... sequence */
                    char seq[32];
                    if (n >= sizeof(seq)) n = sizeof(seq) - 1;
                    memcpy(seq, start, n);
                    seq[n] = '\0';
                    (void)save;
                    expand_vars(seq, one, sizeof(one), 0);
                    for (const char *s = one; *s && p + 1 < sizeof(vars); s++)
                        vars[p++] = *s;
                    continue;
                }
                vars[p++] = *in++;
            }
            vars[p] = '\0';
        }
    }

    quote_split_prepare(vars, quoted, sizeof(quoted));

    /* Tokenize, tilde, glob (heap-allocate large scratch arrays so recursive
     * `source` / `.` calls never overflow the 32 KB shell stack). */
    char *rawv[MAX_ARGS];
    int rawc = tokenize(quoted, rawv, MAX_ARGS);
    char (*store)[512] = (char (*)[512])malloc((size_t)MAX_ARGS * 512U);
    char (*gl)[512] = (char (*)[512])malloc((size_t)MAX_GLOB * 512U);
    char *argv[MAX_ARGS];
    int argc = 0;
    if (!store || !gl) {
        free(store);
        free(gl);
        puts("sh: out of memory");
        return 1;
    }
    for (int i = 0; i < rawc && argc < MAX_ARGS; i++) {
        restore_spaces(rawv[i]);
        char til[512];
        expand_tilde(rawv[i], til, sizeof(til));
        int gn = expand_glob(til, gl, MAX_GLOB);
        for (int g = 0; g < gn && argc < MAX_ARGS; g++) {
            strncpy(store[argc], gl[g], 511);
            store[argc][511] = '\0';
            argv[argc] = store[argc];
            argc++;
        }
    }
    free(gl);
    if (argc == 0) {
        free(store);
        return 0;
    }

    if (argc == 1 && strchr(argv[0], '=') && argv[0][0] != '=') {
        char *eq = strchr(argv[0], '=');
        *eq = '\0';
        setenv(argv[0], eq + 1, 1);
        if (strcmp(argv[0], "CURSOR") == 0) {
            const char *cv = eq + 1;
            if (strcmp(cv, "underline") == 0) {
                fputs("\x1b[4 q", stdout);
                fflush(stdout);
            } else if (strcmp(cv, "block") == 0) {
                fputs("\x1b[2 q", stdout);
                fflush(stdout);
            }
        }
        free(store);
        return 0;
    }

    /* Rebuild a command string for pipeline splitter using expanded argv.
     * Re-quote args so spaces in filenames survive the second tokenize. */
    char rebuilt[LINE_MAX];
    rebuilt[0] = '\0';
    for (int i = 0; i < argc; i++) {
        size_t n = strlen(rebuilt);
        int need_quote = 0;
        for (const char *s = argv[i]; *s; s++) {
            if (*s == ' ' || *s == '\t' || *s == '|' || *s == '"' || *s == '\'') {
                need_quote = 1;
                break;
            }
        }
        if (need_quote)
            snprintf(rebuilt + n, sizeof(rebuilt) - n, "%s\"%s\"", i ? " " : "", argv[i]);
        else
            snprintf(rebuilt + n, sizeof(rebuilt) - n, "%s%s", i ? " " : "", argv[i]);
    }
    free(store);
    return run_pipeline(rebuilt, background);
}

static int exec_line(const char *raw)
{
    char buf[LINE_MAX];
    strncpy(buf, raw, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    char *hash = strchr(buf, '#');
    if (hash && (hash == buf || hash[-1] == ' ' || hash[-1] == '\t'))
        *hash = '\0';

    char *p = buf;
    int mode = 0;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char *next = p;
        int next_mode = 0;
        int sq = 0, dq = 0;
        while (*next) {
            if (!dq && *next == '\'') sq = !sq;
            else if (!sq && *next == '"') dq = !dq;
            else if (!sq && !dq) {
                if (*next == ';') { *next++ = '\0'; next_mode = 0; break; }
                if (next[0] == '&' && next[1] == '&') { *next = '\0'; next += 2; next_mode = 1; break; }
                if (next[0] == '|' && next[1] == '|') { *next = '\0'; next += 2; next_mode = 2; break; }
            }
            next++;
        }
        int should = (mode == 0) || (mode == 1 && g_last_status == 0) || (mode == 2 && g_last_status != 0);
        if (should) {
            char *cmd = p;
            while (*cmd == ' ' || *cmd == '\t') cmd++;
            size_t n = strlen(cmd);
            while (n && (cmd[n - 1] == ' ' || cmd[n - 1] == '\t')) cmd[--n] = '\0';
            int bg = 0;
            if (n && cmd[n - 1] == '&' && (n == 1 || cmd[n - 2] != '&')) {
                bg = 1;
                cmd[--n] = '\0';
                while (n && (cmd[n - 1] == ' ' || cmd[n - 1] == '\t')) cmd[--n] = '\0';
            }
            if (cmd[0])
                g_last_status = run_simple_text(cmd, bg);
        }
        mode = next_mode;
        p = next;
    }
    return g_last_status;
}

static int startswith_word(const char *s, const char *w)
{
    size_t n = strlen(w);
    return strncmp(s, w, n) == 0 && (s[n] == '\0' || s[n] == ' ' || s[n] == '\t');
}

static int exec_block(char lines[][LINE_MAX], int nlines, int *idx)
{
    char *line = lines[*idx];
    while (*line == ' ' || *line == '\t') line++;

    if (startswith_word(line, "if")) {
        char *cond = line + 2;
        while (*cond == ' ') cond++;
        char *thenp = strstr(cond, "; then");
        if (thenp) *thenp = '\0';
        int cond_rc = exec_line(cond);
        int taken = (cond_rc == 0);
        int ran = 0;
        (*idx)++;
        while (*idx < nlines) {
            char *l = lines[*idx];
            while (*l == ' ' || *l == '\t') l++;
            if (startswith_word(l, "fi")) { (*idx)++; break; }
            if (startswith_word(l, "elif")) {
                if (taken && !ran) { /* skip until else/fi handled below */ }
                char *c2 = l + 4;
                while (*c2 == ' ') c2++;
                char *t2 = strstr(c2, "; then");
                if (t2) *t2 = '\0';
                if (!taken) {
                    taken = (exec_line(c2) == 0);
                    ran = 0;
                } else {
                    taken = 0;
                }
                (*idx)++;
                continue;
            }
            if (startswith_word(l, "else")) {
                taken = !taken && !ran ? 1 : (ran ? 0 : !taken);
                if (!ran && taken) { /* else branch */ }
                (*idx)++;
                /* After else, taken means run else */
                continue;
            }
            if (taken && !ran) {
                exec_line(l);
            }
            if (taken) ran = 1;
            (*idx)++;
        }
        return g_last_status;
    }

    if (startswith_word(line, "for")) {
        char *rest = line + 3;
        while (*rest == ' ') rest++;
        char var[16];
        int vn = 0;
        while (*rest && *rest != ' ' && vn + 1 < (int)sizeof(var))
            var[vn++] = *rest++;
        var[vn] = '\0';
        while (*rest == ' ') rest++;
        if (startswith_word(rest, "in")) rest += 2;
        while (*rest == ' ') rest++;
        char *dop = strstr(rest, "; do");
        if (dop) *dop = '\0';
        char words[LINE_MAX];
        strncpy(words, rest, sizeof(words) - 1);
        words[sizeof(words) - 1] = '\0';
        int body = *idx + 1;
        int end = body;
        while (end < nlines) {
            char *l = lines[end];
            while (*l == ' ' || *l == '\t') l++;
            if (startswith_word(l, "done")) break;
            end++;
        }
        char *argv[MAX_ARGS];
        int argc = tokenize(words, argv, MAX_ARGS);
        for (int i = 0; i < argc; i++) {
            setenv(var, argv[i], 1);
            for (int b = body; b < end; b++)
                exec_line(lines[b]);
        }
        *idx = (end < nlines) ? end + 1 : end;
        return g_last_status;
    }

    if (startswith_word(line, "while")) {
        char *cond = line + 5;
        while (*cond == ' ') cond++;
        char *dop = strstr(cond, "; do");
        if (dop) *dop = '\0';
        int body = *idx + 1;
        int end = body;
        while (end < nlines) {
            char *l = lines[end];
            while (*l == ' ' || *l == '\t') l++;
            if (startswith_word(l, "done")) break;
            end++;
        }
        int guard = 0;
        while (exec_line(cond) == 0 && guard++ < 256) {
            for (int b = body; b < end; b++)
                exec_line(lines[b]);
        }
        *idx = (end < nlines) ? end + 1 : end;
        return g_last_status;
    }

    exec_line(line);
    (*idx)++;
    return g_last_status;
}

static int run_lines(char lines[][LINE_MAX], int nlines)
{
    int idx = 0;
    while (idx < nlines)
        exec_block(lines, nlines, &idx);
    return g_last_status;
}

static int run_script_file(const char *path)
{
    FILE *fp = fopen(path, "r");
    if (!fp) {
        printf("sh: cannot open %s\n", path);
        return 1;
    }
    char (*lines)[LINE_MAX] = (char (*)[LINE_MAX])malloc(32U * LINE_MAX);
    int n = 0;
    char line[LINE_MAX];
    int rc;

    if (!lines) {
        fclose(fp);
        puts("sh: out of memory");
        return 1;
    }
    while (n < 32 && fgets(line, sizeof(line), fp)) {
        size_t L = strlen(line);
        while (L && (line[L - 1] == '\n' || line[L - 1] == '\r'))
            line[--L] = '\0';
        strncpy(lines[n], line, LINE_MAX - 1);
        lines[n][LINE_MAX - 1] = '\0';
        n++;
    }
    fclose(fp);
    rc = run_lines(lines, n);
    free(lines);
    return rc;
}

#define TAB_MATCH_MAX 48

static void tab_add(char names[][256], int *n, const char *name, const char *prefix, size_t plen)
{
    if (!name || !name[0] || *n >= TAB_MATCH_MAX)
        return;
    if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
        return;
    if (strncmp(name, prefix, plen) != 0)
        return;
    for (int i = 0; i < *n; i++) {
        if (strcmp(names[i], name) == 0)
            return;
    }
    strncpy(names[*n], name, 255);
    names[*n][255] = '\0';
    (*n)++;
}

static void tab_scan_dir(char names[][256], int *n, const char *dir,
                         const char *prefix, size_t plen)
{
    DIR *d = opendir(dir && dir[0] ? dir : ".");
    if (!d)
        return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL)
        tab_add(names, n, ent->d_name, prefix, plen);
    closedir(d);
}

static int tab_is_dir(const char *dir, const char *name)
{
    char path[512];
    struct stat st;
    if (!dir || !dir[0] || strcmp(dir, ".") == 0)
        snprintf(path, sizeof(path), "%s", name);
    else if (dir[strlen(dir) - 1] == '/')
        snprintf(path, sizeof(path), "%s%s", dir, name);
    else
        snprintf(path, sizeof(path), "%s/%s", dir, name);
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static void tab_complete(char *buf, size_t *len, size_t *cursor, size_t cap)
{
    size_t start = *cursor;
    size_t end = *cursor;
    while (start > 0 && buf[start - 1] != ' ' && buf[start - 1] != '=' && buf[start - 1] != ':')
        start--;
    while (end < *len && buf[end] != ' ' && buf[end] != ':')
        end++;

    int in_assign = (start > 0 && (buf[start - 1] == '=' || buf[start - 1] == ':'));

    char word[512];
    size_t wlen = end - start;
    if (wlen >= sizeof(word))
        wlen = sizeof(word) - 1;
    memcpy(word, buf + start, wlen);
    word[wlen] = '\0';

    char dir[512];
    char scan_dir[512];
    const char *prefix = word;
    dir[0] = '\0';
    char *slash = strrchr(word, '/');
    if (slash) {
        size_t dlen = (size_t)(slash - word) + 1;
        if (dlen >= sizeof(dir))
            dlen = sizeof(dir) - 1;
        memcpy(dir, word, dlen);
        dir[dlen] = '\0';
        prefix = slash + 1;
    }
    size_t plen = strlen(prefix);

    /* Expand leading ~/ when opening the directory, while keeping ~/ in typed text */
    if (dir[0] == '~' && (dir[1] == '\0' || dir[1] == '/'))
        expand_tilde(dir, scan_dir, sizeof(scan_dir));
    else
        snprintf(scan_dir, sizeof(scan_dir), "%s", dir[0] ? dir : ".");

    char names[TAB_MATCH_MAX][256];
    int matches = 0;
    int command_pos = (start == 0 && !in_assign);

    if (command_pos && !slash) {
        const char *path_env = getenv("PATH");
        if (!path_env) path_env = "/bin";
        const char *pp = path_env;
        while (*pp) {
            const char *sep = strchr(pp, ':');
            size_t dlen = sep ? (size_t)(sep - pp) : strlen(pp);
            char pdir[512];
            if (dlen >= sizeof(pdir)) dlen = sizeof(pdir) - 1;
            memcpy(pdir, pp, dlen);
            pdir[dlen] = '\0';
            tab_scan_dir(names, &matches, pdir[0] ? pdir : ".", prefix, plen);
            if (!sep) break;
            pp = sep + 1;
        }
        const char *builtins[] = { "cd", "pwd", "echo", "export", "unset", "env", "exit",
                                   "alias", "unalias", "source", "help", "test", "[", NULL };
        for (int i = 0; builtins[i]; i++)
            tab_add(names, &matches, builtins[i], prefix, plen);
    } else {
        tab_scan_dir(names, &matches, scan_dir, prefix, plen);
    }

    if (matches <= 0)
        return;

    char repl[512];
    size_t rlen = 0;
    if (dir[0]) {
        size_t dlen = strlen(dir);
        if (dlen >= sizeof(repl))
            dlen = sizeof(repl) - 1;
        memcpy(repl, dir, dlen);
        rlen = dlen;
    }

    size_t common = strlen(names[0]);
    for (int i = 1; i < matches; i++) {
        size_t k = 0;
        while (k < common && names[0][k] && names[0][k] == names[i][k])
            k++;
        common = k;
    }
    if (rlen + common >= sizeof(repl))
        common = sizeof(repl) - 1 - rlen;
    memcpy(repl + rlen, names[0], common);
    rlen += common;

    int unique = (matches == 1);
    if (unique) {
        int isdir = tab_is_dir(command_pos && !slash ? NULL : scan_dir, names[0]);
        if (command_pos && !slash)
            isdir = 0;
        if (rlen + 1 < sizeof(repl)) {
            if (isdir)
                repl[rlen++] = '/';
            else if (!in_assign)
                repl[rlen++] = ' ';
        }
    }
    repl[rlen] = '\0';

    if (rlen > wlen || unique) {
        size_t tail = *len - end;
        if (start + rlen + tail + 1 < cap) {
            memmove(buf + start + rlen, buf + end, tail + 1);
            memcpy(buf + start, repl, rlen);
            *len = start + rlen + tail;
            *cursor = start + rlen;
        }
    }

    if (!unique && common <= plen) {
        putchar('\n');
        for (int i = 0; i < matches; i++) {
            fputs(names[i], stdout);
            putchar(i + 1 == matches ? '\n' : ' ');
        }
    }
}

static void format_prompt(char *out, size_t cap)
{
    const char *user = getenv("USER");
    const char *home = getenv("HOME");
    const char *mounted = getenv("HOME_MOUNTED");
    char cwd[512];
    if (!getcwd(cwd, sizeof(cwd))) strcpy(cwd, "/");
    if (!user) user = "the crisp";
    int home_ok = mounted && strcmp(mounted, "1") == 0;
    char short_cwd[512];
    if (home_ok && home && strlen(home) > 1 && strncmp(cwd, home, strlen(home)) == 0 &&
        (cwd[strlen(home)] == '\0' || cwd[strlen(home)] == '/')) {
        snprintf(short_cwd, sizeof(short_cwd), "~%s", cwd + strlen(home));
    } else {
        strncpy(short_cwd, cwd, sizeof(short_cwd) - 1);
        short_cwd[sizeof(short_cwd) - 1] = '\0';
    }
    const char *ps1 = getenv("PS1");
    if (home_ok && ps1 && ps1[0]) {
        size_t pos = 0;
        const char *p = ps1;
        while (*p && pos + 1 < cap) {
            if (*p == '\\' && p[1]) {
                const char *ins = NULL;
                p++;
                if (*p == 'u') ins = user;
                else if (*p == 'w') ins = short_cwd;
                else if (*p == 'h') ins = "the-crisp";
                else if (*p == '\\') ins = "\\";
                if (ins) {
                    while (*ins && pos + 1 < cap)
                        out[pos++] = *ins++;
                } else if (pos + 1 < cap) {
                    out[pos++] = *p;
                }
                p++;
            } else {
                out[pos++] = *p++;
            }
        }
        out[pos] = '\0';
        return;
    }
    if (home_ok)
        snprintf(out, cap, "%s:%s# ", user, short_cwd);
    else
        snprintf(out, cap, "%s (no home):%s# ", user, short_cwd);
}

static void source_if_exists(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0 && S_ISREG(st.st_mode))
        run_script_file(path);
}

static void ensure_default_bashrc(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0)
        return;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return;
    const char *def =
        "# the crisp OS shell config (~/.bashrc)\n"
        "# Prompt escapes: \\u = username, \\w = directory, \\h = hostname\n"
        "PS1='\\u:\\w$ '\n"
        "\n"
        "# Add custom scripts/bins to PATH:\n"
        "# PATH=~/scripts:$PATH\n"
        "\n"
        "# Cursor style: underline (default) or block\n"
        "CURSOR=underline\n";
    (void)write(fd, def, strlen(def));
    close(fd);
}

static void login_setup(int is_subshell)
{
    const char *hm = getenv("HOME_MOUNTED");
    const char *home = getenv("HOME");
    if (hm && strcmp(hm, "1") == 0 && home) {
        char rc[512];
        if (!getenv("CRISP_PROFILE_LOADED")) {
            setenv("CRISP_PROFILE_LOADED", "1", 1);
            snprintf(rc, sizeof(rc), "%s/.profile", home);
            source_if_exists(rc);
        }
        snprintf(rc, sizeof(rc), "%s/.bashrc", home);
        ensure_default_bashrc(rc);
        source_if_exists(rc);
        if (!is_subshell) {
            char *nargv[3] = { "net", "up", "--auto" };
            crisp_spawnp("net", 3, nargv, 1);
        }
    }
}

int main(int argc, char **argv)
{
    signal(SIGINT, SIG_IGN); /* login shell ignores Ctrl-C; children get default */

    if (argc >= 3 && strcmp(argv[1], "-c") == 0) {
        exec_line(argv[2]);
        return g_last_status;
    }

    if (argc >= 2)
        return run_script_file(argv[1]);

    /* Interactive shells always source ~/.bashrc; subshells skip .profile & net-up. */
    login_setup(getenv("CRISP_SUBSHELL") != NULL);

    crisp_set_tab_completer(tab_complete);

    char line[LINE_MAX];
    char prompt[160];
    for (;;) {
        format_prompt(prompt, sizeof(prompt));
        int n = crisp_readline(prompt, line, sizeof(line), NULL);
        if (n < 0) {
            if (line[0] == '\0') {
                printf("logout\n");
                return 0;
            }
            continue;
        }
        if (line[0])
            crisp_history_add(line);
        exec_line(line);
    }
}
