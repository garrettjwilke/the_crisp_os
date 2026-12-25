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
static uint8_t    g_order[UI_WIN_MAX];
static uint8_t    g_order_n;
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
static gfx_rect_t g_dirty;
static int        g_dirty_on;
static gfx_rect_t g_update;
static int        g_update_on;
static int        g_redraw_queued;
static int        g_redraw_live;
static gfx_rect_t g_pieces[16];
static int        g_piece_n;
static int        g_piece_i;
static int        g_draw_win;

static void drag_erase_outline(void);
static void flush_damage(void);
static void post_redraw(void);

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
    if (out->type == UI_EV_REDRAW) {
        g_redraw_queued = 0;
        g_redraw_live = 1;
    } else {
        if (g_redraw_live)
            g_update_on = 0;
        g_redraw_live = 0;
    }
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
    for (i = (int)g_order_n - 1; i >= 0; i--) {
        ui_win_t *w = &g_wins[g_order[i]];
        if (!w->used)
            continue;
        if (x >= w->x && y >= w->y && x < w->x + w->w && y < w->y + w->h)
            return (int)g_order[i] + 1;
    }
    return 0;
}

static void order_remove(int slot)
{
    int i;
    int n = 0;
    for (i = 0; i < (int)g_order_n; i++) {
        if (g_order[i] != (uint8_t)slot)
            g_order[n++] = g_order[i];
    }
    g_order_n = (uint8_t)n;
}

static void order_push(int slot)
{
    order_remove(slot);
    if (g_order_n < UI_WIN_MAX)
        g_order[g_order_n++] = (uint8_t)slot;
}

static int win_is_front(int win)
{
    return g_order_n > 0 && g_order[g_order_n - 1] == (uint8_t)(win - 1);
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
    gfx_reset_clip();
    gfx_clear(UI_DESK_PATTERN);
    for (i = 0; i < (int)g_order_n; i++) {
        if (g_wins[g_order[i]].used)
            draw_window(&g_wins[g_order[i]]);
    }
    cursor_unlock();
}

static void rect_union(gfx_rect_t *dst, const gfx_rect_t *src)
{
    int x0 = dst->x;
    int y0 = dst->y;
    int x1 = dst->x + dst->w;
    int y1 = dst->y + dst->h;
    int sx1 = src->x + src->w;
    int sy1 = src->y + src->h;

    if (src->x < x0)
        x0 = src->x;
    if (src->y < y0)
        y0 = src->y;
    if (sx1 > x1)
        x1 = sx1;
    if (sy1 > y1)
        y1 = sy1;
    dst->x = (int16_t)x0;
    dst->y = (int16_t)y0;
    dst->w = (int16_t)(x1 - x0);
    dst->h = (int16_t)(y1 - y0);
}

static int rect_intersect(gfx_rect_t *dst, const gfx_rect_t *a, const gfx_rect_t *b)
{
    int x0 = a->x > b->x ? a->x : b->x;
    int y0 = a->y > b->y ? a->y : b->y;
    int x1 = (a->x + a->w) < (b->x + b->w) ? (a->x + a->w) : (b->x + b->w);
    int y1 = (a->y + a->h) < (b->y + b->h) ? (a->y + a->h) : (b->y + b->h);

    if (x0 >= x1 || y0 >= y1) {
        dst->x = dst->y = dst->w = dst->h = 0;
        return 0;
    }
    dst->x = (int16_t)x0;
    dst->y = (int16_t)y0;
    dst->w = (int16_t)(x1 - x0);
    dst->h = (int16_t)(y1 - y0);
    return 1;
}

static void win_damage_rect(const ui_win_t *w, gfx_rect_t *out)
{
    fb_info_t *fb = gfx_fb();
    int x1 = w->x + w->w + 1;
    int y1 = w->y + w->h + 1;

    out->x = w->x;
    out->y = w->y;
    if (x1 > (int)fb->width)
        x1 = (int)fb->width;
    if (y1 > (int)fb->height)
        y1 = (int)fb->height;
    out->w = (int16_t)(x1 - w->x);
    out->h = (int16_t)(y1 - w->y);
}

static void damage_rect(const gfx_rect_t *r)
{
    gfx_rect_t clipped;
    fb_info_t *fb = gfx_fb();
    gfx_rect_t screen;

    screen.x = 0;
    screen.y = 0;
    screen.w = (int16_t)fb->width;
    screen.h = (int16_t)fb->height;
    if (!rect_intersect(&clipped, r, &screen))
        return;
    if (!g_dirty_on) {
        g_dirty = clipped;
        g_dirty_on = 1;
    } else {
        rect_union(&g_dirty, &clipped);
    }
}

static void damage_win(const ui_win_t *w)
{
    gfx_rect_t r;
    win_damage_rect(w, &r);
    damage_rect(&r);
}

static int win_hits_rect(const ui_win_t *w, const gfx_rect_t *r)
{
    gfx_rect_t wr;
    gfx_rect_t hit;
    win_damage_rect(w, &wr);
    return rect_intersect(&hit, &wr, r);
}

static int rect_subtract(const gfx_rect_t *a, const gfx_rect_t *b, gfx_rect_t *out)
{
    gfx_rect_t hit;
    int n = 0;

    if (!rect_intersect(&hit, a, b)) {
        out[0] = *a;
        return 1;
    }
    if (hit.y > a->y) {
        out[n].x = a->x;
        out[n].y = a->y;
        out[n].w = a->w;
        out[n].h = (int16_t)(hit.y - a->y);
        n++;
    }
    if (hit.y + hit.h < a->y + a->h) {
        out[n].x = a->x;
        out[n].y = (int16_t)(hit.y + hit.h);
        out[n].w = a->w;
        out[n].h = (int16_t)((a->y + a->h) - (hit.y + hit.h));
        n++;
    }
    if (hit.x > a->x) {
        out[n].x = a->x;
        out[n].y = hit.y;
        out[n].w = (int16_t)(hit.x - a->x);
        out[n].h = hit.h;
        n++;
    }
    if (hit.x + hit.w < a->x + a->w) {
        out[n].x = (int16_t)(hit.x + hit.w);
        out[n].y = hit.y;
        out[n].w = (int16_t)((a->x + a->w) - (hit.x + hit.w));
        out[n].h = hit.h;
        n++;
    }
    return n;
}

static int win_front_index(int slot)
{
    int i;
    for (i = 0; i < (int)g_order_n; i++) {
        if (g_order[i] == (uint8_t)slot)
            return i;
    }
    return -1;
}

static int build_visible_pieces(int win, const gfx_rect_t *limit)
{
    ui_win_t *w = win_get(win);
    gfx_rect_t wr;
    gfx_rect_t damaged;
    gfx_rect_t next[16];
    int slot;
    int zi;
    int i;
    int n;
    int m;

    if (!w)
        return 0;
    win_damage_rect(w, &wr);
    if (!rect_intersect(&damaged, &wr, limit))
        return 0;

    g_pieces[0] = damaged;
    n = 1;
    slot = win - 1;
    zi = win_front_index(slot);
    for (i = zi + 1; i < (int)g_order_n && n > 0; i++) {
        ui_win_t *front = &g_wins[g_order[i]];
        gfx_rect_t cover;
        int p;
        if (!front->used)
            continue;
        win_damage_rect(front, &cover);
        m = 0;
        for (p = 0; p < n; p++) {
            gfx_rect_t parts[4];
            int k;
            int c = rect_subtract(&g_pieces[p], &cover, parts);
            for (k = 0; k < c && m < 16; k++)
                next[m++] = parts[k];
        }
        n = m;
        for (p = 0; p < n; p++)
            g_pieces[p] = next[p];
    }
    return n;
}

static int apply_draw_piece(int win)
{
    ui_win_t *w = win_get(win);
    gfx_rect_t content;
    gfx_rect_t content_dmg;
    gfx_rect_t empty;

    if (!w || g_piece_i >= g_piece_n)
        return 0;
    if (ui_win_content(win, &content) != 0)
        return 0;

    gfx_set_clip(&g_pieces[g_piece_i]);
    draw_window(w);
    if (rect_intersect(&content_dmg, &content, &g_pieces[g_piece_i])) {
        gfx_set_clip(&content_dmg);
    } else {
        empty.x = empty.y = empty.w = empty.h = 0;
        gfx_set_clip(&empty);
    }
    g_piece_i++;
    return 1;
}

static void flush_damage(void)
{
    int i;

    if (!g_dirty_on)
        return;

    cursor_lock();
    gfx_set_clip(&g_dirty);
    for (i = 0; i < (int)g_order_n; i++) {
        ui_win_t *w = &g_wins[g_order[i]];
        int n;
        int p;
        if (!w->used || !win_hits_rect(w, &g_dirty))
            continue;
        n = build_visible_pieces((int)g_order[i] + 1, &g_dirty);
        for (p = 0; p < n; p++) {
            gfx_set_clip(&g_pieces[p]);
            draw_window(w);
        }
    }

    /* Restore desktop only where no window covers the damaged area. */
    {
        gfx_rect_t desk[16];
        gfx_rect_t next[16];
        int n = 1;
        int p;
        desk[0] = g_dirty;
        for (i = 0; i < (int)g_order_n && n > 0; i++) {
            ui_win_t *w = &g_wins[g_order[i]];
            gfx_rect_t wr;
            int m = 0;
            if (!w->used)
                continue;
            wr.x = w->x;
            wr.y = w->y;
            wr.w = w->w;
            wr.h = w->h;
            for (p = 0; p < n; p++) {
                gfx_rect_t parts[4];
                int k;
                int c = rect_subtract(&desk[p], &wr, parts);
                for (k = 0; k < c && m < 16; k++)
                    next[m++] = parts[k];
            }
            n = m;
            for (p = 0; p < n; p++)
                desk[p] = next[p];
        }
        for (p = 0; p < n; p++) {
            gfx_set_clip(&desk[p]);
            gfx_fill_rect(desk[p].x, desk[p].y, desk[p].w, desk[p].h, GFX_PAT_WHITE);
        }
    }
    gfx_reset_clip();
    cursor_unlock();

    if (!g_update_on)
        g_update = g_dirty;
    else
        rect_union(&g_update, &g_dirty);
    g_update_on = 1;
    g_dirty_on = 0;
}

static void post_redraw(void)
{
    ui_event_t ev;

    flush_damage();
    if (g_redraw_queued)
        return;
    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_REDRAW;
    ev.x = mouse_x();
    ev.y = mouse_y();
    ev_push(&ev);
    g_redraw_queued = 1;
}

static void close_box_rect(const ui_win_t *w, gfx_rect_t *out)
{
    out->x = (int16_t)(w->x + UI_BORDER + UI_CLOSE_INSET);
    out->y = (int16_t)(w->y + (UI_TITLE_H - UI_CLOSE_SIZE) / 2);
    out->w = UI_CLOSE_SIZE;
    out->h = UI_CLOSE_SIZE;
}

static void invert_close_box(int win)
{
    ui_win_t *w = win_get(win);
    gfx_rect_t r;

    if (!w)
        return;
    close_box_rect(w, &r);
    gfx_reset_clip();
    gfx_invert_rect(r.x, r.y, r.w, r.h);
}

void ui_kernel_init(void)
{
    kmemset(g_wins, 0, sizeof(g_wins));
    g_order_n = 0;
    g_ev_head = g_ev_tail = g_ev_count = 0;
    g_active = false;
    g_owner = 0;
    g_console_save = NULL;
    g_drag_win = 0;
    g_drag_outline = 0;
    g_close_armed = 0;
    g_dirty_on = 0;
    g_update_on = 0;
    g_redraw_queued = 0;
    g_redraw_live = 0;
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
    g_dirty_on = 0;
    g_update_on = 0;
    g_redraw_queued = 0;
    g_redraw_live = 0;

    fb_console_suspend();
    gfx_reset_clip();
    redraw_all();
    cursor_enable(true);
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
    g_order_n = 0;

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
            order_push(i);
            damage_win(w);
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
    damage_win(w);
    w->used = false;
    order_remove(win - 1);
    post_redraw();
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
    damage_win(w);
    win_clamp(w, x, y);
    damage_win(w);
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

int ui_win_content(int win, gfx_rect_t *out)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    int top;
    if (!w || !out || !cur || w->pid != cur->pid)
        return -1;
    top = UI_BORDER + UI_TITLE_H;
    out->x = (int16_t)(w->x + UI_BORDER + UI_CONTENT_MARGIN);
    out->y = (int16_t)(w->y + top + UI_CONTENT_MARGIN);
    out->w = (int16_t)(w->w - 2 * (UI_BORDER + UI_CONTENT_MARGIN));
    out->h = (int16_t)(w->h - top - UI_BORDER - 2 * UI_CONTENT_MARGIN);
    if (out->w < 0)
        out->w = 0;
    if (out->h < 0)
        out->h = 0;
    return 0;
}

int ui_win_raise(int win)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    if (win_is_front(win))
        return 0;
    order_push(win - 1);
    damage_win(w);
    post_redraw();
    return 0;
}

int ui_win_begin_draw(int win)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    gfx_rect_t content;

    if (!w || !cur || w->pid != cur->pid)
        return -1;
    if (ui_win_content(win, &content) != 0)
        return -1;

    if (g_redraw_live && g_update_on) {
        g_piece_n = build_visible_pieces(win, &g_update);
        g_piece_i = 0;
        g_draw_win = win;
        if (g_piece_n <= 0 || !apply_draw_piece(win))
            return -1;
        return 0;
    }

    g_piece_n = 0;
    g_piece_i = 0;
    g_draw_win = win;
    gfx_set_clip(&content);
    return 0;
}

int ui_win_more_draw(int win)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();

    if (!w || !cur || w->pid != cur->pid)
        return 0;
    if (g_draw_win != win)
        return 0;
    return apply_draw_piece(win);
}

void ui_win_end_draw(void)
{
    g_piece_n = 0;
    g_piece_i = 0;
    g_draw_win = 0;
    gfx_reset_clip();
}

int ui_win_order(int *ids, int max)
{
    proc_t *cur = proc_current();
    int i;
    int n = 0;

    if (!cur || !ids || max <= 0)
        return -1;
    for (i = 0; i < (int)g_order_n && n < max; i++) {
        ui_win_t *w = &g_wins[g_order[i]];
        if (w->used && w->pid == cur->pid)
            ids[n++] = (int)g_order[i] + 1;
    }
    return n;
}

int ui_win_front(void)
{
    proc_t *cur = proc_current();
    int i;
    if (!cur)
        return 0;
    for (i = (int)g_order_n - 1; i >= 0; i--) {
        ui_win_t *w = &g_wins[g_order[i]];
        if (w->used && w->pid == cur->pid)
            return (int)g_order[i] + 1;
    }
    return 0;
}

void ui_draw_button(const gfx_rect_t *r, const char *label, uint32_t flags)
{
    int tw;
    int th;
    int tx;
    int ty;
    int h;
    if (!r || r->w <= 2)
        return;
    h = r->h > 0 ? r->h : UI_BUTTON_H;
    gfx_fill_rect(r->x, r->y, r->w, h, GFX_PAT_WHITE);
    gfx_frame_rect(r->x, r->y, r->w, h);
    if (label) {
        tw = gfx_measure_text(label);
        th = gfx_font_height();
        tx = r->x + (r->w - tw) / 2;
        ty = r->y + (h - th) / 2;
        gfx_draw_text(tx, ty, label, 0);
    }
    if (flags & UI_BUTTON_PRESSED)
        gfx_invert_rect(r->x, r->y, r->w, h);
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
                if (!win_is_front(win)) {
                    order_push(win - 1);
                    damage_win(w);
                    post_redraw();
                }
                if (w && hit_close(w, x, y)) {
                    g_close_armed = win;
                    invert_close_box(win);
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
                if (w && (w->x != g_drag_x || w->y != g_drag_y)) {
                    damage_win(w);
                    win_clamp(w, g_drag_x, g_drag_y);
                    damage_win(w);
                    post_redraw();
                }
            } else if (g_close_armed) {
                invert_close_box(g_close_armed);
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
        if (g_wins[i].used && g_wins[i].pid == pid)
            g_wins[i].used = false;
    }
    g_order_n = 0;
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
