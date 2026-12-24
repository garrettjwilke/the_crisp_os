/*
 * the crisp OS — shared CLI TUI API (<crisp_tui.h>)
 *
 * Boxes, menus, tables, and form widgets for interactive console apps.
 * All CLI tools should draw through this API so menus stay consistent.
 */
#ifndef _CRISP_TUI_H
#define _CRISP_TUI_H

#include <stddef.h>

#define TUI_KEY_NONE   0
#define TUI_KEY_ENTER  13
#define TUI_KEY_ESC    27
#define TUI_KEY_BACK   8
#define TUI_KEY_TAB    9
#define TUI_KEY_UP     1001
#define TUI_KEY_DOWN   1002
#define TUI_KEY_LEFT   1003
#define TUI_KEY_RIGHT  1004
#define TUI_KEY_HOME   1005
#define TUI_KEY_END    1006
#define TUI_KEY_PGUP   1007
#define TUI_KEY_PGDN   1008
#define TUI_KEY_DEL    1009

#define TUI_ITEM_MAX   24
#define TUI_LABEL_MAX  48

typedef struct {
    char label[TUI_LABEL_MAX];
    char detail[TUI_LABEL_MAX];
    int  enabled;
} tui_item_t;

typedef struct {
    int rows;
    int cols;
    int margin;
} tui_screen_t;

void tui_init(void);
void tui_shutdown(void);
void tui_screen(tui_screen_t *out);

void tui_clear(void);
void tui_goto(int row, int col);
void tui_puts(const char *s);
void tui_printf(const char *fmt, ...);
void tui_reverse(int on);
void tui_cursor(int on);

void tui_hline(int row, int col, int width);
void tui_box(int row, int col, int height, int width, const char *title);
void tui_header(const char *title, const char *subtitle);
void tui_footer(const char *hint);
void tui_text(int row, int col, int width, const char *s);
void tui_margin_text(int row, const char *s);

/* Flicker-free single-row helpers for differential selection updates. */
void tui_list_row(int row, int col, int width, const tui_item_t *item, int selected);
void tui_table_row(int row, int col, int width,
                   const int *colw, int ncols,
                   const char **cells, int selected);

/* Draw a simple table inside the current content area. */
void tui_table(int row, int col, int width,
               const char **headers, const int *colw, int ncols,
               const char ***cells, int nrows, int selected);

int  tui_getkey(void);
int  tui_menu(const char *title, const char *subtitle,
              const tui_item_t *items, int n, int selected);
int  tui_confirm(const char *title, const char *message);
int  tui_input(const char *title, const char *prompt,
               char *buf, int cap, int password);
int  tui_input_number(const char *title, const char *prompt,
                      int *value, int minv, int maxv);
int  tui_checkbox(const char *title, const char *label, int *checked);
void tui_message(const char *title, const char *message);
void tui_busy(const char *title, const char *message);
void tui_pause(const char *hint);

void tui_item_set(tui_item_t *it, const char *label, const char *detail, int enabled);

#endif /* _CRISP_TUI_H */
