/*
 * the crisp OS — shared CLI TUI (libcrisp.a)
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include "crisp_tui.h"
#include "ctype.h"

static tui_screen_t g_scr;
static int g_tui_on;

static int clampi(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void tui_repeat(char ch, int n)
{
    while (n-- > 0)
        putchar(ch);
}

void tui_screen(tui_screen_t *out)
{
    if (out)
        *out = g_scr;
}

void tui_goto(int row, int col)
{
    if (row < 0) row = 0;
    if (col < 0) col = 0;
    printf("\x1b[%d;%dH", row + 1, col + 1);
}

void tui_reverse(int on)
{
    fputs(on ? "\x1b[7m" : "\x1b[0m", stdout);
}

void tui_cursor(int on)
{
    fputs(on ? "\x1b[?25h" : "\x1b[?25l", stdout);
}

/* Present a completed off-screen frame on fb_console while keeping cursor hidden */
static void tui_present(void)
{
    tui_cursor(1);
    fflush(stdout);
    tui_cursor(0);
    fflush(stdout);
}

void tui_puts(const char *s)
{
    if (s)
        fputs(s, stdout);
}

void tui_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char buf[160];
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    fputs(buf, stdout);
}

void tui_clear(void)
{
    fputs("\x1b[0m\x1b[2J\x1b[H", stdout);
}

void tui_init(void)
{
    struct winsize ws;
    memset(&ws, 0, sizeof(ws));
    g_scr.cols = 64;
    g_scr.rows = 24;
    g_scr.margin = 1;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
        if (ws.ws_col)
            g_scr.cols = ws.ws_col;
        if (ws.ws_row)
            g_scr.rows = ws.ws_row;
    }
    ioctl(STDIN_FILENO, CRISP_TTY_RAW, 0);
    g_tui_on = 1;
    tui_cursor(0);
    tui_clear();
}

void tui_shutdown(void)
{
    if (!g_tui_on)
        return;
    tui_reverse(0);
    tui_cursor(1);
    tui_clear();
    fflush(stdout);
    ioctl(STDIN_FILENO, CRISP_TTY_COOKED, 0);
    g_tui_on = 0;
}

void tui_hline(int row, int col, int width)
{
    if (width < 2)
        return;
    tui_goto(row, col);
    putchar('+');
    tui_repeat('-', width - 2);
    putchar('+');
}

void tui_box(int row, int col, int height, int width, const char *title)
{
    if (height < 2 || width < 4)
        return;
    tui_hline(row, col, width);
    for (int r = 1; r < height - 1; r++) {
        tui_goto(row + r, col);
        putchar('|');
        tui_repeat(' ', width - 2);
        putchar('|');
    }
    tui_hline(row + height - 1, col, width);
    if (title && title[0]) {
        int max = width - 4;
        int n = (int)strlen(title);
        if (n > max)
            n = max;
        tui_goto(row, col + 2);
        putchar(' ');
        for (int i = 0; i < n; i++)
            putchar(title[i]);
        putchar(' ');
    }
}

void tui_text(int row, int col, int width, const char *s)
{
    tui_goto(row, col);
    int n = 0;
    if (s) {
        while (s[n] && n < width) {
            putchar(s[n]);
            n++;
        }
    }
    while (n < width) {
        putchar(' ');
        n++;
    }
}

void tui_margin_text(int row, const char *s)
{
    tui_text(row, g_scr.margin + 1, g_scr.cols - 2 * g_scr.margin - 2, s);
}

void tui_header(const char *title, const char *subtitle)
{
    tui_box(0, 0, 3, g_scr.cols, NULL);
    tui_reverse(1);
    tui_goto(1, 2);
    tui_printf("%s", title ? title : "");
    if (subtitle && subtitle[0]) {
        int sl = (int)strlen(subtitle);
        int col = g_scr.cols - sl - 2;
        if (col < 2)
            col = 2;
        tui_goto(1, col);
        tui_printf("%s", subtitle);
    }
    tui_reverse(0);
}

void tui_footer(const char *hint)
{
    tui_text(g_scr.rows - 1, 1, g_scr.cols - 2, hint ? hint : "");
}

void tui_table_row(int row, int col, int width,
                   const int *colw, int ncols,
                   const char **cells, int selected)
{
    if (!colw || ncols <= 0 || width < 4)
        return;
    tui_goto(row, col);
    if (selected)
        tui_reverse(1);
    putchar('|');
    int used = 1;
    for (int c = 0; c < ncols; c++) {
        int w = colw[c];
        const char *cell = cells ? cells[c] : "";
        tui_printf(" %-*.*s", w - 1, w - 1, cell ? cell : "");
        used += w;
        if (c + 1 < ncols) {
            putchar('|');
            used++;
        }
    }
    while (used < width - 1) {
        putchar(' ');
        used++;
    }
    putchar('|');
    if (selected)
        tui_reverse(0);
}

void tui_table(int row, int col, int width,
               const char **headers, const int *colw, int ncols,
               const char ***cells, int nrows, int selected)
{
    if (!headers || !colw || ncols <= 0 || width < 4)
        return;
    tui_table_row(row, col, width, colw, ncols, headers, 0);

    tui_goto(row + 1, col);
    putchar('+');
    tui_repeat('-', width - 2);
    putchar('+');

    for (int r = 0; r < nrows; r++)
        tui_table_row(row + 2 + r, col, width, colw, ncols,
                      cells ? cells[r] : NULL, r == selected);
}

int tui_getkey(void)
{
    int c = getchar();
    if (c == EOF)
        return TUI_KEY_ESC;
    if (c == '\r' || c == '\n')
        return TUI_KEY_ENTER;
    if (c == 0x7F || c == '\b')
        return TUI_KEY_BACK;
    if (c == 0x03)
        return TUI_KEY_ESC;
    if (c != 0x1B)
        return c;

    int c1 = getchar();
    if (c1 != '[')
        return TUI_KEY_ESC;
    int c2 = getchar();
    if (c2 == 'A') return TUI_KEY_UP;
    if (c2 == 'B') return TUI_KEY_DOWN;
    if (c2 == 'C') return TUI_KEY_RIGHT;
    if (c2 == 'D') return TUI_KEY_LEFT;
    if (c2 == 'H') return TUI_KEY_HOME;
    if (c2 == 'F') return TUI_KEY_END;
    if (c2 >= '0' && c2 <= '9') {
        int c3 = getchar();
        (void)c3;
        if (c2 == '3') return TUI_KEY_DEL;
        if (c2 == '5') return TUI_KEY_PGUP;
        if (c2 == '6') return TUI_KEY_PGDN;
        if (c2 == '1') return TUI_KEY_HOME;
        if (c2 == '4') return TUI_KEY_END;
    }
    return TUI_KEY_ESC;
}

void tui_item_set(tui_item_t *it, const char *label, const char *detail, int enabled)
{
    if (!it)
        return;
    memset(it, 0, sizeof(*it));
    if (label)
        strncpy(it->label, label, TUI_LABEL_MAX - 1);
    if (detail)
        strncpy(it->detail, detail, TUI_LABEL_MAX - 1);
    it->enabled = enabled;
}

void tui_list_row(int row, int col, int width, const tui_item_t *item, int selected)
{
    if (!item || width <= 0)
        return;
    char line[80];
    const char *mark = item->enabled ? " " : "-";
    if (item->detail[0])
        snprintf(line, sizeof(line), "%s %-28s %s", mark, item->label, item->detail);
    else
        snprintf(line, sizeof(line), "%s %s", mark, item->label);
    if (selected)
        tui_reverse(1);
    tui_text(row, col, width, line);
    if (selected)
        tui_reverse(0);
}

static void tui_menu_draw_all_rows(const tui_item_t *items, int n,
                                   int top, int inner_h, int selected)
{
    int row_w = g_scr.cols - 4;
    for (int i = 0; i < inner_h; i++) {
        int idx = top + i;
        int row = 4 + i;
        if (idx < n)
            tui_list_row(row, 2, row_w, &items[idx], idx == selected);
        else
            tui_text(row, 2, row_w, "");
    }
}

int tui_menu(const char *title, const char *subtitle,
             const tui_item_t *items, int n, int selected)
{
    if (!items || n <= 0)
        return -1;
    selected = clampi(selected, 0, n - 1);
    int inner_h = g_scr.rows - 6;
    if (inner_h < 3)
        inner_h = 3;

    int top = 0;
    if (selected >= inner_h)
        top = selected - inner_h + 1;

    /* Draw chrome and initial rows ONCE — subsequent moves only update changed rows */
    tui_clear();
    tui_header(title, subtitle);
    tui_box(3, 0, g_scr.rows - 4, g_scr.cols, NULL);
    tui_menu_draw_all_rows(items, n, top, inner_h, selected);
    tui_footer("Up/Down move   Enter select   q back");
    tui_present();

    int row_w = g_scr.cols - 4;
    for (;;) {
        int old_sel = selected;
        int old_top = top;

        int k = tui_getkey();
        if (k == TUI_KEY_UP || k == 'k') {
            int tries = 0;
            do {
                selected = (selected + n - 1) % n;
            } while (!items[selected].enabled && ++tries < n);
        } else if (k == TUI_KEY_DOWN || k == 'j') {
            int tries = 0;
            do {
                selected = (selected + 1) % n;
            } while (!items[selected].enabled && ++tries < n);
        } else if (k == TUI_KEY_HOME) {
            selected = 0;
            int tries = 0;
            while (!items[selected].enabled && ++tries < n)
                selected = (selected + 1) % n;
        } else if (k == TUI_KEY_END) {
            selected = n - 1;
            int tries = 0;
            while (!items[selected].enabled && ++tries < n)
                selected = (selected + n - 1) % n;
        } else if (k == TUI_KEY_ENTER) {
            if (items[selected].enabled)
                return selected;
            continue;
        } else if (k == TUI_KEY_ESC || k == 'q' || k == 'Q') {
            return -1;
        } else {
            continue;
        }

        if (selected == old_sel)
            continue;

        if (selected < top)
            top = selected;
        if (selected >= top + inner_h)
            top = selected - inner_h + 1;

        if (top != old_top) {
            /* Viewport scrolled: redraw only the rows inside the box (no clear/flash) */
            tui_menu_draw_all_rows(items, n, top, inner_h, selected);
        } else {
            /* Fast differential update: unhighlight old row, highlight new row */
            tui_list_row(4 + (old_sel - top), 2, row_w, &items[old_sel], 0);
            tui_list_row(4 + (selected - top), 2, row_w, &items[selected], 1);
        }
        tui_present();
    }
}

void tui_busy(const char *title, const char *message)
{
    tui_clear();
    tui_header(title ? title : "Working", NULL);
    tui_box(4, 2, 8, g_scr.cols - 4, title);
    tui_text(6, 4, g_scr.cols - 8, message ? message : "");
    tui_footer("Please wait");
    tui_present();
}

void tui_message(const char *title, const char *message)
{
    tui_busy(title, message);
    tui_footer("Press any key");
    tui_present();
    tui_getkey();
}

void tui_pause(const char *hint)
{
    tui_footer(hint ? hint : "Press any key to continue");
    tui_present();
    tui_getkey();
}

int tui_confirm(const char *title, const char *message)
{
    tui_item_t items[2];
    tui_item_set(&items[0], "Yes", NULL, 1);
    tui_item_set(&items[1], "No", NULL, 1);
    int sel = tui_menu(title ? title : "Confirm", message, items, 2, 1);
    return sel == 0;
}

int tui_input(const char *title, const char *prompt,
              char *buf, int cap, int password)
{
    if (!buf || cap <= 1)
        return -1;
    int len = (int)strlen(buf);
    if (len >= cap)
        len = cap - 1;
    int cursor = len;

    int vis = g_scr.cols - 10;
    if (vis < 1)
        vis = 1;

    /* Draw frame ONCE — keystrokes only update the single input line */
    int hide = password ? 1 : 0;
    tui_clear();
    tui_header(title ? title : "Input", NULL);
    tui_box(4, 2, 7, g_scr.cols - 4, prompt);
    tui_footer(password ? "Type text   Tab show/hide   Enter save   Esc cancel"
                        : "Type text   Enter save   Esc cancel");

    for (;;) {
        int start = 0;
        if (cursor > vis)
            start = cursor - vis;
        tui_goto(7, 4);
        int drawn = 0;
        for (int i = 0; i < vis && start + i < len; i++) {
            putchar(hide ? '*' : buf[start + i]);
            drawn++;
        }
        while (drawn < vis) {
            putchar(' ');
            drawn++;
        }
        tui_goto(7, 4 + (cursor - start));
        tui_cursor(1);
        fflush(stdout);

        int k = tui_getkey();
        tui_cursor(0);
        if (k == TUI_KEY_ENTER) {
            buf[len] = '\0';
            return len;
        }
        if (k == TUI_KEY_ESC) {
            return -1;
        }
        if (k == '\t' && password) {
            hide = !hide;
            continue;
        }
        if (k == TUI_KEY_BACK) {
            if (cursor > 0) {
                memmove(buf + cursor - 1, buf + cursor, (size_t)(len - cursor + 1));
                cursor--;
                len--;
            }
        } else if (k == TUI_KEY_DEL) {
            if (cursor < len) {
                memmove(buf + cursor, buf + cursor + 1, (size_t)(len - cursor));
                len--;
            }
        } else if (k == TUI_KEY_LEFT) {
            if (cursor > 0)
                cursor--;
        } else if (k == TUI_KEY_RIGHT) {
            if (cursor < len)
                cursor++;
        } else if (k == TUI_KEY_HOME) {
            cursor = 0;
        } else if (k == TUI_KEY_END) {
            cursor = len;
        } else if (k >= 32 && k < 127 && len + 1 < cap) {
            memmove(buf + cursor + 1, buf + cursor, (size_t)(len - cursor + 1));
            buf[cursor++] = (char)k;
            len++;
        }
    }
}

int tui_input_number(const char *title, const char *prompt,
                     int *value, int minv, int maxv)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%d", value ? *value : 0);
    if (tui_input(title, prompt, buf, (int)sizeof(buf), 0) < 0)
        return -1;
    int v = atoi(buf);
    if (v < minv) v = minv;
    if (v > maxv) v = maxv;
    if (value)
        *value = v;
    return 0;
}

int tui_checkbox(const char *title, const char *label, int *checked)
{
    int on = checked ? *checked : 0;

    /* Draw frame ONCE — toggling only updates the checkbox indicator */
    tui_clear();
    tui_header(title ? title : "Option", NULL);
    tui_box(4, 2, 6, g_scr.cols - 4, NULL);
    tui_goto(6, 4);
    tui_printf("[%c] %s", on ? 'x' : ' ', label ? label : "");
    tui_footer("Space toggle   Enter save   Esc cancel");
    tui_present();

    for (;;) {
        int k = tui_getkey();
        if (k == ' ' || k == TUI_KEY_LEFT || k == TUI_KEY_RIGHT) {
            on = !on;
            tui_goto(6, 5);
            putchar(on ? 'x' : ' ');
            tui_present();
        } else if (k == TUI_KEY_ENTER) {
            if (checked)
                *checked = on;
            return 0;
        } else if (k == TUI_KEY_ESC || k == 'q') {
            return -1;
        }
    }
}
