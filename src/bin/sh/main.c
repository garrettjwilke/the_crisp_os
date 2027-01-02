/*
 * /bin/sh — interactive login shell, multi-line prompt, and tab completion
 */
#include "sh.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <dirent.h>
#include <signal.h>
#include <crisp_tty.h>

/* ---- Stack-safe tab completion ---- */

#define TAB_MATCH_MAX 48
static char g_tab_names[TAB_MATCH_MAX][256];

static void tab_add(int *n, const char *name, const char *prefix, size_t plen)
{
    if (!name || !name[0] || *n >= TAB_MATCH_MAX)
        return;
    if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
        return;
    if (strncmp(name, prefix, plen) != 0)
        return;
    for (int i = 0; i < *n; i++) {
        if (strcmp(g_tab_names[i], name) == 0)
            return;
    }
    strncpy(g_tab_names[*n], name, 255);
    g_tab_names[*n][255] = '\0';
    (*n)++;
}

static void tab_scan_dir(int *n, const char *dir, const char *prefix, size_t plen)
{
    DIR *d = opendir(dir && dir[0] ? dir : ".");
    if (!d)
        return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL)
        tab_add(n, ent->d_name, prefix, plen);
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

static int is_cmd_delim(char c)
{
    return c == ';' || c == '|' || c == '&';
}

static void tab_complete(char *buf, size_t *len, size_t *cursor, size_t cap)
{
    size_t start = *cursor;
    size_t end = *cursor;
    while (start > 0 && buf[start - 1] != ' ' && buf[start - 1] != '=' &&
           buf[start - 1] != ':' && !is_cmd_delim(buf[start - 1]))
        start--;
    while (end < *len && buf[end] != ' ' && buf[end] != ':' && !is_cmd_delim(buf[end]))
        end++;

    int in_assign = (start > 0 && (buf[start - 1] == '=' || buf[start - 1] == ':'));

    /* Command position if at start of line or only whitespace after ; | && || */
    int command_pos = 0;
    if (!in_assign) {
        size_t k = start;
        while (k > 0 && (buf[k - 1] == ' ' || buf[k - 1] == '\t'))
            k--;
        if (k == 0 || is_cmd_delim(buf[k - 1]))
            command_pos = 1;
    }

    char word[512];
    size_t wlen = end - start;
    if (wlen >= sizeof(word))
        wlen = sizeof(word) - 1;
    memcpy(word, buf + start, wlen);
    word[wlen] = '\0';

    /* Typing bare "~" + Tab -> "~/" */
    if (strcmp(word, "~") == 0 && *len + 1 < cap) {
        memmove(buf + end + 1, buf + end, *len - end + 1);
        buf[end] = '/';
        (*len)++;
        *cursor = end + 1;
        return;
    }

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

    if (dir[0] == '~' && (dir[1] == '\0' || dir[1] == '/'))
        sh_expand_tilde(dir, scan_dir, sizeof(scan_dir));
    else
        snprintf(scan_dir, sizeof(scan_dir), "%s", dir[0] ? dir : ".");

    int matches = 0;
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
            tab_scan_dir(&matches, pdir[0] ? pdir : ".", prefix, plen);
            if (!sep) break;
            pp = sep + 1;
        }
        static const char *const builtins[] = {
            "cd", "pushd", "popd", "dirs", "pwd", "echo", "printf", "export",
            "unset", "env", "set", "exit", "alias", "unalias", "source", "eval",
            "history", "which", "type", "command", "basename", "dirname",
            "whoami", "seq", "help", "test", "[", NULL
        };
        for (int i = 0; builtins[i]; i++)
            tab_add(&matches, builtins[i], prefix, plen);
    } else {
        tab_scan_dir(&matches, scan_dir, prefix, plen);
    }

    if (matches <= 0)
        return;

    char repl[512];
    size_t rlen = 0;
    if (dir[0]) {
        size_t dlen = strlen(dir);
        if (dlen >= sizeof(repl)) dlen = sizeof(repl) - 1;
        memcpy(repl, dir, dlen);
        rlen = dlen;
    }

    size_t common = strlen(g_tab_names[0]);
    for (int i = 1; i < matches; i++) {
        size_t k = 0;
        while (k < common && g_tab_names[0][k] && g_tab_names[0][k] == g_tab_names[i][k])
            k++;
        common = k;
    }
    if (rlen + common >= sizeof(repl))
        common = sizeof(repl) - 1 - rlen;
    memcpy(repl + rlen, g_tab_names[0], common);
    rlen += common;

    int unique = (matches == 1);
    if (unique) {
        int isdir = tab_is_dir(command_pos && !slash ? NULL : scan_dir, g_tab_names[0]);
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
            fputs(g_tab_names[i], stdout);
            putchar(i + 1 == matches ? '\n' : ' ');
        }
    }
}

/* ---- Prompt & login rc ---- */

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
    const char *ps1 = sh_var_get("PS1");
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
        sh_run_script_file(path, 0, NULL);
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

/* ---- Interactive multi-line block detector ---- */

static int line_starts_kw(const char *s, const char *kw)
{
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(kw);
    return strncmp(s, kw, n) == 0 &&
           (s[n] == '\0' || s[n] == ' ' || s[n] == '\t' || s[n] == ';');
}

static int line_block_delta(const char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    if (line_starts_kw(s, "if") || line_starts_kw(s, "for") ||
        line_starts_kw(s, "while") || line_starts_kw(s, "until") ||
        line_starts_kw(s, "case"))
        return 1;
    if (line_starts_kw(s, "fi") || line_starts_kw(s, "done") ||
        line_starts_kw(s, "esac"))
        return -1;
    /* Function header with open '{' and no closing '}' on same line */
    if (strstr(s, "()") && strchr(s, '{') && !strchr(s, '}'))
        return 1;
    if (s[0] == '}')
        return -1;
    return 0;
}

int main(int argc, char **argv)
{
    signal(SIGINT, SIG_IGN); /* login shell ignores Ctrl-C; children get default */

    char cwd[512];
    if (getcwd(cwd, sizeof(cwd)))
        setenv("PWD", cwd, 1);

    if (argc >= 3 && strcmp(argv[1], "-c") == 0) {
        sh_pos_init(argc >= 4 ? argv[3] : "sh", argc >= 5 ? argc - 4 : 0,
                    argc >= 5 ? argv + 4 : NULL);
        return sh_run_string(argv[2]);
    }

    if (argc >= 2) {
        sh_pos_init(argv[1], argc - 2, argv + 2);
        return sh_run_script_file(argv[1], 0, NULL);
    }

    sh_pos_init("sh", 0, NULL);
    login_setup(getenv("CRISP_SUBSHELL") != NULL);
    sh_hist_load();
    crisp_set_tab_completer(tab_complete);

    char line[SH_LINE_MAX];
    char prompt[160];
    for (;;) {
        format_prompt(prompt, sizeof(prompt));
        int n = crisp_readline(prompt, line, sizeof(line), NULL);
        if (n < 0) {
            if (line[0] == '\0') {
                sh_hist_save();
                puts("logout");
                return 0;
            }
            continue;
        }
        if (!line[0])
            continue;

        int depth = line_block_delta(line);
        if (depth > 0) {
            int cap = 16, nl = 0;
            char **blk = (char **)malloc((size_t)cap * sizeof(char *));
            if (!blk) continue;
            blk[nl++] = strdup(line);
            while (depth > 0) {
                int m = crisp_readline("> ", line, sizeof(line), NULL);
                if (m < 0) { depth = -1; break; }
                if (m == 0 && line[0] == '\0') {
                    /* Ctrl-C cancelled multi-line entry */
                    depth = -1;
                    break;
                }
                if (nl >= cap) {
                    cap *= 2;
                    char **nb = (char **)realloc(blk, (size_t)cap * sizeof(char *));
                    if (!nb) break;
                    blk = nb;
                }
                blk[nl++] = strdup(line);
                depth += line_block_delta(line);
            }
            if (depth == 0) {
                sh_hist_add(blk[0]);
                sh_run_lines(blk, nl);
            }
            for (int i = 0; i < nl; i++)
                free(blk[i]);
            free(blk);
        } else {
            sh_hist_add(line);
            sh_exec_line(line);
        }
    }
}
