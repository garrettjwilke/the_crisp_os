#ifndef SETTINGS_PAT_EDITOR_H
#define SETTINGS_PAT_EDITOR_H

#include <stddef.h>

void settings_redraw_parent(void);

/*
 * Open modal pixel-art pattern editor.
 * initial_ref: NULL/"" for blank 8x8, "0".."10" for built-in, or "custom:<name>".
 * Returns 1 if saved (writes "custom:<name>" into saved_ref_out), 0 otherwise.
 */
int settings_pat_editor_run(const char *initial_ref, char *saved_ref_out, size_t cap);

typedef void (*pat_pick_cb_t)(const char *new_ref, void *ctx);
int settings_pat_picker_run(const char *title, char *cur_ref, size_t cap,
                            pat_pick_cb_t on_pick, void *ctx);

#endif
