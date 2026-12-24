/*
 * /bin/sh — the crisp OS custom POSIX shell (standalone CRX1 binary)
 *
 * Written in pure POSIX C using libcrisp.a:
 *   - Interactive mode (`sh`) and script mode (`sh script.sh`, `sh -c "..."`)
 *   - $VAR / ${VAR} / $? expansion, export, unset, env
 *   - PATH command resolution via crisp_spawnp()
 *   - Command lists (';'), conditionals ('&&', '||'), comments ('#')
 *   - Builtins: cd, pwd, echo, export, unset, env, test / [, true, false, exit
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <ctype.h>
#include "../../kernel/include/syscall.h"

extern int32_t sys_call3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);

static int g_last_status = 0;

static void expand_vars(const char *in, char *out, size_t cap)
{
    size_t pos = 0;
    while (*in && pos + 1 < cap) {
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
            char key[32];
            size_t n = 0;
            int braced = (*in == '{');
            if (braced) in++;
            while (*in && n + 1 < sizeof(key) && (isalnum((unsigned char)*in) || *in == '_'))
                key[n++] = *in++;
            if (braced && *in == '}') in++;
            key[n] = '\0';
            const char *val = getenv(key);
            if (val) {
                while (*val && pos + 1 < cap)
                    out[pos++] = *val++;
            }
        } else {
            out[pos++] = *in++;
        }
    }
    out[pos] = '\0';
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

static int run_simple(char *cmd)
{
    char *argv[16];
    int argc = 0;
    char *p = cmd;
    while (*p && argc < 16) {
        while (isspace((unsigned char)*p)) p++;
        if (!*p) break;
        if (*p == '"') {
            p++;
            argv[argc++] = p;
            while (*p && *p != '"') p++;
            if (*p == '"') *p++ = '\0';
        } else {
            argv[argc++] = p;
            while (*p && !isspace((unsigned char)*p)) p++;
            if (*p) *p++ = '\0';
        }
    }
    if (argc == 0) return 0;

    const char *c = argv[0];
    if (strcmp(c, "exit") == 0) {
        exit(argc >= 2 ? atoi(argv[1]) : g_last_status);
    } else if (strcmp(c, "true") == 0) {
        return 0;
    } else if (strcmp(c, "false") == 0) {
        return 1;
    } else if (strcmp(c, "pwd") == 0) {
        char buf[128];
        if (getcwd(buf, sizeof(buf))) printf("%s\n", buf);
        return 0;
    } else if (strcmp(c, "cd") == 0) {
        const char *dir = (argc >= 2) ? argv[1] : getenv("HOME");
        if (!dir) dir = "/";
        if (chdir(dir) != 0) {
            printf("sh: cd: %s: no such directory\n", dir);
            return 1;
        }
        return 0;
    } else if (strcmp(c, "echo") == 0) {
        for (int i = 1; i < argc; i++) {
            if (i > 1) putchar(' ');
            fputs(argv[i], stdout);
        }
        putchar('\n');
        return 0;
    } else if (strcmp(c, "export") == 0) {
        for (int i = 1; i < argc; i++) {
            char *eq = strchr(argv[i], '=');
            if (eq) {
                *eq = '\0';
                setenv(argv[i], eq + 1, 1);
            }
        }
        return 0;
    } else if (strcmp(c, "unset") == 0) {
        for (int i = 1; i < argc; i++)
            unsetenv(argv[i]);
        return 0;
    } else if (strcmp(c, "env") == 0) {
        char k[24], v[96];
        for (int i = 0; sys_call3(SYS_ENV_AT, (uint32_t)i, (uint32_t)(uintptr_t)k, (uint32_t)(uintptr_t)v) == 0; i++)
            printf("%s=%s\n", k, v);
        return 0;
    } else if (strcmp(c, "test") == 0 || strcmp(c, "[") == 0) {
        return builtin_test(argc, argv);
    }

    /* Handle bare KEY=VAL assignment */
    if (argc == 1 && strchr(argv[0], '=')) {
        char *eq = strchr(argv[0], '=');
        *eq = '\0';
        setenv(argv[0], eq + 1, 1);
        return 0;
    }

    int rc = crisp_spawnp(c, argc, argv, 1);
    if (rc < 0) {
        printf("sh: %s: not found\n", c);
        return 127;
    }
    return rc;
}

static void exec_line(const char *raw)
{
    char buf[256];
    expand_vars(raw, buf, sizeof(buf));

    /* Strip comments */
    char *hash = strchr(buf, '#');
    if (hash && (hash == buf || isspace((unsigned char)hash[-1])))
        *hash = '\0';

    /* Split on ';', '&&', '||' */
    char *p = buf;
    int mode = 0; /* 0 = always, 1 = &&, 2 = || */
    while (*p) {
        char *next = p;
        int next_mode = 0;
        while (*next) {
            if (*next == ';') {
                *next++ = '\0';
                next_mode = 0;
                break;
            }
            if (next[0] == '&' && next[1] == '&') {
                *next = '\0';
                next += 2;
                next_mode = 1;
                break;
            }
            if (next[0] == '|' && next[1] == '|') {
                *next = '\0';
                next += 2;
                next_mode = 2;
                break;
            }
            next++;
        }

        int should_run = (mode == 0) ||
                         (mode == 1 && g_last_status == 0) ||
                         (mode == 2 && g_last_status != 0);
        if (should_run)
            g_last_status = run_simple(p);

        mode = next_mode;
        p = next;
    }
}

static void read_tty_line(char *buf, size_t cap)
{
    size_t len = 0;
    for (;;) {
        int c = getchar();
        if (c == EOF || c == '\n' || c == '\r') {
            putchar('\n');
            buf[len] = '\0';
            return;
        }
        if ((c == '\b' || c == 0x7F) && len > 0) {
            len--;
            putchar('\b');
        } else if (isprint(c) && len + 1 < cap) {
            buf[len++] = (char)c;
            putchar(c);
        }
    }
}

int main(int argc, char **argv)
{
    /* sh -c "commands" */
    if (argc >= 3 && strcmp(argv[1], "-c") == 0) {
        exec_line(argv[2]);
        return g_last_status;
    }

    /* sh script.sh */
    if (argc >= 2) {
        FILE *fp = fopen(argv[1], "r");
        if (!fp) {
            printf("sh: cannot open %s\n", argv[1]);
            return 1;
        }
        char line[256];
        while (fgets(line, sizeof(line), fp)) {
            size_t n = strlen(line);
            while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
                line[--n] = '\0';
            exec_line(line);
        }
        fclose(fp);
        return g_last_status;
    }

    /* Interactive POSIX shell */
    printf("the crisp POSIX sh (pid=%d, type 'exit' to return)\n", (int)getpid());
    char line[256];
    char cwd[128];
    for (;;) {
        if (!getcwd(cwd, sizeof(cwd))) strcpy(cwd, "/");
        printf("sh:%s$ ", cwd);
        read_tty_line(line, sizeof(line));
        exec_line(line);
    }
}
