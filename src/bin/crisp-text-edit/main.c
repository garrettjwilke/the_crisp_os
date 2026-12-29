/*
 * /bin/editor — GUI text editor on the shared text view
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <crisp_help.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

#define EDIT_CAP 8192

enum {
    CMD_NEW = 1,
    CMD_OPEN,
    CMD_SAVE,
    CMD_SAVEAS,
    CMD_CLOSE,
    CMD_CUT,
    CMD_COPY,
    CMD_PASTE
};

static const ui_menu_item_t g_file_items[] = {
    { CMD_NEW,    0, "New",     'n', UI_MOD_CMD, 0, 0 },
    { CMD_OPEN,   0, "Open",    'o', UI_MOD_CMD, 0, 0 },
    { CMD_SAVE,   0, "Save",    's', UI_MOD_CMD, 0, 0 },
    { CMD_SAVEAS, 0, "Save As", 0, 0, 0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_CLOSE,  0, "Close",   'w', UI_MOD_CMD, 0, 0 }
};
static const ui_menu_item_t g_edit_items[] = {
    { CMD_CUT,   0, "Cut",   'x', UI_MOD_CMD, 0, 0 },
    { CMD_COPY,  0, "Copy",  'c', UI_MOD_CMD, 0, 0 },
    { CMD_PASTE, 0, "Paste", 'v', UI_MOD_CMD, 0, 0 }
};
static const ui_menu_t g_menus[] = {
    { "File", g_file_items, 6 },
    { "Edit", g_edit_items, 3 }
};

static int g_win;
static ui_textview_t g_tv;
static char g_buf[EDIT_CAP];
static ui_doc_t g_doc;

static void mark_dirty(void)
{
    ui_doc_set_dirty(&g_doc, 1);
}

static int load_path(const char *path)
{
    int fd, n;

    if (!path || !path[0])
        return -1;
    fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    n = (int)read(fd, g_buf, EDIT_CAP - 1);
    close(fd);
    if (n < 0)
        n = 0;
    g_buf[n] = '\0';
    g_tv.len = (uint16_t)n;
    g_tv.cursor = 0;
    g_tv.sel = 0;
    g_tv.scroll_y = 0;
    ui_doc_set_path(&g_doc, path);
    ui_doc_set_dirty(&g_doc, 0);
    return 0;
}

static int save_path(const char *path)
{
    int fd;

    if (!path || !path[0])
        return -1;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    if (g_tv.len > 0 && write(fd, g_buf, g_tv.len) != (int)g_tv.len) {
        close(fd);
        return -1;
    }
    close(fd);
    ui_doc_set_path(&g_doc, path);
    ui_doc_set_dirty(&g_doc, 0);
    return 0;
}

static void reset_buffer(void)
{
    g_buf[0] = '\0';
    g_tv.len = 0;
    g_tv.cursor = 0;
    g_tv.sel = 0;
    g_tv.scroll_y = 0;
    ui_doc_set_path(&g_doc, 0);
    ui_doc_set_dirty(&g_doc, 0);
}

static void do_new(void)
{
    if (!ui_doc_can_discard(&g_doc, "creating a new file"))
        return;
    reset_buffer();
}

static const ui_file_type_t g_edit_types[] = {
    { "Text", "text/plain", ".txt" },
    { "Markdown", "text/markdown", ".md" }
};

static void do_open(void)
{
    char path[512];

    if (!ui_doc_can_discard(&g_doc, "opening another file"))
        return;
    ui_file_browser_set_app("editor");
    path[0] = '\0';
    if (ui_open_file_types(path, sizeof(path), g_edit_types, 2) == 0) {
        if (load_path(path) != 0)
            ui_alert("Editor", "Could not open file.");
    }
}

static int do_saveas(void)
{
    char path[512];

    ui_file_browser_set_app("editor");
    strncpy(path, g_doc.path[0] ? g_doc.path : "untitled.txt", sizeof(path) - 1);
    path[sizeof(path) - 1] = '\0';
    if (ui_save_file_types(path, sizeof(path), g_edit_types, 2) == 0) {
        if (save_path(path) != 0) {
            ui_alert("Editor", "Could not save file.");
            return -1;
        }
        return 0;
    }
    return -1;
}

static int do_save(void)
{
    if (!g_doc.path[0])
        return do_saveas();
    if (save_path(g_doc.path) != 0) {
        ui_alert("Editor", "Could not save file.");
        return -1;
    }
    return 0;
}

static int editor_save_cb(void *ctx)
{
    (void)ctx;
    return do_save();
}

static void clip_sel(int cut)
{
    uint16_t a = g_tv.sel, b = g_tv.cursor, i;
    if (a > b) {
        uint16_t t = a;
        a = b;
        b = t;
    }
    if (b <= a)
        return;
    ui_clip_set(UI_CLIP_TEXT, g_buf + a, (uint16_t)(b - a));
    if (cut) {
        for (i = a; i + (b - a) <= g_tv.len; i++)
            g_buf[i] = g_buf[i + (b - a)];
        g_tv.len = (uint16_t)(g_tv.len - (b - a));
        g_tv.cursor = a;
        g_tv.sel = a;
        g_buf[g_tv.len] = '\0';
        mark_dirty();
    }
}

static void clip_paste(void)
{
    char tmp[512];
    int n, i;
    uint16_t a = g_tv.sel, b = g_tv.cursor;

    n = ui_clip_get(UI_CLIP_TEXT, tmp, sizeof(tmp) - 1);
    if (n <= 0)
        return;
    tmp[n] = '\0';
    if (a > b) {
        uint16_t t = a;
        a = b;
        b = t;
    }
    if (b > a) {
        for (i = a; i + (int)(b - a) <= (int)g_tv.len; i++)
            g_buf[i] = g_buf[i + (b - a)];
        g_tv.len = (uint16_t)(g_tv.len - (b - a));
        g_tv.cursor = a;
    }
    for (i = 0; i < n && g_tv.len + 1 < g_tv.cap; i++) {
        uint16_t j;
        if ((unsigned char)tmp[i] < 0x20 && tmp[i] != '\n' && tmp[i] != '\t')
            continue;
        for (j = g_tv.len + 1; j > g_tv.cursor; j--)
            g_buf[j] = g_buf[j - 1];
        g_buf[g_tv.cursor] = tmp[i];
        g_tv.cursor++;
        g_tv.len++;
    }
    g_tv.sel = g_tv.cursor;
    g_buf[g_tv.len] = '\0';
    mark_dirty();
}

static void handle_menu(uint16_t id)
{
    if (id == CMD_NEW)
        do_new();
    else if (id == CMD_OPEN)
        do_open();
    else if (id == CMD_SAVE)
        do_save();
    else if (id == CMD_SAVEAS)
        do_saveas();
    else if (id == CMD_CUT)
        clip_sel(1);
    else if (id == CMD_COPY)
        clip_sel(0);
    else if (id == CMD_PASTE)
        clip_paste();
}

static void view_rect(const gfx_rect_t *c, gfx_rect_t *view)
{
    *view = *c;
    view->x = (int16_t)(c->x + 1);
    view->y = (int16_t)(c->y + 1);
    view->w = (int16_t)(c->w - 2);
    view->h = (int16_t)(c->h - 2);
}

static void draw(void)
{
    gfx_rect_t c, view;

    if (ui_win_begin_draw(g_win) != 0)
        return;
    if (ui_win_content(g_win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    view_rect(&c, &view);
    do {
        ui_w_textview_draw(&view, &g_tv);
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
}

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa, c;
    char open_arg[512];

    if (crisp_maybe_help(argc, argv, "editor"))
        return 0;
    if (ui_init() != 0)
        return 1;
    ui_get_work_area(&wa);

    memset(&g_tv, 0, sizeof(g_tv));
    g_tv.buf = g_buf;
    g_tv.cap = EDIT_CAP;
    g_tv.flags = UI_W_FOCUSED;
    g_tv.caret_on = 1;
    g_buf[0] = '\0';
    ui_doc_init(&g_doc, 0, "Untitled", editor_save_cb, 0);
    reset_buffer();

    if (argc > 1 && argv[1] && argv[1][0] == '/')
        load_path(argv[1]);
    else if (ui_app_open_arg(open_arg, (int)sizeof(open_arg)) > 0 && open_arg[0] == '/')
        load_path(open_arg);

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_DOCUMENT;
    d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_CLOSE_BTN |
              UI_WF_MIN_BTN | UI_WF_MAX_BTN | UI_WF_FULLSCREEN_BTN |
              UI_WF_RESIZABLE | UI_WF_MOVABLE | UI_WF_BORDER | UI_WF_SHADOW |
              UI_WF_NO_MARGIN;
    d.x = (int16_t)(wa.x + 28);
    d.y = (int16_t)(wa.y + 18);
    d.w = 360;
    d.h = 240;
    d.min_w = 220;
    d.min_h = 140;
    d.title = g_doc.title;
    ui_win_geom_restore(&d, "editor");
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_icon(g_win, crisp_app_icon("editor"));
    ui_win_geom_watch(g_win, "editor");
    ui_win_geom_apply(g_win, "editor");
    ui_win_set_overflow(g_win, UI_OVERFLOW_CLIP);
    ui_win_set_menu(g_win, g_menus, 2, 0);
    ui_win_menu_show(g_win, 1);
    ui_doc_set_win(&g_doc, g_win);
    draw();

    for (;;) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE) {
            if (ui_doc_can_discard(&g_doc, "closing"))
                break;
            draw();
            continue;
        }
        if (ev.type == UI_EV_MENU) {
            if (ev.key == CMD_CLOSE) {
                if (ui_doc_can_discard(&g_doc, "closing"))
                    break;
                draw();
                continue;
            }
            handle_menu(ev.key);
            draw();
            continue;
        }
        if (ev.type == UI_EV_OPEN) {
            if (ui_app_open_arg(open_arg, (int)sizeof(open_arg)) > 0) {
                if (ui_doc_can_discard(&g_doc, "opening another file"))
                    load_path(open_arg);
            }
            draw();
            continue;
        }
        if (ev.type == UI_EV_POWER_REQ) {
            int proceed = ui_doc_handle_power(&g_doc, ev.key);
            ui_win_power_reply(g_win, proceed ? UI_POWER_PROCEED : UI_POWER_CANCEL);
            draw();
            continue;
        }
        if (ev.type == UI_EV_REDRAW || ev.type == UI_EV_RESIZE) {
            draw();
            continue;
        }
        if (ui_win_content(g_win, &c) != 0)
            continue;
        {
            gfx_rect_t view;
            uint16_t before_len = g_tv.len;
            uint16_t before_sel = g_tv.sel;
            uint16_t before_cur = g_tv.cursor;
            view_rect(&c, &view);
            if (ui_w_textview_event(&view, &g_tv, &ev)) {
                if (g_tv.len != before_len ||
                    (before_sel != before_cur && ev.type == UI_EV_KEY &&
                     !(ev.mods & (UI_MOD_CMD | UI_MOD_CTRL)) &&
                     ((ev.key >= 32 && ev.key < 127) ||
                      ev.key == UI_KEY_ENTER || ev.key == '\n' ||
                      ev.key == '\r' || ev.key == UI_KEY_TAB ||
                      ev.key == '\t')))
                    mark_dirty();
                continue;
            }
        }
    }
    ui_win_destroy(g_win);
    ui_shutdown();
    return 0;
}
