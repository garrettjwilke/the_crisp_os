/*
 * /bin/crisp-setup — first-boot GUI user setup
 *
 * Shown before the desktop on a fresh /home disk so the very first user
 * name is chosen graphically instead of in the text console.
 */
#include <crisp_user.h>
#include <crisp_xdg.h>
#include <stdio.h>
#include <string.h>

static int g_win;
static int g_done;
static char g_user[24];
static ui_textfield_t g_tf;
static ui_button_t g_btn = { "Create User", UI_W_DEFAULT, 0, 0 };
static char g_err[80];

static void layout(const gfx_rect_t *c, gfx_rect_t *tf, gfx_rect_t *br)
{
    int x = c->x + 12;
    int w = c->w - 24;
    if (w < 120)
        w = 120;
    tf->x = (int16_t)x;
    tf->y = (int16_t)(c->y + 86);
    tf->w = (int16_t)w;
    tf->h = 18;
    br->x = (int16_t)(c->x + c->w - 12 - 96);
    br->y = (int16_t)(c->y + c->h - 10 - 18);
    br->w = 96;
    br->h = 18;
    if (br->y < tf->y + 26)
        br->y = (int16_t)(tf->y + 26);
}

static void draw(void)
{
    gfx_rect_t c, tf, br;
    int x, y;

    if (ui_win_begin_draw(g_win) != 0)
        return;
    if (ui_win_content(g_win, &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }
    layout(&c, &tf, &br);
    do {
        gfx_rect_t fill = { 0, 0, c.w, c.h };
        gfx_fill_rect(&fill, GFX_PAT_WHITE);
        x = c.x + 12;
        y = c.y + 10;
        gfx_draw_header(x, y, "Welcome to the crisp OS");
        y += 20;
        gfx_draw_text(x, y, "Choose a user name for this Mac.");
        y += 14;
        gfx_draw_text(x, y, "Lowercase letters, numbers, - and _");
        y += 16;
        ui_w_textfield_draw(&tf, &g_tf);
        if (g_err[0])
            gfx_draw_bold(x, tf.y + 24, g_err);
        else
            gfx_draw_text(x, tf.y + 24, "Space becomes underscore; uppercase is lowered.");
        ui_w_button_draw(&br, &g_btn);
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
}

static void sanitize_field(void)
{
    char out[24];
    int n = 0;
    int cur = 0;
    uint16_t i;

    for (i = 0; i < g_tf.len && i < sizeof(g_user) - 1; i++) {
        char ch = g_user[i];
        if (ch == ' ')
            ch = '_';
        if (ch >= 'A' && ch <= 'Z')
            ch = (char)(ch - 'A' + 'a');
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '_') {
            if (n < 20) {
                out[n++] = ch;
                if (i < g_tf.cursor)
                    cur = n;
            }
        }
    }
    out[n] = '\0';
    memcpy(g_user, out, (size_t)n + 1);
    g_tf.len = (uint16_t)n;
    g_tf.cursor = (uint16_t)cur;
    if (g_tf.sel > g_tf.len)
        g_tf.sel = g_tf.len;
}

static int submit(void)
{
    sanitize_field();
    if (!g_user[0]) {
        strcpy(g_err, "Please enter a user name.");
        crisp_beep();
        return -1;
    }
    if (crisp_setup_create_home(g_user, 1) != 0) {
        strcpy(g_err, "Could not create /home folder.");
        crisp_beep();
        return -1;
    }
    g_err[0] = '\0';
    g_done = 1;
    return 0;
}

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa;

    (void)argc;
    (void)argv;

    if (ui_init() != 0)
        return 1;
    ui_get_work_area(&wa);

    memset(&g_tf, 0, sizeof(g_tf));
    g_tf.buf = g_user;
    g_tf.cap = sizeof(g_user);
    g_tf.len = 0;
    g_tf.cursor = 0;
    g_tf.sel = 0;
    g_tf.flags = UI_W_FOCUSED;
    g_tf.caret_on = 1;
    g_err[0] = '\0';

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_SETTINGS;
    d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_MOVABLE |
              UI_WF_BORDER | UI_WF_SHADOW;
    d.w = 360;
    d.h = 188;
    if (d.w > wa.w - 16) d.w = (int16_t)(wa.w - 16);
    if (d.h > wa.h - 16) d.h = (int16_t)(wa.h - 16);
    d.x = (int16_t)(wa.x + (wa.w - d.w) / 2);
    d.y = (int16_t)(wa.y + (wa.h - d.h) / 2);
    d.title = "the crisp OS setup";
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        ui_shutdown();
        return 1;
    }

    while (!g_done) {
        gfx_rect_t c, tf, br;
        int rc;
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_REDRAW) {
            draw();
            continue;
        }
        if (ev.win != (uint16_t)g_win)
            continue;
        if (ev.type == UI_EV_CLOSE || ev.type == UI_EV_KEY) {
            if (ev.type == UI_EV_CLOSE)
                continue;
            if (ev.key == UI_KEY_ESC)
                continue;
        }
        if (ui_win_content(g_win, &c) != 0)
            continue;
        layout(&c, &tf, &br);
        rc = ui_w_textfield_event(&tf, &g_tf, &ev);
        if (rc > 0) {
            g_err[0] = '\0';
            if (rc == 2) {
                if (submit() == 0)
                    break;
            } else {
                sanitize_field();
            }
            ui_win_invalidate(g_win, 0);
            continue;
        }
        if (ui_w_button_event(&br, &g_btn, &ev) == 2) {
            if (submit() == 0)
                break;
            ui_win_invalidate(g_win, 0);
        }
    }

    ui_win_destroy(g_win);
    ui_shutdown();
    return 0;
}
