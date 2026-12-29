/*
 * /bin/crisp-terminal — Multi-window, tabbed GUI terminal wrapping /bin/sh on PTYs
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

#define TERM_MAX_WINS 8
#define TERM_MAX_TABS UI_TAB_MAX
#define TAB_BAR_H     18

enum {
    CMD_NEW_WIN = 1,
    CMD_NEW_TAB,
    CMD_CLOSE_TAB,
    CMD_CLOSE_WIN,
    CMD_QUIT,
    CMD_COPY,
    CMD_PASTE
};

static const ui_menu_item_t g_file_items[] = {
    { CMD_NEW_WIN,   0,               "New Window",   'n', UI_MOD_CMD,                0, 0 },
    { CMD_NEW_TAB,   0,               "New Tab",      't', UI_MOD_CMD,                0, 0 },
    { 0,             UI_MI_SEPARATOR, "",              0,  0,                         0, 0 },
    { CMD_CLOSE_TAB, 0,               "Close Tab",    'w', UI_MOD_CMD,                0, 0 },
    { CMD_CLOSE_WIN, 0,               "Close Window", 'w', UI_MOD_CMD | UI_MOD_SHIFT, 0, 0 },
    { 0,             UI_MI_SEPARATOR, "",              0,  0,                         0, 0 },
    { CMD_QUIT,      0,               "Quit",         'q', UI_MOD_CMD,                0, 0 }
};

static const ui_menu_item_t g_edit_items[] = {
    { CMD_COPY,  0, "Copy",  'c', UI_MOD_CMD, 0, 0 },
    { CMD_PASTE, 0, "Paste", 'v', UI_MOD_CMD, 0, 0 }
};

static const ui_menu_t g_menus[] = {
    { "File", g_file_items, (uint16_t)(sizeof(g_file_items) / sizeof(g_file_items[0])) },
    { "Edit", g_edit_items, (uint16_t)(sizeof(g_edit_items) / sizeof(g_edit_items[0])) }
};

typedef struct {
    int       master;
    int       shell;
    int       cols;
    int       rows;
    int       id;
    char      label[20];
    ui_term_t term;
} term_tab_t;

typedef struct {
    int         used;
    int         win;
    int         ntabs;
    int         active;
    term_tab_t *tabs[TERM_MAX_TABS];
    const char *tab_labels[TERM_MAX_TABS];
    ui_tabs_t   ui_tabs;
    gfx_rect_t  tab_r;
    gfx_rect_t  term_r;
} term_win_t;

static term_win_t g_wins[TERM_MAX_WINS];
static int g_next_tab_id = 1;
static int g_win_cascade = 0;

static int open_win_count(void)
{
    int i, n = 0;
    for (i = 0; i < TERM_MAX_WINS; i++) {
        if (g_wins[i].used)
            n++;
    }
    return n;
}

static term_win_t *find_win(uint16_t win_id)
{
    int i;
    if (win_id != 0) {
        for (i = 0; i < TERM_MAX_WINS; i++) {
            if (g_wins[i].used && (uint16_t)g_wins[i].win == win_id)
                return &g_wins[i];
        }
    }
    {
        int front = ui_win_front();
        if (front > 0) {
            for (i = 0; i < TERM_MAX_WINS; i++) {
                if (g_wins[i].used && g_wins[i].win == front)
                    return &g_wins[i];
            }
        }
    }
    for (i = 0; i < TERM_MAX_WINS; i++) {
        if (g_wins[i].used)
            return &g_wins[i];
    }
    return 0;
}

static term_tab_t *active_tab(term_win_t *w)
{
    if (!w || w->ntabs <= 0 || w->active < 0 || w->active >= w->ntabs)
        return 0;
    return w->tabs[w->active];
}

static void sync_tabs_widget(term_win_t *w)
{
    int i;
    for (i = 0; i < w->ntabs; i++)
        w->tab_labels[i] = w->tabs[i]->label;
    w->ui_tabs.labels = w->tab_labels;
    w->ui_tabs.count = (int16_t)w->ntabs;
    w->ui_tabs.selected = (int16_t)w->active;
    if (w->ui_tabs.first < 0)
        w->ui_tabs.first = 0;
    if (w->ui_tabs.first >= w->ntabs && w->ntabs > 0)
        w->ui_tabs.first = (int16_t)(w->ntabs - 1);
    if (w->ui_tabs.selected < w->ui_tabs.first)
        w->ui_tabs.first = w->ui_tabs.selected;
    w->ui_tabs.flags = UI_W_CLOSABLE | UI_W_ADDABLE;
}

static void compute_layout(term_win_t *w, const gfx_rect_t *c)
{
    gfx_rect_t rem = *c;
    w->tab_r = gfx_rect_split_top(&rem, TAB_BAR_H, 0);
    w->term_r = rem;
}

static void apply_winsize_tab(term_tab_t *t, const gfx_rect_t *r)
{
    struct winsize ws;
    int cols = 80, rows = 24;

    if (!t || !r)
        return;
    ui_w_term_fit(r, &cols, &rows);
    if (cols == t->cols && rows == t->rows && t->term.cols == cols)
        return;
    t->cols = cols;
    t->rows = rows;
    ui_w_term_reset(&t->term, cols, rows);
    if (t->master >= 0) {
        memset(&ws, 0, sizeof(ws));
        ws.ws_col = (uint16_t)cols;
        ws.ws_row = (uint16_t)rows;
        ws.ws_xpixel = (uint16_t)r->w;
        ws.ws_ypixel = (uint16_t)r->h;
        ioctl(t->master, TIOCSWINSZ, &ws);
    }
}

static void apply_winsize_all(term_win_t *w, const gfx_rect_t *r)
{
    int i;
    for (i = 0; i < w->ntabs; i++)
        apply_winsize_tab(w->tabs[i], r);
}

static int pump_tab(term_tab_t *t)
{
    char buf[128];
    int n;
    int got = 0;

    if (!t || t->master < 0)
        return 0;
    for (;;) {
        n = (int)read(t->master, buf, sizeof(buf));
        if (n <= 0)
            break;
        ui_w_term_feed(&t->term, buf, n);
        got += n;
    }
    return got;
}

static void copy_screen(term_tab_t *t)
{
    char buf[UI_TERM_MAX_ROWS * (UI_TERM_MAX_COLS + 1)];
    int r, c, n = 0;

    if (!t)
        return;
    for (r = 0; r < t->term.rows; r++) {
        int last = -1;
        for (c = 0; c < t->term.cols; c++) {
            char ch = (char)t->term.cells[r][c];
            buf[n++] = ch;
            if (ch != ' ')
                last = c;
        }
        n -= (t->term.cols - 1 - last);
        buf[n++] = '\n';
    }
    if (n > 0)
        ui_clip_set(UI_CLIP_TEXT, buf, (uint16_t)n);
}

static void paste_clip(term_tab_t *t)
{
    char buf[512];
    int n;

    if (!t || t->master < 0)
        return;
    n = ui_clip_get(UI_CLIP_TEXT, buf, sizeof(buf));
    if (n > 0)
        write(t->master, buf, (size_t)n);
}

static int start_shell_for_tab(term_tab_t *t)
{
    int slave, idx = -1;
    char path[16];
    char *argv[2];

    t->master = open("/dev/ptmx", O_RDWR);
    if (t->master < 0)
        return -1;
    if (ioctl(t->master, CRISP_PTY_INDEX, &idx) != 0 || idx < 0) {
        close(t->master);
        t->master = -1;
        return -1;
    }
    snprintf(path, sizeof(path), "/dev/pts/%d", idx);
    slave = open(path, O_RDWR);
    if (slave < 0) {
        close(t->master);
        t->master = -1;
        return -1;
    }
    argv[0] = "/bin/sh";
    argv[1] = 0;
    setenv("CRISP_SUBSHELL", "1", 1);
    t->shell = crisp_spawn_stdio("/bin/sh", 1, argv, 0, slave, slave, slave);
    unsetenv("CRISP_SUBSHELL");
    close(slave);
    if (t->shell < 0) {
        close(t->master);
        t->master = -1;
        return -1;
    }
    return 0;
}

static void destroy_tab(term_tab_t *t)
{
    if (!t)
        return;
    if (t->shell > 0) {
        kill(t->shell, SIGTERM);
        t->shell = -1;
    }
    if (t->master >= 0) {
        close(t->master);
        t->master = -1;
    }
    free(t);
}

static void draw_win(term_win_t *w)
{
    gfx_rect_t c;
    term_tab_t *t;

    if (!w || !w->used)
        return;
    if (ui_win_begin_draw(w->win) != 0)
        return;
    if (ui_win_content(w->win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    compute_layout(w, &c);
    sync_tabs_widget(w);
    t = active_tab(w);
    do {
        ui_w_tabs_draw(&w->tab_r, &w->ui_tabs);
        if (t) {
            apply_winsize_tab(t, &w->term_r);
            pump_tab(t);
            t->term.full_dirty = 1;
            ui_w_term_draw(&w->term_r, &t->term);
        } else {
            gfx_fill_rect(&w->term_r, GFX_PAT_WHITE);
        }
    } while (ui_win_more_draw(w->win));
    ui_win_end_draw();
}

static void draw_win_fast(term_win_t *w)
{
    gfx_rect_t c;
    term_tab_t *t;

    if (!w || !w->used)
        return;
    t = active_tab(w);
    if (!t) {
        draw_win(w);
        return;
    }
    if (!t->term.drawn || t->term.full_dirty || ui_win_begin_scroll(w->win) != 0) {
        draw_win(w);
        return;
    }
    if (ui_win_content(w->win, &c) == 0) {
        compute_layout(w, &c);
        apply_winsize_tab(t, &w->term_r);
        pump_tab(t);
        ui_w_term_draw(&w->term_r, &t->term);
    }
    ui_win_end_draw();
}

static int add_tab(term_win_t *w, int show_alert)
{
    term_tab_t *t;
    gfx_rect_t c;

    if (!w || !w->used)
        return -1;
    if (w->ntabs >= TERM_MAX_TABS) {
        if (show_alert)
            ui_alert("Terminal", "Maximum tabs reached in this window.");
        return -1;
    }
    t = (term_tab_t *)calloc(1, sizeof(*t));
    if (!t) {
        if (show_alert)
            ui_alert("Terminal", "Out of memory.");
        return -1;
    }
    t->master = -1;
    t->shell = -1;
    t->id = g_next_tab_id++;
    snprintf(t->label, sizeof(t->label), "Shell %d", t->id);
    ui_w_term_reset(&t->term, 48, 12);

    if (ui_win_content(w->win, &c) == 0) {
        compute_layout(w, &c);
        apply_winsize_tab(t, &w->term_r);
    }
    if (start_shell_for_tab(t) != 0) {
        free(t);
        if (show_alert)
            ui_alert("Terminal", "Could not start shell (PTY or process limit reached).");
        return -1;
    }
    if (t->cols > 0 && t->rows > 0) {
        struct winsize ws;
        memset(&ws, 0, sizeof(ws));
        ws.ws_col = (uint16_t)t->cols;
        ws.ws_row = (uint16_t)t->rows;
        ws.ws_xpixel = (uint16_t)w->term_r.w;
        ws.ws_ypixel = (uint16_t)w->term_r.h;
        ioctl(t->master, TIOCSWINSZ, &ws);
    }

    w->tabs[w->ntabs] = t;
    w->active = w->ntabs;
    w->ntabs++;
    sync_tabs_widget(w);
    t->term.full_dirty = 1;
    pump_tab(t);
    return w->active;
}

static void close_window(term_win_t *w)
{
    int i;
    if (!w || !w->used)
        return;
    for (i = 0; i < w->ntabs; i++) {
        destroy_tab(w->tabs[i]);
        w->tabs[i] = 0;
    }
    w->ntabs = 0;
    w->active = 0;
    if (w->win > 0) {
        ui_win_destroy(w->win);
        w->win = 0;
    }
    w->used = 0;
}

static void close_tab(term_win_t *w, int idx)
{
    int i;
    if (!w || !w->used || idx < 0 || idx >= w->ntabs)
        return;
    destroy_tab(w->tabs[idx]);
    for (i = idx; i + 1 < w->ntabs; i++)
        w->tabs[i] = w->tabs[i + 1];
    w->tabs[w->ntabs - 1] = 0;
    w->ntabs--;
    if (w->ntabs <= 0) {
        close_window(w);
        return;
    }
    if (w->active > idx)
        w->active--;
    else if (w->active >= w->ntabs)
        w->active = w->ntabs - 1;
    sync_tabs_widget(w);
    if (w->tabs[w->active])
        w->tabs[w->active]->term.full_dirty = 1;
}

static term_win_t *create_window(int show_alert)
{
    term_win_t *w = 0;
    ui_win_desc_t d;
    ui_metrics_t m;
    gfx_rect_t wa;
    int i, xoff, step;

    for (i = 0; i < TERM_MAX_WINS; i++) {
        if (!g_wins[i].used) {
            w = &g_wins[i];
            break;
        }
    }
    if (!w) {
        if (show_alert)
            ui_alert("Terminal", "Maximum terminal windows reached.");
        return 0;
    }
    memset(w, 0, sizeof(*w));
    ui_get_work_area(&wa);
    ui_get_metrics(&m);

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_DOCUMENT;
    xoff = (int)m.border + (int)m.content_margin;
    step = (g_win_cascade++ % 6) * 16;
    d.x = (int16_t)(wa.x + 16 + step - (xoff & 7));
    if (d.x < wa.x + 8)
        d.x = (int16_t)(d.x + 8);
    d.y = (int16_t)(wa.y + 16 + step);
    d.w = 400;
    d.h = 220 + TAB_BAR_H;
    if (d.x + d.w > wa.x + wa.w)
        d.x = (int16_t)(wa.x + 16 - (xoff & 7));
    if (d.y + d.h > wa.y + wa.h)
        d.y = (int16_t)(wa.y + 16);
    d.min_w = 200;
    d.min_h = 100 + TAB_BAR_H;
    d.title = "Terminal";
    d.flags = UI_WF_FULLSCREEN_BTN;
    {
        int16_t cascade_x = d.x;
        int16_t cascade_y = d.y;
        if (ui_win_geom_restore(&d, "terminal") == 0 && open_win_count() > 0) {
            d.x = cascade_x;
            d.y = cascade_y;
            d.flags &= ~(UI_WF_START_MAXIMIZED | UI_WF_START_FULLSCREEN);
        }
    }

    w->win = ui_win_create(&d);
    if (w->win < 0) {
        if (show_alert)
            ui_alert("Terminal", "Could not create window.");
        return 0;
    }
    w->used = 1;
    ui_win_set_icon(w->win, crisp_app_icon("terminal"));
    ui_win_geom_watch(w->win, "terminal");
    if (open_win_count() <= 1)
        ui_win_geom_apply(w->win, "terminal");
    ui_win_set_overflow(w->win, UI_OVERFLOW_CLIP);
    ui_win_set_menu(w->win, g_menus, 2, 0);
    ui_win_menu_show(w->win, 1);

    if (add_tab(w, show_alert) < 0) {
        close_window(w);
        return 0;
    }
    draw_win(w);
    return w;
}

static uint32_t g_fast_until;

static void pump_note_activity(void)
{
    g_fast_until = get_ticks() + 120U; /* keep 50 ms polling for ~2 s */
}

static int pump_and_reap_all(int *need_draw_fast)
{
    int wi, ti, st, total = 0;

    for (wi = 0; wi < TERM_MAX_WINS; wi++) {
        term_win_t *w = &g_wins[wi];
        need_draw_fast[wi] = 0;
        if (!w->used)
            continue;
        for (ti = 0; ti < w->ntabs; ) {
            term_tab_t *t = w->tabs[ti];
            int got = pump_tab(t);
            total += got;
            if (got > 0 && ti == w->active)
                need_draw_fast[wi] = 1;
            if (t->shell > 0 && waitpid(t->shell, &st, WNOHANG) == t->shell) {
                t->shell = -1;
                close_tab(w, ti);
                if (!w->used) {
                    need_draw_fast[wi] = 0;
                    break;
                }
                draw_win(w);
                need_draw_fast[wi] = 0;
                continue;
            }
            ti++;
        }
    }
    return total;
}

int main(int argc, char **argv)
{
    ui_event_t ev;
    int need_fast[TERM_MAX_WINS];
    int i;

    if (crisp_maybe_help(argc, argv, "terminal"))
        return 0;
    if (ui_init() != 0)
        return 1;

    if (!create_window(1)) {
        ui_shutdown();
        return 1;
    }

    pump_note_activity();
    while (open_win_count() > 0) {
        uint32_t wait_ms = ((int32_t)(g_fast_until - get_ticks()) > 0) ? 50U : 250U;
        int wr = ui_wait_event_timeout(&ev, wait_ms);
        int pumped;
        term_win_t *w;
        term_tab_t *t;
        gfx_rect_t c;

        pumped = pump_and_reap_all(need_fast);
        if (pumped > 0)
            pump_note_activity();
        if (open_win_count() <= 0)
            break;

        if (wr <= 0) {
            for (i = 0; i < TERM_MAX_WINS; i++) {
                if (need_fast[i])
                    draw_win_fast(&g_wins[i]);
            }
            continue;
        }

        pump_note_activity();
        w = find_win(ev.win);
        if (!w)
            continue;

        if (ev.type == UI_EV_CLOSE) {
            close_window(w);
            continue;
        }

        if (ev.type == UI_EV_MENU) {
            if (ev.key == CMD_NEW_WIN) {
                create_window(1);
            } else if (ev.key == CMD_NEW_TAB) {
                if (add_tab(w, 1) >= 0)
                    draw_win(w);
            } else if (ev.key == CMD_CLOSE_TAB) {
                close_tab(w, w->active);
                if (w->used)
                    draw_win(w);
            } else if (ev.key == CMD_CLOSE_WIN) {
                close_window(w);
            } else if (ev.key == CMD_QUIT) {
                for (i = 0; i < TERM_MAX_WINS; i++)
                    close_window(&g_wins[i]);
                break;
            } else if (ev.key == CMD_COPY) {
                copy_screen(active_tab(w));
            } else if (ev.key == CMD_PASTE) {
                t = active_tab(w);
                paste_clip(t);
                yield();
                if (pump_tab(t) > 0)
                    draw_win_fast(w);
            }
            continue;
        }

        if (ev.type == UI_EV_REDRAW) {
            for (i = 0; i < TERM_MAX_WINS; i++) {
                if (g_wins[i].used)
                    draw_win(&g_wins[i]);
            }
            continue;
        }
        if (ev.type == UI_EV_RESIZE) {
            if (ui_win_content(w->win, &c) == 0) {
                compute_layout(w, &c);
                apply_winsize_all(w, &w->term_r);
            }
            draw_win(w);
            continue;
        }

        /* Tab bar events: click tab, click close 'x', click '+', Ctrl-Tab */
        if (ev.type == UI_EV_MOUSE_DOWN ||
            (ev.type == UI_EV_KEY && (ev.mods & UI_MOD_CTRL) && ev.key == UI_KEY_TAB)) {
            int prev_sel = w->active;
            int tr;
            if (ui_win_content(w->win, &c) == 0)
                compute_layout(w, &c);
            sync_tabs_widget(w);
            tr = ui_w_tabs_event(&w->tab_r, &w->ui_tabs, &ev);
            if (tr == UI_TABS_EV_SELECT) {
                if (w->ui_tabs.selected != prev_sel &&
                    w->ui_tabs.selected >= 0 && w->ui_tabs.selected < w->ntabs) {
                    w->active = w->ui_tabs.selected;
                    w->tabs[w->active]->term.full_dirty = 1;
                    draw_win(w);
                }
                continue;
            }
            if (tr == UI_TABS_EV_CLOSE) {
                int close_idx = w->ui_tabs.selected;
                w->active = prev_sel;
                close_tab(w, close_idx);
                if (w->used)
                    draw_win(w);
                continue;
            }
            if (tr == UI_TABS_EV_ADD) {
                if (add_tab(w, 1) >= 0)
                    draw_win(w);
                continue;
            }
        }

        /* Cmd+1..8 quick tab switch */
        if (ev.type == UI_EV_KEY && (ev.mods & UI_MOD_CMD) &&
            ev.key >= '1' && ev.key <= '8') {
            int idx = (int)(ev.key - '1');
            if (idx < w->ntabs && idx != w->active) {
                w->active = idx;
                w->tabs[w->active]->term.full_dirty = 1;
                draw_win(w);
            }
            continue;
        }

        if (ev.type == UI_EV_KEY) {
            t = active_tab(w);
            if (t && t->master >= 0) {
                char seq[8];
                int n = ui_w_term_key(&t->term, ev.key, ev.mods, seq, (int)sizeof(seq));
                if (n > 0) {
                    write(t->master, seq, (size_t)n);
                    yield();
                }
                if (pump_tab(t) > 0)
                    need_fast[(int)(w - g_wins)] = 1;
            }
        }

        for (i = 0; i < TERM_MAX_WINS; i++) {
            if (need_fast[i])
                draw_win_fast(&g_wins[i]);
        }
    }

    for (i = 0; i < TERM_MAX_WINS; i++)
        close_window(&g_wins[i]);
    ui_shutdown();
    return 0;
}
