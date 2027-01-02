/*
 * /bin/sh — POSIX shell builtins
 */
#include "sh.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <ctype.h>
#include <crisp_tty.h>
#include "syscall.h"

extern int32_t sys_call3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);

/* ---- PATH resolution helper ---- */

int sh_resolve_in_path(const char *name, char *out, size_t cap)
{
    struct stat st;
    if (!name || !name[0])
        return -1;
    if (strchr(name, '/')) {
        if (stat(name, &st) == 0 && S_ISREG(st.st_mode)) {
            strncpy(out, name, cap - 1);
            out[cap - 1] = '\0';
            return 0;
        }
        return -1;
    }
    const char *path_env = getenv("PATH");
    if (!path_env)
        path_env = "/bin";
    const char *p = path_env;
    while (*p) {
        const char *sep = strchr(p, ':');
        size_t dlen = sep ? (size_t)(sep - p) : strlen(p);
        if (dlen > 0 && dlen + 1 + strlen(name) < cap) {
            memcpy(out, p, dlen);
            out[dlen] = '/';
            strcpy(out + dlen + 1, name);
            if (stat(out, &st) == 0 && S_ISREG(st.st_mode))
                return 0;
        }
        if (!sep)
            break;
        p = sep + 1;
    }
    return -1;
}

/* ---- test / [ evaluator ---- */

static int test_eval_prim(char **argv, int start, int end)
{
    int n = end - start;
    if (n <= 0)
        return 0;
    if (n == 1)
        return argv[start][0] != '\0';
    if (strcmp(argv[start], "!") == 0)
        return !test_eval_prim(argv, start + 1, end);

    if (n == 2) {
        const char *op = argv[start];
        const char *a = argv[start + 1];
        struct stat st;
        if (strcmp(op, "-f") == 0)
            return stat(a, &st) == 0 && S_ISREG(st.st_mode);
        if (strcmp(op, "-d") == 0)
            return stat(a, &st) == 0 && S_ISDIR(st.st_mode);
        if (strcmp(op, "-e") == 0 || strcmp(op, "-r") == 0 || strcmp(op, "-w") == 0)
            return stat(a, &st) == 0;
        if (strcmp(op, "-x") == 0)
            return stat(a, &st) == 0 && ((st.st_mode & 0111U) != 0);
        if (strcmp(op, "-s") == 0)
            return stat(a, &st) == 0 && st.st_size > 0;
        if (strcmp(op, "-z") == 0)
            return a[0] == '\0';
        if (strcmp(op, "-n") == 0)
            return a[0] != '\0';
        return 0;
    }

    if (n == 3) {
        const char *a = argv[start];
        const char *op = argv[start + 1];
        const char *b = argv[start + 2];
        if (strcmp(op, "=") == 0 || strcmp(op, "==") == 0)
            return strcmp(a, b) == 0;
        if (strcmp(op, "!=") == 0)
            return strcmp(a, b) != 0;
        long la = strtol(a, NULL, 10);
        long lb = strtol(b, NULL, 10);
        if (strcmp(op, "-eq") == 0) return la == lb;
        if (strcmp(op, "-ne") == 0) return la != lb;
        if (strcmp(op, "-lt") == 0) return la < lb;
        if (strcmp(op, "-le") == 0) return la <= lb;
        if (strcmp(op, "-gt") == 0) return la > lb;
        if (strcmp(op, "-ge") == 0) return la >= lb;
        return 0;
    }
    return 0;
}

static int test_eval_and(char **argv, int start, int end)
{
    int seg = start;
    for (int i = start; i < end; i++) {
        if (strcmp(argv[i], "-a") == 0) {
            if (!test_eval_prim(argv, seg, i))
                return 0;
            seg = i + 1;
        }
    }
    return test_eval_prim(argv, seg, end);
}

static int test_eval_or(char **argv, int start, int end)
{
    int seg = start;
    for (int i = start; i < end; i++) {
        if (strcmp(argv[i], "-o") == 0) {
            if (test_eval_and(argv, seg, i))
                return 1;
            seg = i + 1;
        }
    }
    return test_eval_and(argv, seg, end);
}

static int builtin_test(int argc, char **argv)
{
    int end = argc;
    if (strcmp(argv[0], "[") == 0) {
        if (end < 2 || strcmp(argv[end - 1], "]") != 0) {
            puts("sh: [: missing ']'");
            return 2;
        }
        end--;
    }
    return test_eval_or(argv, 1, end) ? 0 : 1;
}

/* ---- echo / printf ---- */

static void print_escaped(const char *s)
{
    while (*s) {
        if (*s == '\\' && s[1]) {
            s++;
            switch (*s) {
            case 'n': putchar('\n'); break;
            case 't': putchar('\t'); break;
            case 'r': putchar('\r'); break;
            case '\\': putchar('\\'); break;
            case 'e': putchar(0x1B); break;
            case '0': putchar('\0'); break;
            default: putchar('\\'); putchar(*s); break;
            }
            s++;
        } else {
            putchar(*s++);
        }
    }
}

static int builtin_echo(int argc, char **argv)
{
    int nl = 1, esc = 0, i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        int valid = 1;
        for (const char *p = argv[i] + 1; *p; p++) {
            if (*p != 'n' && *p != 'e' && *p != 'E') { valid = 0; break; }
        }
        if (!valid)
            break;
        for (const char *p = argv[i] + 1; *p; p++) {
            if (*p == 'n') nl = 0;
            else if (*p == 'e') esc = 1;
            else if (*p == 'E') esc = 0;
        }
        i++;
    }
    for (int j = i; j < argc; j++) {
        if (j > i)
            putchar(' ');
        if (esc)
            print_escaped(argv[j]);
        else
            fputs(argv[j], stdout);
    }
    if (nl)
        putchar('\n');
    fflush(stdout);
    return 0;
}

static int builtin_printf(int argc, char **argv)
{
    if (argc < 2)
        return 0;
    const char *fmt = argv[1];
    int argi = 2;
    while (*fmt) {
        if (*fmt == '\\' && fmt[1]) {
            fmt++;
            switch (*fmt) {
            case 'n': putchar('\n'); break;
            case 't': putchar('\t'); break;
            case 'r': putchar('\r'); break;
            case '\\': putchar('\\'); break;
            default: putchar(*fmt); break;
            }
            fmt++;
            continue;
        }
        if (*fmt == '%' && fmt[1]) {
            fmt++;
            if (*fmt == '%') { putchar('%'); fmt++; continue; }
            /* Optional width/flags (e.g. %02d, %-10s) */
            char spec[16];
            size_t sn = 0;
            spec[sn++] = '%';
            while (*fmt && (isdigit((unsigned char)*fmt) || *fmt == '-' || *fmt == '+' || *fmt == '.')) {
                if (sn + 2 < sizeof(spec))
                    spec[sn++] = *fmt;
                fmt++;
            }
            char conv = *fmt ? *fmt++ : 's';
            const char *val = (argi < argc) ? argv[argi++] : "";
            if (conv == 's') {
                spec[sn++] = 's'; spec[sn] = '\0';
                printf(spec, val);
            } else if (conv == 'd' || conv == 'i') {
                spec[sn++] = 'l'; spec[sn++] = 'd'; spec[sn] = '\0';
                printf(spec, strtol(val, NULL, 0));
            } else if (conv == 'u') {
                spec[sn++] = 'l'; spec[sn++] = 'u'; spec[sn] = '\0';
                printf(spec, strtoul(val, NULL, 0));
            } else if (conv == 'x' || conv == 'X') {
                spec[sn++] = 'l'; spec[sn++] = conv; spec[sn] = '\0';
                printf(spec, strtoul(val, NULL, 0));
            } else if (conv == 'c') {
                putchar(val[0] ? val[0] : ' ');
            } else {
                putchar(conv);
            }
            continue;
        }
        putchar(*fmt++);
    }
    fflush(stdout);
    return 0;
}

/* ---- cd / pushd / popd / dirs ---- */

static int do_cd(const char *target, int print_dir)
{
    char oldpwd[512], newpwd[512], tmp[512];
    if (!getcwd(oldpwd, sizeof(oldpwd)))
        strcpy(oldpwd, "/");

    const char *dir = target;
    if (!dir || !dir[0])
        dir = getenv("HOME");
    else if (strcmp(dir, "-") == 0) {
        dir = getenv("OLDPWD");
        if (!dir || !dir[0]) {
            puts("sh: cd: OLDPWD not set");
            return 1;
        }
        print_dir = 1;
    }
    if (!dir)
        dir = "/";

    sh_expand_tilde(dir, tmp, sizeof(tmp));
    if (chdir(tmp) != 0) {
        printf("sh: cd: %s: no such directory\n", tmp);
        return 1;
    }
    setenv("OLDPWD", oldpwd, 1);
    if (getcwd(newpwd, sizeof(newpwd))) {
        setenv("PWD", newpwd, 1);
        if (print_dir)
            puts(newpwd);
    }
    return 0;
}

/* ---- Builtin registry ---- */

static const char *const g_builtin_names[] = {
    ":", "true", "false", "exit", "pwd", "cd", "pushd", "popd", "dirs",
    "echo", "printf", "export", "unset", "local", "env", "set",
    "test", "[", "help", "source", ".", "alias", "unalias", "read",
    "shift", "return", "break", "continue", "eval", "history",
    "which", "type", "command", "basename", "dirname", "whoami", "seq",
    NULL
};

int sh_is_builtin(const char *name)
{
    if (!name)
        return 0;
    for (int i = 0; g_builtin_names[i]; i++) {
        if (strcmp(g_builtin_names[i], name) == 0)
            return 1;
    }
    return 0;
}

int sh_run_builtin(int argc, char **argv)
{
    const char *c = argv[0];

    if (strcmp(c, ":") == 0 || strcmp(c, "true") == 0)
        return 0;
    if (strcmp(c, "false") == 0)
        return 1;
    if (strcmp(c, "exit") == 0) {
        int code = argc >= 2 ? atoi(argv[1]) : g_last_status;
        if (g_subscript_depth > 0) {
            g_exit_code = code;
            g_exit_flag = 1;
            return code;
        }
        sh_hist_save();
        exit(code);
    }
    if (strcmp(c, "pwd") == 0) {
        char buf[512];
        if (getcwd(buf, sizeof(buf)))
            puts(buf);
        return 0;
    }
    if (strcmp(c, "cd") == 0)
        return do_cd(argc >= 2 ? argv[1] : NULL, 0);
    if (strcmp(c, "pushd") == 0) {
        if (argc < 2) {
            puts("usage: pushd <dir>");
            return 1;
        }
        char cur[512];
        if (!getcwd(cur, sizeof(cur)))
            strcpy(cur, "/");
        if (do_cd(argv[1], 0) != 0)
            return 1;
        if (sh_dirstack_push(cur) != 0) {
            puts("sh: pushd: directory stack full");
            return 1;
        }
        sh_dirstack_print();
        return 0;
    }
    if (strcmp(c, "popd") == 0) {
        if (sh_dirstack_pop() != 0) {
            puts("sh: popd: directory stack empty");
            return 1;
        }
        sh_dirstack_print();
        return 0;
    }
    if (strcmp(c, "dirs") == 0) {
        sh_dirstack_print();
        return 0;
    }
    if (strcmp(c, "echo") == 0)
        return builtin_echo(argc, argv);
    if (strcmp(c, "printf") == 0)
        return builtin_printf(argc, argv);
    if (strcmp(c, "export") == 0 || strcmp(c, "local") == 0) {
        if (argc == 1 && strcmp(c, "export") == 0) {
            char k[64], v[512];
            for (int i = 0; sys_call3(SYS_ENV_AT, (uint32_t)i,
                                     (uint32_t)(uintptr_t)k, (uint32_t)(uintptr_t)v) == 0; i++)
                printf("export %s=%s\n", k, v);
            return 0;
        }
        for (int i = 1; i < argc; i++) {
            char *eq = strchr(argv[i], '=');
            if (eq) {
                char til[512];
                sh_expand_tilde(argv[i], til, sizeof(til));
                char *teq = strchr(til, '=');
                if (teq) {
                    *teq = '\0';
                    if (strcmp(c, "export") == 0)
                        sh_var_export(til, teq + 1);
                    else
                        sh_var_set(til, teq + 1);
                    sh_apply_var_side_effects(til, teq + 1);
                }
            } else if (strcmp(c, "export") == 0) {
                sh_var_export(argv[i], NULL);
            }
        }
        return 0;
    }
    if (strcmp(c, "unset") == 0) {
        for (int i = 1; i < argc; i++)
            sh_var_unset(argv[i]);
        return 0;
    }
    if (strcmp(c, "env") == 0) {
        char k[64], v[512];
        for (int i = 0; sys_call3(SYS_ENV_AT, (uint32_t)i,
                                 (uint32_t)(uintptr_t)k, (uint32_t)(uintptr_t)v) == 0; i++)
            printf("%s=%s\n", k, v);
        return 0;
    }
    if (strcmp(c, "set") == 0) {
        if (argc == 1) {
            char k[64], v[512];
            for (int i = 0; sys_call3(SYS_ENV_AT, (uint32_t)i,
                                     (uint32_t)(uintptr_t)k, (uint32_t)(uintptr_t)v) == 0; i++)
                printf("%s=%s\n", k, v);
            return 0;
        }
        for (int i = 1; i < argc; i++) {
            if (strcmp(argv[i], "--") == 0) {
                sh_pos_set(argc - i - 1, argv + i + 1);
                return 0;
            }
            if (argv[i][0] == '-' || argv[i][0] == '+') {
                int on = (argv[i][0] == '-');
                for (const char *p = argv[i] + 1; *p; p++) {
                    if (*p == 'e') g_opt_errexit = on;
                    else if (*p == 'x') g_opt_xtrace = on;
                }
            }
        }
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
        if (argc < 2) {
            puts("usage: source <file>");
            return 1;
        }
        return sh_run_script_file(argv[1], argc - 2, argc > 2 ? argv + 2 : NULL);
    }
    if (strcmp(c, "eval") == 0) {
        char buf[SH_LINE_MAX];
        buf[0] = '\0';
        for (int i = 1; i < argc; i++) {
            size_t n = strlen(buf);
            snprintf(buf + n, sizeof(buf) - n, "%s%s", i > 1 ? " " : "", argv[i]);
        }
        return sh_run_string(buf);
    }
    if (strcmp(c, "alias") == 0) {
        if (argc == 1) {
            sh_alias_print_all();
            return 0;
        }
        for (int i = 1; i < argc; i++) {
            char *eq = strchr(argv[i], '=');
            if (!eq) {
                const char *v = sh_alias_lookup(argv[i]);
                if (v) printf("alias %s='%s'\n", argv[i], v);
                else { printf("sh: alias: %s: not found\n", argv[i]); return 1; }
            } else {
                *eq = '\0';
                sh_alias_set(argv[i], eq + 1);
            }
        }
        return 0;
    }
    if (strcmp(c, "unalias") == 0) {
        if (argc < 2) return 1;
        for (int i = 1; i < argc; i++)
            sh_alias_unset(argv[i]);
        return 0;
    }
    if (strcmp(c, "read") == 0) {
        int argi = 1;
        if (argi + 1 < argc && strcmp(argv[argi], "-p") == 0) {
            fputs(argv[argi + 1], stdout);
            fflush(stdout);
            argi += 2;
        }
        char buf[SH_LINE_MAX];
        if (!fgets(buf, sizeof(buf), stdin))
            return 1;
        size_t n = strlen(buf);
        while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
            buf[--n] = '\0';
        if (argi < argc) {
            /* Split into multiple vars if given */
            char *p = buf;
            for (int v = argi; v < argc; v++) {
                while (*p == ' ' || *p == '\t') p++;
                if (v == argc - 1) {
                    sh_var_set(argv[v], p);
                } else {
                    char *sp = p;
                    while (*sp && *sp != ' ' && *sp != '\t') sp++;
                    if (*sp) *sp++ = '\0';
                    sh_var_set(argv[v], p);
                    p = sp;
                }
            }
        } else {
            sh_var_set("REPLY", buf);
        }
        return 0;
    }
    if (strcmp(c, "shift") == 0) {
        int n = (argc >= 2) ? atoi(argv[1]) : 1;
        return sh_pos_shift(n);
    }
    if (strcmp(c, "return") == 0) {
        g_return_code = (argc >= 2) ? atoi(argv[1]) : g_last_status;
        g_return_flag = 1;
        return g_return_code;
    }
    if (strcmp(c, "break") == 0) {
        int n = (argc >= 2) ? atoi(argv[1]) : 1;
        if (n < 1) n = 1;
        if (g_loop_depth > 0)
            g_break_cnt = n;
        return 0;
    }
    if (strcmp(c, "continue") == 0) {
        int n = (argc >= 2) ? atoi(argv[1]) : 1;
        if (n < 1) n = 1;
        if (g_loop_depth > 0)
            g_continue_cnt = n;
        return 0;
    }
    if (strcmp(c, "history") == 0) {
        sh_hist_print();
        return 0;
    }
    if (strcmp(c, "which") == 0 || strcmp(c, "type") == 0 || strcmp(c, "command") == 0) {
        int is_type = (strcmp(c, "type") == 0);
        int is_cmd = (strcmp(c, "command") == 0);
        int argi = 1;
        int want_v = 0;
        if (is_cmd && argi < argc && strcmp(argv[argi], "-v") == 0) {
            want_v = 1;
            argi++;
        }
        if (is_cmd && !want_v) {
            if (argi >= argc)
                return 0;
            return crisp_spawnp(argv[argi], argc - argi, argv + argi, 1);
        }
        if (argi >= argc)
            return 1;
        int rc = 0;
        for (int i = argi; i < argc; i++) {
            const char *name = argv[i];
            const char *al = sh_alias_lookup(name);
            char resolved[512];
            if (al) {
                if (is_type) printf("%s is aliased to '%s'\n", name, al);
                else printf("alias %s='%s'\n", name, al);
            } else if (sh_func_find(name)) {
                if (is_type) printf("%s is a shell function\n", name);
                else puts(name);
            } else if (sh_is_builtin(name)) {
                if (is_type) printf("%s is a shell builtin\n", name);
                else puts(name);
            } else if (sh_resolve_in_path(name, resolved, sizeof(resolved)) == 0) {
                if (is_type) printf("%s is %s\n", name, resolved);
                else puts(resolved);
            } else {
                if (is_type) printf("%s: not found\n", name);
                rc = 1;
            }
        }
        return rc;
    }
    if (strcmp(c, "basename") == 0) {
        if (argc < 2) { puts("usage: basename <path> [suffix]"); return 1; }
        char buf[512];
        strncpy(buf, argv[1], sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = '\0';
        size_t len = strlen(buf);
        while (len > 1 && buf[len - 1] == '/') buf[--len] = '\0';
        char *sl = strrchr(buf, '/');
        char *base = (sl && len > 1) ? (sl + 1) : buf;
        if (argc >= 3) {
            size_t bl = strlen(base), slen = strlen(argv[2]);
            if (bl > slen && strcmp(base + bl - slen, argv[2]) == 0)
                base[bl - slen] = '\0';
        }
        puts(base);
        return 0;
    }
    if (strcmp(c, "dirname") == 0) {
        if (argc < 2) { puts("usage: dirname <path>"); return 1; }
        char buf[512];
        strncpy(buf, argv[1], sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = '\0';
        size_t len = strlen(buf);
        while (len > 1 && buf[len - 1] == '/') buf[--len] = '\0';
        char *sl = strrchr(buf, '/');
        if (!sl) puts(".");
        else if (sl == buf) puts("/");
        else { *sl = '\0'; puts(buf); }
        return 0;
    }
    if (strcmp(c, "whoami") == 0) {
        const char *u = getenv("USER");
        puts(u && u[0] ? u : "root");
        return 0;
    }
    if (strcmp(c, "seq") == 0) {
        long first = 1, step = 1, last = 1;
        if (argc == 2) {
            last = strtol(argv[1], NULL, 10);
        } else if (argc == 3) {
            first = strtol(argv[1], NULL, 10);
            last = strtol(argv[2], NULL, 10);
        } else if (argc >= 4) {
            first = strtol(argv[1], NULL, 10);
            step = strtol(argv[2], NULL, 10);
            last = strtol(argv[3], NULL, 10);
        } else {
            puts("usage: seq [first [step]] last");
            return 1;
        }
        if (step == 0) return 1;
        if (step > 0) {
            for (long v = first; v <= last; v += step)
                printf("%ld\n", v);
        } else {
            for (long v = first; v >= last; v += step)
                printf("%ld\n", v);
        }
        return 0;
    }
    return -1;
}
