/*
 * the crisp OS — shared CLI / TTY line-editing API (<crisp_tty.h>)
 *
 * Provides consistent interactive line editing (Left/Right cursor, insert,
 * Backspace, Ctrl-A/E/K/U/W) across all CLI applications.
 *
 * The framebuffer console keeps a cell shadow, VT100 wrap-pending, and a
 * backbuffer. TTY writes, including raw frames from full-screen apps, are
 * composed off-screen. Cursor-hide/show (ESC[?25l / ESC[?25h) marks a
 * redraw, so status bars and text are presented once and do not flash.
 * Apps inherit this through stdout/write(); they do not opt in.
 */
#ifndef _CRISP_TTY_H
#define _CRISP_TTY_H

#include <stddef.h>

/* Optional input filter: return transformed ASCII char, or 0 to ignore */
typedef int (*crisp_char_filter_t)(int ch);

/* Tab completer: rewrite buf in place; update *len and *cursor. */
typedef void (*crisp_tab_fn)(char *buf, size_t *len, size_t *cursor, size_t cap);

void crisp_history_add(const char *line);
void crisp_set_tab_completer(crisp_tab_fn fn);

/* Read a line with full cursor editing; returns length (>=0), or -1 on EOF/Ctrl-C */
int crisp_readline(const char *prompt, char *buf, size_t cap, crisp_char_filter_t filter);

#endif /* _CRISP_TTY_H */
