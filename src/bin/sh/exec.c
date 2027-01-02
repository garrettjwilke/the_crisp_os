/*
 * /bin/sh — execution engine: pipelines, redirections, control flow, functions, scripts
 */
#include "sh.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <ctype.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <crisp_tty.h>

/* ---- Shared shell state ---- */
int g_last_status;
int g_opt_errexit;
int g_opt_xtrace;
int g_break_cnt;
int g_continue_cnt;
int g_return_flag;
int g_return_code;
int g_exit_flag;
int g_exit_code;
int g_subscript_depth;
int g_loop_depth;
int g_func_depth;

static int g_in_cond; /* suppresses set -e inside if/while/until conditions and &&/|| LHS */

/* ---- Shell-local variable table (avoids kernel ENV_MAX_VARS=16 limit) ---- */

#define SH_MAX_VARS 64
typedef struct {
    char *key;
    char *val;
} sh_var_t;

static sh_var_t g_vars[SH_MAX_VARS];
static int      g_var_count;

const char *sh_var_get(const char *name)
{
    if (!name || !name[0])
        return NULL;
    for (int i = 0; i < g_var_count; i++) {
        if (strcmp(g_vars[i].key, name) == 0)
            return g_vars[i].val;
    }
    return getenv(name);
}

void sh_var_set(const char *name, const char *val)
{
    if (!name || !name[0])
        return;
    const char *v = val ? val : "";
    for (int i = 0; i < g_var_count; i++) {
        if (strcmp(g_vars[i].key, name) == 0) {
            free(g_vars[i].val);
            g_vars[i].val = strdup(v);
            if (getenv(name) != NULL)
                setenv(name, v, 1);
            return;
        }
    }
    if (g_var_count < SH_MAX_VARS) {
        g_vars[g_var_count].key = strdup(name);
        g_vars[g_var_count].val = strdup(v);
        g_var_count++;
    }
    if (getenv(name) != NULL)
        setenv(name, v, 1);
}

void sh_var_export(const char *name, const char *val)
{
    if (!name || !name[0])
        return;
    if (val)
        sh_var_set(name, val);
    const char *cur = sh_var_get(name);
    setenv(name, cur ? cur : "", 1);
}

void sh_var_unset(const char *name)
{
    if (!name || !name[0])
        return;
    for (int i = 0; i < g_var_count; i++) {
        if (strcmp(g_vars[i].key, name) == 0) {
            free(g_vars[i].key);
            free(g_vars[i].val);
            for (int j = i + 1; j < g_var_count; j++)
                g_vars[j - 1] = g_vars[j];
            g_var_count--;
            break;
        }
    }
    unsetenv(name);
}

/* ---- Positional parameter stack ---- */

typedef struct {
    char *arg0;
    char *args[SH_MAX_POS_ARGS];
    int   argc;
} pos_frame_t;

static pos_frame_t g_pos[SH_MAX_POS_DEPTH];
static int         g_pos_top = -1;

static void pos_free_frame(pos_frame_t *f)
{
    free(f->arg0);
    f->arg0 = NULL;
    for (int i = 0; i < f->argc; i++) {
        free(f->args[i]);
        f->args[i] = NULL;
    }
    f->argc = 0;
}

void sh_pos_init(const char *arg0, int argc, char **argv)
{
    while (g_pos_top >= 0) {
        pos_free_frame(&g_pos[g_pos_top]);
        g_pos_top--;
    }
    sh_pos_push(arg0 ? arg0 : "sh", argc, argv);
}

int sh_pos_push(const char *arg0, int argc, char **argv)
{
    if (g_pos_top + 1 >= SH_MAX_POS_DEPTH)
        return -1;
    g_pos_top++;
    pos_frame_t *f = &g_pos[g_pos_top];
    memset(f, 0, sizeof(*f));
    f->arg0 = strdup(arg0 ? arg0 : "sh");
    for (int i = 0; i < argc && i < SH_MAX_POS_ARGS; i++) {
        f->args[f->argc++] = strdup(argv[i] ? argv[i] : "");
    }
    return 0;
}

void sh_pos_pop(void)
{
    if (g_pos_top <= 0)
        return;
    pos_free_frame(&g_pos[g_pos_top]);
    g_pos_top--;
}

void sh_pos_set(int argc, char **argv)
{
    if (g_pos_top < 0)
        sh_pos_push("sh", 0, NULL);
    pos_frame_t *f = &g_pos[g_pos_top];
    for (int i = 0; i < f->argc; i++) {
        free(f->args[i]);
        f->args[i] = NULL;
    }
    f->argc = 0;
    for (int i = 0; i < argc && i < SH_MAX_POS_ARGS; i++)
        f->args[f->argc++] = strdup(argv[i] ? argv[i] : "");
}

int sh_pos_shift(int n)
{
    if (g_pos_top < 0 || n < 0)
        return 1;
    pos_frame_t *f = &g_pos[g_pos_top];
    if (n > f->argc)
        return 1;
    for (int i = 0; i < n; i++)
        free(f->args[i]);
    for (int i = n; i < f->argc; i++)
        f->args[i - n] = f->args[i];
    for (int i = f->argc - n; i < f->argc; i++)
        f->args[i] = NULL;
    f->argc -= n;
    return 0;
}

int sh_pos_argc(void)
{
    return (g_pos_top >= 0) ? g_pos[g_pos_top].argc : 0;
}

const char *sh_pos_arg0(void)
{
    return (g_pos_top >= 0 && g_pos[g_pos_top].arg0) ? g_pos[g_pos_top].arg0 : "sh";
}

const char *sh_pos_get(int idx)
{
    if (g_pos_top < 0 || idx < 1 || idx > g_pos[g_pos_top].argc)
        return NULL;
    return g_pos[g_pos_top].args[idx - 1];
}

void sh_pos_join(char *out, size_t cap, char sep)
{
    size_t pos = 0;
    if (!cap) return;
    out[0] = '\0';
    if (g_pos_top < 0) return;
    pos_frame_t *f = &g_pos[g_pos_top];
    for (int i = 0; i < f->argc; i++) {
        if (i > 0 && pos + 1 < cap)
            out[pos++] = sep;
        const char *s = f->args[i];
        while (s && *s && pos + 1 < cap)
            out[pos++] = *s++;
    }
    out[pos] = '\0';
}

/* ---- Aliases ---- */

static char g_alias_n[SH_MAX_ALIAS][24];
static char g_alias_v[SH_MAX_ALIAS][128];
static int  g_alias_count;

const char *sh_alias_lookup(const char *name)
{
    for (int i = 0; i < g_alias_count; i++) {
        if (strcmp(g_alias_n[i], name) == 0)
            return g_alias_v[i];
    }
    return NULL;
}

int sh_alias_set(const char *name, const char *val)
{
    if (!name || !name[0])
        return -1;
    for (int i = 0; i < g_alias_count; i++) {
        if (strcmp(g_alias_n[i], name) == 0) {
            strncpy(g_alias_v[i], val ? val : "", sizeof(g_alias_v[i]) - 1);
            g_alias_v[i][sizeof(g_alias_v[i]) - 1] = '\0';
            return 0;
        }
    }
    if (g_alias_count >= SH_MAX_ALIAS)
        return -1;
    strncpy(g_alias_n[g_alias_count], name, sizeof(g_alias_n[0]) - 1);
    g_alias_n[g_alias_count][sizeof(g_alias_n[0]) - 1] = '\0';
    strncpy(g_alias_v[g_alias_count], val ? val : "", sizeof(g_alias_v[0]) - 1);
    g_alias_v[g_alias_count][sizeof(g_alias_v[0]) - 1] = '\0';
    g_alias_count++;
    return 0;
}

void sh_alias_unset(const char *name)
{
    for (int i = 0; i < g_alias_count; i++) {
        if (strcmp(g_alias_n[i], name) == 0) {
            for (int j = i + 1; j < g_alias_count; j++) {
                strcpy(g_alias_n[j - 1], g_alias_n[j]);
                strcpy(g_alias_v[j - 1], g_alias_v[j]);
            }
            g_alias_count--;
            return;
        }
    }
}

void sh_alias_print_all(void)
{
    for (int i = 0; i < g_alias_count; i++)
        printf("alias %s='%s'\n", g_alias_n[i], g_alias_v[i]);
}

/* ---- Shell functions ---- */

static sh_func_t g_funcs[SH_MAX_FUNCS];
static int       g_func_count;

static void func_free_body(sh_func_t *fn)
{
    for (int i = 0; i < fn->nlines; i++)
        free(fn->lines[i]);
    free(fn->lines);
    fn->lines = NULL;
    fn->nlines = 0;
}

int sh_func_define(const char *name, char **lines, int nlines)
{
    sh_func_t *slot = sh_func_find(name);
    if (slot) {
        func_free_body(slot);
    } else {
        if (g_func_count >= SH_MAX_FUNCS)
            return -1;
        slot = &g_funcs[g_func_count++];
        memset(slot, 0, sizeof(*slot));
        strncpy(slot->name, name, sizeof(slot->name) - 1);
        slot->name[sizeof(slot->name) - 1] = '\0';
    }
    if (nlines > 0) {
        slot->lines = (char **)malloc((size_t)nlines * sizeof(char *));
        if (!slot->lines)
            return -1;
        for (int i = 0; i < nlines; i++)
            slot->lines[i] = strdup(lines[i] ? lines[i] : "");
        slot->nlines = nlines;
    }
    return 0;
}

sh_func_t *sh_func_find(const char *name)
{
    for (int i = 0; i < g_func_count; i++) {
        if (strcmp(g_funcs[i].name, name) == 0)
            return &g_funcs[i];
    }
    return NULL;
}

int sh_func_call(sh_func_t *fn, int argc, char **argv)
{
    if (!fn || g_func_depth >= SH_MAX_POS_DEPTH - 1)
        return 1;
    if (sh_pos_push(sh_pos_arg0(), argc > 1 ? argc - 1 : 0, argc > 1 ? argv + 1 : NULL) != 0)
        return 1;
    g_func_depth++;
    int saved_ret_flag = g_return_flag;
    int saved_ret_code = g_return_code;
    g_return_flag = 0;
    g_return_code = 0;

    int rc = sh_run_lines(fn->lines, fn->nlines);
    if (g_return_flag)
        rc = g_return_code;

    g_return_flag = saved_ret_flag;
    g_return_code = saved_ret_code;
    g_func_depth--;
    sh_pos_pop();
    g_last_status = rc;
    return rc;
}

/* ---- Directory stack (pushd / popd / dirs) ---- */

static char *g_dirstack[SH_DIRSTACK_MAX];
static int   g_dirstack_n;

int sh_dirstack_push(const char *dir)
{
    if (g_dirstack_n >= SH_DIRSTACK_MAX)
        return -1;
    g_dirstack[g_dirstack_n++] = strdup(dir ? dir : "/");
    return 0;
}

int sh_dirstack_pop(void)
{
    if (g_dirstack_n <= 0)
        return -1;
    char *target = g_dirstack[--g_dirstack_n];
    g_dirstack[g_dirstack_n] = NULL;
    char oldpwd[512];
    if (!getcwd(oldpwd, sizeof(oldpwd)))
        strcpy(oldpwd, "/");
    int rc = chdir(target);
    if (rc == 0) {
        setenv("OLDPWD", oldpwd, 1);
        char newpwd[512];
        if (getcwd(newpwd, sizeof(newpwd)))
            setenv("PWD", newpwd, 1);
    } else {
        printf("sh: popd: %s: no such directory\n", target);
    }
    free(target);
    return rc;
}

void sh_dirstack_print(void)
{
    char cwd[512];
    if (!getcwd(cwd, sizeof(cwd)))
        strcpy(cwd, "/");
    fputs(cwd, stdout);
    for (int i = g_dirstack_n - 1; i >= 0; i--) {
        putchar(' ');
        fputs(g_dirstack[i], stdout);
    }
    putchar('\n');
}

/* ---- Persistent history ---- */

static char *g_hist_lines[SH_HIST_MAX];
static int   g_hist_n;

void sh_hist_add(const char *line)
{
    if (!line || !line[0])
        return;
    if (g_hist_n > 0 && strcmp(g_hist_lines[g_hist_n - 1], line) == 0)
        return;
    if (g_hist_n >= SH_HIST_MAX) {
        free(g_hist_lines[0]);
        for (int i = 1; i < SH_HIST_MAX; i++)
            g_hist_lines[i - 1] = g_hist_lines[i];
        g_hist_n = SH_HIST_MAX - 1;
    }
    g_hist_lines[g_hist_n++] = strdup(line);
    crisp_history_add(line);
}

void sh_hist_print(void)
{
    for (int i = 0; i < g_hist_n; i++)
        printf("%3d  %s\n", i + 1, g_hist_lines[i]);
}

void sh_hist_load(void)
{
    const char *hm = getenv("HOME_MOUNTED");
    const char *home = getenv("HOME");
    if (!hm || strcmp(hm, "1") != 0 || !home)
        return;
    char path[512];
    snprintf(path, sizeof(path), "%s/.sh_history", home);
    FILE *fp = fopen(path, "r");
    if (!fp)
        return;
    char line[SH_LINE_MAX];
    while (fgets(line, sizeof(line), fp)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = '\0';
        if (line[0])
            sh_hist_add(line);
    }
    fclose(fp);
}

void sh_hist_save(void)
{
    const char *hm = getenv("HOME_MOUNTED");
    const char *home = getenv("HOME");
    if (!hm || strcmp(hm, "1") != 0 || !home || g_hist_n == 0)
        return;
    char path[512];
    snprintf(path, sizeof(path), "%s/.sh_history", home);
    FILE *fp = fopen(path, "w");
    if (!fp)
        return;
    for (int i = 0; i < g_hist_n; i++) {
        fputs(g_hist_lines[i], fp);
        fputc('\n', fp);
    }
    fclose(fp);
}

void sh_apply_var_side_effects(const char *name, const char *val)
{
    if (strcmp(name, "CURSOR") == 0 && val) {
        if (strcmp(val, "underline") == 0) {
            fputs("\x1b[4 q", stdout);
            fflush(stdout);
        } else if (strcmp(val, "block") == 0) {
            fputs("\x1b[2 q", stdout);
            fflush(stdout);
        }
    }
}

/* ---- Redirections ---- */

typedef struct {
    int saved0;
    int saved1;
    int saved2;
} redir_state_t;

static void redir_init(redir_state_t *rs)
{
    rs->saved0 = rs->saved1 = rs->saved2 = -1;
}

static void redir_restore(redir_state_t *rs)
{
    if (rs->saved0 >= 0) { dup2(rs->saved0, STDIN_FILENO); close(rs->saved0); rs->saved0 = -1; }
    if (rs->saved1 >= 0) { dup2(rs->saved1, STDOUT_FILENO); close(rs->saved1); rs->saved1 = -1; }
    if (rs->saved2 >= 0) { dup2(rs->saved2, STDERR_FILENO); close(rs->saved2); rs->saved2 = -1; }
}

static int apply_redir(char **argv, int argc, redir_state_t *rs)
{
    redir_init(rs);
    int outc = 0;
    char *kept[SH_MAX_ARGS];

    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "<") == 0 && i + 1 < argc) {
            int fd = open(argv[++i], O_RDONLY);
            if (fd < 0) { printf("sh: cannot open %s\n", argv[i]); redir_restore(rs); return -1; }
            if (rs->saved0 < 0) rs->saved0 = dup(STDIN_FILENO);
            dup2(fd, STDIN_FILENO);
            close(fd);
        } else if ((strcmp(argv[i], ">") == 0 || strcmp(argv[i], ">>") == 0) && i + 1 < argc) {
            int app = (argv[i][1] == '>');
            int fd = open(argv[++i], O_WRONLY | O_CREAT | (app ? O_APPEND : O_TRUNC), 0644);
            if (fd < 0) { printf("sh: cannot create %s\n", argv[i]); redir_restore(rs); return -1; }
            if (app) lseek(fd, 0, SEEK_END);
            if (rs->saved1 < 0) rs->saved1 = dup(STDOUT_FILENO);
            dup2(fd, STDOUT_FILENO);
            close(fd);
        } else if ((strcmp(argv[i], "2>") == 0 || strcmp(argv[i], "2>>") == 0) && i + 1 < argc) {
            int app = (argv[i][2] == '>');
            int fd = open(argv[++i], O_WRONLY | O_CREAT | (app ? O_APPEND : O_TRUNC), 0644);
            if (fd < 0) { printf("sh: cannot create %s\n", argv[i]); redir_restore(rs); return -1; }
            if (app) lseek(fd, 0, SEEK_END);
            if (rs->saved2 < 0) rs->saved2 = dup(STDERR_FILENO);
            dup2(fd, STDERR_FILENO);
            close(fd);
        } else if (strcmp(argv[i], "&>") == 0 && i + 1 < argc) {
            int fd = open(argv[++i], O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd < 0) { printf("sh: cannot create %s\n", argv[i]); redir_restore(rs); return -1; }
            if (rs->saved1 < 0) rs->saved1 = dup(STDOUT_FILENO);
            if (rs->saved2 < 0) rs->saved2 = dup(STDERR_FILENO);
            dup2(fd, STDOUT_FILENO);
            dup2(fd, STDERR_FILENO);
            close(fd);
        } else if (strcmp(argv[i], "2>&1") == 0) {
            if (rs->saved2 < 0) rs->saved2 = dup(STDERR_FILENO);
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

/* ---- Stage execution ---- */

static int is_assign_word(const char *w)
{
    const char *eq = strchr(w, '=');
    return eq && sh_is_valid_name(w, (size_t)(eq - w));
}

static int expand_stage_words(const char *stage, char **argv, int max_args)
{
    char *raw[SH_MAX_ARGS];
    int nraw = sh_split_words(stage, raw, SH_MAX_ARGS);
    int argc = 0;
    char (*gl)[512] = NULL;

    for (int i = 0; i < nraw && argc < max_args; i++) {
        /* Preserve redirection operators verbatim */
        if (strcmp(raw[i], "<") == 0 || strcmp(raw[i], ">") == 0 ||
            strcmp(raw[i], ">>") == 0 || strcmp(raw[i], "2>") == 0 ||
            strcmp(raw[i], "2>>") == 0 || strcmp(raw[i], "2>&1") == 0 ||
            strcmp(raw[i], "&>") == 0) {
            argv[argc++] = strdup(raw[i]);
            continue;
        }
        int had_quotes = 0, has_glob = 0;
        char exp[512];
        sh_expand_word(raw[i], exp, sizeof(exp), &had_quotes, &has_glob);

        /* Unquoted empty expansion drops the word; quoted "" stays empty */
        if (!had_quotes && exp[0] == '\0')
            continue;

        /* Unquoted word splitting on whitespace when expansion produced spaces
         * (e.g. from $VAR or $(cmd)), except for NAME=VAL assignments. */
        if (!had_quotes && !is_assign_word(exp) &&
            (strchr(exp, ' ') || strchr(exp, '\t'))) {
            char *p = exp;
            while (*p && argc < max_args) {
                while (*p == ' ' || *p == '\t') p++;
                if (!*p) break;
                char *s = p;
                while (*p && *p != ' ' && *p != '\t') p++;
                char saved = *p;
                *p = '\0';
                char *br;
                if (strchr(s, '*') || strchr(s, '?') || ((br = strchr(s, '[')) != NULL && strchr(br + 1, ']') != NULL)) {
                    if (!gl) gl = (char (*)[512])malloc((size_t)SH_MAX_GLOB * 512U);
                    if (gl) {
                        int gn = sh_expand_glob(s, gl, SH_MAX_GLOB);
                        for (int g = 0; g < gn && argc < max_args; g++)
                            argv[argc++] = strdup(gl[g]);
                    } else {
                        argv[argc++] = strdup(s);
                    }
                } else {
                    argv[argc++] = strdup(s);
                }
                *p = saved;
            }
        } else if (has_glob && !is_assign_word(exp)) {
            if (!gl) gl = (char (*)[512])malloc((size_t)SH_MAX_GLOB * 512U);
            if (gl) {
                int gn = sh_expand_glob(exp, gl, SH_MAX_GLOB);
                for (int g = 0; g < gn && argc < max_args; g++)
                    argv[argc++] = strdup(gl[g]);
            } else {
                argv[argc++] = strdup(exp);
            }
        } else {
            argv[argc++] = strdup(exp);
        }
    }

    if (gl)
        free(gl);
    sh_free_words(raw, nraw);
    if (argc < max_args)
        argv[argc] = NULL;
    return argc;
}

static int is_sh_script(const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    char hdr[32];
    ssize_t n = read(fd, hdr, sizeof(hdr) - 1);
    close(fd);
    if (n < 9 || hdr[0] != '#' || hdr[1] != '!')
        return 0;
    hdr[n] = '\0';
    char *p = hdr + 2;
    while (*p == ' ' || *p == '\t') p++;
    char *eol = p;
    while (*eol && *eol != '\n' && *eol != '\r' && *eol != ' ' && *eol != '\t')
        eol++;
    *eol = '\0';
    return (strcmp(p, "/bin/sh") == 0 || strcmp(p, "/bin020/sh") == 0);
}

typedef struct {
    sh_var_t  vars[SH_MAX_VARS];
    int       var_count;
    sh_func_t funcs[SH_MAX_FUNCS];
    int       func_count;
    char      alias_n[SH_MAX_ALIAS][24];
    char      alias_v[SH_MAX_ALIAS][128];
    int       alias_count;
} sh_substate_t;

static int run_subscript_inproc(const char *path, int argc, char **argv)
{
    sh_substate_t *st = (sh_substate_t *)malloc(sizeof(sh_substate_t));
    if (!st)
        return -1;
    if (sh_pos_push(path, argc > 1 ? argc - 1 : 0, argc > 1 ? argv + 1 : NULL) != 0) {
        free(st);
        return -1;
    }

    /* Isolate shell-local vars, functions, and aliases (POSIX subshell semantics:
     * exported vars live in kernel env and are inherited automatically). */
    memcpy(st->vars, g_vars, sizeof(g_vars));
    st->var_count = g_var_count;
    memset(g_vars, 0, sizeof(g_vars));
    g_var_count = 0;

    memcpy(st->funcs, g_funcs, sizeof(g_funcs));
    st->func_count = g_func_count;
    memset(g_funcs, 0, sizeof(g_funcs));
    g_func_count = 0;

    memcpy(st->alias_n, g_alias_n, sizeof(g_alias_n));
    memcpy(st->alias_v, g_alias_v, sizeof(g_alias_v));
    st->alias_count = g_alias_count;
    g_alias_count = 0;

    g_subscript_depth++;
    int saved_ef = g_exit_flag, saved_ec = g_exit_code;
    int saved_rf = g_return_flag, saved_rc = g_return_code;
    int saved_err = g_opt_errexit, saved_xt = g_opt_xtrace;
    g_exit_flag = 0;
    g_exit_code = 0;
    g_return_flag = 0;
    g_return_code = 0;

    int rc = sh_run_script_file(path, 0, NULL);
    if (g_exit_flag)
        rc = g_exit_code;

    /* Free subscript's local vars and functions, then restore parent state */
    for (int i = 0; i < g_var_count; i++) {
        free(g_vars[i].key);
        free(g_vars[i].val);
    }
    memcpy(g_vars, st->vars, sizeof(g_vars));
    g_var_count = st->var_count;

    for (int i = 0; i < g_func_count; i++)
        func_free_body(&g_funcs[i]);
    memcpy(g_funcs, st->funcs, sizeof(g_funcs));
    g_func_count = st->func_count;

    memcpy(g_alias_n, st->alias_n, sizeof(g_alias_n));
    memcpy(g_alias_v, st->alias_v, sizeof(g_alias_v));
    g_alias_count = st->alias_count;
    free(st);

    g_exit_flag = saved_ef;
    g_exit_code = saved_ec;
    g_return_flag = saved_rf;
    g_return_code = saved_rc;
    g_opt_errexit = saved_err;
    g_opt_xtrace = saved_xt;
    g_subscript_depth--;
    sh_pos_pop();
    g_last_status = rc;
    return rc;
}

static int exec_single_cmd(int argc, char **argv, int wait)
{
    if (argc <= 0)
        return 0;

    if (g_opt_xtrace) {
        fputs("+ ", stderr);
        for (int i = 0; i < argc; i++) {
            if (i > 0) fputc(' ', stderr);
            fputs(argv[i], stderr);
        }
        fputc('\n', stderr);
    }

    /* Check prefix assignments (A=1 B=2 [cmd ...]) */
    int na = 0;
    while (na < argc && is_assign_word(argv[na]))
        na++;

    if (na == argc) {
        /* Standalone variable assignments */
        for (int i = 0; i < na; i++) {
            char *eq = strchr(argv[i], '=');
            *eq = '\0';
            sh_var_set(argv[i], eq + 1);
            sh_apply_var_side_effects(argv[i], eq + 1);
            *eq = '=';
        }
        return 0;
    }

    /* Save previous env values for inline prefix assignments */
    char *saved_k[8];
    char *saved_v[8];
    int nsaved = 0;
    for (int i = 0; i < na && nsaved < 8; i++) {
        char *eq = strchr(argv[i], '=');
        *eq = '\0';
        const char *old = getenv(argv[i]);
        saved_k[nsaved] = strdup(argv[i]);
        saved_v[nsaved] = old ? strdup(old) : NULL;
        nsaved++;
        setenv(argv[i], eq + 1, 1);
        *eq = '=';
    }

    int cmd_argc = argc - na;
    char **cmd_argv = argv + na;
    int rc;

    sh_func_t *fn = sh_func_find(cmd_argv[0]);
    if (fn) {
        rc = sh_func_call(fn, cmd_argc, cmd_argv);
    } else if (sh_is_builtin(cmd_argv[0])) {
        rc = sh_run_builtin(cmd_argc, cmd_argv);
    } else {
        char resolved[512];
        if (sh_resolve_in_path(cmd_argv[0], resolved, sizeof(resolved)) == 0) {
            if (wait && g_subscript_depth < 4 && is_sh_script(resolved)) {
                rc = run_subscript_inproc(resolved, cmd_argc, cmd_argv);
            } else {
                rc = crisp_spawnp(resolved, cmd_argc, cmd_argv, wait);
                if (rc < 0) {
                    printf("sh: %s: not found\n", cmd_argv[0]);
                    rc = wait ? 127 : -1;
                }
            }
        } else {
            printf("sh: %s: not found\n", cmd_argv[0]);
            rc = wait ? 127 : -1;
        }
    }

    for (int i = 0; i < nsaved; i++) {
        if (saved_v[i]) {
            setenv(saved_k[i], saved_v[i], 1);
            free(saved_v[i]);
        } else {
            unsetenv(saved_k[i]);
        }
        free(saved_k[i]);
    }
    return rc;
}

static int run_pipeline(const char *cmd, int background, int alias_depth)
{
    int negate = 0;
    while (*cmd == ' ' || *cmd == '\t')
        cmd++;
    if (cmd[0] == '!' && (cmd[1] == ' ' || cmd[1] == '\t')) {
        negate = 1;
        cmd += 2;
        while (*cmd == ' ' || *cmd == '\t')
            cmd++;
    }

    char *copy = strdup(cmd);
    if (!copy)
        return 1;

    char *stages[SH_MAX_PIPE];
    int nstg = 0;
    stages[nstg++] = copy;
    {
        int sq = 0, dq = 0, bt = 0, paren = 0;
        char *p = copy;
        while (*p && nstg < SH_MAX_PIPE) {
            if (!sq && *p == '\\' && p[1]) { p += 2; continue; }
            if (!dq && !bt && *p == '\'') sq = !sq;
            else if (!sq && !bt && *p == '"') dq = !dq;
            else if (!sq && *p == '`') bt = !bt;
            else if (!sq && p[0] == '$' && p[1] == '(') { paren++; p += 2; continue; }
            else if (!sq && paren > 0) {
                if (*p == '(') paren++;
                else if (*p == ')') paren--;
            } else if (!sq && !dq && !bt && paren == 0 && *p == '|' && p[1] != '|') {
                *p++ = '\0';
                stages[nstg++] = p;
                continue;
            }
            p++;
        }
    }

    /* Check alias on first word of single-stage or pipeline head */
    if (alias_depth < 4) {
        char *p = stages[0];
        while (*p == ' ' || *p == '\t') p++;
        char first[32];
        size_t fn = 0;
        while (p[fn] && p[fn] != ' ' && p[fn] != '\t' && fn + 1 < sizeof(first)) {
            first[fn] = p[fn];
            fn++;
        }
        first[fn] = '\0';
        const char *al = sh_alias_lookup(first);
        if (al) {
            char *rebuilt = (char *)malloc(SH_LINE_MAX);
            if (rebuilt) {
                snprintf(rebuilt, SH_LINE_MAX, "%s%s", al, p + fn);
                /* Append remaining pipeline stages if any */
                for (int s = 1; s < nstg; s++) {
                    size_t l = strlen(rebuilt);
                    snprintf(rebuilt + l, SH_LINE_MAX - l, " | %s", stages[s]);
                }
                free(copy);
                int rc = run_pipeline(rebuilt, background, alias_depth + 1);
                free(rebuilt);
                return rc;
            }
        }
    }

    /* Fast path for single-stage commands (avoids dup/dup2/close syscalls on every line) */
    if (nstg == 1) {
        char *argv[SH_MAX_ARGS];
        int argc = expand_stage_words(stages[0], argv, SH_MAX_ARGS);
        int last_rc = 0;
        if (argc > 0) {
            redir_state_t rs;
            int orig_argc = argc;
            char *orig_ptrs[SH_MAX_ARGS];
            memcpy(orig_ptrs, argv, (size_t)orig_argc * sizeof(char *));
            argc = apply_redir(argv, argc, &rs);
            if (argc < 0) {
                last_rc = 1;
            } else {
                int rc = exec_single_cmd(argc, argv, !background);
                fflush(stdout);
                redir_restore(&rs);
                if (background && rc > 0)
                    printf("[%d]\n", rc);
                last_rc = background ? 0 : rc;
            }
            sh_free_words(orig_ptrs, orig_argc);
        }
        free(copy);
        if (negate)
            return (last_rc == 0) ? 1 : 0;
        return last_rc;
    }

    int pipes[SH_MAX_PIPE][2];
    for (int i = 0; i < SH_MAX_PIPE; i++)
        pipes[i][0] = pipes[i][1] = -1;
    for (int i = 0; i < nstg - 1; i++) {
        if (pipe(pipes[i]) != 0) {
            puts("sh: pipe failed");
            for (int k = 0; k < i; k++) { close(pipes[k][0]); close(pipes[k][1]); }
            free(copy);
            return 1;
        }
    }

    int saved0 = dup(STDIN_FILENO);
    int saved1 = dup(STDOUT_FILENO);
    int last_rc = 0;
    int pids[SH_MAX_PIPE];
    for (int i = 0; i < nstg; i++)
        pids[i] = -1;

    for (int s = 0; s < nstg; s++) {
        char *argv[SH_MAX_ARGS];
        int argc = expand_stage_words(stages[s], argv, SH_MAX_ARGS);
        if (argc <= 0) {
            sh_free_words(argv, argc);
            continue;
        }

        if (s > 0) dup2(pipes[s - 1][0], STDIN_FILENO);
        else dup2(saved0, STDIN_FILENO);
        if (s < nstg - 1) dup2(pipes[s][1], STDOUT_FILENO);
        else dup2(saved1, STDOUT_FILENO);

        redir_state_t rs;
        int orig_argc = argc;
        char *orig_ptrs[SH_MAX_ARGS];
        memcpy(orig_ptrs, argv, (size_t)orig_argc * sizeof(char *));

        argc = apply_redir(argv, argc, &rs);
        if (argc < 0) {
            sh_free_words(orig_ptrs, orig_argc);
            last_rc = 1;
            break;
        }

        if (s > 0 && pipes[s - 1][0] >= 0) { close(pipes[s - 1][0]); pipes[s - 1][0] = -1; }
        if (s < nstg - 1 && pipes[s][1] >= 0) { close(pipes[s][1]); pipes[s][1] = -1; }
        if (s > 0 && pipes[s - 1][1] >= 0) { close(pipes[s - 1][1]); pipes[s - 1][1] = -1; }

        int wait = (!background && s == nstg - 1);
        int rc = exec_single_cmd(argc, argv, wait);
        fflush(stdout);
        redir_restore(&rs);
        sh_free_words(orig_ptrs, orig_argc);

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
    }

    free(copy);
    if (negate)
        return (last_rc == 0) ? 1 : 0;
    return last_rc;
}

int sh_exec_line(const char *raw)
{
    char *buf = strdup(raw ? raw : "");
    if (!buf)
        return 1;
    sh_strip_comment(buf);

    char *p = buf;
    int mode = 0; /* 0 = seq, 1 = &&, 2 = || */
    while (*p && !g_return_flag && !g_exit_flag && !g_break_cnt && !g_continue_cnt) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;

        char *next = p;
        int next_mode = 0;
        int sq = 0, dq = 0, bt = 0, paren = 0;
        while (*next) {
            if (!sq && *next == '\\' && next[1]) { next += 2; continue; }
            if (!dq && !bt && *next == '\'') sq = !sq;
            else if (!sq && !bt && *next == '"') dq = !dq;
            else if (!sq && *next == '`') bt = !bt;
            else if (!sq && next[0] == '$' && next[1] == '(') { paren++; next += 2; continue; }
            else if (!sq && paren > 0) {
                if (*next == '(') paren++;
                else if (*next == ')') paren--;
            } else if (!sq && !dq && !bt && paren == 0) {
                if (*next == ';') { *next++ = '\0'; next_mode = 0; break; }
                if (next[0] == '&' && next[1] == '&') { *next = '\0'; next += 2; next_mode = 1; break; }
                if (next[0] == '|' && next[1] == '|') { *next = '\0'; next += 2; next_mode = 2; break; }
            }
            next++;
        }

        int should = (mode == 0) ||
                     (mode == 1 && g_last_status == 0) ||
                     (mode == 2 && g_last_status != 0);
        if (should) {
            char *cmd = p;
            while (*cmd == ' ' || *cmd == '\t') cmd++;
            size_t n = strlen(cmd);
            while (n && (cmd[n - 1] == ' ' || cmd[n - 1] == '\t')) cmd[--n] = '\0';
            int bg = 0;
            if (n && cmd[n - 1] == '&' && (n == 1 || (cmd[n - 2] != '&' && cmd[n - 2] != '>'))) {
                bg = 1;
                cmd[--n] = '\0';
                while (n && (cmd[n - 1] == ' ' || cmd[n - 1] == '\t')) cmd[--n] = '\0';
            }
            if (cmd[0]) {
                int saved_cond = g_in_cond;
                if (next_mode == 1 || next_mode == 2)
                    g_in_cond = 1;
                g_last_status = run_pipeline(cmd, bg, 0);
                g_in_cond = saved_cond;
                if (g_opt_errexit && !g_in_cond && g_last_status != 0 &&
                    next_mode == 0 && !g_return_flag) {
                    free(buf);
                    exit(g_last_status);
                }
            }
        }
        mode = next_mode;
        p = next;
    }

    free(buf);
    return g_last_status;
}

/* ---- Structured control-flow block helpers ---- */

static const char *skip_ws(const char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    return s;
}

static int startswith_kw(const char *s, const char *kw)
{
    size_t n = strlen(kw);
    return strncmp(s, kw, n) == 0 &&
           (s[n] == '\0' || s[n] == ' ' || s[n] == '\t' || s[n] == ';');
}

static int is_func_header(const char *s, char *name_out, size_t cap, const char **after_brace)
{
    const char *p = skip_ws(s);
    if (startswith_kw(p, "function")) {
        p = skip_ws(p + 8);
    }
    const char *start = p;
    while (*p && sh_is_name_char((unsigned char)*p))
        p++;
    size_t nlen = (size_t)(p - start);
    if (!sh_is_valid_name(start, nlen) || nlen >= cap)
        return 0;
    p = skip_ws(p);
    if (p[0] == '(' && p[1] == ')') {
        p = skip_ws(p + 2);
        if (*p == '{') {
            memcpy(name_out, start, nlen);
            name_out[nlen] = '\0';
            *after_brace = p + 1;
            return 1;
        }
    }
    return 0;
}

/* Strip trailing "; then" or "; do" from a condition/header line */
static void strip_trailing_kw(char *s, const char *kw)
{
    size_t klen = strlen(kw);
    size_t slen = strlen(s);
    while (slen > 0 && (s[slen - 1] == ' ' || s[slen - 1] == '\t'))
        s[--slen] = '\0';
    if (slen >= klen && strcmp(s + slen - klen, kw) == 0) {
        size_t pos = slen - klen;
        while (pos > 0 && (s[pos - 1] == ' ' || s[pos - 1] == '\t'))
            pos--;
        if (pos > 0 && s[pos - 1] == ';') {
            pos--;
            while (pos > 0 && (s[pos - 1] == ' ' || s[pos - 1] == '\t'))
                pos--;
            s[pos] = '\0';
        }
    }
}

static int find_matching_done(char **lines, int nlines, int start)
{
    int depth = 1;
    for (int i = start; i < nlines; i++) {
        const char *l = skip_ws(lines[i]);
        if (startswith_kw(l, "for") || startswith_kw(l, "while") || startswith_kw(l, "until"))
            depth++;
        else if (startswith_kw(l, "done")) {
            depth--;
            if (depth == 0)
                return i;
        }
    }
    return nlines;
}

static int find_matching_fi(char **lines, int nlines, int start)
{
    int depth = 1;
    for (int i = start; i < nlines; i++) {
        const char *l = skip_ws(lines[i]);
        if (startswith_kw(l, "if"))
            depth++;
        else if (startswith_kw(l, "fi")) {
            depth--;
            if (depth == 0)
                return i;
        }
    }
    return nlines;
}

static int find_matching_esac(char **lines, int nlines, int start)
{
    int depth = 1;
    for (int i = start; i < nlines; i++) {
        const char *l = skip_ws(lines[i]);
        if (startswith_kw(l, "case"))
            depth++;
        else if (startswith_kw(l, "esac")) {
            depth--;
            if (depth == 0)
                return i;
        }
    }
    return nlines;
}

static int exec_if_block(char **lines, int nlines, int *idx)
{
    int fi_idx = find_matching_fi(lines, nlines, *idx + 1);
    int cur = *idx;
    int done_branch = 0;

    while (cur < fi_idx) {
        const char *l = skip_ws(lines[cur]);
        int is_if = startswith_kw(l, "if");
        int is_elif = startswith_kw(l, "elif");
        int is_else = startswith_kw(l, "else");

        int cond_ok = 0;
        if (is_if || is_elif) {
            if (!done_branch) {
                char cond[SH_LINE_MAX];
                strncpy(cond, skip_ws(l + (is_if ? 2 : 4)), sizeof(cond) - 1);
                cond[sizeof(cond) - 1] = '\0';
                sh_strip_comment(cond);
                strip_trailing_kw(cond, "then");
                int saved = g_in_cond;
                g_in_cond = 1;
                cond_ok = (sh_exec_line(cond) == 0);
                g_in_cond = saved;
            }
            cur++;
            if (cur < fi_idx && startswith_kw(skip_ws(lines[cur]), "then"))
                cur++;
        } else if (is_else) {
            cond_ok = !done_branch;
            cur++;
        } else {
            cur++;
            continue;
        }

        /* Find end of this branch (next top-level elif/else or fi_idx) */
        int body_start = cur;
        int depth = 0;
        int body_end = fi_idx;
        for (int j = body_start; j < fi_idx; j++) {
            const char *bl = skip_ws(lines[j]);
            if (startswith_kw(bl, "if"))
                depth++;
            else if (startswith_kw(bl, "fi"))
                depth--;
            else if (depth == 0 && (startswith_kw(bl, "elif") || startswith_kw(bl, "else"))) {
                body_end = j;
                break;
            }
        }

        if (cond_ok && !done_branch) {
            done_branch = 1;
            sh_run_lines(lines + body_start, body_end - body_start);
        }
        cur = body_end;
    }

    *idx = (fi_idx < nlines) ? fi_idx + 1 : fi_idx;
    return g_last_status;
}

static int exec_for_block(char **lines, int nlines, int *idx)
{
    char header[SH_LINE_MAX];
    strncpy(header, skip_ws(lines[*idx]), sizeof(header) - 1);
    header[sizeof(header) - 1] = '\0';
    sh_strip_comment(header);
    strip_trailing_kw(header, "do");

    int done_idx = find_matching_done(lines, nlines, *idx + 1);
    int body_start = *idx + 1;
    if (body_start < done_idx && startswith_kw(skip_ws(lines[body_start]), "do"))
        body_start++;

    char *p = (char *)skip_ws(header + 3); /* after "for" */
    char var[64];
    size_t vn = 0;
    while (*p && sh_is_name_char((unsigned char)*p) && vn + 1 < sizeof(var))
        var[vn++] = *p++;
    var[vn] = '\0';
    p = (char *)skip_ws(p);

    char *items[SH_MAX_ARGS];
    int nitems = 0;
    if (startswith_kw(p, "in")) {
        p = (char *)skip_ws(p + 2);
        nitems = expand_stage_words(p, items, SH_MAX_ARGS);
    } else {
        int pc = sh_pos_argc();
        for (int i = 1; i <= pc && nitems < SH_MAX_ARGS; i++)
            items[nitems++] = strdup(sh_pos_get(i));
    }

    g_loop_depth++;
    for (int i = 0; i < nitems; i++) {
        sh_var_set(var, items[i]);
        sh_run_lines(lines + body_start, done_idx - body_start);
        if (g_return_flag || g_exit_flag)
            break;
        if (g_break_cnt > 0) {
            g_break_cnt--;
            break;
        }
        if (g_continue_cnt > 0) {
            g_continue_cnt--;
            if (g_continue_cnt > 0)
                break;
        }
    }
    g_loop_depth--;

    sh_free_words(items, nitems);
    *idx = (done_idx < nlines) ? done_idx + 1 : done_idx;
    return g_last_status;
}

static int exec_while_until_block(char **lines, int nlines, int *idx, int is_until)
{
    char cond[SH_LINE_MAX];
    const char *l = skip_ws(lines[*idx]);
    strncpy(cond, skip_ws(l + 5), sizeof(cond) - 1); /* both "while" and "until" are 5 chars */
    cond[sizeof(cond) - 1] = '\0';
    sh_strip_comment(cond);
    strip_trailing_kw(cond, "do");

    int done_idx = find_matching_done(lines, nlines, *idx + 1);
    int body_start = *idx + 1;
    if (body_start < done_idx && startswith_kw(skip_ws(lines[body_start]), "do"))
        body_start++;

    g_loop_depth++;
    for (;;) {
        int saved = g_in_cond;
        g_in_cond = 1;
        int rc = sh_exec_line(cond);
        g_in_cond = saved;
        int go = is_until ? (rc != 0) : (rc == 0);
        if (!go)
            break;
        sh_run_lines(lines + body_start, done_idx - body_start);
        if (g_return_flag || g_exit_flag)
            break;
        if (g_break_cnt > 0) {
            g_break_cnt--;
            break;
        }
        if (g_continue_cnt > 0) {
            g_continue_cnt--;
            if (g_continue_cnt > 0)
                break;
        }
    }
    g_loop_depth--;

    *idx = (done_idx < nlines) ? done_idx + 1 : done_idx;
    return g_last_status;
}

static int case_pattern_matches(const char *pats, const char *word)
{
    char buf[256];
    strncpy(buf, pats, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    char *p = buf;
    while (*p) {
        char *bar = strchr(p, '|');
        if (bar) *bar = '\0';
        char *s = (char *)skip_ws(p);
        size_t len = strlen(s);
        while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t'))
            s[--len] = '\0';
        char exp[256];
        sh_expand_word(s, exp, sizeof(exp), NULL, NULL);
        if (sh_glob_match(exp, word))
            return 1;
        if (!bar) break;
        p = bar + 1;
    }
    return 0;
}

static int exec_case_block(char **lines, int nlines, int *idx)
{
    char header[SH_LINE_MAX];
    strncpy(header, skip_ws(skip_ws(lines[*idx]) + 4), sizeof(header) - 1);
    header[sizeof(header) - 1] = '\0';
    sh_strip_comment(header);

    char *in_kw = strstr(header, " in");
    if (in_kw) *in_kw = '\0';
    char *wstart = (char *)skip_ws(header);
    size_t wlen = strlen(wstart);
    while (wlen > 0 && (wstart[wlen - 1] == ' ' || wstart[wlen - 1] == '\t'))
        wstart[--wlen] = '\0';

    char word[256];
    sh_expand_word(wstart, word, sizeof(word), NULL, NULL);

    int esac_idx = find_matching_esac(lines, nlines, *idx + 1);
    int cur = *idx + 1;
    int matched_any = 0;

    while (cur < esac_idx && !matched_any) {
        const char *l = skip_ws(lines[cur]);
        if (!l[0] || l[0] == '#') { cur++; continue; }
        const char *rp = strchr(l, ')');
        if (!rp) { cur++; continue; }

        char pats[256];
        size_t plen = (size_t)(rp - l);
        if (plen >= sizeof(pats)) plen = sizeof(pats) - 1;
        memcpy(pats, l, plen);
        pats[plen] = '\0';

        int hit = case_pattern_matches(pats, word);
        const char *rest = skip_ws(rp + 1);

        /* Check if ;; is on this same line */
        const char *semi = strstr(rest, ";;");
        if (semi) {
            if (hit) {
                char inline_cmd[SH_LINE_MAX];
                size_t clen = (size_t)(semi - rest);
                if (clen >= sizeof(inline_cmd)) clen = sizeof(inline_cmd) - 1;
                memcpy(inline_cmd, rest, clen);
                inline_cmd[clen] = '\0';
                sh_exec_line(inline_cmd);
                matched_any = 1;
            }
            cur++;
            continue;
        }

        /* Multi-line case arm: collect until ;; */
        int arm_end = esac_idx;
        for (int j = cur + 1; j < esac_idx; j++) {
            if (strstr(lines[j], ";;")) {
                arm_end = j;
                break;
            }
        }
        if (hit) {
            if (rest[0])
                sh_exec_line(rest);
            if (arm_end > cur + 1)
                sh_run_lines(lines + cur + 1, arm_end - (cur + 1));
            if (arm_end < esac_idx) {
                const char *end_semi = strstr(lines[arm_end], ";;");
                if (end_semi && end_semi > lines[arm_end]) {
                    char tail[SH_LINE_MAX];
                    size_t tl = (size_t)(end_semi - lines[arm_end]);
                    if (tl >= sizeof(tail)) tl = sizeof(tail) - 1;
                    memcpy(tail, lines[arm_end], tl);
                    tail[tl] = '\0';
                    if (skip_ws(tail)[0])
                        sh_exec_line(tail);
                }
            }
            matched_any = 1;
        }
        cur = (arm_end < esac_idx) ? arm_end + 1 : esac_idx;
    }

    *idx = (esac_idx < nlines) ? esac_idx + 1 : esac_idx;
    return g_last_status;
}

static int exec_func_def(char **lines, int nlines, int *idx, const char *name, const char *after)
{
    const char *rest = skip_ws(after);
    const char *rb = strrchr(rest, '}');
    if (rb && rest[0]) {
        /* Single-line function: foo() { echo hi; } */
        char body[SH_LINE_MAX];
        size_t bl = (size_t)(rb - rest);
        if (bl >= sizeof(body)) bl = sizeof(body) - 1;
        memcpy(body, rest, bl);
        body[bl] = '\0';
        char *one[1] = { body };
        sh_func_define(name, one, 1);
        (*idx)++;
        return 0;
    }

    /* Multi-line function: scan for matching '}' */
    int depth = 1;
    int end = nlines;
    for (int i = *idx + 1; i < nlines; i++) {
        const char *l = skip_ws(lines[i]);
        if (l[0] == '}') {
            depth--;
            if (depth == 0) { end = i; break; }
        } else {
            char dummy[32];
            const char *da = NULL;
            if (is_func_header(l, dummy, sizeof(dummy), &da) && !strrchr(da, '}'))
                depth++;
        }
    }
    sh_func_define(name, lines + *idx + 1, end - (*idx + 1));
    *idx = (end < nlines) ? end + 1 : end;
    return 0;
}

int sh_run_lines(char **lines, int nlines)
{
    int idx = 0;
    while (idx < nlines && !g_return_flag && !g_exit_flag && !g_break_cnt && !g_continue_cnt) {
        const char *l = skip_ws(lines[idx]);
        if (!l[0] || l[0] == '#') {
            idx++;
            continue;
        }
        char fname[32];
        const char *after = NULL;
        if (is_func_header(l, fname, sizeof(fname), &after)) {
            exec_func_def(lines, nlines, &idx, fname, after);
        } else if (startswith_kw(l, "if")) {
            exec_if_block(lines, nlines, &idx);
        } else if (startswith_kw(l, "for")) {
            exec_for_block(lines, nlines, &idx);
        } else if (startswith_kw(l, "while")) {
            exec_while_until_block(lines, nlines, &idx, 0);
        } else if (startswith_kw(l, "until")) {
            exec_while_until_block(lines, nlines, &idx, 1);
        } else if (startswith_kw(l, "case")) {
            exec_case_block(lines, nlines, &idx);
        } else {
            sh_exec_line(l);
            idx++;
        }
    }
    return g_last_status;
}

int sh_run_string(const char *code)
{
    if (!code || !code[0])
        return 0;
    int cap = 16, n = 0;
    char **lines = (char **)malloc((size_t)cap * sizeof(char *));
    if (!lines)
        return 1;

    const char *p = code;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len > 0 && p[len - 1] == '\r')
            len--;
        if (n >= cap) {
            cap *= 2;
            char **nl2 = (char **)realloc(lines, (size_t)cap * sizeof(char *));
            if (!nl2) break;
            lines = nl2;
        }
        char *ln = (char *)malloc(len + 1);
        if (!ln) break;
        memcpy(ln, p, len);
        ln[len] = '\0';
        lines[n++] = ln;
        if (!nl) break;
        p = nl + 1;
    }

    int rc = sh_run_lines(lines, n);
    for (int i = 0; i < n; i++)
        free(lines[i]);
    free(lines);
    return rc;
}

int sh_run_script_file(const char *path, int argc, char **argv)
{
    FILE *fp = fopen(path, "r");
    if (!fp) {
        printf("sh: cannot open %s\n", path);
        return 1;
    }

    int cap = 64, n = 0;
    char **lines = (char **)malloc((size_t)cap * sizeof(char *));
    if (!lines) {
        fclose(fp);
        puts("sh: out of memory");
        return 1;
    }

    char line[SH_LINE_MAX];
    while (fgets(line, sizeof(line), fp)) {
        size_t L = strlen(line);
        while (L && (line[L - 1] == '\n' || line[L - 1] == '\r'))
            line[--L] = '\0';
        if (n >= cap) {
            cap *= 2;
            char **nl = (char **)realloc(lines, (size_t)cap * sizeof(char *));
            if (!nl) break;
            lines = nl;
        }
        lines[n] = strdup(line);
        if (!lines[n]) break;
        n++;
    }
    fclose(fp);

    int pushed = (argc > 0 && argv != NULL);
    if (pushed)
        sh_pos_push(path, argc, argv);
    int saved_ret = g_return_flag;
    int saved_code = g_return_code;
    g_return_flag = 0;

    int rc = sh_run_lines(lines, n);
    if (g_return_flag)
        rc = g_return_code;

    g_return_flag = saved_ret;
    g_return_code = saved_code;
    if (pushed)
        sh_pos_pop();

    for (int i = 0; i < n; i++)
        free(lines[i]);
    free(lines);
    return rc;
}
