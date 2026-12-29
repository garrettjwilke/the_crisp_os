/*
 * /bin/edit — crisp full-screen VT100 terminal text editor (pure POSIX C)
 *
 * Demonstrates the crisp OS POSIX layer (<stdio.h>, <stdlib.h>, <string.h>,
 * <unistd.h>, <fcntl.h>, <sys/ioctl.h>, VT100 escapes, and arrow keys).
 *
 * Controls:
 *   Arrow keys   move cursor
 *   Enter        insert newline
 *   Backspace    delete character
 *   Ctrl-S       save file
 *   Ctrl-Q       quit editor
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <ctype.h>

#define MAX_LINES 256
#define LINE_CAP  128

static char (*g_lines)[LINE_CAP];
static int   g_nlines = 1;
static int   g_cx = 0, g_cy = 0;
static int   g_row_off = 0;
static int   g_rows = 24, g_cols = 64;
static int   g_dirty = 0;
static char  g_filename[512];
static char  g_status[64];

static void load_file(const char *path)
{
    g_nlines = 0;
    FILE *fp = fopen(path, "r");
    if (!fp) {
        g_nlines = 1;
        g_lines[0][0] = '\0';
        snprintf(g_status, sizeof(g_status), "New file: %s", path);
        return;
    }
    char buf[LINE_CAP];
    while (g_nlines < MAX_LINES && fgets(buf, sizeof(buf), fp)) {
        size_t n = strlen(buf);
        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
            buf[--n] = '\0';
        strncpy(g_lines[g_nlines], buf, LINE_CAP - 1);
        g_lines[g_nlines][LINE_CAP - 1] = '\0';
        g_nlines++;
    }
    fclose(fp);
    if (g_nlines == 0) {
        g_nlines = 1;
        g_lines[0][0] = '\0';
    }
    snprintf(g_status, sizeof(g_status), "Loaded %d lines", g_nlines);
}

static void save_file(void)
{
    FILE *fp = fopen(g_filename, "w");
    if (!fp) {
        snprintf(g_status, sizeof(g_status), "Save failed!");
        return;
    }
    for (int i = 0; i < g_nlines; i++) {
        fputs(g_lines[i], fp);
        fputc('\n', fp);
    }
    fclose(fp);
    g_dirty = 0;
    snprintf(g_status, sizeof(g_status), "Saved %s (%d lines)", g_filename, g_nlines);
}

static void draw_screen(void)
{
    int text_rows = g_rows - 1;
    if (g_cy < g_row_off) g_row_off = g_cy;
    if (g_cy >= g_row_off + text_rows) g_row_off = g_cy - text_rows + 1;

    fputs("\x1b[?25l\x1b[H", stdout);
    for (int y = 0; y < text_rows; y++) {
        int r = y + g_row_off;
        if (r < g_nlines) {
            int len = (int)strlen(g_lines[r]);
            if (len > g_cols) len = g_cols;
            fwrite(g_lines[r], 1, (size_t)len, stdout);
        } else {
            fputs("~", stdout);
        }
        fputs("\x1b[K\n", stdout);
    }

    /* Reverse-video status bar on bottom line */
    char bar[80];
    snprintf(bar, sizeof(bar), " the crisp edit | %s%s | L%d/%d | ^S Save ^Q Quit",
             g_filename, g_dirty ? "*" : "", g_cy + 1, g_nlines);
    if (g_status[0]) {
        snprintf(bar, sizeof(bar), " %s | ^S Save ^Q Quit", g_status);
        g_status[0] = '\0';
    }
    fputs("\x1b[7m", stdout);
    int blen = (int)strlen(bar);
    if (blen > g_cols) blen = g_cols;
    fwrite(bar, 1, (size_t)blen, stdout);
    for (int i = blen; i < g_cols; i++) putchar(' ');
    fputs("\x1b[0m", stdout);

    /* Position cursor */
    printf("\x1b[%d;%dH\x1b[?25h", (g_cy - g_row_off) + 1, g_cx + 1);
    fflush(stdout);
}

static void insert_char(char c)
{
    char *line = g_lines[g_cy];
    int len = (int)strlen(line);
    if (len + 1 >= LINE_CAP) return;
    memmove(line + g_cx + 1, line + g_cx, (size_t)(len - g_cx + 1));
    line[g_cx++] = c;
    g_dirty = 1;
}

static void insert_newline(void)
{
    if (g_nlines >= MAX_LINES) return;
    for (int i = g_nlines; i > g_cy + 1; i--)
        memcpy(g_lines[i], g_lines[i - 1], LINE_CAP);
    g_nlines++;
    strcpy(g_lines[g_cy + 1], g_lines[g_cy] + g_cx);
    g_lines[g_cy][g_cx] = '\0';
    g_cy++;
    g_cx = 0;
    g_dirty = 1;
}

static void backspace_char(void)
{
    if (g_cx > 0) {
        char *line = g_lines[g_cy];
        int len = (int)strlen(line);
        memmove(line + g_cx - 1, line + g_cx, (size_t)(len - g_cx + 1));
        g_cx--;
        g_dirty = 1;
    } else if (g_cy > 0) {
        int prev_len = (int)strlen(g_lines[g_cy - 1]);
        int cur_len = (int)strlen(g_lines[g_cy]);
        if (prev_len + cur_len < LINE_CAP) {
            strcat(g_lines[g_cy - 1], g_lines[g_cy]);
            for (int i = g_cy; i + 1 < g_nlines; i++)
                memcpy(g_lines[i], g_lines[i + 1], LINE_CAP);
            g_nlines--;
            g_cy--;
            g_cx = prev_len;
            g_dirty = 1;
        }
    }
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        puts("usage: edit <filename>");
        return 1;
    }
    strncpy(g_filename, argv[1], sizeof(g_filename) - 1);
    g_filename[sizeof(g_filename) - 1] = '\0';

    g_lines = (char (*)[LINE_CAP])malloc((size_t)MAX_LINES * LINE_CAP);
    if (!g_lines) {
        puts("edit: out of memory");
        return 1;
    }

    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 2 && ws.ws_col > 10) {
        g_rows = ws.ws_row;
        g_cols = ws.ws_col;
    }

    load_file(g_filename);
    ioctl(STDIN_FILENO, CRISP_TTY_RAW, 0);

    for (;;) {
        int cur_len = (int)strlen(g_lines[g_cy]);
        if (g_cx > cur_len) g_cx = cur_len;
        draw_screen();

        int c = getchar();
        if (c == 17) { /* Ctrl-Q */
            break;
        } else if (c == 19) { /* Ctrl-S */
            save_file();
        } else if (c == '\r' || c == '\n') {
            insert_newline();
        } else if (c == '\b' || c == 0x7F) {
            backspace_char();
        } else if (c == 0x1B) {
            int c1 = getchar();
            if (c1 == '[') {
                int c2 = getchar();
                if (c2 == 'A' && g_cy > 0) g_cy--;
                else if (c2 == 'B' && g_cy + 1 < g_nlines) g_cy++;
                else if (c2 == 'D' && g_cx > 0) g_cx--;
                else if (c2 == 'C' && g_cx < (int)strlen(g_lines[g_cy])) g_cx++;
                else if (c2 == 'H') g_cx = 0;
                else if (c2 == 'F') g_cx = (int)strlen(g_lines[g_cy]);
                else if (c2 >= '0' && c2 <= '9') {
                    int c3 = getchar();
                    if (c2 == '3' && c3 == '~') { /* Forward Delete */
                        int l = (int)strlen(g_lines[g_cy]);
                        if (g_cx < l) {
                            memmove(g_lines[g_cy] + g_cx, g_lines[g_cy] + g_cx + 1, (size_t)(l - g_cx));
                            g_dirty = 1;
                        }
                    } else if (c2 == '5' && c3 == '~') { /* Page Up */
                        g_cy = (g_cy > g_rows - 2) ? (g_cy - (g_rows - 2)) : 0;
                    } else if (c2 == '6' && c3 == '~') { /* Page Down */
                        g_cy += g_rows - 2;
                        if (g_cy >= g_nlines) g_cy = g_nlines - 1;
                    }
                }
            }
        } else if (isprint(c)) {
            insert_char((char)c);
        }
    }

    ioctl(STDIN_FILENO, CRISP_TTY_COOKED, 0);
    fputs("\x1b[2J\x1b[H\x1b[?25h", stdout);
    return 0;
}
