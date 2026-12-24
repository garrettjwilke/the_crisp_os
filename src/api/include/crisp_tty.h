/*
 * the crisp OS — shared CLI / TTY line-editing API (<crisp_tty.h>)
 *
 * Provides consistent interactive line editing (Left/Right cursor, insert,
 * Backspace, Ctrl-A/E/K/U/W) across all CLI applications.
 */
#ifndef _CRISP_TTY_H
#define _CRISP_TTY_H

#include <stddef.h>

/* Optional input filter: return transformed ASCII char, or 0 to ignore */
typedef int (*crisp_char_filter_t)(int ch);

/* Read a line with full cursor editing; returns length (>=0), or -1 on EOF/Ctrl-C */
int crisp_readline(const char *prompt, char *buf, size_t cap, crisp_char_filter_t filter);

#endif /* _CRISP_TTY_H */
