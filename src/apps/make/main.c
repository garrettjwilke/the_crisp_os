/*
 * /bin/make — lightweight POSIX-subset make for the crisp OS
 *
 * Supports:
 *   - Variables: =, :=, ?=, +=, $(VAR), ${VAR}, command-line VAR=val
 *   - Rules: target: prereqs, pattern rules (%.o: %.c), .PHONY
 *   - Automatic variables: $@, $<, $^
 *   - Recipe prefixes: @ (quiet), - (ignore exit status)
 *   - Flags: -f <file>, -C <dir>, -n (dry-run), -B (force), -s (silent)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <sys/stat.h>

#define MAX_VARS      32
#define MAX_RULES     24
#define MAX_DEPS      12
#define MAX_CMDS      8
#define MAX_PHONY     16
#define MAX_LINE      384
#define MAX_EXP       512

typedef struct {
    char name[32];
    char val[256];
    int  override;
} Var;

typedef struct {
    char target[64];
    char deps[MAX_DEPS][64];
    int  ndeps;
    char cmds[MAX_CMDS][224];
    int  ncmds;
    int  is_pattern;
    int  built;
    int  building;
} Rule;

static Var  *g_vars;
static int   g_nvars;
static Rule *g_rules;
static int   g_nrules;
static char  g_phony[MAX_PHONY][96];
static int   g_nphony;

static int   g_dry_run;
static int   g_force;
static int   g_silent;

static Var *find_var(const char *name)
{
    for (int i = 0; i < g_nvars; i++) {
        if (strcmp(g_vars[i].name, name) == 0)
            return &g_vars[i];
    }
    return NULL;
}

static void set_var(const char *name, const char *val, int override)
{
    Var *v = find_var(name);
    if (v) {
        if (v->override && !override)
            return;
        snprintf(v->val, sizeof(v->val), "%s", val);
        if (override)
            v->override = 1;
        return;
    }
    if (g_nvars >= MAX_VARS)
        return;
    v = &g_vars[g_nvars++];
    snprintf(v->name, sizeof(v->name), "%s", name);
    snprintf(v->val, sizeof(v->val), "%s", val);
    v->override = override;
}

static const char *get_var(const char *name)
{
    Var *v = find_var(name);
    if (v)
        return v->val;
    const char *env = getenv(name);
    return env ? env : "";
}

static void expand_str(const char *in, char *out, size_t cap,
                       const char *auto_at, const char *auto_lt,
                       const char *auto_hat, int depth)
{
    size_t pos = 0;
    if (depth > 4) {
        snprintf(out, cap, "%s", in);
        return;
    }
    while (*in && pos + 1 < cap) {
        if (*in != '$') {
            out[pos++] = *in++;
            continue;
        }
        in++;
        if (*in == '$') {
            out[pos++] = *in++;
            continue;
        }
        if (*in == '@') {
            in++;
            if (auto_at) {
                for (const char *s = auto_at; *s && pos + 1 < cap; s++)
                    out[pos++] = *s;
            }
            continue;
        }
        if (*in == '<') {
            in++;
            if (auto_lt) {
                for (const char *s = auto_lt; *s && pos + 1 < cap; s++)
                    out[pos++] = *s;
            }
            continue;
        }
        if (*in == '^') {
            in++;
            if (auto_hat) {
                for (const char *s = auto_hat; *s && pos + 1 < cap; s++)
                    out[pos++] = *s;
            }
            continue;
        }
        char vname[32];
        size_t vn = 0;
        if (*in == '(' || *in == '{') {
            char close = (*in == '(') ? ')' : '}';
            in++;
            while (*in && *in != close && vn + 1 < sizeof(vname))
                vname[vn++] = *in++;
            if (*in == close)
                in++;
        } else if (*in) {
            vname[vn++] = *in++;
        }
        vname[vn] = '\0';
        const char *val = get_var(vname);
        if (val && *val) {
            char sub[256];
            expand_str(val, sub, sizeof(sub), auto_at, auto_lt, auto_hat, depth + 1);
            for (const char *s = sub; *s && pos + 1 < cap; s++)
                out[pos++] = *s;
        }
    }
    out[pos] = '\0';
}

static char *trim_ws(char *s)
{
    while (*s && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n'))
        s++;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
                       s[len - 1] == '\r' || s[len - 1] == '\n')) {
        s[--len] = '\0';
    }
    return s;
}

static void strip_comment(char *s)
{
    int in_sq = 0, in_dq = 0;
    for (; *s; s++) {
        if (*s == '\'' && !in_dq) in_sq = !in_sq;
        else if (*s == '"' && !in_sq) in_dq = !in_dq;
        else if (*s == '#' && !in_sq && !in_dq) {
            *s = '\0';
            break;
        }
    }
}

static int is_phony(const char *name)
{
    for (int i = 0; i < g_nphony; i++) {
        if (strcmp(g_phony[i], name) == 0)
            return 1;
    }
    return 0;
}

static void add_phony(const char *name)
{
    if (is_phony(name) || g_nphony >= MAX_PHONY)
        return;
    snprintf(g_phony[g_nphony++], sizeof(g_phony[0]), "%s", name);
}

static int parse_makefile(const char *path)
{
    FILE *fp = fopen(path, "r");
    if (!fp)
        return -1;

    Rule *cur_rule = NULL;
    static char raw[MAX_LINE];
    static char line[MAX_EXP];
    static char exp_buf[MAX_EXP];
    static char lhs_exp[MAX_EXP];
    static char rhs_exp[MAX_EXP];

    while (fgets(raw, sizeof(raw), fp)) {
        /* Handle backslash line continuations */
        size_t len = strlen(raw);
        while (len > 0 && (raw[len - 1] == '\n' || raw[len - 1] == '\r'))
            raw[--len] = '\0';
        snprintf(line, sizeof(line), "%s", raw);
        while (len > 0 && line[len - 1] == '\\') {
            line[--len] = '\0';
            if (!fgets(raw, sizeof(raw), fp))
                break;
            size_t rlen = strlen(raw);
            while (rlen > 0 && (raw[rlen - 1] == '\n' || raw[rlen - 1] == '\r'))
                raw[--rlen] = '\0';
            char *cont = raw;
            while (*cont == ' ' || *cont == '\t')
                cont++;
            if (len + 1 + strlen(cont) < sizeof(line)) {
                line[len++] = ' ';
                strcpy(line + len, cont);
                len += strlen(cont);
            }
        }

        /* Recipe line (starts with tab) */
        if (line[0] == '\t') {
            if (cur_rule && cur_rule->ncmds < MAX_CMDS) {
                char *cmd = line + 1;
                while (*cmd == '\t')
                    cmd++;
                if (*cmd) {
                    snprintf(cur_rule->cmds[cur_rule->ncmds++],
                             sizeof(cur_rule->cmds[0]), "%s", cmd);
                }
            }
            continue;
        }

        strip_comment(line);
        char *p = trim_ws(line);
        if (*p == '\0')
            continue;

        /* Distinguish variable assignment (=, :=, ?=, +=) from rule (:) */
        char *colon = strchr(p, ':');
        char *eq    = strchr(p, '=');
        int is_assign = 0;
        if (eq) {
            if (!colon || eq < colon || (colon + 1 == eq))
                is_assign = 1;
        }

        if (is_assign) {
            cur_rule = NULL;
            int mode = 0; /* 0: =, 1: :=, 2: ?=, 3: += */
            char *lhs_end = eq;
            if (eq > p && eq[-1] == ':') { mode = 1; lhs_end = eq - 1; }
            else if (eq > p && eq[-1] == '?') { mode = 2; lhs_end = eq - 1; }
            else if (eq > p && eq[-1] == '+') { mode = 3; lhs_end = eq - 1; }
            *lhs_end = '\0';
            char *vname = trim_ws(p);
            char *vval  = trim_ws(eq + 1);

            if (mode == 2 && find_var(vname))
                continue;
            if (mode == 1) {
                expand_str(vval, exp_buf, sizeof(exp_buf), NULL, NULL, NULL, 0);
                set_var(vname, exp_buf, 0);
            } else if (mode == 3) {
                const char *old = get_var(vname);
                if (old && *old)
                    snprintf(exp_buf, sizeof(exp_buf), "%s %s", old, vval);
                else
                    snprintf(exp_buf, sizeof(exp_buf), "%s", vval);
                set_var(vname, exp_buf, 0);
            } else {
                set_var(vname, vval, 0);
            }
            continue;
        }

        if (colon) {
            *colon = '\0';
            expand_str(trim_ws(p), lhs_exp, sizeof(lhs_exp), NULL, NULL, NULL, 0);
            expand_str(trim_ws(colon + 1), rhs_exp, sizeof(rhs_exp), NULL, NULL, NULL, 0);

            if (strcmp(lhs_exp, ".PHONY") == 0) {
                cur_rule = NULL;
                char *tok = strtok(rhs_exp, " \t");
                while (tok) {
                    add_phony(tok);
                    tok = strtok(NULL, " \t");
                }
                continue;
            }

            if (g_nrules >= MAX_RULES) {
                cur_rule = NULL;
                continue;
            }
            Rule *r = &g_rules[g_nrules++];
            memset(r, 0, sizeof(*r));
            snprintf(r->target, sizeof(r->target), "%s", lhs_exp);
            r->is_pattern = (strchr(r->target, '%') != NULL);
            char *tok = strtok(rhs_exp, " \t");
            while (tok && r->ndeps < MAX_DEPS) {
                snprintf(r->deps[r->ndeps++], sizeof(r->deps[0]), "%s", tok);
                tok = strtok(NULL, " \t");
            }
            cur_rule = r;
        }
    }

    fclose(fp);
    return 0;
}

static Rule *find_exact_rule(const char *target)
{
    for (int i = 0; i < g_nrules; i++) {
        if (!g_rules[i].is_pattern && strcmp(g_rules[i].target, target) == 0)
            return &g_rules[i];
    }
    return NULL;
}

static Rule *match_pattern_rule(const char *target, char *stem_out, size_t stem_cap)
{
    size_t tlen = strlen(target);
    for (int i = 0; i < g_nrules; i++) {
        if (!g_rules[i].is_pattern)
            continue;
        const char *pct = strchr(g_rules[i].target, '%');
        if (!pct)
            continue;
        size_t pre = (size_t)(pct - g_rules[i].target);
        const char *suf = pct + 1;
        size_t suflen = strlen(suf);
        if (tlen < pre + suflen)
            continue;
        if (strncmp(target, g_rules[i].target, pre) != 0)
            continue;
        if (strcmp(target + tlen - suflen, suf) != 0)
            continue;
        size_t slen = tlen - pre - suflen;
        if (slen + 1 > stem_cap)
            continue;
        memcpy(stem_out, target + pre, slen);
        stem_out[slen] = '\0';
        return &g_rules[i];
    }
    return NULL;
}

static void subst_percent(const char *pat, const char *stem, char *out, size_t cap)
{
    const char *pct = strchr(pat, '%');
    if (!pct) {
        snprintf(out, cap, "%s", pat);
        return;
    }
    size_t pre = (size_t)(pct - pat);
    size_t slen = strlen(stem);
    size_t suf = strlen(pct + 1);
    if (pre + slen + suf + 1 > cap) {
        out[0] = '\0';
        return;
    }
    memcpy(out, pat, pre);
    memcpy(out + pre, stem, slen);
    memcpy(out + pre + slen, pct + 1, suf + 1);
}

static int file_mtime(const char *path, uint32_t *mtime_out)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    if (mtime_out)
        *mtime_out = (uint32_t)st.st_mtime;
    return 1;
}

static int run_cmd(const char *cmd_raw, const char *target,
                   const char *first_dep, const char *all_deps)
{
    static char cmd[MAX_EXP];
    expand_str(cmd_raw, cmd, sizeof(cmd), target, first_dep, all_deps, 0);
    char *p = cmd;
    int quiet = g_silent;
    int ignore = 0;
    while (*p == '@' || *p == '-' || *p == ' ' || *p == '\t') {
        if (*p == '@') quiet = 1;
        else if (*p == '-') ignore = 1;
        p++;
    }
    if (!*p)
        return 0;
    if (!quiet || g_dry_run)
        printf("%s\n", p);
    if (g_dry_run)
        return 0;

    char *argv[4];
    argv[0] = "sh";
    argv[1] = "-c";
    argv[2] = p;
    argv[3] = NULL;
    int rc = crisp_spawnp("sh", 3, argv, 1);
    if (rc != 0 && !ignore) {
        printf("make: *** [%s] Error %d\n", target, rc);
        return rc;
    }
    return 0;
}

static int build_target(const char *target, int *did_build)
{
    char stem[96];
    stem[0] = '\0';
    Rule *r = find_exact_rule(target);
    int matched_pat = 0;
    if (!r) {
        r = match_pattern_rule(target, stem, sizeof(stem));
        if (r)
            matched_pat = 1;
    }

    if (!r) {
        if (file_mtime(target, NULL))
            return 0;
        printf("make: *** No rule to make target '%s'. Stop.\n", target);
        return 2;
    }

    if (!matched_pat) {
        if (r->built)
            return 0;
        if (r->building) {
            printf("make: circular dependency on '%s'\n", target);
            return 2;
        }
        r->building = 1;
    }

    int phony = is_phony(target);
    uint32_t target_mt = 0;
    int target_exists = phony ? 0 : file_mtime(target, &target_mt);
    int need_build = g_force || phony || !target_exists;

    char (*resolved_deps)[64] = (char (*)[64])malloc(MAX_DEPS * 64);
    char *all_deps = (char *)malloc(MAX_EXP);
    if (!resolved_deps || !all_deps) {
        free(resolved_deps);
        free(all_deps);
        if (!matched_pat) r->building = 0;
        return 2;
    }
    all_deps[0] = '\0';

    for (int i = 0; i < r->ndeps; i++) {
        if (matched_pat)
            subst_percent(r->deps[i], stem, resolved_deps[i], 64);
        else
            snprintf(resolved_deps[i], 64, "%s", r->deps[i]);

        if (i > 0 && strlen(all_deps) + 2 < MAX_EXP)
            strcat(all_deps, " ");
        if (strlen(all_deps) + strlen(resolved_deps[i]) + 1 < MAX_EXP)
            strcat(all_deps, resolved_deps[i]);

        int dep_built = 0;
        int rc = build_target(resolved_deps[i], &dep_built);
        if (rc != 0) {
            free(resolved_deps);
            free(all_deps);
            if (!matched_pat) r->building = 0;
            return rc;
        }
        if (dep_built)
            need_build = 1;
        else if (target_exists) {
            uint32_t dmt = 0;
            if (file_mtime(resolved_deps[i], &dmt) && dmt > target_mt)
                need_build = 1;
        }
    }

    if (need_build) {
        const char *first_dep = (r->ndeps > 0) ? resolved_deps[0] : "";
        for (int i = 0; i < r->ncmds; i++) {
            int rc = run_cmd(r->cmds[i], target, first_dep, all_deps);
            if (rc != 0) {
                free(resolved_deps);
                free(all_deps);
                if (!matched_pat) r->building = 0;
                return rc;
            }
        }
        if (did_build && (r->ncmds > 0 || phony))
            *did_build = 1;
    }

    free(resolved_deps);
    free(all_deps);

    if (!matched_pat) {
        r->building = 0;
        r->built = 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *makefile = NULL;
    const char *chdir_to = NULL;
    const char *targets[16];
    int ntargets = 0;

    /* Allocate rule/var tables lazily: kernel malloc does not zero them, so
     * only entries actually used get initialized and the executable's BSS
     * stays small at launch. */
    g_rules = (Rule *)malloc(sizeof(Rule) * MAX_RULES);
    g_vars = (Var *)malloc(sizeof(Var) * MAX_VARS);
    if (!g_rules || !g_vars) {
        printf("make: out of memory\n");
        return 2;
    }

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-f") == 0 && i + 1 < argc) {
            makefile = argv[++i];
        } else if (strcmp(argv[i], "-C") == 0 && i + 1 < argc) {
            chdir_to = argv[++i];
        } else if (strcmp(argv[i], "-n") == 0) {
            g_dry_run = 1;
        } else if (strcmp(argv[i], "-B") == 0) {
            g_force = 1;
        } else if (strcmp(argv[i], "-s") == 0) {
            g_silent = 1;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printf("usage: make [-f file] [-C dir] [-n] [-B] [-s] [VAR=val ...] [target ...]\n");
            return 0;
        } else if (strchr(argv[i], '=')) {
            char buf[384];
            snprintf(buf, sizeof(buf), "%s", argv[i]);
            char *eq = strchr(buf, '=');
            *eq = '\0';
            set_var(buf, eq + 1, 1);
        } else if (ntargets < 16) {
            targets[ntargets++] = argv[i];
        }
    }

    if (chdir_to && chdir(chdir_to) != 0) {
        printf("make: cannot chdir to %s\n", chdir_to);
        return 2;
    }

    if (makefile) {
        if (parse_makefile(makefile) != 0) {
            printf("make: %s: No such file\n", makefile);
            return 2;
        }
    } else if (parse_makefile("Makefile") != 0 && parse_makefile("makefile") != 0) {
        printf("make: *** No Makefile found. Stop.\n");
        return 2;
    }

    if (ntargets == 0) {
        for (int i = 0; i < g_nrules; i++) {
            if (!g_rules[i].is_pattern && g_rules[i].target[0] != '.') {
                targets[ntargets++] = g_rules[i].target;
                break;
            }
        }
        if (ntargets == 0) {
            printf("make: *** No targets. Stop.\n");
            return 2;
        }
    }

    for (int i = 0; i < ntargets; i++) {
        int built = 0;
        int rc = build_target(targets[i], &built);
        if (rc != 0)
            return rc;
        if (!built && !g_silent)
            printf("make: '%s' is up to date.\n", targets[i]);
    }
    return 0;
}
