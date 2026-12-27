/*
 * /bin/terminal — GUI terminal wrapping /bin/sh on a PTY
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <crisp_help.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>

enum { CMD_CLOSE = 1, CMD_COPY, CMD_PASTE };

static const ui_menu_item_t g_file_items[] = {
    { CMD_CLOSE, 0, "Close", 'w', UI_MOD_CMD, 0, 0 }
};
static const ui_menu_item_t g_edit_items[] = {
    { CMD_COPY,  0, "Copy",  'c', UI_MOD_CMD, 0, 0 },
    { CMD_PASTE, 0, "Paste", 'v', UI_MOD_CMD, 0, 0 }
};
static const ui_menu_t g_menus[] = {
    { "File", g_file_items, 1 },
    { "Edit", g_edit_items, 2 }
};

static int g_win;
static int g_master = -1;
static int g_shell = -1;
static ui_term_t g_term;
static int g_cols;
static int g_rows;

static void apply_winsize(const gfx_rect_t *r)
{
    struct winsize ws;
    int cols = 80, rows = 24;

    ui_w_term_fit(r, &cols, &rows);
    if (cols == g_cols && rows == g_rows && g_term.cols == cols)
        return;
    g_cols = cols;
    g_rows = rows;
    ui_w_term_reset(&g_term, cols, rows);
    if (g_master >= 0) {
        memset(&ws, 0, sizeof(ws));
        ws.ws_col = (uint16_t)cols;
        ws.ws_row = (uint16_t)rows;
        ws.ws_xpixel = (uint16_t)r->w;
        ws.ws_ypixel = (uint16_t)r->h;
        ioctl(g_master, TIOCSWINSZ, &ws);
    }
}

static int pump_master(void)
{
    char buf[128];
    int n;
    int got = 0;

    if (g_master < 0)
        return 0;
    for (;;) {
        n = (int)read(g_master, buf, sizeof(buf));
        if (n <= 0)
            break;
        ui_w_term_feed(&g_term, buf, n);
        got += n;
    }
    return got;
}

static void copy_screen(void)
{
    char buf[UI_TERM_MAX_ROWS * (UI_TERM_MAX_COLS + 1)];
    int r, c, n = 0;

    for (r = 0; r < g_term.rows; r++) {
        int last = -1;
        for (c = 0; c < g_term.cols; c++) {
            char ch = (char)g_term.cells[r][c];
            buf[n++] = ch;
            if (ch != ' ')
                last = c;
        }
        n -= (g_term.cols - 1 - last);
        buf[n++] = '\n';
    }
    if (n > 0)
        ui_clip_set(UI_CLIP_TEXT, buf, (uint16_t)n);
}

static void paste_clip(void)
{
    char buf[512];
    int n;

    if (g_master < 0)
        return;
    n = ui_clip_get(UI_CLIP_TEXT, buf, sizeof(buf));
    if (n > 0)
        write(g_master, buf, (size_t)n);
}

static int start_shell(void)
{
    int slave, idx = -1;
    char path[16];
    char *argv[2];

    g_master = open("/dev/ptmx", O_RDWR);
    if (g_master < 0)
        return -1;
    if (ioctl(g_master, CRISP_PTY_INDEX, &idx) != 0 || idx < 0) {
        close(g_master);
        g_master = -1;
        return -1;
    }
    snprintf(path, sizeof(path), "/dev/pts/%d", idx);
    slave = open(path, O_RDWR);
    if (slave < 0) {
        close(g_master);
        g_master = -1;
        return -1;
    }
    argv[0] = "/bin/sh";
    argv[1] = 0;
    setenv("CRISP_SUBSHELL", "1", 1);
    g_shell = crisp_spawn_stdio("/bin/sh", 1, argv, 0, slave, slave, slave);
    unsetenv("CRISP_SUBSHELL");
    close(slave);
    if (g_shell < 0) {
        close(g_master);
        g_master = -1;
        return -1;
    }
    return 0;
}

static void draw(void)
{
    gfx_rect_t c;

    if (ui_win_begin_draw(g_win) != 0)
        return;
    if (ui_win_content(g_win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        apply_winsize(&c);
        pump_master();
        g_term.full_dirty = 1;
        ui_w_term_draw(&c, &g_term);
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
}

static void draw_fast(void)
{
    gfx_rect_t c;

    if (!g_term.drawn || g_term.full_dirty || ui_win_begin_scroll(g_win) != 0) {
        draw();
        return;
    }
    if (ui_win_content(g_win, &c) == 0) {
        apply_winsize(&c);
        pump_master();
        ui_w_term_draw(&c, &g_term);
    }
    ui_win_end_draw();
}

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_metrics_t m;
    ui_event_t ev;
    gfx_rect_t wa, c;
    int st;
    int xoff;

    if (crisp_maybe_help(argc, argv, "terminal"))
        return 0;
    if (ui_init() != 0)
        return 1;
    ui_get_work_area(&wa);
    ui_get_metrics(&m);

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_DOCUMENT;
    xoff = (int)m.border + (int)m.content_margin;
    d.x = (int16_t)(wa.x + 16 - (xoff & 7));
    if (d.x < wa.x + 8)
        d.x = (int16_t)(d.x + 8);
    d.y = (int16_t)(wa.y + 16);
    d.w = 400;
    d.h = 220;
    d.min_w = 200;
    d.min_h = 100;
    d.title = "Terminal";
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_icon(g_win, crisp_app_icon("terminal"));
    ui_win_set_overflow(g_win, UI_OVERFLOW_CLIP);
    ui_win_set_menu(g_win, g_menus, 2, 0);
    ui_win_menu_show(g_win, 1);
    ui_w_term_reset(&g_term, 48, 12);

    if (ui_win_content(g_win, &c) == 0)
        apply_winsize(&c);
    draw();
    if (start_shell() != 0) {
        ui_alert("Terminal", "Could not start shell.");
        ui_win_destroy(g_win);
        ui_shutdown();
        return 1;
    }
    if (pump_master() > 0)
        draw_fast();

    for (;;) {
        int wr = ui_wait_event_timeout(&ev, 50);
        int pumped = pump_master();
        if (g_shell > 0 && waitpid(g_shell, &st, WNOHANG) == g_shell) {
            g_shell = -1;
            break;
        }
        if (wr <= 0) {
            if (pumped > 0)
                draw_fast();
            continue;
        }
        if (ev.type == UI_EV_CLOSE)
            break;
        if (ev.type == UI_EV_MENU) {
            if (ev.key == CMD_CLOSE)
                break;
            if (ev.key == CMD_COPY)
                copy_screen();
            if (ev.key == CMD_PASTE) {
                paste_clip();
                yield();
                pumped += pump_master();
            }
            if (pumped > 0)
                draw_fast();
            continue;
        }
        if (ev.type == UI_EV_REDRAW || ev.type == UI_EV_RESIZE) {
            if (ev.type == UI_EV_RESIZE && ui_win_content(g_win, &c) == 0)
                apply_winsize(&c);
            draw();
            continue;
        }
        if (ev.type == UI_EV_KEY && g_master >= 0 &&
            (ev.win == (uint16_t)g_win || ev.win == 0)) {
            char seq[8];
            int n = ui_w_term_key(&g_term, ev.key, ev.mods, seq, (int)sizeof(seq));
            if (n > 0) {
                write(g_master, seq, (size_t)n);
                yield();
            }
            pumped += pump_master();
            if (pumped > 0)
                draw_fast();
            continue;
        }
        if (pumped > 0)
            draw_fast();
    }

    if (g_shell > 0)
        kill(g_shell, SIGTERM);
    if (g_master >= 0)
        close(g_master);
    ui_win_destroy(g_win);
    ui_shutdown();
    return 0;
}
