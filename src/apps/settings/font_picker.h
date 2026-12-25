#ifndef SETTINGS_FONT_PICKER_H
#define SETTINGS_FONT_PICKER_H

#include <stddef.h>

/*
 * Open modal visual font picker with live rendered preview.
 * cur_font: in/out font name buffer (e.g. "Geneva 9").
 * Returns 1 if the user clicked Apply with a chosen font, 0 on Cancel.
 */
int settings_font_picker_run(const char *title, char *cur_font, size_t cap,
                             int fallback_id);

#endif
