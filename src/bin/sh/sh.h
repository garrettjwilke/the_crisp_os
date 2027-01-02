/*
 * /bin/sh — internal definitions for the crisp OS POSIX shell
 */
#ifndef CRISP_SH_H
#define CRISP_SH_H

#include <stddef.h>
#include <stdint.h>

#define SH_LINE_MAX      1024
#define SH_MAX_ARGS      64
#define SH_MAX_PIPE      8
#define SH_MAX_ALIAS     24
#define SH_MAX_GLOB      64
#define SH_MAX_FUNCS     16
#define SH_MAX_POS_DEPTH 8
#define SH_MAX_POS_ARGS  16
#define SH_DIRSTACK_MAX  16
#define SH_HIST_MAX      32

typedef struct {
    char  name[32];
    char **lines;
    int   nlines;
} sh_func_t;

extern int g_last_status;
extern int g_opt_errexit;
extern int g_opt_xtrace;
extern int g_break_cnt;
extern int g_continue_cnt;
extern int g_return_flag;
extern int g_return_code;
extern int g_exit_flag;
extern int g_exit_code;
extern int g_subscript_depth;
extern int g_loop_depth;
extern int g_func_depth;

/* Positional parameters */
void        sh_pos_init(const char *arg0, int argc, char **argv);
int         sh_pos_push(const char *arg0, int argc, char **argv);
void        sh_pos_pop(void);
void        sh_pos_set(int argc, char **argv);
int         sh_pos_shift(int n);
int         sh_pos_argc(void);
const char *sh_pos_arg0(void);
const char *sh_pos_get(int idx); /* 1-based */
void        sh_pos_join(char *out, size_t cap, char sep);

/* Aliases */
const char *sh_alias_lookup(const char *name);
int         sh_alias_set(const char *name, const char *val);
void        sh_alias_unset(const char *name);
void        sh_alias_print_all(void);

/* Functions */
int         sh_func_define(const char *name, char **lines, int nlines);
sh_func_t  *sh_func_find(const char *name);
int         sh_func_call(sh_func_t *fn, int argc, char **argv);

/* Directory stack */
int         sh_dirstack_push(const char *dir);
int         sh_dirstack_pop(void);
void        sh_dirstack_print(void);

/* History */
void        sh_hist_add(const char *line);
void        sh_hist_print(void);
void        sh_hist_load(void);
void        sh_hist_save(void);

/* Shell variables (local table + kernel env fallback) */
const char *sh_var_get(const char *name);
void        sh_var_set(const char *name, const char *val);
void        sh_var_export(const char *name, const char *val);
void        sh_var_unset(const char *name);

/* expand.c */
int         sh_is_name_char(int c);
int         sh_is_valid_name(const char *s, size_t len);
void        sh_strip_comment(char *buf);
void        sh_expand_tilde(const char *in, char *out, size_t cap);
int         sh_glob_match(const char *pat, const char *str);
int         sh_expand_glob(const char *word, char out[][512], int max);
int32_t     sh_arith_eval(const char *expr);
int         sh_capture_cmd(const char *cmd, char *out, size_t cap);
void        sh_expand_word(const char *in, char *out, size_t cap, int *had_quotes, int *has_glob);
int         sh_split_words(const char *in, char **out_words, int max_words);
void        sh_free_words(char **words, int n);

/* exec.c */
int         sh_exec_line(const char *raw);
int         sh_run_lines(char **lines, int nlines);
int         sh_run_string(const char *code);
int         sh_run_script_file(const char *path, int argc, char **argv);
void        sh_apply_var_side_effects(const char *name, const char *val);

/* builtins.c */
int         sh_is_builtin(const char *name);
int         sh_run_builtin(int argc, char **argv);
int         sh_resolve_in_path(const char *name, char *out, size_t cap);

#endif /* CRISP_SH_H */
