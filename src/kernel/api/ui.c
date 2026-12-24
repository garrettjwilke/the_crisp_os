/*
 * the crisp kernel — first-pass window chrome and event queue
 *
 * Look is driven entirely by ui_theme.h so chrome can be restyled without
 * changing apps.
 */
#include "gui.h"
#include "ui_theme.h"
#include "proc.h"
#include "kalloc.h"
#include "kstring.h"

#define UI_WIN_MAX   4
#define UI_EV_QDEPTH 16
#define UI_TITLE_MAX 31

typedef struct {
    bool     used;
    uint16_t pid;
    int16_t  x, y, w, h;
    char     title[UI_TITLE_MAX + 1];
} ui_win_t;

static ui_win_t   g_wins[UI_WIN_MAX];
static ui_event_t g_evq[UI_EV_QDEPTH];
static uint8_t    g_ev_head;
static uint8_t    g_ev_tail;
static uint8_t    g_ev_count;
static bool       g_active;
static uint16_t   g_owner;
static uint8_t   *g_console_save;
static uint32_t   g_console_save_bytes;
static int        g_drag_win;
static int16_t    g_drag_dx;
static int16_t    g_drag_dy;
static int16_t    g_drag_x;
static int16_t    g_drag_y;
static int        g_drag_outline;
static int        g_close_armed;
static uint16_t   g_last_buttons;

static void drag_erase_outline(void);

static void ev_push(const ui_event_t *ev)
{
    uint16_t sr = irq_save();
    if (g_ev_count >= UI_EV_QDEPTH) {
        /* Drop oldest move events first so clicks/keys survive */
        if (g_evq[g_ev_tail].type == UI_EV_MOUSE_MOVE) {
            g_ev_tail = (uint8_t)((g_ev_tail + 1U) % UI_EV_QDEPTH);
            g_ev_count--;
        } else {
            irq_restore(sr);
            return;
        }
    }
    g_evq[g_ev_head] = *ev;
    g_ev_head = (uint8_t)((g_ev_head + 1U) % UI_EV_QDEPTH);
    g_ev_count++;
    irq_restore(sr);
}

static int ev_pop(ui_event_t *out)
{
    uint16_t sr = irq_save();
    if (g_ev_count == 0) {
        irq_restore(sr);
        return 0;
    }
    *out = g_evq[g_ev_tail];
    g_ev_tail = (uint8_t)((g_ev_tail + 1U) % UI_EV_QDEPTH);
    g_ev_count--;
    irq_restore(sr);
    return 1;
}

static ui_win_t *win_get(int id)
{
    if (id < 1 || id > UI_WIN_MAX)
        return NULL;
    if (!g_wins[id - 1].used)
        return NULL;
    return &g_wins[id - 1];
}

static int hit_win(int16_t x, int16_t y)
{
    int i;
    for (i = UI_WIN_MAX - 1; i >= 0; i--) {
        ui_win_t *w = &g_wins[i];
        if (!w->used)
            continue;
        if (x >= w->x && y >= w->y && x < w->x + w->w && y < w->y + w->h)
            return i + 1;
    }
    return 0;
}

static bool hit_close(const ui_win_t *w, int16_t x, int16_t y)
{
    int cx = w->x + UI_BORDER + UI_CLOSE_INSET;
    int cy = w->y + (UI_TITLE_H - UI_CLOSE_SIZE) / 2;
    return x >= cx && y >= cy && x < cx + UI_CLOSE_SIZE && y < cy + UI_CLOSE_SIZE;
}

static bool hit_title(const ui_win_t *w, int16_t x, int16_t y)
{
    return x >= w->x && x < w->x + w->w &&
           y >= w->y && y < w->y + UI_BORDER + UI_TITLE_H;
}

static void clip_title(const char *src, char *dst, int max_w)
{
    int n = 0;
    dst[0] = '\0';
    if (!src || max_w <= 0)
        return;
    while (src[n] && n < UI_TITLE_MAX) {
        dst[n] = src[n];
        dst[n + 1] = '\0';
        if (gfx_measure_text(dst) > max_w) {
            dst[n] = '\0';
            break;
        }
        n++;
    }
}

static void draw_window(const ui_win_t *w)
{
    int title_y = w->y + UI_BORDER;
    int close_x = w->x + UI_BORDER + UI_CLOSE_INSET;
    int close_y = w->y + (UI_TITLE_H - UI_CLOSE_SIZE) / 2;
    int font_h = gfx_font_height();
    int text_y = title_y + (UI_TITLE_H - 1 - font_h) / 2;
    int title_w;
    int text_x;
    int avail;
    char clipped[UI_TITLE_MAX + 1];

    gfx_fill_rect(w->x, w->y, w->w, w->h, UI_WIN_FILL);
    gfx_frame_rect(w->x, w->y, w->w, w->h);

    if (UI_TITLE_INVERT)
        gfx_fill_rect(w->x + UI_BORDER, title_y, w->w - 2 * UI_BORDER, UI_TITLE_H, 1);
    gfx_hline(w->x, w->y + UI_TITLE_H, w->w);

    gfx_fill_rect(close_x, close_y, UI_CLOSE_SIZE, UI_CLOSE_SIZE, 0);
    gfx_frame_rect(close_x, close_y, UI_CLOSE_SIZE, UI_CLOSE_SIZE);

    avail = w->w - 2 * UI_BORDER - 2 * (UI_CLOSE_INSET + UI_CLOSE_SIZE + UI_TITLE_PAD_X);
    clip_title(w->title, clipped, avail);
    title_w = gfx_measure_text(clipped);
    text_x = w->x + (w->w - title_w) / 2;
    if (text_x < close_x + UI_CLOSE_SIZE + UI_TITLE_PAD_X)
        text_x = close_x + UI_CLOSE_SIZE + UI_TITLE_PAD_X;
    gfx_draw_text(text_x, text_y, clipped, UI_TITLE_INVERT);

    if (g_close_armed) {
        ui_win_t *armed = win_get(g_close_armed);
        if (armed == w)
            gfx_invert_rect(close_x, close_y, UI_CLOSE_SIZE, UI_CLOSE_SIZE);
    }

    /* Classic 1-pixel drop shadow on the right and bottom. */
    gfx_vline(w->x + w->w, w->y + 2, w->h - 1);
    gfx_hline(w->x + 2, w->y + w->h, w->w - 1);
}

static void redraw_all(void)
{
    int i;
    /* One cursor hide/show for the whole redraw. Nested gfx locks stay cheap. */
    cursor_lock();
    gfx_clear(UI_DESK_PATTERN);
    for (i = 0; i < UI_WIN_MAX; i++) {
        if (g_wins[i].used)
            draw_window(&g_wins[i]);
    }
    cursor_unlock();
}

static void post_redraw(void)
{
    ui_event_t ev;
    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_REDRAW;
    ev.x = mouse_x();
    ev.y = mouse_y();
    ev_push(&ev);
}

void ui_kernel_init(void)
{
    kmemset(g_wins, 0, sizeof(g_wins));
    g_ev_head = g_ev_tail = g_ev_count = 0;
    g_active = false;
    g_owner = 0;
    g_console_save = NULL;
    g_drag_win = 0;
    g_drag_outline = 0;
    g_close_armed = 0;
}

bool ui_gui_active(void)
{
    return g_active;
}

int ui_init(void)
{
    proc_t *cur = proc_current();
    fb_info_t *fb = gfx_fb();
    uint32_t bytes;

    if (!cur)
        return -1;
    if (g_active && g_owner != cur->pid)
        return -1;

    bytes = (uint32_t)fb->stride * fb->height;
    if (!g_console_save) {
        g_console_save = (uint8_t *)kmalloc_pid(bytes, cur->pid);
        if (g_console_save) {
            kmemcpy(g_console_save, fb->base, bytes);
            g_console_save_bytes = bytes;
        }
    }

    g_active = true;
    g_owner = cur->pid;
    g_ev_head = g_ev_tail = g_ev_count = 0;
    g_drag_win = 0;
    g_drag_outline = 0;
    g_close_armed = 0;
    g_last_buttons = mouse_buttons();

    fb_console_suspend();
    gfx_reset_clip();
    redraw_all();
    cursor_enable(true);

    {
        ui_event_t ev;
        kmemset(&ev, 0, sizeof(ev));
        ev.type = UI_EV_REDRAW;
        ev.x = mouse_x();
        ev.y = mouse_y();
        ev_push(&ev);
    }
    return 0;
}

int ui_shutdown(void)
{
    int i;
    proc_t *cur = proc_current();
    fb_info_t *fb = gfx_fb();

    if (!g_active)
        return 0;
    if (cur && g_owner != cur->pid)
        return -1;

    drag_erase_outline();
    g_drag_win = 0;
    cursor_enable(false);
    for (i = 0; i < UI_WIN_MAX; i++)
        g_wins[i].used = false;

    g_active = false;
    g_owner = 0;
    fb_console_resume();
    if (g_console_save && fb->base) {
        kmemcpy(fb->base, g_console_save, g_console_save_bytes);
        kfree(g_console_save);
        g_console_save = NULL;
    }
    fb_console_set_cursor(true);
    return 0;
}

int ui_win_create(const ui_win_desc_t *desc)
{
    proc_t *cur = proc_current();
    int i;
    ui_win_t *w;
    if (!g_active || !desc || !cur)
        return -1;
    for (i = 0; i < UI_WIN_MAX; i++) {
        if (!g_wins[i].used) {
            w = &g_wins[i];
            kmemset(w, 0, sizeof(*w));
            w->used = true;
            w->pid = cur->pid;
            w->x = desc->x;
            w->y = desc->y;
            w->w = desc->w > 32 ? desc->w : 32;
            w->h = desc->h > 32 ? desc->h : 32;
            if (desc->title)
                kstrncpy(w->title, desc->title, UI_TITLE_MAX);
            redraw_all();
            post_redraw();
            return i + 1;
        }
    }
    return -1;
}

int ui_win_destroy(int win)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    w->used = false;
    redraw_all();
    return 0;
}

static void win_clamp(ui_win_t *w, int x, int y)
{
    fb_info_t *fb = gfx_fb();
    w->x = (int16_t)x;
    w->y = (int16_t)y;
    if (w->x < 0)
        w->x = 0;
    if (w->y < 0)
        w->y = 0;
    if (w->x + w->w > (int16_t)fb->width)
        w->x = (int16_t)(fb->width - (uint16_t)w->w);
    if (w->y + w->h > (int16_t)fb->height)
        w->y = (int16_t)(fb->height - (uint16_t)w->h);
}

static void drag_clamp(const ui_win_t *w, int x, int y, int16_t *ox, int16_t *oy)
{
    fb_info_t *fb = gfx_fb();
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (x + w->w > (int)fb->width)
        x = (int)fb->width - w->w;
    if (y + w->h > (int)fb->height)
        y = (int)fb->height - w->h;
    *ox = (int16_t)x;
    *oy = (int16_t)y;
}

static void drag_erase_outline(void)
{
    if (!g_drag_outline)
        return;
    gfx_outline_hide();
    g_drag_outline = 0;
}

static void drag_draw_outline(void)
{
    ui_win_t *w = win_get(g_drag_win);
    if (!w)
        return;
    gfx_outline_show(g_drag_x, g_drag_y, w->w, w->h);
    g_drag_outline = 1;
}

int ui_win_move(int win, int x, int y)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    win_clamp(w, x, y);
    redraw_all();
    post_redraw();
    return 0;
}

int ui_win_get(int win, ui_win_desc_t *out)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !out || !cur || w->pid != cur->pid)
        return -1;
    out->x = w->x;
    out->y = w->y;
    out->w = w->w;
    out->h = w->h;
    out->title = w->title;
    return 0;
}

void ui_post_key(uint16_t key)
{
    ui_event_t ev;
    if (!g_active)
        return;
    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_KEY;
    ev.key = key;
    ev.x = mouse_x();
    ev.y = mouse_y();
    ev.buttons = mouse_buttons();
    ev_push(&ev);
}

void ui_on_mouse(int16_t x, int16_t y, uint16_t buttons, int moved, int btn_changed)
{
    ui_event_t ev;
    int win;
    if (!g_active)
        return;

    win = hit_win(x, y);
    kmemset(&ev, 0, sizeof(ev));
    ev.win = (uint16_t)win;
    ev.x = x;
    ev.y = y;
    ev.buttons = buttons;

    if (moved) {
        ev.type = UI_EV_MOUSE_MOVE;
        ev_push(&ev);
        if (g_drag_win && (buttons & 1)) {
            ui_win_t *w = win_get(g_drag_win);
            int16_t nx, ny;
            if (w) {
                drag_clamp(w, x - g_drag_dx, y - g_drag_dy, &nx, &ny);
                if (nx != g_drag_x || ny != g_drag_y) {
                    drag_erase_outline();
                    g_drag_x = nx;
                    g_drag_y = ny;
                    drag_draw_outline();
                }
            }
        }
    }

    if (btn_changed) {
        if ((buttons & 1) && !(g_last_buttons & 1)) {
            ev.type = UI_EV_MOUSE_DOWN;
            ev_push(&ev);
            if (win) {
                ui_win_t *w = win_get(win);
                if (w && hit_close(w, x, y)) {
                    g_close_armed = win;
                    redraw_all();
                    post_redraw();
                } else if (w && hit_title(w, x, y)) {
                    g_drag_win = win;
                    g_drag_dx = (int16_t)(x - w->x);
                    g_drag_dy = (int16_t)(y - w->y);
                    g_drag_x = w->x;
                    g_drag_y = w->y;
                    drag_draw_outline();
                }
            }
        } else if (!(buttons & 1) && (g_last_buttons & 1)) {
            ev.type = UI_EV_MOUSE_UP;
            ev_push(&ev);
            if (g_close_armed) {
                ui_win_t *w = win_get(g_close_armed);
                if (w && hit_close(w, x, y)) {
                    ui_event_t cev;
                    kmemset(&cev, 0, sizeof(cev));
                    cev.type = UI_EV_CLOSE;
                    cev.win = (uint16_t)g_close_armed;
                    cev.x = x;
                    cev.y = y;
                    ev_push(&cev);
                }
            }
            if (g_drag_win) {
                ui_win_t *w = win_get(g_drag_win);
                drag_erase_outline();
                /* Window manager owns this move: VBL can run it while the
                 * GUI app is asleep and the shell is current. */
                if (w && (w->x != g_drag_x || w->y != g_drag_y))
                    win_clamp(w, g_drag_x, g_drag_y);
                redraw_all();
                post_redraw();
            } else if (g_close_armed) {
                redraw_all();
                post_redraw();
            }
            g_close_armed = 0;
            g_drag_win = 0;
        }
        g_last_buttons = buttons;
    }
}

static void ui_pump_input(void)
{
    int c;
    mouse_poll_tick();
    while ((c = kbd_getc_nonblock()) >= 0)
        ui_post_key((uint16_t)c);
}

int ui_poll_event(ui_event_t *out)
{
    if (!out)
        return -1;
    ui_pump_input();
    if (!ev_pop(out)) {
        kmemset(out, 0, sizeof(*out));
        return 0;
    }
    return 1;
}

int ui_wait_event(ui_event_t *out)
{
    if (!out)
        return -1;
    for (;;) {
        ui_pump_input();
        if (ev_pop(out))
            return 1;
        proc_sleep_ticks(1);
    }
}

void ui_proc_exit(uint16_t pid)
{
    int i;
    bool any = false;
    if (!g_active || g_owner != pid)
        return;
    for (i = 0; i < UI_WIN_MAX; i++) {
        if (g_wins[i].used && g_wins[i].pid == pid) {
            g_wins[i].used = false;
            any = true;
        }
    }
    (void)any;
    drag_erase_outline();
    g_drag_win = 0;
    cursor_enable(false);
    g_active = false;
    g_owner = 0;
    fb_console_resume();
    if (g_console_save) {
        fb_info_t *fb = gfx_fb();
        if (fb->base)
            kmemcpy(fb->base, g_console_save, g_console_save_bytes);
        kfree(g_console_save);
        g_console_save = NULL;
    }
    fb_console_set_cursor(true);
}
