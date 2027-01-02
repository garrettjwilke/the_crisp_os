/*
 * the crisp kernel — window manager, window types, and event routing
 *
 * Implements:
 * - Z-order layers & composable window types/chrome flags
 * - Content-local (0,0) drawing & mouse coordinates
 * - Dirty-rect invalidation, visible-region clipping, and event coalescing
 * - Mouse capture, WM-owned move/resize/title-bar buttons, and timers
 * - Per-window in-app menus, collapsible strip, cascading submenus, and context menus
 */
#include "gui.h"
#include "ui_theme.h"
#include "gen_icons.h"
#include "vfs.h"
#include "proc.h"
#include "kalloc.h"
#include "kstring.h"
#include "radius.h"

#define UI_WIN_MAX    16
#define UI_EV_QDEPTH  32
#define UI_TIMER_MAX  16
#define UI_TITLE_MAX  31
#define UI_PIECES_MAX 24

ui_perf_t g_ui_perf;

int ui_perf_get(ui_perf_t *out)
{
    if (!out)
        return -1;
    *out = g_ui_perf;
    return 0;
}

/* Z-order layers (lower value = further back) */
#define UI_LAYER_DESKTOP    0
#define UI_LAYER_NORMAL     1
#define UI_LAYER_PALETTE    2
#define UI_LAYER_MODAL      3
#define UI_LAYER_PANEL      4
#define UI_LAYER_POPUP      5
#define UI_LAYER_OVERLAY    6
#define UI_LAYER_SHELL      7
#define UI_LAYER_SYS_MODAL  8
#define UI_LAYER_TOOLTIP    9
#define UI_LAYER_HUD        10

/* Armed title-bar button identifiers */
#define BTN_NONE   0
#define BTN_CLOSE  1
#define BTN_MIN    2
#define BTN_MAX    3
#define BTN_SHADE  4
#define BTN_MENU     5
#define BTN_SETTINGS 6
#define BTN_FULLSCREEN 7

typedef struct {
    bool       used;
    uint16_t   pid;
    uint16_t   type;
    uint16_t   parent;
    uint8_t    layer;
    uint8_t    minimized;
    uint8_t    maximized;
    uint8_t    shaded;
    uint8_t    unsaved;
    uint8_t    power_pending;
    uint8_t    dirty_on;
    uint8_t    chrome_dirty;
    uint32_t   flags;
    int16_t    x, y, w, h;
    int16_t    min_w, min_h, max_w, max_h;
    int16_t    saved_x, saved_y, saved_w, saved_h;
    int16_t    unshaded_h;
    gfx_rect_t dirty;
    char       title[UI_TITLE_MAX + 1];
    uint8_t    overflow;
    uint8_t    ov_v;
    uint8_t    ov_h;
    uint8_t    ov_pad;
    int16_t    scroll_x;
    int16_t    scroll_y;
    int16_t    ext_w;
    int16_t    ext_h;
    int16_t    set_cw;
    int16_t    set_ch;
    ui_scrollbar_t sb_v;
    ui_scrollbar_t sb_h;
    uint16_t   bg_pat_id;
    int16_t    title_active_pat;
    int16_t    title_inactive_pat;
    uint8_t    drop_enabled;
    uint8_t    drop_mime_count;
    uint8_t    fullscreen;
    uint8_t    fs_menu_hover;
    uint8_t    fs_chrome_hover;
    uint8_t    fs_saved_menu_vis;
    uint8_t    fs_saved_layer;
    uint32_t   fs_saved_flags;
    const gfx_pattern_t *bg_pat_custom;
    const gfx_pattern_t *title_active_custom;
    const gfx_pattern_t *title_inactive_custom;
    const gfx_icon_set_t *icon;
    char       drop_mimes[UI_DROP_MIME_MAX][UI_MIME_MAX_LEN];
} ui_win_t;

typedef struct ui_mi_store {
    uint16_t id;
    uint16_t flags;
    uint16_t accel_key;
    uint16_t accel_mods;
    uint8_t  nsub;
    uint8_t  pad;
    struct ui_mi_store *sub;
    char     label[UI_MENU_LABEL_MAX + 1];
} ui_mi_store_t;

typedef struct {
    char     title[UI_MENU_LABEL_MAX + 1];
    uint8_t  nitems;
    uint8_t  pad;
    ui_mi_store_t items[UI_MENU_ITEM_MAX];
} ui_menu_store_t;

typedef struct {
    uint8_t nmenus;
    uint8_t flags;
    uint8_t visible;
    uint8_t ctx_n;
    ui_menu_store_t menus[UI_MENU_MAX];
    ui_mi_store_t   ctx[UI_MENU_ITEM_MAX];
} ui_win_menus_t;

typedef struct {
    bool     used;
    uint16_t win;
    uint16_t id;
    uint32_t fire_tick;
} ui_timer_t;

static ui_win_t   g_wins[UI_WIN_MAX];
static uint8_t    g_order[UI_WIN_MAX];
static uint8_t    g_order_n;
static ui_timer_t g_timers[UI_TIMER_MAX];
static int g_toast_win;
static uint32_t g_toast_until;
static char g_toast_title[32];
static char g_toast_msg[48];
static uint16_t g_toast_sender_pid;
static uint16_t g_toast_action;
static char g_toast_app[64];
static char g_toast_arg[64];
static uint8_t g_toast_pending;
static uint16_t g_toast_pend_pid;
static uint16_t g_toast_pend_act;
static char g_toast_pend_app[64];
static char g_toast_pend_arg[64];

static void toast_clear_state(void)
{
    g_toast_win = 0;
    g_toast_until = 0;
    g_toast_sender_pid = 0;
    g_toast_action = UI_TOAST_ACT_NONE;
    g_toast_app[0] = '\0';
    g_toast_arg[0] = '\0';
}

typedef struct {
    ui_event_t q[UI_EV_QDEPTH];
    uint8_t    head;
    uint8_t    tail;
    uint8_t    count;
    uint8_t    redraw_queued;
    uint8_t    redraw_live;
    uint8_t    widget_fast;
    uint8_t    attached;
    uint8_t    waiting;
    uint16_t   pid;
} ui_client_t;

static ui_client_t g_cli[PROC_MAX];
#define UI_OPEN_ARG_MAX 512
static char      *g_open_arg[PROC_MAX];
static bool       g_active;
static uint16_t   g_owner;
static uint32_t   g_input_tick;
static int        g_cursor_blanked;
static uint16_t   g_gui_lock_pid;
static int        g_gui_lock_depth;
static uint8_t    g_in_pump;

static int        g_active_win;
static int        g_capture_win;
static int        g_implicit_cap;
static int        g_drag_win;
static int        g_resize_win;
static int        g_resize_edges;
static int        g_ov_win;
static int        g_ov_horiz;
static int        g_sb_hold_win;
static int16_t    g_drag_dx;
static int16_t    g_drag_dy;
static int16_t    g_drag_x;
static int16_t    g_drag_y;
static int16_t    g_drag_w;
static int16_t    g_drag_h;
static int        g_drag_outline;
static int        g_armed_win;
static int        g_armed_btn;
static int        g_flash_win;
static uint32_t   g_flash_until;
static int        g_title_btn_side = UI_TITLE_BTN_SIDE;
static int        g_title_dblclick = UI_TITLE_DBLCLICK;
static int        g_thin_title;
static ui_theme_pats_t g_theme_pats = {
    GFX_PAT_WHITE,
    GFX_PAT_LTGRAY,
    GFX_PAT_LTGRAY,
    GFX_PAT_WHITE,
    NULL, NULL, NULL, NULL
};
static uint32_t      g_theme_pat_rows[4][32];
static gfx_pattern_t g_theme_pat_copy[4];
static ui_theme_fonts_t g_theme_fonts = {
    UI_FONT_BODY,
    UI_FONT_HEADER,
    UI_FONT_CHROME,
    UI_FONT_MONO
};

int ui_theme_font_body(void)   { return (int)g_theme_fonts.body_font; }
int ui_theme_font_header(void) { return (int)g_theme_fonts.header_font; }
int ui_theme_font_chrome(void) { return (int)g_theme_fonts.chrome_font; }
int ui_theme_font_mono(void)   { return (int)g_theme_fonts.mono_font; }

static void fill_pat_or_id(int x, int y, int w, int h, uint32_t pat_id, const gfx_pattern_t *custom)
{
    if (custom)
        gfx_fill_pattern(x, y, w, h, custom);
    else
        gfx_fill_rect(x, y, w, h, pat_id);
}

static int mime_matches(const char *pattern, const char *mime)
{
    int i = 0;
    if (!pattern || !mime || !pattern[0] || !mime[0])
        return 0;
    if (kstrcmp(pattern, "*/*") == 0)
        return 1;
    while (pattern[i] && mime[i]) {
        if (pattern[i] == '*')
            return 1;
        if (pattern[i] != mime[i])
            return 0;
        i++;
    }
    return pattern[i] == '\0' && mime[i] == '\0';
}

static int win_accepts_dnd(int win_id, const char *mime)
{
    ui_win_t *w;
    int i;
    if (win_id < 1 || win_id > UI_WIN_MAX || !mime || !mime[0])
        return 0;
    w = &g_wins[win_id - 1];
    if (!w->used || !w->drop_enabled || w->drop_mime_count == 0)
        return 0;
    for (i = 0; i < (int)w->drop_mime_count; i++) {
        if (mime_matches(w->drop_mimes[i], mime))
            return 1;
    }
    return 0;
}

typedef struct {
    uint16_t pid;
    uint16_t key;
    uint16_t mods;
    uint16_t used;
} ui_hotkey_t;

static ui_hotkey_t g_hotkeys[UI_HOTKEY_MAX];
static ui_scrollbar_t *g_sb_hold;
static uint32_t        g_sb_hold_next;
static int             g_dnd_src_win;
static int             g_dnd_over_win;
static void sb_clamp_pos(ui_scrollbar_t *sb);
static int        g_last_title_win;
static uint32_t   g_last_title_tick;
static int16_t    g_last_title_x;
static int16_t    g_last_title_y;
static uint16_t   g_last_buttons;
static ui_win_menus_t *g_menus[UI_WIN_MAX];
static int        g_menu_open;
static int        g_menu_win;
static int        g_menu_idx;
static int        g_menu_hover;
static gfx_rect_t g_menu_drop;
static int        g_menu_depth;
static gfx_rect_t g_menu_pane[UI_MENU_DEPTH_MAX];
static ui_mi_store_t *g_menu_items[UI_MENU_DEPTH_MAX];
static int        g_menu_nitems[UI_MENU_DEPTH_MAX];
static int        g_menu_hover_at[UI_MENU_DEPTH_MAX];
typedef struct {
    uint8_t *buf;
    uint16_t bx0;
    uint16_t bspan;
    uint16_t y0;
    uint16_t h;
} menu_save_t;
static menu_save_t g_menu_save[UI_MENU_DEPTH_MAX];
static menu_save_t g_tip_save;
static int        g_tip_save_win;
static int        g_last_click_win;
static uint32_t   g_last_click_tick;
static int16_t    g_last_click_x;
static int16_t    g_last_click_y;
static int        g_focus_only_win;

static int        g_redraw_queued;
static int        g_redraw_live;
static int        g_frame_depth;
static int        g_sys_snap_ok;
static uint16_t   g_busy_pid;
static int        g_busy_depth;
static uint32_t   g_busy_flags;
static int        g_busy_box_shown;
static int        g_busy_snap_owned;
static uint32_t   g_busy_painted; /* windows drawn over the busy snapshot */
static gfx_rect_t g_busy_box_rect;
static gfx_rect_t g_busy_cancel_rect;
static int        g_busy_cancel;
static int        g_busy_progress;
static int        g_busy_progress_max;
static char       g_busy_msg[64];
static uint16_t   g_launch_wait_pid;
static volatile uint8_t g_launch_wait_phase;
static volatile uint8_t g_launch_timed_out;
static uint32_t   g_launch_deadline;
static uint16_t   g_auto_busy_ticks;
static uint8_t    g_auto_busy;
static int        g_dock_hide_on_max = 1;
static gfx_rect_t g_pieces[UI_PIECES_MAX];
static int        g_piece_n;
static int        g_piece_i;
static int        g_draw_win;
static int        g_draw_preserve;
#define UI_CHROME_SAVE_MAX 8
typedef struct {
    uint8_t   *buf;
    gfx_rect_t r;
} chrome_save_t;
static chrome_save_t g_chrome_save[UI_CHROME_SAVE_MAX];
static int           g_chrome_save_n;

static ui_win_t *win_get(int id);
static void drag_erase_outline(void);
static void post_redraw(void);
static void blank_cursor_sync(void);
static void win_content_screen(const ui_win_t *w, gfx_rect_t *out);
static void win_view_screen(const ui_win_t *w, gfx_rect_t *out);
static void expose_screen_rect(const gfx_rect_t *r);
static void redraw_title_only(int win);
static void win_paint_chrome_now(int win);
static void toast_paint_locked(void);
static void damage_win(ui_win_t *w);
static void busy_repaint_lost(void);
static ui_win_menus_t *win_menus(const ui_win_t *w);
static int  win_menu_h(const ui_win_t *w);
static int  win_menu_collapsible(const ui_win_t *w);
static void menu_close(void);
static void menu_draw_pane(int depth);
static int  menu_handle_mouse(int16_t x, int16_t y, uint16_t buttons, int moved, int btn_changed);
static int  menu_handle_key(uint16_t key, int up);
static int  menu_try_accel(uint16_t key, uint16_t mods);
static void menu_free_win(int win);
static int  menu_show_internal(int win, int visible);
static void post_content_resize(int win);
static void win_apply_create_state(int win);

static uint8_t layer_for_type(uint16_t type)
{
    switch (type) {
    case UI_WIN_DESKTOP:    return UI_LAYER_DESKTOP;
    case UI_WIN_DOCUMENT:
    case UI_WIN_SETTINGS:   return UI_LAYER_NORMAL;
    case UI_WIN_PALETTE:    return UI_LAYER_PALETTE;
    case UI_WIN_MODAL:      return UI_LAYER_MODAL;
    case UI_WIN_PANEL:      return UI_LAYER_PANEL;
    case UI_WIN_POPUP:      return UI_LAYER_POPUP;
    case UI_WIN_TOAST:
    case UI_WIN_OVERLAY:    return UI_LAYER_OVERLAY;
    case UI_WIN_FULLSCREEN: return UI_LAYER_NORMAL;
    case UI_WIN_SYS_MODAL:  return UI_LAYER_SYS_MODAL;
    case UI_WIN_TOOLTIP:    return UI_LAYER_TOOLTIP;
    default:                return UI_LAYER_NORMAL;
    }
}

static uint32_t default_flags_for_type(uint16_t type)
{
    switch (type) {
    case UI_WIN_DOCUMENT:
        return UI_WF_TITLEBAR | UI_WF_CLOSE_BTN | UI_WF_MIN_BTN |
               UI_WF_MAX_BTN | UI_WF_RESIZABLE |
               UI_WF_MOVABLE | UI_WF_BORDER | UI_WF_SHADOW;
    case UI_WIN_SETTINGS:
        return UI_WF_TITLEBAR | UI_WF_CLOSE_BTN | UI_WF_MIN_BTN |
               UI_WF_MOVABLE | UI_WF_BORDER | UI_WF_SHADOW;
    case UI_WIN_MODAL:
        return UI_WF_TITLEBAR | UI_WF_CLOSE_BTN | UI_WF_MOVABLE |
               UI_WF_BORDER | UI_WF_DOUBLE_BORDER | UI_WF_SHADOW |
               UI_WF_MODAL | UI_WF_CRITICAL;
    case UI_WIN_SYS_MODAL:
        return UI_WF_TITLEBAR | UI_WF_CLOSE_BTN | UI_WF_MOVABLE |
               UI_WF_BORDER | UI_WF_DOUBLE_BORDER | UI_WF_SHADOW |
               UI_WF_MODAL | UI_WF_SYS_CRITICAL | UI_WF_CONFINED;
    case UI_WIN_PALETTE:
        return UI_WF_TITLEBAR | UI_WF_SLIM_TITLE | UI_WF_CLOSE_BTN |
               UI_WF_MOVABLE | UI_WF_BORDER | UI_WF_SHADOW | UI_WF_NO_ACTIVATE;
    case UI_WIN_POPUP:
        return UI_WF_BORDER | UI_WF_SHADOW | UI_WF_NO_ACTIVATE |
               UI_WF_DISMISS_OUTSIDE | UI_WF_CONFINED;
    case UI_WIN_TOOLTIP:
        return UI_WF_BORDER | UI_WF_NO_ACTIVATE | UI_WF_CLICK_THROUGH |
               UI_WF_NO_MARGIN | UI_WF_CONFINED;
    case UI_WIN_TOAST:
        return UI_WF_CLOSE_BTN | UI_WF_BORDER | UI_WF_SHADOW |
               UI_WF_NO_ACTIVATE | UI_WF_NO_MARGIN | UI_WF_CONFINED;
    case UI_WIN_OVERLAY:
        return UI_WF_BORDER | UI_WF_DOUBLE_BORDER | UI_WF_SHADOW |
               UI_WF_DISMISS_OUTSIDE | UI_WF_CONFINED;
    case UI_WIN_FULLSCREEN:
        return UI_WF_NO_MARGIN;
    case UI_WIN_DESKTOP:
        return UI_WF_NO_ACTIVATE | UI_WF_NO_MARGIN;
    case UI_WIN_PANEL:
        return UI_WF_BORDER | UI_WF_NO_ACTIVATE | UI_WF_NO_MARGIN;
    default:
        return UI_WF_TITLEBAR | UI_WF_CLOSE_BTN | UI_WF_MOVABLE |
               UI_WF_BORDER | UI_WF_SHADOW;
    }
}

/* 14px title height: original palette slim chrome, or theme thin titlebars. */
static int title_flags_short(uint32_t flags)
{
    if (!(flags & UI_WF_TITLEBAR))
        return 0;
    return ((flags & UI_WF_SLIM_TITLE) != 0) || g_thin_title;
}

/* Original palette slim chrome: slim pattern, body font, 8px buttons. */
static int title_flags_palette_slim(uint32_t flags)
{
    if (!(flags & UI_WF_TITLEBAR))
        return 0;
    return (flags & UI_WF_SLIM_TITLE) != 0;
}

static int win_uses_short_title(const ui_win_t *w)
{
    return w ? title_flags_short(w->flags) : 0;
}

static int win_uses_palette_slim(const ui_win_t *w)
{
    return w ? title_flags_palette_slim(w->flags) : 0;
}

static int win_title_h(const ui_win_t *w)
{
    if (!(w->flags & UI_WF_TITLEBAR))
        return 0;
    return win_uses_short_title(w) ? UI_SLIM_TITLE_H : UI_TITLE_H;
}

static int win_border_w(const ui_win_t *w)
{
    if (w->flags & UI_WF_DOUBLE_BORDER)
        return UI_BORDER + 2;
    if (w->flags & UI_WF_BORDER)
        return UI_BORDER;
    return 0;
}

static int win_menu_visible(const ui_win_t *w);

/* A normal window being fullscreen (not its shaded title-bar state). */
static int win_is_fs_active(const ui_win_t *w)
{
    return w && w->fullscreen && !w->shaded;
}

static int win_can_fullscreen(const ui_win_t *w)
{
    uint32_t flags;

    if (!w || w->type != UI_WIN_DOCUMENT)
        return 0;
    flags = w->fullscreen ? w->fs_saved_flags : w->flags;
    if (flags & UI_WF_MODAL)
        return 0;
    return (flags & UI_WF_FULLSCREEN_BTN) != 0;
}

static int win_fs_overlay_on(const ui_win_t *w)
{
    return win_is_fs_active(w) && w->fs_chrome_hover;
}

static void win_fs_band(int *x, int *bw)
{
    fb_info_t *fb = gfx_fb();
    int width = fb ? (int)fb->width : 512;
    int band = width * 30 / 100 + 32;
    if (band < 1)
        band = 1;
    if (band > width)
        band = width;
    if (bw)
        *bw = band;
    if (x)
        *x = (width - band) / 2;
}

static uint32_t win_chrome_flags(const ui_win_t *w)
{
    if (!w)
        return 0;
    if (win_fs_overlay_on(w))
        return w->fs_saved_flags;
    return w->flags;
}

static int win_chrome_uses_palette_slim(const ui_win_t *w)
{
    return title_flags_palette_slim(win_chrome_flags(w));
}

static int win_chrome_title_h(const ui_win_t *w)
{
    uint32_t flags = win_chrome_flags(w);
    if (!(flags & UI_WF_TITLEBAR))
        return 0;
    return title_flags_short(flags) ? UI_SLIM_TITLE_H : UI_TITLE_H;
}

static int win_fs_overlay_title_h(const ui_win_t *w)
{
    if (w && title_flags_short(w->fs_saved_flags))
        return UI_SLIM_TITLE_H;
    return g_thin_title ? UI_SLIM_TITLE_H : UI_TITLE_H;
}

static void win_fs_overlay_rect(const ui_win_t *w, gfx_rect_t *out)
{
    int x, bw;
    int h = win_fs_overlay_title_h(w);
    win_fs_band(&x, &bw);
    if (w && win_menu_visible(w))
        h += UI_MENU_H + 1;
    out->x = (int16_t)x;
    out->y = 0;
    out->w = (int16_t)bw;
    out->h = (int16_t)h;
}

static int win_fs_hot_zone(int16_t x, int16_t y)
{
    int bx, bw;
    win_fs_band(&bx, &bw);
    return y <= 2 && x >= bx && x < bx + bw;
}

static int win_fs_overlay_hit(const ui_win_t *w, int16_t x, int16_t y)
{
    gfx_rect_t r;
    if (!win_fs_overlay_on(w))
        return 0;
    win_fs_overlay_rect(w, &r);
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

static void win_chrome_frame(const ui_win_t *w, int *x, int *y, int *fw)
{
    if (win_fs_overlay_on(w)) {
        int bx, bw;
        win_fs_band(&bx, &bw);
        if (x) *x = bx;
        if (y) *y = 0;
        if (fw) *fw = bw;
        return;
    }
    if (x) *x = w ? w->x : 0;
    if (y) *y = w ? w->y : 0;
    if (fw) *fw = w ? w->w : 0;
}

static int ui_slot_of_pid(uint16_t pid)
{
    int i;
    for (i = 0; i < PROC_MAX; i++) {
        proc_t *p = proc_get(i);
        if (p && p->state != PROC_UNUSED && p->pid == pid)
            return i;
    }
    return -1;
}

static ui_client_t *ui_client_pid(uint16_t pid)
{
    int s = ui_slot_of_pid(pid);
    if (s < 0)
        return NULL;
    return &g_cli[s];
}

static ui_client_t *ui_client_cur(void)
{
    proc_t *cur = proc_current();
    proc_t *base;
    int slot;
    if (!cur)
        return NULL;
    base = proc_get(0);
    slot = (int)(cur - base);
    if (slot < 0 || slot >= PROC_MAX)
        return NULL;
    return &g_cli[slot];
}

static uint16_t ev_target_pid(const ui_event_t *ev)
{
    ui_win_t *w;
    if (ev->win) {
        w = win_get(ev->win);
        if (w)
            return w->pid;
    }
    return g_owner;
}

static int any_redraw_queued(void)
{
    int i;
    for (i = 0; i < PROC_MAX; i++) {
        if (g_cli[i].attached && g_cli[i].redraw_queued)
            return 1;
    }
    return 0;
}

static void ui_wake_client(ui_client_t *c)
{
    if (c && c->waiting) {
        c->waiting = 0;
        proc_wake(c->pid);
    }
}

void ui_wake_waiters(void)
{
    int i;
    for (i = 0; i < PROC_MAX; i++) {
        if (g_cli[i].attached && g_cli[i].waiting)
            ui_wake_client(&g_cli[i]);
    }
}

static int ui_client_has_work(ui_client_t *c)
{
    if (!c || !c->attached)
        return 0;
    return c->count > 0 || c->redraw_queued;
}

void ui_wake_ready_waiters(void)
{
    int i;
    int keys = kbd_gui_pending();
    for (i = 0; i < PROC_MAX; i++) {
        ui_client_t *c = &g_cli[i];
        if (!c->attached || !c->waiting)
            continue;
        if (keys || ui_client_has_work(c))
            ui_wake_client(c);
    }
}

void ui_gui_lock(void)
{
    proc_t *cur = proc_current();
    uint16_t pid = cur ? cur->pid : 0;

    for (;;) {
        uint16_t sr = irq_save();
        if (g_gui_lock_depth == 0 || g_gui_lock_pid == pid) {
            g_gui_lock_pid = pid;
            g_gui_lock_depth++;
            irq_restore(sr);
            return;
        }
        irq_restore(sr);
        proc_yield();
    }
}

void ui_gui_unlock(void)
{
    if (g_gui_lock_depth <= 0)
        return;
    g_gui_lock_depth--;
    if (g_gui_lock_depth == 0)
        g_gui_lock_pid = 0;
}

int ui_gui_defer_mouse(void)
{
    /* VBL can interrupt a locked draw on the same process. Keep mouse
     * deltas pending until the pump path runs with a stable clip/origin. */
    return g_active && g_gui_lock_depth > 0 && !g_in_pump;
}

static void ui_gui_drop_pid(uint16_t pid)
{
    if (g_gui_lock_pid != pid || g_gui_lock_depth <= 0)
        return;
    while (g_gui_lock_depth > 0)
        ui_gui_unlock();
}

static void ui_raise_gui_prio(uint16_t pid)
{
    int i;
    for (i = 0; i < PROC_MAX; i++) {
        proc_t *p = proc_get(i);
        if (p && p->state != PROC_UNUSED && p->pid == pid &&
            p->priority < PRIO_NORMAL)
            p->priority = PRIO_NORMAL;
    }
}

static void ev_push_client(ui_client_t *c, const ui_event_t *ev)
{
    uint16_t sr;
    ui_event_t stamped;

    if (!c || !c->attached)
        return;
    stamped = *ev;
    stamped.mods = kbd_mods();
    sr = irq_save();

    if (c->count > 0 &&
        (stamped.type == UI_EV_MOUSE_MOVE || stamped.type == UI_EV_RESIZE)) {
        uint8_t last = (uint8_t)((c->head + UI_EV_QDEPTH - 1U) % UI_EV_QDEPTH);
        if (c->q[last].type == stamped.type && c->q[last].win == stamped.win &&
            (stamped.type != UI_EV_MOUSE_MOVE || c->q[last].buttons == stamped.buttons)) {
            c->q[last] = stamped;
            irq_restore(sr);
            ui_wake_client(c);
            return;
        }
    }

    if (c->count >= UI_EV_QDEPTH) {
        if (c->q[c->tail].type == UI_EV_MOUSE_MOVE) {
            c->tail = (uint8_t)((c->tail + 1U) % UI_EV_QDEPTH);
            c->count--;
        } else {
            irq_restore(sr);
            return;
        }
    }
    c->q[c->head] = stamped;
    c->head = (uint8_t)((c->head + 1U) % UI_EV_QDEPTH);
    c->count++;
    irq_restore(sr);
    ui_wake_client(c);
}

static void ev_push(const ui_event_t *ev)
{
    ev_push_client(ui_client_pid(ev_target_pid(ev)), ev);
}

static void ev_pop_commit(ui_client_t *c, const ui_event_t *ev)
{
    c->widget_fast = 0;
    if (ev->type == UI_EV_REDRAW) {
        c->redraw_queued = 0;
        c->redraw_live = 1;
        g_redraw_queued = any_redraw_queued();
        g_redraw_live = 1;
    } else {
        c->redraw_live = 0;
        g_redraw_live = 0;
    }
}

static int ev_pop(ui_event_t *out)
{
    ui_client_t *c = ui_client_cur();
    uint16_t sr;

    if (!c)
        return 0;
    sr = irq_save();
    if (c->count == 0) {
        irq_restore(sr);
        return 0;
    }
    *out = c->q[c->tail];
    c->tail = (uint8_t)((c->tail + 1U) % UI_EV_QDEPTH);
    c->count--;
    irq_restore(sr);
    ev_pop_commit(c, out);
    return 1;
}

static int ev_matches_win(const ui_event_t *ev, int win)
{
    /* REDRAW is process-wide (ev.win == 0); every window may repaint. */
    return ev->type == UI_EV_REDRAW || ev->win == (uint16_t)win;
}

static int ev_has_for(ui_client_t *c, int win)
{
    int i;

    if (!c)
        return 0;
    if (win <= 0)
        return c->count > 0;
    for (i = 0; i < (int)c->count; i++) {
        uint8_t pos = (uint8_t)((c->tail + i) % UI_EV_QDEPTH);
        if (ev_matches_win(&c->q[pos], win))
            return 1;
    }
    return 0;
}

/* Pop the first event addressed to win (or a process-wide REDRAW), leaving
 * events for other windows of this process queued for the main loop. */
static int ev_pop_for(int win, ui_event_t *out)
{
    ui_client_t *c = ui_client_cur();
    uint16_t sr;
    int i, idx = -1;

    if (!c)
        return 0;
    sr = irq_save();
    for (i = 0; i < (int)c->count; i++) {
        uint8_t pos = (uint8_t)((c->tail + i) % UI_EV_QDEPTH);
        if (ev_matches_win(&c->q[pos], win)) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        irq_restore(sr);
        return 0;
    }
    *out = c->q[(uint8_t)((c->tail + idx) % UI_EV_QDEPTH)];
    for (i = idx; i + 1 < (int)c->count; i++) {
        uint8_t dst = (uint8_t)((c->tail + i) % UI_EV_QDEPTH);
        uint8_t src = (uint8_t)((c->tail + i + 1) % UI_EV_QDEPTH);
        c->q[dst] = c->q[src];
    }
    c->count--;
    c->head = (uint8_t)((c->head + UI_EV_QDEPTH - 1U) % UI_EV_QDEPTH);
    irq_restore(sr);
    ev_pop_commit(c, out);
    return 1;
}

static int ev_pop_wait(int win, ui_event_t *out)
{
    if (win > 0)
        return ev_pop_for(win, out);
    return ev_pop(out);
}

static ui_win_t *win_get(int id)
{
    if (id < 1 || id > UI_WIN_MAX)
        return NULL;
    if (!g_wins[id - 1].used)
        return NULL;
    return &g_wins[id - 1];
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

/* Insert slot at the top of its z-order layer */
static void order_insert_layer(int slot)
{
    uint8_t layer = g_wins[slot].layer;
    int pos = 0;
    int i;

    order_remove(slot);
    if (g_order_n >= UI_WIN_MAX)
        return;
    while (pos < (int)g_order_n && g_wins[g_order[pos]].layer <= layer)
        pos++;
    for (i = (int)g_order_n; i > pos; i--)
        g_order[i] = g_order[i - 1];
    g_order[pos] = (uint8_t)slot;
    g_order_n++;
}

static int win_is_top_of_layer(int win)
{
    ui_win_t *w = win_get(win);
    int i;
    if (!w)
        return 0;
    for (i = (int)g_order_n - 1; i >= 0; i--) {
        if (g_wins[g_order[i]].layer == w->layer)
            return g_order[i] == (uint8_t)(win - 1);
    }
    return 0;
}

static int top_sys_critical_win(void)
{
    int i;
    for (i = (int)g_order_n - 1; i >= 0; i--) {
        ui_win_t *w = &g_wins[g_order[i]];
        if (w->used && !w->minimized && (w->flags & UI_WF_SYS_CRITICAL))
            return (int)g_order[i] + 1;
    }
    return 0;
}

static int find_critical_child(int parent_win)
{
    int i;
    if (parent_win <= 0)
        return 0;
    for (i = (int)g_order_n - 1; i >= 0; i--) {
        ui_win_t *w = &g_wins[g_order[i]];
        if (w->used && !w->minimized &&
            w->parent == (uint16_t)parent_win &&
            (w->flags & (UI_WF_CRITICAL | UI_WF_MODAL)))
            return (int)g_order[i] + 1;
    }
    return 0;
}

static int win_is_dimmed(int win)
{
    int sys = top_sys_critical_win();
    if (g_busy_box_shown && g_busy_snap_owned)
        return 1;
    if (sys) {
        ui_win_t *sw = win_get(sys);
        ui_win_t *w = win_get(win);
        if (!w || win == sys)
            return 0;
        if (sw && w->layer > sw->layer)
            return 0;
        return 1;
    }
    return find_critical_child(win) != 0;
}

static int top_modal_win(void)
{
    int i;
    for (i = (int)g_order_n - 1; i >= 0; i--) {
        ui_win_t *w = &g_wins[g_order[i]];
        if (w->used && !w->minimized && (w->flags & UI_WF_MODAL) &&
            !(w->flags & UI_WF_SYS_CRITICAL) && w->parent == 0)
            return (int)g_order[i] + 1;
    }
    return 0;
}

static int top_dismiss_win(void)
{
    int i;
    for (i = (int)g_order_n - 1; i >= 0; i--) {
        ui_win_t *w = &g_wins[g_order[i]];
        if (w->used && !w->minimized && (w->flags & UI_WF_DISMISS_OUTSIDE))
            return (int)g_order[i] + 1;
    }
    return 0;
}

static int win_z_index(int win)
{
    int i;
    if (win <= 0)
        return -1;
    for (i = 0; i < (int)g_order_n; i++) {
        if ((int)g_order[i] + 1 == win)
            return i;
    }
    return -1;
}

static int hit_win(int16_t x, int16_t y)
{
    int i;
    for (i = (int)g_order_n - 1; i >= 0; i--) {
        ui_win_t *w = &g_wins[g_order[i]];
        if (!w->used || w->minimized)
            continue;
        if (w->flags & UI_WF_CLICK_THROUGH)
            continue;
        if (x >= w->x && y >= w->y && x < w->x + w->w && y < w->y + w->h)
            return (int)g_order[i] + 1;
    }
    return 0;
}

static ui_win_menus_t *win_menus(const ui_win_t *w)
{
    int slot;
    if (!w)
        return NULL;
    slot = (int)(w - g_wins);
    if (slot < 0 || slot >= UI_WIN_MAX)
        return NULL;
    return g_menus[slot];
}

static int menu_store_close_only(const ui_win_menus_t *m)
{
    int i;
    int closes = 0;

    if (!m || m->nmenus != 1)
        return 0;
    if (kstrcmp(m->menus[0].title, "File") != 0)
        return 0;
    for (i = 0; i < (int)m->menus[0].nitems; i++) {
        const ui_mi_store_t *it = &m->menus[0].items[i];
        if (it->flags & UI_MI_SEPARATOR)
            continue;
        if (it->nsub || (it->flags & UI_MI_SUBMENU))
            return 0;
        if (kstrcmp(it->label, "Close") != 0)
            return 0;
        closes++;
    }
    return closes == 1;
}

static int win_menu_collapsible(const ui_win_t *w)
{
    ui_win_menus_t *m = win_menus(w);
    return m && m->nmenus > 0 && !(m->flags & UI_MENU_FIXED) &&
           !menu_store_close_only(m);
}

static int win_menu_visible(const ui_win_t *w)
{
    ui_win_menus_t *m = win_menus(w);
    if (win_is_fs_active(w) && !w->fs_chrome_hover)
        return 0;
    return m && m->nmenus > 0 && m->visible && !w->shaded && !w->minimized &&
           !menu_store_close_only(m);
}

static int win_menu_y(const ui_win_t *w)
{
    int bw = win_border_w(w);
    int th = win_title_h(w);
    if (win_fs_overlay_on(w))
        return win_fs_overlay_title_h(w) + 1;
    return (th > 0) ? (w->y + bw + th + 1) : (w->y + bw);
}

static int win_menu_origin_x(const ui_win_t *w)
{
    int fx, fy, fw;
    (void)fy;
    (void)fw;
    if (win_fs_overlay_on(w)) {
        win_chrome_frame(w, &fx, &fy, &fw);
        return fx + UI_TITLE_PAD_X;
    }
    return w->x + win_border_w(w) + UI_TITLE_PAD_X;
}

static int win_menu_h(const ui_win_t *w)
{
    if (w && w->fullscreen)
        return 0;
    return win_menu_visible(w) ? UI_MENU_H : 0;
}

static int win_has_btn(const ui_win_t *w, int btn)
{
    uint32_t flags = win_chrome_flags(w);
    int th = win_chrome_title_h(w);
    switch (btn) {
    case BTN_CLOSE: return (flags & UI_WF_CLOSE_BTN) != 0;
    case BTN_MIN:   return th > 0 && (flags & UI_WF_MIN_BTN) != 0;
    case BTN_MAX:   return th > 0 && (flags & UI_WF_MAX_BTN) != 0;
    case BTN_FULLSCREEN: return th > 0 && win_can_fullscreen(w);
    case BTN_SHADE:    return th > 0 && (flags & UI_WF_SHADE_BTN) != 0;
    case BTN_MENU:     return th > 0 && win_menu_collapsible(w);
    case BTN_SETTINGS: return th > 0 && (flags & UI_WF_SETTINGS_BTN) != 0;
    default:           return 0;
    }
}

/* Single unified title-bar button layout:
 * Left side (L->R):  Close, Minimize, Maximize, Fullscreen
 * Right side (L->R): Minimize, Maximize, Fullscreen, Close */
static void title_btn_rect(const ui_win_t *w, int btn, gfx_rect_t *out)
{
    static const int order_left[5]  = { BTN_CLOSE, BTN_MIN, BTN_MAX, BTN_FULLSCREEN, BTN_SHADE };
    static const int order_right[5] = { BTN_CLOSE, BTN_FULLSCREEN, BTN_MAX, BTN_MIN, BTN_SHADE };
    uint32_t flags = win_chrome_flags(w);
    int th = win_chrome_title_h(w);
    int bw = win_fs_overlay_on(w) ? 0 : win_border_w(w);
    int fx, fy, fw;
    int sz;
    int by;
    int pos;
    int i;

    out->x = out->y = out->w = out->h = 0;
    if (!win_has_btn(w, btn))
        return;

    win_chrome_frame(w, &fx, &fy, &fw);

    if (th > 0) {
        sz = title_flags_palette_slim(flags) ? UI_SLIM_BTN_SIZE : UI_CLOSE_SIZE;
        by = fy + bw + (th - sz) / 2;
    } else if (w->type == UI_WIN_TOAST && btn == BTN_CLOSE) {
        /* Compact notifications put their close button at the top-right. */
        sz = UI_SLIM_BTN_SIZE + 1;
        out->x = (int16_t)(fx + fw - bw - 4 - sz);
        out->y = (int16_t)(fy + bw + 4);
        out->w = (int16_t)sz;
        out->h = (int16_t)sz;
        return;
    } else {
        sz = UI_SLIM_BTN_SIZE + 1;
        by = fy + bw + UI_CLOSE_INSET;
    }

    /* Menu toggle always sits on the outside (closest to the edge, opposite Close/Min/Max).
     * Settings cog sits immediately inside the menu toggle (or at the edge if no menu toggle). */
    if (btn == BTN_MENU || btn == BTN_SETTINGS) {
        int has_menu = win_has_btn(w, BTN_MENU);
        int inner_off = (btn == BTN_SETTINGS && has_menu) ? (sz + UI_BTN_GAP) : 0;
        if (g_title_btn_side == UI_TITLE_BTNS_RIGHT)
            pos = fx + bw + UI_CLOSE_INSET + inner_off;
        else
            pos = fx + fw - bw - UI_CLOSE_INSET - sz - inner_off;
        out->x = (int16_t)pos;
        out->y = (int16_t)by;
        out->w = (int16_t)sz;
        out->h = (int16_t)sz;
        return;
    }

    if (g_title_btn_side == UI_TITLE_BTNS_RIGHT) {
        pos = fx + fw - bw - UI_CLOSE_INSET;
        for (i = 0; i < 5; i++) {
            if (!win_has_btn(w, order_right[i]))
                continue;
            pos -= sz;
            if (order_right[i] == btn) {
                out->x = (int16_t)pos;
                out->y = (int16_t)by;
                out->w = (int16_t)sz;
                out->h = (int16_t)sz;
                return;
            }
            pos -= UI_BTN_GAP;
        }
    } else {
        pos = fx + bw + UI_CLOSE_INSET;
        for (i = 0; i < 5; i++) {
            if (!win_has_btn(w, order_left[i]))
                continue;
            if (order_left[i] == btn) {
                out->x = (int16_t)pos;
                out->y = (int16_t)by;
                out->w = (int16_t)sz;
                out->h = (int16_t)sz;
                return;
            }
            pos += sz + UI_BTN_GAP;
        }
    }
}

static int title_btn_strip_width(const ui_win_t *w)
{
    static const int order[5] = { BTN_CLOSE, BTN_MIN, BTN_MAX, BTN_FULLSCREEN, BTN_SHADE };
    uint32_t flags = win_chrome_flags(w);
    int th = win_chrome_title_h(w);
    int sz = (th > 0 && title_flags_palette_slim(flags)) ? UI_SLIM_BTN_SIZE : UI_CLOSE_SIZE;
    int count = 0;
    int i;
    for (i = 0; i < 5; i++) {
        if (win_has_btn(w, order[i]))
            count++;
    }
    if (count == 0)
        return 0;
    return UI_CLOSE_INSET + count * sz + (count - 1) * UI_BTN_GAP;
}

static int hit_title_btn(const ui_win_t *w, int16_t x, int16_t y)
{
    static const int btns[7] = { BTN_CLOSE, BTN_MAX, BTN_FULLSCREEN, BTN_MIN, BTN_SHADE, BTN_MENU, BTN_SETTINGS };
    int i;
    for (i = 0; i < 7; i++) {
        gfx_rect_t r;
        title_btn_rect(w, btns[i], &r);
        if (r.w > 0 && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h)
            return btns[i];
    }
    return BTN_NONE;
}

static bool hit_title(const ui_win_t *w, int16_t x, int16_t y)
{
    int th = win_chrome_title_h(w);
    int bw = win_fs_overlay_on(w) ? 0 : win_border_w(w);
    int fx, fy, fw;
    if (th <= 0)
        return false;
    win_chrome_frame(w, &fx, &fy, &fw);
    return x >= fx && x < fx + fw &&
           y >= fy && y < fy + bw + th;
}

#define RSZ_L 1
#define RSZ_R 2
#define RSZ_T 4
#define RSZ_B 8
#define RSZ_EDGE 4

static int hit_resize(const ui_win_t *w, int16_t x, int16_t y)
{
    int edges = 0;
    if (!w || !(w->flags & UI_WF_RESIZABLE) || w->shaded)
        return 0;
    if (x < w->x || y < w->y || x >= w->x + w->w || y >= w->y + w->h)
        return 0;
    if (x < w->x + RSZ_EDGE)
        edges |= RSZ_L;
    if (x >= w->x + w->w - RSZ_EDGE)
        edges |= RSZ_R;
    if (y < w->y + RSZ_EDGE)
        edges |= RSZ_T;
    if (y >= w->y + w->h - RSZ_EDGE)
        edges |= RSZ_B;
    return edges;
}

static int resize_cursor_for_edges(int edges)
{
    int horiz = (edges & (RSZ_L | RSZ_R)) != 0;
    int vert = (edges & (RSZ_T | RSZ_B)) != 0;
    if (horiz && vert) {
        if (edges == (RSZ_L | RSZ_B) || edges == (RSZ_R | RSZ_T))
            return UI_CURSOR_RESIZE_D2;
        return UI_CURSOR_RESIZE_D;
    }
    if (horiz)
        return UI_CURSOR_RESIZE_H;
    if (vert)
        return UI_CURSOR_RESIZE_V;
    return UI_CURSOR_ARROW;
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

static void draw_chrome_btn(const ui_win_t *w, int win_id, int btn)
{
    gfx_rect_t r;
    title_btn_rect(w, btn, &r);
    if (r.w <= 0)
        return;

    gfx_fill_rect(r.x, r.y, r.w, r.h, GFX_PAT_WHITE);
    gfx_frame_rect(r.x, r.y, r.w, r.h);

    if (btn == BTN_MAX && r.w >= 7) {
        gfx_frame_rect(r.x + 2, r.y + 2, r.w - 4, r.h - 4);
    } else if (btn == BTN_FULLSCREEN && r.w >= 7) {
        /* Four corner marks: distinct from Maximize's inner square. */
        gfx_hline(r.x + 2, r.y + 2, 3);
        gfx_vline(r.x + 2, r.y + 2, 3);
        gfx_hline(r.x + r.w - 5, r.y + 2, 3);
        gfx_vline(r.x + r.w - 3, r.y + 2, 3);
        gfx_hline(r.x + 2, r.y + r.h - 3, 3);
        gfx_vline(r.x + 2, r.y + r.h - 5, 3);
        gfx_hline(r.x + r.w - 5, r.y + r.h - 3, 3);
        gfx_vline(r.x + r.w - 3, r.y + r.h - 5, 3);
    } else if (btn == BTN_MIN && r.w >= 7) {
        gfx_hline(r.x + 2, r.y + r.h - 3, r.w - 4);
    } else if (btn == BTN_SHADE && r.w >= 7) {
        gfx_hline(r.x + 2, r.y + 2, r.w - 4);
        gfx_hline(r.x + 2, r.y + 4, r.w - 4);
    } else if (btn == BTN_MENU && r.w >= 7) {
        int cx = r.x + r.w / 2;
        int cy = r.y + r.h / 2;
        ui_win_menus_t *m = win_menus(w);
        int shown = m && m->visible;
        if (shown) {
            /* Up arrow: strip is visible, click to hide */
            gfx_hline(cx - 1, cy - 2, 3);
            gfx_hline(cx - 2, cy - 1, 5);
            gfx_hline(cx - 3, cy, 7);
        } else {
            /* Down arrow: strip is hidden, click to show */
            gfx_hline(cx - 3, cy - 1, 7);
            gfx_hline(cx - 2, cy, 5);
            gfx_hline(cx - 1, cy + 1, 3);
        }
    } else if (btn == BTN_SETTINGS && r.w >= 7) {
        /* 7x7 8-tooth gear cog wheel with hollow center hub */
        int cx = r.x + r.w / 2;
        int cy = r.y + r.h / 2;
        gfx_hline(cx, cy - 3, 1);
        gfx_hline(cx - 2, cy - 2, 1);
        gfx_hline(cx, cy - 2, 1);
        gfx_hline(cx + 2, cy - 2, 1);
        gfx_hline(cx - 1, cy - 1, 3);
        gfx_hline(cx - 3, cy, 3);
        gfx_hline(cx + 1, cy, 3);
        gfx_hline(cx - 1, cy + 1, 3);
        gfx_hline(cx - 2, cy + 2, 1);
        gfx_hline(cx, cy + 2, 1);
        gfx_hline(cx + 2, cy + 2, 1);
        gfx_hline(cx, cy + 3, 1);
    } else if (btn == BTN_CLOSE && win_chrome_title_h(w) <= 0 && r.w >= 7) {
        if (w->type == UI_WIN_TOAST) {
            int i;
            int x0 = r.x + 2;
            int y0 = r.y + 2;
            int x1 = r.x + r.w - 3;
            for (i = 0; i <= r.w - 5; i++) {
                gfx_hline(x0 + i, y0 + i, 1);
                gfx_hline(x1 - i, y0 + i, 1);
            }
        } else {
            /* Dash mark for other titlebar-less close buttons. */
            gfx_hline(r.x + 2, r.y + r.h / 2, r.w - 4);
        }
    }

    if (g_armed_win == win_id && g_armed_btn == btn)
        gfx_invert_rect(r.x, r.y, r.w, r.h);
}

static void draw_fs_overlay(const ui_win_t *w, int win_id)
{
    int fx, fy, fw;
    int th = win_fs_overlay_title_h(w);
    int slim = win_chrome_uses_palette_slim(w);
    int btn_sz = slim ? UI_SLIM_BTN_SIZE : UI_CLOSE_SIZE;
    int saved_font;
    int font_h;
    int text_y;
    int left_x;
    int right_x;
    int avail;
    int title_w;
    int text_x;
    int strip_w;
    int menu_btn;
    int set_btn;
    int opp_count;
    int opp_w;
    char clipped[UI_TITLE_MAX + 1];

    if (!win_fs_overlay_on(w))
        return;

    win_chrome_frame(w, &fx, &fy, &fw);
    if (slim)
        fill_pat_or_id(fx, fy, fw, th, g_theme_pats.slim_title_pat,
                       g_theme_pats.slim_title_custom);
    else
        gfx_fill_rect(fx, fy, fw, th, GFX_PAT_WHITE);
    gfx_frame_rect(fx, fy, fw, th);

    saved_font = gfx_get_font();
    gfx_set_font(slim ? ui_theme_font_body() : ui_theme_font_chrome());
    font_h = gfx_font_height();
    text_y = fy + (th - 1 - font_h) / 2;
    left_x = fx + UI_TITLE_PAD_X;
    right_x = fx + fw - UI_TITLE_PAD_X;
    strip_w = title_btn_strip_width(w);
    menu_btn = win_has_btn(w, BTN_MENU);
    set_btn = win_has_btn(w, BTN_SETTINGS);
    opp_count = (menu_btn ? 1 : 0) + (set_btn ? 1 : 0);
    opp_w = opp_count > 0 ? (UI_CLOSE_INSET + opp_count * btn_sz + (opp_count - 1) * UI_BTN_GAP) : 0;

    if (strip_w > 0) {
        if (g_title_btn_side == UI_TITLE_BTNS_RIGHT)
            right_x = fx + fw - strip_w - UI_TITLE_PAD_X;
        else
            left_x = fx + strip_w + UI_TITLE_PAD_X;
    }
    if (opp_w > 0) {
        if (g_title_btn_side == UI_TITLE_BTNS_RIGHT)
            left_x = fx + opp_w + UI_TITLE_PAD_X;
        else
            right_x = fx + fw - opp_w - UI_TITLE_PAD_X;
    }

    avail = right_x - left_x;
    clip_title(w->title, clipped, avail);
    title_w = gfx_measure_text(clipped);
    text_x = fx + (fw - title_w) / 2;
    if (text_x < left_x)
        text_x = left_x;
    if (text_x + title_w > right_x)
        text_x = right_x - title_w;
    if (text_x < left_x)
        text_x = left_x;
    if (clipped[0])
        gfx_draw_text(text_x, text_y, clipped, 0);

    draw_chrome_btn(w, win_id, BTN_CLOSE);
    draw_chrome_btn(w, win_id, BTN_MAX);
    draw_chrome_btn(w, win_id, BTN_FULLSCREEN);
    draw_chrome_btn(w, win_id, BTN_MIN);
    draw_chrome_btn(w, win_id, BTN_SHADE);
    draw_chrome_btn(w, win_id, BTN_MENU);
    draw_chrome_btn(w, win_id, BTN_SETTINGS);

    if (win_menu_visible(w)) {
        ui_win_menus_t *menus = win_menus(w);
        int my = win_menu_y(w);
        int mx = win_menu_origin_x(w);
        int i;
        int mfont_h = gfx_font_height();
        int mtext_y = my + (UI_MENU_H - 1 - mfont_h) / 2;

        gfx_fill_rect(fx, my, fw, UI_MENU_H, GFX_PAT_WHITE);
        gfx_frame_rect(fx, my, fw, UI_MENU_H + 1);
        if (menus) {
            for (i = 0; i < (int)menus->nmenus; i++) {
                int tw = gfx_measure_text(menus->menus[i].title);
                int hot = (g_menu_open == 1 && g_menu_win == win_id && g_menu_idx == i);
                if (mx + tw > fx + fw - UI_TITLE_PAD_X)
                    break;
                if (hot) {
                    gfx_fill_rect(mx - 3, my + 1, tw + 6, UI_MENU_H - 2, GFX_PAT_BLACK);
                    gfx_draw_text(mx, mtext_y, menus->menus[i].title, 1);
                } else {
                    gfx_draw_text(mx, mtext_y, menus->menus[i].title, 0);
                }
                mx += tw + 12;
            }
        }
    }
    gfx_set_font(saved_font);
}

static void draw_window(const ui_win_t *w, int win_id, int fill_bg)
{
    int th = win_title_h(w);
    int bw = win_border_w(w);
    int is_active = (win_id == g_active_win);

    if (w->minimized)
        return;

    if (fill_bg && !(w->flags & UI_WF_HUD))
        fill_pat_or_id(w->x, w->y, w->w, w->h, w->bg_pat_id, w->bg_pat_custom);

    if (w->flags & UI_WF_BORDER)
        gfx_frame_rect(w->x, w->y, w->w, w->h);
    if ((w->flags & UI_WF_DOUBLE_BORDER) && w->w > 6 && w->h > 6)
        gfx_frame_rect(w->x + 2, w->y + 2, w->w - 4, w->h - 4);

    if (th > 0) {
        int saved_font = gfx_get_font();
        int title_y = w->y + bw;
        int font_h;
        int text_y;
        int left_x = w->x + bw + UI_TITLE_PAD_X;
        int right_x = w->x + w->w - bw - UI_TITLE_PAD_X;
        int avail;
        int title_w;
        int text_x;
        int strip_w = title_btn_strip_width(w);
        int menu_btn = win_has_btn(w, BTN_MENU);
        int set_btn = win_has_btn(w, BTN_SETTINGS);
        int slim = win_uses_palette_slim(w);
        int menu_sz = slim ? UI_SLIM_BTN_SIZE : UI_CLOSE_SIZE;
        int opp_count = (menu_btn ? 1 : 0) + (set_btn ? 1 : 0);
        int opp_w = opp_count > 0 ? (UI_CLOSE_INSET + opp_count * menu_sz + (opp_count - 1) * UI_BTN_GAP) : 0;
        char clipped[UI_TITLE_MAX + 1];

        gfx_set_font(slim ? ui_theme_font_body() : ui_theme_font_chrome());
        font_h = gfx_font_height();
        text_y = title_y + (th - 1 - font_h) / 2;

        uint32_t tpat_id;
        const gfx_pattern_t *tpat_custom = NULL;
        int title_inv = UI_TITLE_INVERT;

        if (slim) {
            tpat_id = g_theme_pats.slim_title_pat;
            tpat_custom = g_theme_pats.slim_title_custom;
        } else if (UI_TITLE_INVERT) {
            tpat_id = GFX_PAT_BLACK;
        } else if (!is_active) {
            if (w->title_inactive_custom) {
                tpat_id = GFX_PAT_WHITE;
                tpat_custom = w->title_inactive_custom;
            } else if (w->title_inactive_pat >= 0) {
                tpat_id = (uint32_t)w->title_inactive_pat;
            } else {
                tpat_id = g_theme_pats.inactive_title_pat;
                tpat_custom = g_theme_pats.inactive_title_custom;
            }
        } else {
            if (w->title_active_custom) {
                tpat_id = GFX_PAT_WHITE;
                tpat_custom = w->title_active_custom;
            } else if (w->title_active_pat >= 0) {
                tpat_id = (uint32_t)w->title_active_pat;
            } else {
                tpat_id = g_theme_pats.active_title_pat;
                tpat_custom = g_theme_pats.active_title_custom;
            }
        }
        if (!tpat_custom && tpat_id == GFX_PAT_BLACK)
            title_inv = 1;
        fill_pat_or_id(w->x + bw, title_y, w->w - 2 * bw, th, tpat_id, tpat_custom);

        if (!w->shaded)
            gfx_hline(w->x + bw, title_y + th, w->w - 2 * bw);

        if (strip_w > 0) {
            if (g_title_btn_side == UI_TITLE_BTNS_RIGHT)
                right_x = w->x + w->w - bw - strip_w - UI_TITLE_PAD_X;
            else
                left_x = w->x + bw + strip_w + UI_TITLE_PAD_X;
        }
        if (opp_w > 0) {
            if (g_title_btn_side == UI_TITLE_BTNS_RIGHT)
                left_x = w->x + bw + opp_w + UI_TITLE_PAD_X;
            else
                right_x = w->x + w->w - bw - opp_w - UI_TITLE_PAD_X;
        }

        avail = right_x - left_x;
        clip_title(w->title, clipped, avail);
        title_w = gfx_measure_text(clipped);
        text_x = w->x + (w->w - title_w) / 2;
        if (text_x < left_x)
            text_x = left_x;
        if (text_x + title_w > right_x)
            text_x = right_x - title_w;
        if (text_x < left_x)
            text_x = left_x;

        if (clipped[0]) {
            if ((tpat_custom || (tpat_id != GFX_PAT_WHITE && tpat_id != GFX_PAT_BLACK)) &&
                !slim && !title_inv)
                gfx_fill_rect(text_x - 3, title_y + 1, title_w + 6, th - 2, GFX_PAT_WHITE);
            if (!slim)
                gfx_draw_text(text_x, text_y, clipped, title_inv);
            else if (th >= font_h)
                gfx_draw_text(text_x, text_y, clipped, title_inv);
        }

        draw_chrome_btn(w, win_id, BTN_CLOSE);
        draw_chrome_btn(w, win_id, BTN_MAX);
        draw_chrome_btn(w, win_id, BTN_FULLSCREEN);
        draw_chrome_btn(w, win_id, BTN_MIN);
        draw_chrome_btn(w, win_id, BTN_SHADE);
        draw_chrome_btn(w, win_id, BTN_MENU);
        draw_chrome_btn(w, win_id, BTN_SETTINGS);

        if (!w->shaded && win_menu_visible(w)) {
            ui_win_menus_t *menus = win_menus(w);
            int my = win_menu_y(w);
            int mx = w->x + bw + UI_TITLE_PAD_X;
            int i;
            int font_h = gfx_font_height();
            int text_y = my + (UI_MENU_H - 1 - font_h) / 2;

            gfx_fill_rect(w->x + bw, my, w->w - 2 * bw, UI_MENU_H, GFX_PAT_WHITE);
            gfx_hline(w->x + bw, my + UI_MENU_H, w->w - 2 * bw);
            if (menus) {
                for (i = 0; i < (int)menus->nmenus; i++) {
                    int tw = gfx_measure_text(menus->menus[i].title);
                    int hot = (g_menu_open == 1 && g_menu_win == win_id && g_menu_idx == i);
                    if (hot) {
                        gfx_fill_rect(mx - 3, my + 1, tw + 6, UI_MENU_H - 2, GFX_PAT_BLACK);
                        gfx_draw_text(mx, text_y, menus->menus[i].title, 1);
                    } else {
                        gfx_draw_text(mx, text_y, menus->menus[i].title, 0);
                    }
                    mx += tw + 12;
                }
            }
        }
        gfx_set_font(saved_font);
    } else if (win_fs_overlay_on(w)) {
        draw_fs_overlay(w, win_id);
    } else if (w->flags & UI_WF_CLOSE_BTN) {
        draw_chrome_btn(w, win_id, BTN_CLOSE);
    }

    /* Classic 1-pixel drop shadow on right and bottom */
    if (w->flags & UI_WF_SHADOW) {
        gfx_vline(w->x + w->w, w->y + 2, w->h - 1);
        gfx_hline(w->x + 2, w->y + w->h, w->w - 1);
    }
}

static void redraw_all(void)
{
    int i;
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    if (boot_splash_active()) {
        fb_info_t *fb = gfx_fb();
        if (fb && fb->base)
            gfx_fill_rect(0, 0, fb->width, fb->height, GFX_PAT_GRAY);
    } else {
        gfx_clear(UI_DESK_PATTERN);
    }
    for (i = 0; i < (int)g_order_n; i++) {
        int slot = (int)g_order[i];
        if (g_wins[slot].used && !g_wins[slot].minimized)
            draw_window(&g_wins[slot], slot + 1, 1);
    }
    gfx_present_all();
}

static void rect_union(gfx_rect_t *dst, const gfx_rect_t *src)
{
    int x0 = dst->x;
    int y0 = dst->y;
    int x1 = dst->x + dst->w;
    int y1 = dst->y + dst->h;
    int sx1 = src->x + src->w;
    int sy1 = src->y + src->h;

    if (src->x < x0) x0 = src->x;
    if (src->y < y0) y0 = src->y;
    if (sx1 > x1) x1 = sx1;
    if (sy1 > y1) y1 = sy1;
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
    int sh = (w->flags & UI_WF_SHADOW) ? 1 : 0;
    int x0 = w->x;
    int y0 = w->y;
    int x1 = w->x + w->w + sh;
    int y1 = w->y + w->h + sh;

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)fb->width) x1 = (int)fb->width;
    if (y1 > (int)fb->height) y1 = (int)fb->height;
    if (x0 >= x1 || y0 >= y1) {
        out->x = out->y = out->w = out->h = 0;
        return;
    }
    out->x = (int16_t)x0;
    out->y = (int16_t)y0;
    out->w = (int16_t)(x1 - x0);
    out->h = (int16_t)(y1 - y0);
}

static void win_mark_dirty(ui_win_t *w, const gfx_rect_t *r, int chrome)
{
    gfx_rect_t wr;
    gfx_rect_t hit;
    if (!w || w->minimized)
        return;
    win_damage_rect(w, &wr);
    if (!rect_intersect(&hit, &wr, r))
        return;
    if (!w->dirty_on) {
        w->dirty = hit;
        w->dirty_on = 1;
    } else {
        rect_union(&w->dirty, &hit);
    }
    if (chrome)
        w->chrome_dirty = 1;
}

static void damage_win(ui_win_t *w)
{
    gfx_rect_t r;
    if (!w || w->minimized)
        return;
    win_damage_rect(w, &r);
    win_mark_dirty(w, &r, 1);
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
    gfx_rect_t next[UI_PIECES_MAX];
    int slot;
    int zi;
    int i;
    int n;
    int m;

    if (!w || w->minimized)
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
        if (!front->used || front->minimized)
            continue;
        win_damage_rect(front, &cover);
        m = 0;
        for (p = 0; p < n; p++) {
            gfx_rect_t parts[4];
            int k;
            int c = rect_subtract(&g_pieces[p], &cover, parts);
            for (k = 0; k < c && m < UI_PIECES_MAX; k++)
                next[m++] = parts[k];
        }
        n = m;
        for (p = 0; p < n; p++)
            g_pieces[p] = next[p];
    }
    return n;
}

static void chrome_save_clear(void)
{
    int i;

    for (i = 0; i < g_chrome_save_n; i++) {
        if (g_chrome_save[i].buf) {
            kfree(g_chrome_save[i].buf);
            g_chrome_save[i].buf = NULL;
        }
    }
    g_chrome_save_n = 0;
    gfx_protect_clear();
}

/* 0 = fully visible, 1 = only higher-layer chrome overlaps, 2 = another app is in front */
static int win_view_occlusion(int win, const gfx_rect_t *view)
{
    ui_win_t *w = win_get(win);
    int zi;
    int i;
    int chrome = 0;

    if (!w || !view)
        return 2;
    zi = win_front_index(win - 1);
    for (i = zi + 1; i < (int)g_order_n; i++) {
        ui_win_t *front = &g_wins[g_order[i]];
        gfx_rect_t cover;
        gfx_rect_t hit;

        if (!front->used || front->minimized)
            continue;
        win_damage_rect(front, &cover);
        if (!rect_intersect(&hit, view, &cover))
            continue;
        if (front->layer <= w->layer)
            return 2;
        chrome = 1;
    }
    return chrome;
}

static int chrome_save_above(int win, const gfx_rect_t *view)
{
    ui_win_t *w = win_get(win);
    uint8_t *back = gfx_back_base();
    fb_info_t *fb = gfx_fb();
    int zi;
    int i;

    chrome_save_clear();
    gfx_protect_clear();
    if (!w || !view || !back || !fb || fb->stride == 0)
        return 0;
    zi = win_front_index(win - 1);
    for (i = zi + 1; i < (int)g_order_n; i++) {
        ui_win_t *front = &g_wins[g_order[i]];
        gfx_rect_t cover;
        gfx_rect_t hit;
        uint8_t *buf;

        if (!front->used || front->minimized || front->layer <= w->layer)
            continue;
        win_damage_rect(front, &cover);
        if (!rect_intersect(&hit, view, &cover))
            continue;
        if (g_chrome_save_n >= UI_CHROME_SAVE_MAX)
            goto fail;
        buf = (uint8_t *)kmalloc((uint32_t)fb->stride * (uint32_t)hit.h);
        if (!buf)
            goto fail;
        fb_copy_rect_asm(buf, back, fb->stride,
                         (uint32_t)hit.x, 0, (uint32_t)hit.y,
                         (uint32_t)hit.w, (uint32_t)hit.h,
                         (int32_t)fb->stride);
        g_chrome_save[g_chrome_save_n].buf = buf;
        g_chrome_save[g_chrome_save_n].r = hit;
        g_chrome_save_n++;
        gfx_protect_add(&hit);
    }
    return 1;
fail:
    chrome_save_clear();
    return 0;
}

static void chrome_save_restore(void)
{
    uint8_t *back = gfx_back_base();
    fb_info_t *fb = gfx_fb();
    int i;

    if (!back || !fb || fb->stride == 0) {
        chrome_save_clear();
        return;
    }
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    for (i = 0; i < g_chrome_save_n; i++) {
        gfx_rect_t *r = &g_chrome_save[i].r;

        if (!g_chrome_save[i].buf)
            continue;
        fb_copy_rect_asm(back, g_chrome_save[i].buf, fb->stride,
                         (uint32_t)r->x, (uint32_t)r->y, 0,
                         (uint32_t)r->w, (uint32_t)r->h,
                         (int32_t)fb->stride);
        gfx_queue_present(r->x, r->y, r->w, r->h);
    }
    chrome_save_clear();
}

static void win_content_screen(const ui_win_t *w, gfx_rect_t *out)
{
    int bw = win_border_w(w);
    int th = win_title_h(w);
    int mh = win_menu_h(w);
    int top = bw + (th > 0 ? th + 1 : 0) + (mh > 0 ? mh + 1 : 0);
    int margin = (w->flags & UI_WF_NO_MARGIN) ? 0 : UI_CONTENT_MARGIN;

    if (w->shaded || w->minimized) {
        out->x = (int16_t)(w->x + bw + margin);
        out->y = (int16_t)(w->y + top + margin);
        out->w = 0;
        out->h = 0;
        return;
    }

    out->x = (int16_t)(w->x + bw + margin);
    out->y = (int16_t)(w->y + top + margin);
    out->w = (int16_t)(w->w - 2 * (bw + margin));
    out->h = (int16_t)(w->h - top - bw - 2 * margin);
    if (out->w < 0) out->w = 0;
    if (out->h < 0) out->h = 0;
}

static void win_view_screen(const ui_win_t *w, gfx_rect_t *out)
{
    win_content_screen(w, out);
    if (w->ov_v)
        out->w = (int16_t)(out->w - UI_SCROLLBAR_W);
    if (w->ov_h)
        out->h = (int16_t)(out->h - UI_SCROLLBAR_W);
    if (out->w < 0) out->w = 0;
    if (out->h < 0) out->h = 0;
}

static void win_ov_bar_rects(const ui_win_t *w, gfx_rect_t *vr, gfx_rect_t *hr)
{
    gfx_rect_t full;
    win_content_screen(w, &full);
    vr->x = (int16_t)(full.x + full.w - UI_SCROLLBAR_W);
    vr->y = full.y;
    vr->w = UI_SCROLLBAR_W;
    vr->h = (int16_t)(full.h - (w->ov_h ? UI_SCROLLBAR_W : 0));
    hr->x = full.x;
    hr->y = (int16_t)(full.y + full.h - UI_SCROLLBAR_W);
    hr->w = (int16_t)(full.w - (w->ov_v ? UI_SCROLLBAR_W : 0));
    hr->h = UI_SCROLLBAR_W;
}

static void win_sync_overflow_sb(ui_win_t *w)
{
    gfx_rect_t view;
    int ext_w = w->set_cw > 0 ? w->set_cw : w->ext_w;
    int ext_h = w->set_ch > 0 ? w->set_ch : w->ext_h;
    win_view_screen(w, &view);
    w->sb_v.flags = 0;
    w->sb_v.content = ext_h;
    w->sb_v.viewport = view.h;
    w->sb_v.step = 16;
    w->sb_v.pos = w->scroll_y;
    w->sb_h.flags = UI_SB_HORIZONTAL;
    w->sb_h.content = ext_w;
    w->sb_h.viewport = view.w;
    w->sb_h.step = 16;
    w->sb_h.pos = w->scroll_x;
    if (w->sb_v.pos > w->sb_v.content - w->sb_v.viewport)
        w->sb_v.pos = w->sb_v.content - w->sb_v.viewport;
    if (w->sb_v.pos < 0)
        w->sb_v.pos = 0;
    if (w->sb_h.pos > w->sb_h.content - w->sb_h.viewport)
        w->sb_h.pos = w->sb_h.content - w->sb_h.viewport;
    if (w->sb_h.pos < 0)
        w->sb_h.pos = 0;
    w->scroll_y = (int16_t)w->sb_v.pos;
    w->scroll_x = (int16_t)w->sb_h.pos;
}

static void win_draw_overflow_bars(ui_win_t *w)
{
    gfx_rect_t vr, hr;
    if (!w->ov_v && !w->ov_h)
        return;
    win_sync_overflow_sb(w);
    win_ov_bar_rects(w, &vr, &hr);
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    if (w->ov_v)
        ui_draw_scrollbar(&vr, &w->sb_v);
    if (w->ov_h)
        ui_draw_scrollbar(&hr, &w->sb_h);
}

static int apply_draw_piece(int win)
{
    ui_win_t *w = win_get(win);
    gfx_rect_t content;
    gfx_rect_t content_dmg;
    gfx_rect_t empty;

    if (!w || w->minimized || g_piece_i >= g_piece_n)
        return 0;
    g_ui_perf.redraw_pieces++;

    win_view_screen(w, &content);
    gfx_extent_enable(0);
    gfx_set_origin(0, 0);
    if (w->chrome_dirty) {
        gfx_set_clip(&g_pieces[g_piece_i]);
        draw_window(w, win, !g_draw_preserve);
    }

    if (rect_intersect(&content_dmg, &content, &g_pieces[g_piece_i])) {
        if (!g_draw_preserve && !w->chrome_dirty && !(w->flags & UI_WF_HUD)) {
            gfx_set_clip(&content_dmg);
            fill_pat_or_id(content_dmg.x, content_dmg.y,
                           content_dmg.w, content_dmg.h,
                           w->bg_pat_id, w->bg_pat_custom);
        }
        gfx_set_origin(content.x - w->scroll_x, content.y - w->scroll_y);
        gfx_set_clip(&content_dmg);
        gfx_extent_enable(1);
    } else {
        gfx_set_origin(content.x - w->scroll_x, content.y - w->scroll_y);
        empty.x = empty.y = empty.w = empty.h = 0;
        gfx_set_clip(&empty);
        gfx_extent_enable(1);
    }
    g_piece_i++;
    return 1;
}

/* Redraw & present only a window's title bar (zero content redraw or flash) */
static void redraw_title_only(int win)
{
    ui_win_t *w = win_get(win);
    gfx_rect_t tr;
    int th;
    int bw;
    int n, p;

    if (!w || w->minimized)
        return;
    th = win_title_h(w);
    if (th <= 0)
        return;
    if (w->shaded) {
        win_damage_rect(w, &tr);
    } else {
        int sh = (w->flags & UI_WF_SHADOW) ? 1 : 0;
        bw = win_border_w(w);
        tr.x = w->x;
        tr.y = w->y;
        tr.w = (int16_t)(w->w + sh);
        tr.h = (int16_t)(bw + th + 1);
    }

    n = build_visible_pieces(win, &tr);
    gfx_set_origin(0, 0);
    for (p = 0; p < n; p++) {
        gfx_set_clip(&g_pieces[p]);
        draw_window(w, win, 0);
        if (win_is_dimmed(win))
            gfx_dim_rect(g_pieces[p].x, g_pieces[p].y,
                         g_pieces[p].w, g_pieces[p].h);
        gfx_queue_present(g_pieces[p].x, g_pieces[p].y,
                          g_pieces[p].w, g_pieces[p].h);
    }
    gfx_reset_clip();
}

/* Paint a window's full chrome immediately so first show never waits on the app. */
static void win_paint_chrome_now(int win)
{
    ui_win_t *w = win_get(win);
    gfx_rect_t wr;
    int n, p;

    if (!w || w->minimized)
        return;
    win_damage_rect(w, &wr);
    n = build_visible_pieces(win, &wr);
    gfx_set_origin(0, 0);
    for (p = 0; p < n; p++) {
        gfx_set_clip(&g_pieces[p]);
        draw_window(w, win, 1);
        if (win_is_dimmed(win))
            gfx_dim_rect(g_pieces[p].x, g_pieces[p].y,
                         g_pieces[p].w, g_pieces[p].h);
        gfx_queue_present(g_pieces[p].x, g_pieces[p].y,
                          g_pieces[p].w, g_pieces[p].h);
    }
    gfx_reset_clip();
    gfx_flush_present();
}

/* Expose a screen rect after a window moves, resizes, closes, or minimizes */
static void expose_screen_rect(const gfx_rect_t *r)
{
    fb_info_t *fb = gfx_fb();
    gfx_rect_t screen;
    gfx_rect_t area;
    gfx_rect_t desk[UI_PIECES_MAX];
    gfx_rect_t next[UI_PIECES_MAX];
    int i, p;
    int n;

    screen.x = 0;
    screen.y = 0;
    screen.w = (int16_t)fb->width;
    screen.h = (int16_t)fb->height;
    if (!rect_intersect(&area, r, &screen))
        return;

    /* Mark any visible window intersecting the exposed area */
    for (i = 0; i < (int)g_order_n; i++) {
        int slot = (int)g_order[i];
        ui_win_t *w = &g_wins[slot];
        if (!w->used || w->minimized)
            continue;
        if (w->shaded) {
            gfx_rect_t wr, hit;
            win_damage_rect(w, &wr);
            if (rect_intersect(&hit, &wr, &area))
                redraw_title_only(slot + 1);
        } else {
            win_mark_dirty(w, &area, 1);
        }
    }

    /* Uncovered pixels belong to the desktop window when one exists. */
    desk[0] = area;
    n = 1;
    for (i = 0; i < (int)g_order_n && n > 0; i++) {
        ui_win_t *w = &g_wins[g_order[i]];
        gfx_rect_t wr;
        int m = 0;
        if (!w->used || w->minimized)
            continue;
        win_damage_rect(w, &wr);
        for (p = 0; p < n; p++) {
            gfx_rect_t parts[4];
            int k;
            int c = rect_subtract(&desk[p], &wr, parts);
            for (k = 0; k < c && m < UI_PIECES_MAX; k++)
                next[m++] = parts[k];
        }
        n = m;
        for (p = 0; p < n; p++)
            desk[p] = next[p];
    }

    {
        int desk_win = 0;
        for (i = 0; i < UI_WIN_MAX; i++) {
            if (g_wins[i].used && !g_wins[i].minimized &&
                g_wins[i].type == UI_WIN_DESKTOP) {
                desk_win = i + 1;
                break;
            }
        }
        if (desk_win) {
            for (p = 0; p < n; p++)
                win_mark_dirty(&g_wins[desk_win - 1], &desk[p], 0);
            if (n > 0)
                post_redraw();
            return;
        }
    }

    gfx_set_origin(0, 0);
    for (p = 0; p < n; p++) {
        gfx_set_clip(&desk[p]);
        if (boot_splash_active()) {
            gfx_fill_rect(desk[p].x, desk[p].y, desk[p].w, desk[p].h, GFX_PAT_GRAY);
        } else {
            fill_pat_or_id(desk[p].x, desk[p].y, desk[p].w, desk[p].h,
                           g_theme_pats.desktop_pat, g_theme_pats.desktop_custom);
        }
        if (top_sys_critical_win())
            gfx_dim_rect(desk[p].x, desk[p].y, desk[p].w, desk[p].h);
        gfx_queue_present(desk[p].x, desk[p].y, desk[p].w, desk[p].h);
    }
    gfx_reset_clip();
}

/* Raise win to top of its layer and mark ONLY newly uncovered parts dirty */
static void raise_win_smart(int win)
{
    ui_win_t *w = win_get(win);
    gfx_rect_t wr;
    int slot = win - 1;
    int zi;
    int i;
    int uncovered = 0;

    if (!w || win_is_top_of_layer(win))
        return;

    win_damage_rect(w, &wr);
    zi = win_front_index(slot);
    for (i = zi + 1; i < (int)g_order_n; i++) {
        ui_win_t *above = &g_wins[g_order[i]];
        gfx_rect_t ar;
        gfx_rect_t hit;
        if (!above->used || above->minimized || above->layer > w->layer)
            continue;
        win_damage_rect(above, &ar);
        if (rect_intersect(&hit, &wr, &ar)) {
            win_mark_dirty(w, &hit, 1);
            uncovered = 1;
        }
    }

    order_insert_layer(slot);
    if (uncovered) {
        if (w->shaded)
            redraw_title_only(win);
        else
            post_redraw();
    }
}

/* Keep a critical modal paired immediately on top of its parent window */
static void raise_with_pair(int win)
{
    ui_win_t *w = win_get(win);
    int child;
    if (!w)
        return;
    child = find_critical_child(win);
    if (child) {
        raise_win_smart(win);
        raise_win_smart(child);
        return;
    }
    if (w->parent && (w->flags & (UI_WF_CRITICAL | UI_WF_MODAL)) &&
        !(w->flags & UI_WF_SYS_CRITICAL)) {
        ui_win_t *pw = win_get(w->parent);
        if (pw && !pw->minimized)
            raise_win_smart(w->parent);
        raise_win_smart(win);
        return;
    }
    raise_win_smart(win);
}

static int win_is_dirty(int win)
{
    ui_win_t *w = win_get(win);
    return w && (w->dirty_on || w->chrome_dirty);
}

static int pid_has_dirty(uint16_t pid)
{
    int i;
    for (i = 0; i < UI_WIN_MAX; i++) {
        if (g_toast_win > 0 && i + 1 == g_toast_win)
            continue;
        if (g_wins[i].used && g_wins[i].pid == pid &&
            (g_wins[i].dirty_on || g_wins[i].chrome_dirty))
            return 1;
    }
    return 0;
}

static void post_redraw(void)
{
    ui_event_t ev;
    int i;

    if (g_toast_win > 0) {
        ui_win_t *tw = win_get(g_toast_win);
        if (tw && (tw->dirty_on || tw->chrome_dirty))
            toast_paint_locked();
    }

    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_REDRAW;
    ev.x = mouse_x();
    ev.y = mouse_y();
    for (i = 0; i < PROC_MAX; i++) {
        ui_client_t *c = &g_cli[i];
        if (!c->attached || c->redraw_queued)
            continue;
        if (!pid_has_dirty(c->pid))
            continue;
        ev_push_client(c, &ev);
        if (c->count > 0 && c->q[(uint8_t)((c->head + UI_EV_QDEPTH - 1U) % UI_EV_QDEPTH)].type == UI_EV_REDRAW)
            c->redraw_queued = 1;
    }
    g_redraw_queued = any_redraw_queued();
}

static void set_active_win(int win)
{
    int old_id = g_active_win;
    ui_win_t *old_w;
    ui_win_t *new_w;
    ui_event_t ev;

    if (win == g_active_win)
        return;
    old_w = win_get(old_id);
    new_w = win_get(win);

    if (old_w) {
        kmemset(&ev, 0, sizeof(ev));
        ev.type = UI_EV_FOCUS;
        ev.win = (uint16_t)old_id;
        ev.key = 0;
        ev_push(&ev);
    }

    g_active_win = win;

    /* Update ONLY the title bars directly in backbuffer + atomic present! */
    if (old_w)
        redraw_title_only(old_id);
    if (new_w) {
        redraw_title_only(win);
        kmemset(&ev, 0, sizeof(ev));
        ev.type = UI_EV_FOCUS;
        ev.win = (uint16_t)win;
        ev.key = 1;
        ev_push(&ev);
    }
}

static int find_next_activatable(void)
{
    int i;
    for (i = (int)g_order_n - 1; i >= 0; i--) {
        ui_win_t *w = &g_wins[g_order[i]];
        if (w->used && !w->minimized && !(w->flags & UI_WF_NO_ACTIVATE))
            return (int)g_order[i] + 1;
    }
    return 0;
}

static void invert_armed_btn(int win, int btn)
{
    ui_win_t *w = win_get(win);
    gfx_rect_t r;
    if (!w || btn == BTN_NONE)
        return;
    title_btn_rect(w, btn, &r);
    if (r.w <= 0)
        return;
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    gfx_invert_rect(r.x, r.y, r.w, r.h);
    gfx_present_rect(r.x, r.y, r.w, r.h);
}

static void flash_modal(int win)
{
    ui_win_t *w = win_get(win);
    int th;
    int bw;
    if (!w || g_flash_win)
        return;
    th = win_title_h(w);
    bw = win_border_w(w);
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    if (th > 0) {
        gfx_invert_rect(w->x + bw, w->y + bw, w->w - 2 * bw, th);
        gfx_present_rect(w->x + bw, w->y + bw, w->w - 2 * bw, th);
    } else {
        gfx_invert_rect(w->x, w->y, w->w, w->h);
        gfx_present_rect(w->x, w->y, w->w, w->h);
    }
    g_flash_win = win;
    g_flash_until = via_get_ticks() + 6;
    snd_beep();
}

void ui_get_work_area(gfx_rect_t *out)
{
    fb_info_t *fb = gfx_fb();
    int top = 0;
    int bottom = (int)fb->height;
    int i;

    if (!out)
        return;
    for (i = 0; i < (int)g_order_n; i++) {
        ui_win_t *w = &g_wins[g_order[i]];
        if (!w->used || w->minimized || w->type != UI_WIN_PANEL)
            continue;
        if (w->y == 0 && w->y + w->h > top)
            top = w->y + w->h;
        else if (w->y + w->h >= (int)fb->height && w->y < bottom)
            bottom = w->y;
    }
    out->x = 0;
    out->y = (int16_t)top;
    out->w = (int16_t)fb->width;
    out->h = (int16_t)(bottom > top ? bottom - top : 0);
}

void ui_get_metrics(ui_metrics_t *out)
{
    gfx_font_info_t fi;
    if (!out)
        return;
    out->border = UI_BORDER;
    out->title_h = g_thin_title ? UI_SLIM_TITLE_H : UI_TITLE_H;
    out->slim_title_h = UI_SLIM_TITLE_H;
    out->content_margin = UI_CONTENT_MARGIN;
    out->button_h = UI_BUTTON_H;
    out->font_h = (gfx_font_info(ui_theme_font_body(), &fi) == 0) ? (uint16_t)fi.height : UI_FONT_H;
    out->header_font_h = (gfx_font_info(ui_theme_font_header(), &fi) == 0) ? (uint16_t)fi.height : 15;
    out->body_font = (uint16_t)ui_theme_font_body();
    out->header_font = (uint16_t)ui_theme_font_header();
    out->chrome_font = (uint16_t)ui_theme_font_chrome();
    out->mono_font = (uint16_t)ui_theme_font_mono();
    out->grow_size = UI_GROW_SIZE;
    out->pad = UI_PAD;
    out->scrollbar_w = UI_SCROLLBAR_W;
}

int ui_set_title_btn_side(int side)
{
    int i;
    int next = (side == UI_TITLE_BTNS_RIGHT) ? UI_TITLE_BTNS_RIGHT : UI_TITLE_BTNS_LEFT;
    int any_title = 0;

    ui_gui_lock();
    if (next == g_title_btn_side) {
        ui_gui_unlock();
        return 0;
    }
    g_title_btn_side = next;
    for (i = 0; i < (int)g_order_n; i++) {
        int slot = (int)g_order[i];
        ui_win_t *w = &g_wins[slot];
        if (!w->used || w->minimized)
            continue;
        if (win_title_h(w) > 0) {
            redraw_title_only(slot + 1);
            any_title = 1;
        } else if (w->flags & UI_WF_CLOSE_BTN) {
            damage_win(w);
            post_redraw();
        }
    }
    if (any_title && g_frame_depth == 0)
        gfx_flush_present();
    ui_gui_unlock();
    return 0;
}

int ui_set_title_dblclick(int action)
{
    if (action < UI_DBLCLICK_NONE || action > UI_DBLCLICK_MAXIMIZE)
        return -1;
    g_title_dblclick = action;
    return 0;
}

int ui_set_thin_title(int on)
{
    int i;
    int next = on ? 1 : 0;
    gfx_rect_t old_r[UI_WIN_MAX];

    ui_gui_lock();
    if (next == g_thin_title) {
        ui_gui_unlock();
        return 0;
    }
    for (i = 0; i < UI_WIN_MAX; i++) {
        old_r[i].x = old_r[i].y = old_r[i].w = old_r[i].h = 0;
        if (g_wins[i].used && !g_wins[i].minimized)
            win_damage_rect(&g_wins[i], &old_r[i]);
    }
    g_thin_title = next;
    for (i = 0; i < UI_WIN_MAX; i++) {
        ui_win_t *w = &g_wins[i];
        if (!w->used || w->minimized)
            continue;
        if (w->shaded) {
            w->h = (int16_t)(2 * win_border_w(w) + win_title_h(w));
            expose_screen_rect(&old_r[i]);
        }
        damage_win(w);
        if (!w->fullscreen)
            post_content_resize(i + 1);
    }
    post_redraw();
    ui_gui_unlock();
    return 0;
}

void ui_frame_begin(void)
{
    g_frame_depth++;
}

void ui_frame_end(void)
{
    if (g_frame_depth > 0)
        g_frame_depth--;
    if (g_frame_depth == 0)
        gfx_flush_present();
}

static void cancel_win_timers(int win)
{
    int i;
    for (i = 0; i < UI_TIMER_MAX; i++) {
        if (g_timers[i].used && g_timers[i].win == (uint16_t)win)
            g_timers[i].used = false;
    }
}

int ui_hotkey_register(uint16_t key, uint16_t mods)
{
    int i;
    proc_t *cur = proc_current();
    uint16_t pid = cur ? cur->pid : 0;
    for (i = 0; i < UI_HOTKEY_MAX; i++) {
        if (g_hotkeys[i].used && g_hotkeys[i].pid == pid &&
            g_hotkeys[i].key == key && g_hotkeys[i].mods == mods)
            return 0;
    }
    for (i = 0; i < UI_HOTKEY_MAX; i++) {
        if (!g_hotkeys[i].used) {
            g_hotkeys[i].used = 1;
            g_hotkeys[i].pid = pid;
            g_hotkeys[i].key = key;
            g_hotkeys[i].mods = mods;
            return 0;
        }
    }
    return -1;
}

int ui_hotkey_unregister(uint16_t key, uint16_t mods)
{
    int i;
    proc_t *cur = proc_current();
    uint16_t pid = cur ? cur->pid : 0;
    for (i = 0; i < UI_HOTKEY_MAX; i++) {
        if (g_hotkeys[i].used && g_hotkeys[i].pid == pid &&
            g_hotkeys[i].key == key && g_hotkeys[i].mods == mods) {
            g_hotkeys[i].used = 0;
            return 0;
        }
    }
    return -1;
}

void ui_sb_repeat_tick(void)
{
    uint32_t now = via_get_ticks();
    int32_t step;
    if (!g_sb_hold)
        return;
    if (!(mouse_buttons() & 1)) {
        g_sb_hold->drag_part = 0;
        g_sb_hold = 0;
        return;
    }
    if ((int32_t)(now - g_sb_hold_next) < 0)
        return;
    step = g_sb_hold->step > 0 ? g_sb_hold->step : 1;
    if (g_sb_hold->drag_part == 1)
        g_sb_hold->pos -= step;
    else if (g_sb_hold->drag_part == 2)
        g_sb_hold->pos += step;
    else {
        g_sb_hold = 0;
        return;
    }
    sb_clamp_pos(g_sb_hold);
    g_sb_hold_next = now + 4;
    if (g_sb_hold_win) {
        ui_win_t *ow = win_get(g_sb_hold_win);
        if (ow) {
            if (g_sb_hold == &ow->sb_v)
                ow->scroll_y = (int16_t)ow->sb_v.pos;
            else if (g_sb_hold == &ow->sb_h)
                ow->scroll_x = (int16_t)ow->sb_h.pos;
            damage_win(ow);
            post_redraw();
        }
    } else if (g_active_win)
        ui_win_invalidate(g_active_win, 0);
}

void ui_kernel_init(void)
{
    kmemset(g_wins, 0, sizeof(g_wins));
    kmemset(g_timers, 0, sizeof(g_timers));
    kmemset(g_hotkeys, 0, sizeof(g_hotkeys));
    g_sb_hold = 0;
    g_sb_hold_win = 0;
    g_ov_win = 0;
    kmemset(g_menus, 0, sizeof(g_menus));
    g_menu_open = 0;
    g_menu_win = 0;
    g_menu_idx = -1;
    g_menu_hover = -1;
    g_order_n = 0;
    kmemset(g_cli, 0, sizeof(g_cli));
    kmemset(g_open_arg, 0, sizeof(g_open_arg));
    g_active = false;
    g_owner = 0;
    g_gui_lock_pid = 0;
    g_gui_lock_depth = 0;
    g_active_win = 0;
    g_capture_win = 0;
    g_implicit_cap = 0;
    g_drag_win = 0;
    g_resize_win = 0;
    g_drag_outline = 0;
    g_armed_win = 0;
    g_armed_btn = BTN_NONE;
    g_flash_win = 0;
    g_redraw_queued = 0;
    g_redraw_live = 0;
    g_frame_depth = 0;
    g_sys_snap_ok = 0;
    g_busy_pid = 0;
    g_busy_depth = 0;
    g_busy_flags = 0;
    g_busy_box_shown = 0;
    g_busy_snap_owned = 0;
    g_busy_progress = 0;
    g_busy_progress_max = 0;
    g_busy_msg[0] = '\0';
    g_launch_wait_pid = 0;
    g_launch_wait_phase = 0;
    g_launch_timed_out = 0;
    g_launch_deadline = 0;
    g_auto_busy_ticks = 0;
    g_auto_busy = 0;
}

bool ui_gui_active(void)
{
    return g_active;
}

int ui_init(void)
{
    proc_t *cur = proc_current();

    if (!cur)
        return -1;
    if (g_active) {
        ui_client_t *c = ui_client_pid(cur->pid);
        if (!c)
            return -1;
        if (c->attached)
            return 0;
        kmemset(c, 0, sizeof(*c));
        c->attached = 1;
        c->pid = cur->pid;
        ui_raise_gui_prio(cur->pid);
        return 0;
    }

    g_active = true;
    g_owner = cur->pid;
    g_input_tick = via_get_ticks();
    g_cursor_blanked = 0;
    cursor_set_blank(0);
    kmemset(g_cli, 0, sizeof(g_cli));
    {
        ui_client_t *c = ui_client_pid(cur->pid);
        if (c) {
            c->attached = 1;
            c->pid = cur->pid;
        }
    }
    ui_raise_gui_prio(cur->pid);
    kmemset(g_timers, 0, sizeof(g_timers));
    g_order_n = 0;
    g_active_win = 0;
    {
        int wi, pi;
        for (wi = 0; wi < UI_WIN_MAX; wi++) {
            uint16_t wpid;
            int alive = 0;
            if (!g_wins[wi].used)
                continue;
            wpid = g_wins[wi].pid;
            for (pi = 0; pi < PROC_MAX; pi++) {
                proc_t *p = proc_get(pi);
                if (p && p->pid == wpid &&
                    p->state != PROC_UNUSED && p->state != PROC_ZOMBIE) {
                    alive = 1;
                    break;
                }
            }
            if (!alive) {
                menu_free_win(wi + 1);
                g_wins[wi].used = false;
                continue;
            }
            {
                ui_client_t *wc = ui_client_pid(wpid);
                if (wc) {
                    wc->attached = 1;
                    wc->pid = wpid;
                }
            }
            if (!g_wins[wi].minimized)
                order_insert_layer(wi);
            if (g_wins[wi].type == UI_WIN_DOCUMENT || g_wins[wi].type == UI_WIN_SETTINGS)
                g_active_win = wi + 1;
        }
    }
    g_capture_win = 0;
    g_implicit_cap = 0;
    g_drag_win = 0;
    g_resize_win = 0;
    g_drag_outline = 0;
    g_armed_win = 0;
    g_armed_btn = BTN_NONE;
    g_flash_win = 0;
    g_last_buttons = mouse_buttons();
    g_redraw_queued = 0;
    g_redraw_live = 0;
    g_frame_depth = 0;
    g_sys_snap_ok = 0;
    g_busy_pid = 0;
    g_busy_depth = 0;
    g_busy_flags = 0;
    g_busy_box_shown = 0;
    g_busy_snap_owned = 0;
    g_busy_progress = 0;
    g_busy_progress_max = 0;
    g_busy_msg[0] = '\0';
    g_launch_wait_pid = 0;
    g_launch_wait_phase = 0;
    g_launch_timed_out = 0;
    g_launch_deadline = 0;
    g_auto_busy_ticks = 0;
    g_auto_busy = 0;

    if (boot_splash_active())
        boot_splash_mark_dirty();
    fb_console_suspend();
    gfx_backbuffer_enable(cur->pid);
    ui_gui_lock();
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    if (boot_splash_active())
        gfx_backbuffer_sync_from_fb();
    else
        redraw_all();
    cursor_enable(true);
    ui_gui_unlock();
    return 0;
}

int ui_shutdown(void)
{
    int i;
    proc_t *cur = proc_current();

    if (!g_active)
        return 0;
    if (cur && g_owner != cur->pid) {
        ui_proc_exit(cur->pid);
        return 0;
    }

    drag_erase_outline();
    g_drag_win = 0;
    g_resize_win = 0;
    g_capture_win = 0;
    g_implicit_cap = 0;
    g_active_win = 0;
    g_flash_win = 0;
    toast_clear_state();
    g_toast_pending = 0;
    kmemset(g_timers, 0, sizeof(g_timers));
    g_cursor_blanked = 0;
    cursor_set_blank(0);
    cursor_enable(false);
    for (i = 0; i < UI_MENU_DEPTH_MAX; i++) {
        if (g_menu_save[i].buf) {
            kfree(g_menu_save[i].buf);
            g_menu_save[i].buf = NULL;
        }
    }
    if (g_tip_save.buf) {
        kfree(g_tip_save.buf);
        g_tip_save.buf = NULL;
    }
    g_tip_save_win = 0;
    chrome_save_clear();
    for (i = 0; i < UI_WIN_MAX; i++) {
        menu_free_win(i + 1);
        g_wins[i].used = false;
    }
    g_order_n = 0;
    g_menu_open = 0;

    g_active = false;
    g_owner = 0;
    gfx_backbuffer_disable();
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    if (!boot_splash_active()) {
        fb_console_resume();
        fb_console_set_cursor(true);
    }
    return 0;
}

static void win_clamp_size(const ui_win_t *w, int *pw, int *ph)
{
    gfx_rect_t wa;
    int min_w = w->min_w > 0 ? w->min_w : 64;
    int min_h = w->min_h > 0 ? w->min_h : (win_title_h(w) + 2 * win_border_w(w) + 16);
    int max_w = w->max_w;
    int max_h = w->max_h;

    if (w->type == UI_WIN_TOOLTIP || w->type == UI_WIN_POPUP || w->type == UI_WIN_TOAST) {
        if (w->min_w <= 0) min_w = 24;
        if (w->min_h <= 0) min_h = 16;
    }

    if (w->type == UI_WIN_PANEL || w->type == UI_WIN_DESKTOP ||
        w->type == UI_WIN_FULLSCREEN) {
        fb_info_t *fb = gfx_fb();
        wa.x = 0;
        wa.y = 0;
        wa.w = (int16_t)fb->width;
        wa.h = (int16_t)fb->height;
    } else {
        ui_get_work_area(&wa);
    }
    if (max_w <= 0 || max_w > wa.w) max_w = wa.w;
    if (max_h <= 0 || max_h > wa.h) max_h = wa.h;

    if (*pw < min_w) *pw = min_w;
    if (*ph < min_h) *ph = min_h;
    if (*pw > max_w) *pw = max_w;
    if (*ph > max_h) *ph = max_h;
}

static void clamp_pos_to_policy(const ui_win_t *w, int x, int y, int16_t *ox, int16_t *oy)
{
    gfx_rect_t wa;
    fb_info_t *fb = gfx_fb();

    if (w->type == UI_WIN_FULLSCREEN || w->type == UI_WIN_DESKTOP || w->type == UI_WIN_PANEL) {
        wa.x = 0;
        wa.y = 0;
        wa.w = (int16_t)fb->width;
        wa.h = (int16_t)fb->height;
    } else {
        ui_get_work_area(&wa);
    }

    if (w->flags & UI_WF_CONFINED ||
        w->type == UI_WIN_FULLSCREEN || w->type == UI_WIN_DESKTOP || w->type == UI_WIN_PANEL) {
        if (x < wa.x) x = wa.x;
        if (y < wa.y) y = wa.y;
        if (x + w->w > wa.x + wa.w) x = wa.x + wa.w - w->w;
        if (y + w->h > wa.y + wa.h) y = wa.y + wa.h - w->h;
        if (x < wa.x) x = wa.x;
        if (y < wa.y) y = wa.y;
    } else {
        /* Free by default: allow sliding off left/right/bottom while keeping
         * a grabbable strip of the title bar reachable inside the work area. */
        int keep_x = w->w < 32 ? w->w : 32;
        int th = win_title_h(w);
        int keep_y = th > 0 ? (th + 2 * win_border_w(w)) : (w->h < 24 ? w->h : 24);
        int min_x = wa.x + keep_x - w->w;
        int max_x = wa.x + wa.w - keep_x;
        int min_y = wa.y;
        int max_y = wa.y + wa.h - keep_y;

        if (x < min_x) x = min_x;
        if (x > max_x) x = max_x;
        if (y < min_y) y = min_y;
        if (y > max_y) y = max_y;
    }

    *ox = (int16_t)x;
    *oy = (int16_t)y;
}

static void win_clamp_pos(ui_win_t *w, int x, int y)
{
    clamp_pos_to_policy(w, x, y, &w->x, &w->y);
}

static void tooltip_save_invalidate(void)
{
    if (g_tip_save.buf) {
        kfree(g_tip_save.buf);
        g_tip_save.buf = NULL;
    }
    g_tip_save_win = 0;
}

static void tooltip_save_capture(int win, const gfx_rect_t *r)
{
    uint8_t *back = gfx_back_base();
    fb_info_t *fb = gfx_fb();
    int x, y, w, h, bx0, bx1, bspan, row;
    uint8_t *buf;

    tooltip_save_invalidate();
    if (!back || !fb->stride || !r)
        return;
    gfx_flush_present();
    x = r->x;
    y = r->y;
    w = r->w;
    h = r->h;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int)fb->width) w = (int)fb->width - x;
    if (y + h > (int)fb->height) h = (int)fb->height - y;
    if (w <= 0 || h <= 0)
        return;
    bx0 = x >> 3;
    bx1 = (x + w - 1) >> 3;
    bspan = bx1 - bx0 + 1;
    buf = (uint8_t *)kmalloc((uint32_t)bspan * (uint32_t)h);
    if (!buf)
        return;
    for (row = 0; row < h; row++) {
        kmemcpy(buf + (uint32_t)row * (uint32_t)bspan,
                back + (uint32_t)(y + row) * fb->stride + (uint32_t)bx0,
                (uint32_t)bspan);
    }
    g_tip_save.buf = buf;
    g_tip_save.bx0 = (uint16_t)bx0;
    g_tip_save.bspan = (uint16_t)bspan;
    g_tip_save.y0 = (uint16_t)y;
    g_tip_save.h = (uint16_t)h;
    g_tip_save_win = win;
}

static int tooltip_save_restore(int win)
{
    uint8_t *back = gfx_back_base();
    fb_info_t *fb = gfx_fb();
    int row;

    if (!g_tip_save.buf || g_tip_save_win != win)
        return 0;
    if (back && fb->stride) {
        for (row = 0; row < (int)g_tip_save.h; row++) {
            kmemcpy(back + (uint32_t)(g_tip_save.y0 + row) * fb->stride +
                    (uint32_t)g_tip_save.bx0,
                    g_tip_save.buf + (uint32_t)row * (uint32_t)g_tip_save.bspan,
                    (uint32_t)g_tip_save.bspan);
        }
        gfx_present_rect((int)g_tip_save.bx0 << 3, (int)g_tip_save.y0,
                         (int)g_tip_save.bspan << 3, (int)g_tip_save.h);
    }
    tooltip_save_invalidate();
    return back ? 1 : 0;
}

int ui_win_create(const ui_win_desc_t *desc)
{
    proc_t *cur = proc_current();
    fb_info_t *fb = gfx_fb();
    int i;
    ui_win_t *w;
    int ww, wh;

    if (!g_active || !desc || !cur)
        return -1;
    {
        ui_client_t *cli = ui_client_pid(cur->pid);
        if (!cli || !cli->attached)
            return -1;
    }
    ui_gui_lock();
    if (g_launch_wait_phase == 1 && cur->pid == g_launch_wait_pid) {
        if (g_busy_box_shown) {
            g_busy_box_shown = 0;
            if (g_busy_snap_owned) {
                g_busy_snap_owned = 0;
                if (gfx_back_restore_snapshot() == 0) {
                    gfx_present_all();
                    busy_repaint_lost();
                } else {
                    expose_screen_rect(&g_busy_box_rect);
                    post_redraw();
                }
            } else {
                expose_screen_rect(&g_busy_box_rect);
                post_redraw();
            }
        }
        g_launch_wait_phase = 2;
        g_launch_deadline = via_get_ticks() + 120U;
    }
    for (i = 0; i < UI_WIN_MAX; i++) {
        if (!g_wins[i].used) {
            w = &g_wins[i];
            kmemset(w, 0, sizeof(*w));
            w->used = true;
            w->bg_pat_id = GFX_PAT_WHITE;
            w->title_active_pat = GFX_PAT_INHERIT;
            w->title_inactive_pat = GFX_PAT_INHERIT;
            w->drop_enabled = 0;
            w->drop_mime_count = 0;
            menu_free_win(i + 1);
            w->pid = cur->pid;
            w->type = desc->type;
            w->parent = desc->parent;
            if (desc->flags & UI_WF_CUSTOM)
                w->flags = desc->flags;
            else
                w->flags = default_flags_for_type(desc->type) | desc->flags;
            if (w->flags & UI_WF_SYS_CRITICAL) {
                w->layer = UI_LAYER_SYS_MODAL;
            } else if (w->parent && (w->flags & (UI_WF_CRITICAL | UI_WF_MODAL))) {
                ui_win_t *pw = win_get(w->parent);
                w->layer = pw ? pw->layer : UI_LAYER_NORMAL;
            } else {
                w->layer = layer_for_type(desc->type);
            }
            if (w->flags & UI_WF_HUD) {
                w->layer = UI_LAYER_HUD;
            } else if (cur->pid == g_owner &&
                       (w->type == UI_WIN_PANEL || w->type == UI_WIN_POPUP ||
                        w->type == UI_WIN_OVERLAY)) {
                /* Desktop chrome stays above document windows, including fullscreen. */
                w->layer = UI_LAYER_SHELL;
            }
            w->min_w = desc->min_w;
            w->min_h = desc->min_h;
            w->max_w = desc->max_w;
            w->max_h = desc->max_h;

            if (w->type == UI_WIN_FULLSCREEN || w->type == UI_WIN_DESKTOP) {
                w->x = 0;
                w->y = 0;
                w->w = (int16_t)fb->width;
                w->h = (int16_t)fb->height;
            } else {
                ww = desc->w;
                wh = desc->h;
                win_clamp_size(w, &ww, &wh);
                w->w = (int16_t)ww;
                w->h = (int16_t)wh;
                win_clamp_pos(w, desc->x, desc->y);
            }

            if (desc->title)
                kstrncpy(w->title, desc->title, UI_TITLE_MAX);
            if (w->type == UI_WIN_DESKTOP || w->type == UI_WIN_PANEL ||
                w->type == UI_WIN_FULLSCREEN || w->type == UI_WIN_TOOLTIP ||
                w->type == UI_WIN_MODAL || w->type == UI_WIN_SYS_MODAL)
                w->overflow = UI_OVERFLOW_CLIP;
            else
                w->overflow = UI_OVERFLOW_SCROLL;
            if (w->parent && (w->flags & (UI_WF_CRITICAL | UI_WF_MODAL)) &&
                !(w->flags & UI_WF_SYS_CRITICAL)) {
                ui_win_t *pw = win_get(w->parent);
                if (pw && !pw->minimized) {
                    raise_win_smart(w->parent);
                    damage_win(pw);
                }
            }
            order_insert_layer(i);
            win_apply_create_state(i + 1);
            if (w->flags & UI_WF_SYS_CRITICAL) {
                gfx_flush_present();
                if (gfx_back_snapshot(cur->pid) == 0) {
                    /* Fast path: snapshot g_back, dim entire backbuffer in 68k ASM,
                     * draw ONLY the modal, and present once in 1 atomic frame! */
                    g_sys_snap_ok = 1;
                    gfx_set_origin(0, 0);
                    gfx_reset_clip();
                    gfx_dim_rect(0, 0, (int)fb->width, (int)fb->height);
                    gfx_queue_present(0, 0, (int)fb->width, (int)fb->height);
                } else {
                    gfx_rect_t full;
                    g_sys_snap_ok = 0;
                    full.x = 0; full.y = 0;
                    full.w = (int16_t)fb->width;
                    full.h = (int16_t)fb->height;
                    expose_screen_rect(&full);
                }
            }
            if (w->type == UI_WIN_TOOLTIP) {
                gfx_rect_t tr;
                win_damage_rect(w, &tr);
                tooltip_save_capture(i + 1, &tr);
            } else {
                tooltip_save_invalidate();
            }
            damage_win(w);
            if (!(w->flags & UI_WF_NO_ACTIVATE))
                set_active_win(i + 1);
            win_paint_chrome_now(i + 1);
            post_redraw();
            blank_cursor_sync();
            ui_gui_unlock();
            return i + 1;
        }
    }
    ui_gui_unlock();
    return -1;
}

static void power_win_gone(ui_win_t *w, int win);

int ui_win_destroy(int win)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    fb_info_t *fb = gfx_fb();
    gfx_rect_t old_r;
    int was_vis;
    int was_sys;
    uint16_t parent_id;
    if (!w || !cur || (w->pid != cur->pid && win != g_toast_win))
        return -1;
    ui_gui_lock();
    if (g_drag_win == win || g_resize_win == win) {
        drag_erase_outline();
        g_drag_win = 0;
        g_resize_win = 0;
    }
    if (g_capture_win == win) g_capture_win = 0;
    if (g_implicit_cap == win) g_implicit_cap = 0;
    if (g_armed_win == win) { g_armed_win = 0; g_armed_btn = BTN_NONE; }
    if (g_focus_only_win == win) g_focus_only_win = 0;
    if (g_flash_win == win) g_flash_win = 0;
    power_win_gone(w, win);
    cancel_win_timers(win);
    menu_free_win(win);
    if (g_toast_win == win)
        toast_clear_state();
    was_vis = !w->minimized;
    was_sys = (w->flags & UI_WF_SYS_CRITICAL) != 0;
    parent_id = w->parent;
    win_damage_rect(w, &old_r);
    {
        int was_tip = (w->type == UI_WIN_TOOLTIP);
        w->used = false;
        order_remove(win - 1);
        if (was_tip) {
            if (was_vis && tooltip_save_restore(win)) {
                /* Instant save-under restore: zero app redraws underneath! */
                blank_cursor_sync();
                ui_gui_unlock();
                return 0;
            }
            if (was_vis)
                expose_screen_rect(&old_r);
        } else {
            tooltip_save_invalidate();
            if (was_sys) {
                if (g_sys_snap_ok && gfx_back_restore_snapshot() == 0) {
                    /* Instant restore via 32-byte movem.l — zero app redraws needed! */
                    g_sys_snap_ok = 0;
                    g_active_win = find_next_activatable();
                    gfx_present_all();
                    blank_cursor_sync();
                    ui_gui_unlock();
                    return 0;
                } else {
                    gfx_rect_t full;
                    g_sys_snap_ok = 0;
                    full.x = 0; full.y = 0;
                    full.w = (int16_t)fb->width;
                    full.h = (int16_t)fb->height;
                    expose_screen_rect(&full);
                }
            } else if (was_vis) {
                expose_screen_rect(&old_r);
            }
        }
    }
    if (parent_id) {
        ui_win_t *pw = win_get(parent_id);
        if (pw && !pw->minimized)
            damage_win(pw);
    }
    if (g_active_win == win) {
        if (parent_id && win_get(parent_id) && !win_get(parent_id)->minimized)
            set_active_win(parent_id);
        else
            set_active_win(find_next_activatable());
    }
    post_redraw();
    blank_cursor_sync();
    ui_gui_unlock();
    return 0;
}

static void drag_clamp(const ui_win_t *w, int x, int y, int16_t *ox, int16_t *oy)
{
    clamp_pos_to_policy(w, x, y, ox, oy);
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
    gfx_outline_show(g_drag_x, g_drag_y, g_drag_w, g_drag_h);
    g_drag_outline = 1;
}

/* Fast-blit an unoccluded, clean window from old_r to its new position in g_back,
 * exposing only the newly uncovered strip (old_r - new_r). Returns 1 if handled. */
static int win_move_blit_fast(int win, ui_win_t *w, const gfx_rect_t *old_r)
{
    uint8_t *back = gfx_back_base();
    fb_info_t *fb = gfx_fb();
    gfx_rect_t new_r;
    gfx_rect_t uncovered[4];
    int nu, i;

    if (!back || !w || w->minimized || w->shaded || w->dirty_on || w->chrome_dirty)
        return 0;
    if (fb->stride == 0 || fb->stride > 128)
        return 0;
    win_damage_rect(w, &new_r);
    if (old_r->w != new_r.w || old_r->h != new_r.h)
        return 0;
    if (old_r->x < 0 || old_r->y < 0 ||
        old_r->x + old_r->w > (int)fb->width ||
        old_r->y + old_r->h > (int)fb->height)
        return 0;
    if (new_r.x < 0 || new_r.y < 0 ||
        new_r.x + new_r.w > (int)fb->width ||
        new_r.y + new_r.h > (int)fb->height)
        return 0;

    /* Both old and new rects must be completely unoccluded */
    if (build_visible_pieces(win, old_r) != 1 ||
        g_pieces[0].x != old_r->x || g_pieces[0].y != old_r->y ||
        g_pieces[0].w != old_r->w || g_pieces[0].h != old_r->h)
        return 0;
    if (build_visible_pieces(win, &new_r) != 1 ||
        g_pieces[0].x != new_r.x || g_pieces[0].y != new_r.y ||
        g_pieces[0].w != new_r.w || g_pieces[0].h != new_r.h)
        return 0;

    if (new_r.x == old_r->x) {
        int step = (new_r.y > old_r->y) ? -1 : 1;
        int sy0 = (step < 0) ? (old_r->y + old_r->h - 1) : old_r->y;
        int dy0 = (step < 0) ? (new_r.y + new_r.h - 1) : new_r.y;
        fb_copy_rect_asm(back, back, fb->stride,
                         (uint32_t)old_r->x, (uint32_t)dy0, (uint32_t)sy0,
                         (uint32_t)old_r->w, (uint32_t)old_r->h,
                         step * (int32_t)fb->stride);
    } else {
        uint8_t rowbuf[128];
        int step = (new_r.y > old_r->y) ? -1 : 1;
        int sy = (step < 0) ? (old_r->y + old_r->h - 1) : old_r->y;
        int dy = (step < 0) ? (new_r.y + new_r.h - 1) : new_r.y;
        int row;
        fb_bitblt_req_t req;

        req.dst = back;
        req.src = rowbuf;
        req.dst_stride = fb->stride;
        req.src_stride = fb->stride;
        req.dx = (uint16_t)new_r.x;
        req.sx = (uint16_t)old_r->x;
        req.sy = 0;
        req.w = (uint16_t)old_r->w;
        req.h = 1;
        req.mode = GFX_BLIT_COPY;
        for (row = 0; row < old_r->h; row++) {
            kmemcpy(rowbuf, back + (uint32_t)sy * fb->stride, fb->stride);
            req.dy = (uint16_t)dy;
            fb_bitblt_asm(&req);
            sy += step;
            dy += step;
        }
    }

    gfx_queue_present(new_r.x, new_r.y, new_r.w, new_r.h);
    nu = rect_subtract(old_r, &new_r, uncovered);
    for (i = 0; i < nu; i++)
        expose_screen_rect(&uncovered[i]);
    return 1;
}

int ui_win_move(int win, int x, int y)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    gfx_rect_t old_r;
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    win_damage_rect(w, &old_r);
    win_clamp_pos(w, x, y);
    if (w->shaded) {
        expose_screen_rect(&old_r);
        redraw_title_only(win);
        return 0;
    }
    if (win_move_blit_fast(win, w, &old_r))
        return 0;
    expose_screen_rect(&old_r);
    damage_win(w);
    post_redraw();
    return 0;
}

int ui_win_resize(int win, int new_w, int new_h)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    ui_event_t ev;
    gfx_rect_t old_r;
    gfx_rect_t c;

    if (!w || !cur || w->pid != cur->pid)
        return -1;
    if (w->shaded)
        w->shaded = 0;
    win_clamp_size(w, &new_w, &new_h);
    if (w->w == (int16_t)new_w && w->h == (int16_t)new_h)
        return 0;
    win_damage_rect(w, &old_r);
    w->w = (int16_t)new_w;
    w->h = (int16_t)new_h;
    w->ext_w = 0;
    w->ext_h = 0;
    win_clamp_pos(w, w->x, w->y);
    expose_screen_rect(&old_r);
    damage_win(w);

    win_view_screen(w, &c);
    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_RESIZE;
    ev.win = (uint16_t)win;
    ev.x = c.w;
    ev.y = c.h;
    ev_push(&ev);
    post_redraw();
    return 0;
}

int ui_win_set_geom(int win, const gfx_rect_t *r)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    int nw, nh;

    if (!w || !cur || w->pid != cur->pid || !r)
        return -1;
    nw = r->w;
    nh = r->h;
    win_clamp_size(w, &nw, &nh);
    /* Shrink first so a move toward the bottom/right is not clamped
     * against the old, larger size. Grow after the move for the same reason. */
    if (nw < w->w || nh < w->h) {
        if (ui_win_resize(win, nw, nh) != 0)
            return -1;
        if (ui_win_move(win, r->x, r->y) != 0)
            return -1;
    } else {
        if (ui_win_move(win, r->x, r->y) != 0)
            return -1;
        if (ui_win_resize(win, nw, nh) != 0)
            return -1;
    }
    win_clamp_pos(w, r->x, r->y);
    return 0;
}

int ui_win_invalidate(int win, const gfx_rect_t *r)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    gfx_rect_t content;
    gfx_rect_t sr;

    if (!w || !cur || w->pid != cur->pid)
        return -1;
    if (w->minimized)
        return 0;
    win_content_screen(w, &content);
    if (!r) {
        win_mark_dirty(w, &content, 0);
    } else {
        gfx_rect_t view;
        win_view_screen(w, &view);
        sr.x = (int16_t)(view.x + r->x - w->scroll_x);
        sr.y = (int16_t)(view.y + r->y - w->scroll_y);
        sr.w = r->w;
        sr.h = r->h;
        if (!rect_intersect(&sr, &sr, &view))
            return 0;
        win_mark_dirty(w, &sr, 0);
    }
    post_redraw();
    return 0;
}

int ui_win_xor_rect(int win, const gfx_rect_t *r)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    gfx_rect_t view, sr;

    if (!w || !cur || w->pid != cur->pid || !r)
        return -1;
    if (w->minimized || w->shaded)
        return 0;
    win_view_screen(w, &view);
    sr.x = (int16_t)(view.x + r->x - w->scroll_x);
    sr.y = (int16_t)(view.y + r->y - w->scroll_y);
    sr.w = r->w;
    sr.h = r->h;
    if (!rect_intersect(&sr, &sr, &view))
        return 0;

    if (!w->dirty_on && !w->chrome_dirty && !win_is_dimmed(win)) {
        ui_gui_lock();
        if (build_visible_pieces(win, &sr) == 1 &&
            g_pieces[0].x == sr.x && g_pieces[0].y == sr.y &&
            g_pieces[0].w == sr.w && g_pieces[0].h == sr.h) {
            gfx_set_origin(0, 0);
            gfx_reset_clip();
            gfx_invert_rect(sr.x, sr.y, sr.w, sr.h);
            gfx_present_rect(sr.x, sr.y, sr.w, sr.h);
            ui_gui_unlock();
            return 0;
        }
        ui_gui_unlock();
    }
    return ui_win_invalidate(win, r);
}

int ui_win_set_flags(int win, uint32_t flags)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    gfx_rect_t old_r;
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    win_damage_rect(w, &old_r);
    w->flags = flags & ~(UI_WF_START_FULLSCREEN | UI_WF_START_MAXIMIZED);
    expose_screen_rect(&old_r);
    damage_win(w);
    post_redraw();
    return 0;
}

int ui_win_set_title(int win, const char *title)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    ui_gui_lock();
    w->title[0] = '\0';
    if (title)
        kstrncpy(w->title, title, UI_TITLE_MAX);
    redraw_title_only(win);
    if (g_frame_depth == 0)
        gfx_flush_present();
    ui_gui_unlock();
    return 0;
}

static int win_minimize_internal(int win, int minimized)
{
    ui_win_t *w = win_get(win);
    ui_event_t ev;
    gfx_rect_t old_r;

    if (!w || (w->flags & UI_WF_MODAL))
        return -1;
    minimized = minimized ? 1 : 0;
    if (w->minimized == (uint8_t)minimized)
        return 0;
    if (minimized) {
        win_damage_rect(w, &old_r);
        w->minimized = 1;
        expose_screen_rect(&old_r);
        if (g_active_win == win)
            set_active_win(find_next_activatable());
    } else {
        w->minimized = 0;
        order_insert_layer(win - 1);
        damage_win(w);
        if (!(w->flags & UI_WF_NO_ACTIVATE))
            set_active_win(win);
    }
    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_MINIMIZE;
    ev.win = (uint16_t)win;
    ev.key = (uint16_t)minimized;
    ev_push(&ev);
    post_redraw();
    return 0;
}

int ui_win_minimize(int win, int minimized)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    return win_minimize_internal(win, minimized);
}

static int win_maximize_apply(int win, int maximized, int present)
{
    ui_win_t *w = win_get(win);
    gfx_rect_t wa;
    gfx_rect_t old_r;

    if (!w || (w->flags & UI_WF_MODAL) || !(w->flags & UI_WF_RESIZABLE))
        return -1;
    maximized = maximized ? 1 : 0;
    if (w->maximized == (uint8_t)maximized)
        return 0;
    win_damage_rect(w, &old_r);
    if (maximized) {
        if (w->shaded) {
            w->h = w->unshaded_h;
            w->shaded = 0;
        }
        w->saved_x = w->x;
        w->saved_y = w->y;
        w->saved_w = w->w;
        w->saved_h = w->h;
        if (g_dock_hide_on_max) {
            fb_info_t *fb = gfx_fb();
            wa.x = 0;
            wa.y = 0;
            wa.w = (int16_t)fb->width;
            wa.h = (int16_t)fb->height;
        } else {
            ui_get_work_area(&wa);
        }
        w->x = wa.x;
        w->y = wa.y;
        w->w = wa.w;
        w->h = wa.h;
        w->maximized = 1;
    } else {
        w->x = w->saved_x;
        w->y = w->saved_y;
        w->w = w->saved_w;
        w->h = w->saved_h;
        w->maximized = 0;
    }
    if (present) {
        ui_event_t ev;
        gfx_rect_t c;

        expose_screen_rect(&old_r);
        damage_win(w);
        win_content_screen(w, &c);
        kmemset(&ev, 0, sizeof(ev));
        ev.type = UI_EV_RESIZE;
        ev.win = (uint16_t)win;
        ev.x = c.w;
        ev.y = c.h;
        ev_push(&ev);
        post_redraw();
    }
    return 0;
}

static int win_maximize_internal(int win, int maximized)
{
    return win_maximize_apply(win, maximized, 1);
}

int ui_win_maximize(int win, int maximized)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    return win_maximize_internal(win, maximized);
}

int ui_set_dock_hide_on_max(int enabled)
{
    g_dock_hide_on_max = enabled ? 1 : 0;
    return 0;
}

static int win_fullscreen_apply(int win, int fullscreen, int present)
{
    ui_win_t *w = win_get(win);
    fb_info_t *fb = gfx_fb();
    ui_win_menus_t *m;
    gfx_rect_t old_r;

    if (!w || (w->flags & UI_WF_MODAL))
        return -1;
    if (!win_can_fullscreen(w))
        return -1;
    fullscreen = fullscreen ? 1 : 0;
    if (w->fullscreen == (uint8_t)fullscreen)
        return 0;

    if (g_menu_open && g_menu_win == win)
        menu_close();
    win_damage_rect(w, &old_r);
    m = win_menus(w);

    if (fullscreen) {
        if (w->shaded) {
            w->h = w->unshaded_h;
            w->shaded = 0;
        }
        if (!w->maximized) {
            w->saved_x = w->x;
            w->saved_y = w->y;
            w->saved_w = w->w;
            w->saved_h = w->h;
        }
        w->fs_saved_flags = w->flags;
        w->fs_saved_layer = w->layer;
        w->fs_saved_menu_vis = m ? m->visible : 0;
        w->fs_menu_hover = 0;
        w->fs_chrome_hover = 0;
        w->fullscreen = 1;
        w->maximized = 0;
        w->flags = (w->flags & ~(UI_WF_TITLEBAR | UI_WF_SLIM_TITLE |
                                 UI_WF_CLOSE_BTN | UI_WF_MIN_BTN |
                                 UI_WF_MAX_BTN | UI_WF_SHADE_BTN |
                                 UI_WF_RESIZABLE | UI_WF_MOVABLE |
                                 UI_WF_BORDER | UI_WF_DOUBLE_BORDER |
                                 UI_WF_SHADOW)) | UI_WF_CUSTOM;
        /* Stay on the document layer so later apps can raise above fullscreen. */
        w->x = 0;
        w->y = 0;
        w->w = (int16_t)fb->width;
        w->h = (int16_t)fb->height;
        order_insert_layer(win - 1);
        set_active_win(win);
    } else {
        w->fullscreen = 0;
        w->shaded = 0;
        w->fs_menu_hover = 0;
        w->fs_chrome_hover = 0;
        w->flags = w->fs_saved_flags;
        w->layer = w->fs_saved_layer;
        w->x = w->saved_x;
        w->y = w->saved_y;
        w->w = w->saved_w;
        w->h = w->saved_h;
        if (m)
            w->fs_saved_menu_vis = m->visible;
        order_insert_layer(win - 1);
    }

    if (present) {
        ui_event_t ev;
        gfx_rect_t c;

        expose_screen_rect(&old_r);
        damage_win(w);
        win_content_screen(w, &c);
        kmemset(&ev, 0, sizeof(ev));
        ev.type = UI_EV_RESIZE;
        ev.win = (uint16_t)win;
        ev.x = c.w;
        ev.y = c.h;
        ev_push(&ev);
        post_redraw();
    }
    return 0;
}

static int win_fullscreen_internal(int win, int fullscreen)
{
    int rc;

    ui_gui_lock();
    rc = win_fullscreen_apply(win, fullscreen, 1);
    ui_gui_unlock();
    return rc;
}

static void win_apply_create_state(int win)
{
    ui_win_t *w = win_get(win);
    int want_fs;
    int want_max;

    if (!w)
        return;
    want_fs = (w->flags & UI_WF_START_FULLSCREEN) != 0;
    want_max = (w->flags & UI_WF_START_MAXIMIZED) != 0;
    w->flags &= ~(UI_WF_START_FULLSCREEN | UI_WF_START_MAXIMIZED);
    if (want_fs) {
        if (win_fullscreen_apply(win, 1, 0) == 0)
            return;
        want_max = 1;
    }
    if (want_max)
        (void)win_maximize_apply(win, 1, 0);
}

int ui_win_fullscreen(int win, int fullscreen)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    return win_fullscreen_internal(win, fullscreen);
}

static int win_shade_internal(int win, int shaded)
{
    ui_win_t *w = win_get(win);
    gfx_rect_t old_r;
    ui_event_t ev;
    int th;
    int bw;
    int fs;

    if (!w || (w->flags & UI_WF_MODAL))
        return -1;
    fs = w->fullscreen != 0;
    if (fs) {
        if (!(w->fs_saved_flags & UI_WF_TITLEBAR))
            return -1;
        th = title_flags_short(w->fs_saved_flags) ? UI_SLIM_TITLE_H : UI_TITLE_H;
    } else {
        th = win_title_h(w);
        if (th <= 0)
            return -1;
    }
    shaded = shaded ? 1 : 0;
    if (w->shaded == (uint8_t)shaded)
        return 0;
    win_damage_rect(w, &old_r);
    if (shaded) {
        if (fs) {
            /* Shade a fullscreen window at its saved non-fullscreen title bar:
             * restore the original chrome and frame, keeping fullscreen state
             * so unshading brings the app straight back to fullscreen. */
            fb_info_t *fb = gfx_fb();
            w->fs_chrome_hover = 0;
            w->fs_menu_hover = 0;
            w->flags = w->fs_saved_flags;
            w->x = w->saved_x;
            w->y = w->saved_y;
            w->w = w->saved_w;
            bw = win_border_w(w);
            w->unshaded_h = (int16_t)fb->height;
            w->h = (int16_t)(2 * bw + th);
            w->shaded = 1;
        } else {
            bw = win_border_w(w);
            w->unshaded_h = w->h;
            w->h = (int16_t)(2 * bw + th);
            w->shaded = 1;
        }
        w->dirty_on = 0;
        w->chrome_dirty = 0;
        expose_screen_rect(&old_r);
        redraw_title_only(win);
    } else {
        if (fs) {
            fb_info_t *fb = gfx_fb();
            w->shaded = 0;
            w->x = 0;
            w->y = 0;
            w->w = (int16_t)fb->width;
            w->h = (int16_t)fb->height;
            w->flags = (w->fs_saved_flags & ~(UI_WF_TITLEBAR | UI_WF_SLIM_TITLE |
                                              UI_WF_CLOSE_BTN | UI_WF_MIN_BTN |
                                              UI_WF_MAX_BTN | UI_WF_SHADE_BTN |
                                              UI_WF_RESIZABLE | UI_WF_MOVABLE |
                                              UI_WF_BORDER | UI_WF_DOUBLE_BORDER |
                                              UI_WF_SHADOW)) | UI_WF_CUSTOM;
            w->fs_chrome_hover = 0;
            w->fs_menu_hover = 0;
            damage_win(w);
        } else {
            w->h = w->unshaded_h;
            w->shaded = 0;
            win_clamp_pos(w, w->x, w->y);
            damage_win(w);
        }
    }
    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_SHADE;
    ev.win = (uint16_t)win;
    ev.key = (uint16_t)shaded;
    ev_push(&ev);
    post_redraw();
    return 0;
}

int ui_win_shade(int win, int shaded)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    return win_shade_internal(win, shaded);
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
    out->type = w->type;
    out->parent = w->parent;
    out->flags = w->flags;
    out->min_w = w->min_w;
    out->min_h = w->min_h;
    out->max_w = w->max_w;
    out->max_h = w->max_h;
    return 0;
}

/* Returns content-local rect: (0, 0, content_w, content_h) */
int ui_win_set_overflow(int win, int mode)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    if (mode < UI_OVERFLOW_SCROLL || mode > UI_OVERFLOW_CLIP)
        return -1;
    if (w->overflow == (uint8_t)mode)
        return 0;
    w->overflow = (uint8_t)mode;
    w->ext_w = 0;
    w->ext_h = 0;
    if (mode == UI_OVERFLOW_CLIP) {
        w->ov_v = 0;
        w->ov_h = 0;
        w->scroll_x = 0;
        w->scroll_y = 0;
    }
    damage_win(w);
    post_redraw();
    return 0;
}

int ui_win_set_content_size(int win, int wdt, int hgt)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    if (wdt < 0) wdt = 0;
    if (hgt < 0) hgt = 0;
    w->set_cw = (int16_t)wdt;
    w->set_ch = (int16_t)hgt;
    damage_win(w);
    post_redraw();
    return 0;
}

int ui_win_get_scroll(int win, int *x, int *y)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    if (x)
        *x = w->scroll_x;
    if (y)
        *y = w->scroll_y;
    return 0;
}

int ui_win_set_scroll(int win, int x, int y)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    gfx_rect_t view;
    int ext_w;
    int ext_h;
    int max_x;
    int max_y;

    if (!w || !cur || w->pid != cur->pid)
        return -1;
    win_view_screen(w, &view);
    ext_w = w->set_cw > 0 ? w->set_cw : w->ext_w;
    ext_h = w->set_ch > 0 ? w->set_ch : w->ext_h;
    max_x = ext_w - view.w;
    max_y = ext_h - view.h;
    if (max_x < 0)
        max_x = 0;
    if (max_y < 0)
        max_y = 0;
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (x > max_x)
        x = max_x;
    if (y > max_y)
        y = max_y;
    if (w->scroll_x == (int16_t)x && w->scroll_y == (int16_t)y)
        return 0;
    w->scroll_x = (int16_t)x;
    w->scroll_y = (int16_t)y;
    damage_win(w);
    post_redraw();
    return 0;
}

int ui_win_content(int win, gfx_rect_t *out)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    gfx_rect_t sr;
    if (!w || !out || !cur || w->pid != cur->pid)
        return -1;
    win_view_screen(w, &sr);
    out->x = 0;
    out->y = 0;
    out->w = sr.w;
    out->h = sr.h;
    return 0;
}

int ui_win_raise(int win)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    if (w->minimized) {
        w->minimized = 0;
        order_insert_layer(win - 1);
        damage_win(w);
        post_redraw();
    } else {
        raise_win_smart(win);
    }
    if (!(w->flags & UI_WF_NO_ACTIVATE))
        set_active_win(win);
    return 0;
}

int ui_win_begin_draw(int win)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    gfx_rect_t sr;

    if (!w || !cur || w->pid != cur->pid || w->minimized || w->shaded)
        return -1;
    win_view_screen(w, &sr);
    if (sr.w <= 0 || sr.h <= 0)
        return -1;

    ui_gui_lock();
    if (g_tip_save.buf && win != g_tip_save_win)
        tooltip_save_invalidate();
    gfx_extent_begin();
    g_draw_preserve = 0;
    if (ui_client_cur() && ui_client_cur()->redraw_live) {
        /* Chrome damage always expands to the full window so borders,
         * menus, and the grow box are painted on the first show. */
        if (w->chrome_dirty) {
            gfx_rect_t wr;
            win_damage_rect(w, &wr);
            w->dirty = wr;
            w->dirty_on = 1;
        }
        /* Automatically skip windows that have no dirty region! */
        if (!w->dirty_on) {
            gfx_extent_end(0);
            ui_gui_unlock();
            return -1;
        }
        g_piece_n = build_visible_pieces(win, &w->dirty);
        g_piece_i = 0;
        g_draw_win = win;
        if (g_piece_n <= 0 || !apply_draw_piece(win)) {
            /* Keep chrome_dirty so a later draw can still finish the frame. */
            w->dirty_on = 0;
            gfx_extent_end(0);
            ui_gui_unlock();
            return -1;
        }
        return 0;
    }

    /* Widget events already paint with the fast in-place path. A later
     * ui_win_begin_draw() in the same event must not wipe that work with a
     * full-window redraw unless the app marked damage. */
    if (w->chrome_dirty) {
        gfx_rect_t wr;
        win_damage_rect(w, &wr);
        w->dirty = wr;
        w->dirty_on = 1;
        g_piece_n = build_visible_pieces(win, &w->dirty);
    } else if (w->dirty_on) {
        g_piece_n = build_visible_pieces(win, &w->dirty);
    } else if (ui_client_cur() && ui_client_cur()->widget_fast) {
        gfx_extent_end(0);
        ui_gui_unlock();
        return -1;
    } else {
        g_piece_n = build_visible_pieces(win, &sr);
    }
    g_piece_i = 0;
    g_draw_win = win;
    if (g_piece_n <= 0 || !apply_draw_piece(win)) {
        gfx_extent_end(0);
        ui_gui_unlock();
        return -1;
    }
    return 0;
}

/* Begin a fast in-place scroll draw preserving existing pixels.
 * Succeeds when the window is clean and not covered by another app.
 * Desktop chrome may overlap; those pixels are saved and restored.
 * Callers fall back to ui_win_invalidate() when this returns -1. */
void ui_note_widget_fast(void)
{
    ui_client_t *c = ui_client_cur();
    if (c)
        c->widget_fast = 1;
}

int ui_win_begin_scroll(int win)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    gfx_rect_t sr;
    int occ;

    if (!w || !cur || w->pid != cur->pid || w->minimized || w->shaded)
        return -1;
    if ((ui_client_cur() && ui_client_cur()->redraw_live) ||
        w->dirty_on || w->chrome_dirty || win_is_dimmed(win))
        return -1;
    win_view_screen(w, &sr);
    if (sr.w <= 0 || sr.h <= 0)
        return -1;

    ui_gui_lock();
    if (g_tip_save.buf && win != g_tip_save_win)
        tooltip_save_invalidate();
    chrome_save_clear();
    occ = win_view_occlusion(win, &sr);
    if (occ == 2) {
        ui_gui_unlock();
        return -1;
    }
    if (occ == 1) {
        if (!chrome_save_above(win, &sr)) {
            ui_gui_unlock();
            return -1;
        }
        g_piece_n = 1;
        g_pieces[0] = sr;
    } else {
        g_piece_n = build_visible_pieces(win, &sr);
        if (g_piece_n != 1 ||
            g_pieces[0].x != sr.x || g_pieces[0].y != sr.y ||
            g_pieces[0].w != sr.w || g_pieces[0].h != sr.h) {
            g_piece_n = 0;
            ui_gui_unlock();
            return -1;
        }
    }

    g_piece_i = 0;
    g_draw_win = win;
    g_draw_preserve = 1;
    if (!apply_draw_piece(win)) {
        g_draw_preserve = 0;
        g_draw_win = 0;
        g_piece_n = 0;
        chrome_save_clear();
        ui_gui_unlock();
        return -1;
    }
    gfx_dirty_begin();
    return 0;
}

/* Redraw-only scroll transaction for windows that are partially covered by
 * other windows. No pixels are shifted; the caller paints the full viewport
 * once per visible piece, using ui_win_more_draw(), and existing occluders are
 * preserved by the compositor's piece clipping. */
int ui_win_begin_scroll_redraw(int win)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    gfx_rect_t sr;

    if (!w || !cur || w->pid != cur->pid || w->minimized || w->shaded)
        return -1;
    if ((ui_client_cur() && ui_client_cur()->redraw_live) ||
        w->dirty_on || w->chrome_dirty || win_is_dimmed(win))
        return -1;
    win_view_screen(w, &sr);
    if (sr.w <= 0 || sr.h <= 0)
        return -1;

    ui_gui_lock();
    if (g_tip_save.buf && win != g_tip_save_win)
        tooltip_save_invalidate();
    chrome_save_clear();
    g_piece_n = build_visible_pieces(win, &sr);
    if (g_piece_n <= 0) {
        ui_gui_unlock();
        return -1;
    }
    g_piece_i = 0;
    g_draw_win = win;
    g_draw_preserve = 1;
    if (!apply_draw_piece(win)) {
        g_draw_preserve = 0;
        g_draw_win = 0;
        g_piece_n = 0;
        ui_gui_unlock();
        return -1;
    }
    g_ui_perf.scroll_redraws++;
    gfx_dirty_begin();
    return 0;
}

int ui_in_preserve_draw(void)
{
    return g_draw_preserve;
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

/* Returns 1 when the content rect changed and a follow-up redraw was posted. */
static int win_apply_overflow(int win)
{
    ui_win_t *w = win_get(win);
    gfx_rect_t ext;
    gfx_rect_t full;
    gfx_rect_t wa;
    int had;
    int ext_w;
    int ext_h;
    int need_v;
    int need_h;
    int view_w;
    int view_h;
    uint8_t old_v;
    uint8_t old_h;

    if (!w)
        return 0;
    kmemset(&ext, 0, sizeof(ext));
    had = gfx_extent_end(&ext);
    if (w->overflow == UI_OVERFLOW_CLIP) {
        w->ov_v = 0;
        w->ov_h = 0;
        w->scroll_x = 0;
        w->scroll_y = 0;
        return 0;
    }

    if (w->set_cw > 0) {
        ext.x = 0;
        ext.w = w->set_cw;
        had = 1;
    }
    if (w->set_ch > 0) {
        ext.y = 0;
        ext.h = w->set_ch;
        had = 1;
    }
    if (!had && w->set_cw <= 0 && w->set_ch <= 0)
        return 0;

    ext_w = had ? (int)ext.x + (int)ext.w : 0;
    ext_h = had ? (int)ext.y + (int)ext.h : 0;
    if (ext.x < 0)
        ext_w = (int)ext.w;
    if (ext.y < 0)
        ext_h = (int)ext.h;
    w->ext_w = (int16_t)ext_w;
    w->ext_h = (int16_t)ext_h;

    win_content_screen(w, &full);

    if (w->overflow == UI_OVERFLOW_RESIZE) {
        int nw = w->w;
        int nh = w->h;
        if (ext_w > full.w)
            nw += ext_w - full.w;
        if (ext_h > full.h)
            nh += ext_h - full.h;
        ui_get_work_area(&wa);
        win_clamp_size(w, &nw, &nh);
        if (w->x + nw > wa.x + wa.w)
            nw = wa.x + wa.w - w->x;
        if (w->y + nh > wa.y + wa.h)
            nh = wa.y + wa.h - w->y;
        if (nw > w->w || nh > w->h) {
            gfx_rect_t old_r;
            win_damage_rect(w, &old_r);
            w->w = (int16_t)nw;
            w->h = (int16_t)nh;
            expose_screen_rect(&old_r);
            damage_win(w);
            post_redraw();
            win_content_screen(w, &full);
            if (ext_w <= full.w && ext_h <= full.h) {
                w->ov_v = 0;
                w->ov_h = 0;
                return 1;
            }
        } else if (ext_w <= full.w && ext_h <= full.h) {
            w->ov_v = 0;
            w->ov_h = 0;
            return 0;
        }
        /* Could not grow enough: fall through to scrollbars. */
    }

    view_w = full.w;
    view_h = full.h;
    /* Focus rings and 1px frames sit a couple of pixels outside widgets.
     * Treat only real overflow as needing bars. */
    need_v = ext_h > view_h + 3;
    need_h = ext_w > view_w + 3;
    if (need_v)
        view_w -= UI_SCROLLBAR_W;
    if (need_h)
        view_h -= UI_SCROLLBAR_W;
    if (ext_h > view_h + 3)
        need_v = 1;
    if (ext_w > view_w + 3)
        need_h = 1;
    if (view_w < 8) need_v = 0;
    if (view_h < 8) need_h = 0;

    old_v = w->ov_v;
    old_h = w->ov_h;
    w->ov_v = (uint8_t)need_v;
    w->ov_h = (uint8_t)need_h;
    win_sync_overflow_sb(w);
    if (old_v != w->ov_v || old_h != w->ov_h) {
        w->chrome_dirty = 1;
        damage_win(w);
        post_redraw();
        return 1;
    }
    return 0;
}

void ui_win_end_draw(void)
{
    int p;
    int dimmed = win_is_dimmed(g_draw_win);
    int keep_dirty = 0;
    ui_win_t *w = win_get(g_draw_win);

    /* Apply API-wide dim veil if blocked by a critical modal, then present.
     * Origin is screen-space here, so keep this out of content extent. */
    if (dimmed) {
        gfx_extent_enable(0);
        gfx_set_origin(0, 0);
        for (p = 0; p < g_piece_n; p++) {
            gfx_set_clip(&g_pieces[p]);
            gfx_dim_rect(g_pieces[p].x, g_pieces[p].y,
                         g_pieces[p].w, g_pieces[p].h);
        }
    }
    if (w) {
        /* A size change posts another redraw. Leave dirty set so that redraw
         * actually paints; clearing it here left the first frame too small. */
        keep_dirty = win_apply_overflow(g_draw_win);
    }
    if (w)
        win_draw_overflow_bars(w);

    if (w && (w->ov_v || w->ov_h)) {
        gfx_rect_t vr, hr;
        win_ov_bar_rects(w, &vr, &hr);
        if (w->ov_v)
            gfx_queue_present(vr.x, vr.y, vr.w, vr.h);
        if (w->ov_h)
            gfx_queue_present(hr.x, hr.y, hr.w, hr.h);
    }

    /* Queue drawn pieces for single atomic frame commit */
    if (g_draw_preserve) {
        gfx_rect_t dirty_r;
        if (gfx_dirty_end(&dirty_r)) {
            gfx_queue_present(dirty_r.x, dirty_r.y, dirty_r.w, dirty_r.h);
        }
    } else {
        for (p = 0; p < g_piece_n; p++) {
            gfx_queue_present(g_pieces[p].x, g_pieces[p].y,
                              g_pieces[p].w, g_pieces[p].h);
        }
    }
    /* Restore chrome only when it was damaged outside the already-drawn dirty rect. */
    if (w && w->chrome_dirty) {
        gfx_rect_t wr;
        win_damage_rect(w, &wr);
        if (!w->dirty_on ||
            w->dirty.x > wr.x || w->dirty.y > wr.y ||
            w->dirty.x + w->dirty.w < wr.x + wr.w ||
            w->dirty.y + w->dirty.h < wr.y + wr.h) {
            int n = build_visible_pieces(g_draw_win, &wr);
            gfx_set_origin(0, 0);
            gfx_extent_enable(0);
            for (p = 0; p < n; p++) {
                gfx_set_clip(&g_pieces[p]);
                draw_window(w, g_draw_win, 0);
                if (dimmed)
                    gfx_dim_rect(g_pieces[p].x, g_pieces[p].y,
                                 g_pieces[p].w, g_pieces[p].h);
                gfx_queue_present(g_pieces[p].x, g_pieces[p].y,
                                  g_pieces[p].w, g_pieces[p].h);
            }
        }
    }
    if (w && win_fs_overlay_on(w)) {
        gfx_rect_t ov;
        win_fs_overlay_rect(w, &ov);
        gfx_set_origin(0, 0);
        gfx_extent_enable(0);
        gfx_set_clip(&ov);
        draw_fs_overlay(w, g_draw_win);
        gfx_reset_clip();
        gfx_queue_present(ov.x, ov.y, ov.w, ov.h);
    }
    if (g_chrome_save_n > 0)
        chrome_save_restore();
    if (w && !keep_dirty) {
        w->dirty_on = 0;
        w->chrome_dirty = 0;
    }
    /* Restoring the busy snapshot discards this paint, for example the
     * area a dialog exposed just before the busy box appeared. */
    if (w && g_busy_snap_owned)
        g_busy_painted |= 1UL << (g_draw_win - 1);
    g_piece_n = 0;
    g_piece_i = 0;
    g_draw_win = 0;
    g_draw_preserve = 0;
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    if (!(ui_client_cur() && ui_client_cur()->redraw_live) && g_frame_depth == 0)
        gfx_flush_present();
    ui_gui_unlock();
    if (g_launch_wait_phase == 2 && proc_current() &&
        proc_current()->pid == g_launch_wait_pid) {
        g_launch_wait_phase = 0;
        g_launch_wait_pid = 0;
        g_launch_timed_out = 0;
        mouse_flush();
        kbd_gui_flush();
        g_last_buttons = mouse_buttons();
        cursor_set_busy(g_busy_depth > 0);
    }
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
        if (w->used && !w->minimized && w->pid == cur->pid)
            ids[n++] = (int)g_order[i] + 1;
    }
    return n;
}

int ui_win_list(int *ids, int max)
{
    proc_t *cur = proc_current();
    int i;
    int n = 0;

    if (!cur || !ids || max <= 0 || cur->pid != g_owner)
        return -1;
    for (i = 0; i < (int)g_order_n && n < max; i++) {
        ui_win_t *w = &g_wins[g_order[i]];
        if (w->used && !w->minimized)
            ids[n++] = (int)g_order[i] + 1;
    }
    return n;
}

static int ui_client_attached(uint16_t pid)
{
    ui_client_t *c = ui_client_pid(pid);
    return c && c->attached;
}

static int session_skip_type(uint16_t type)
{
    return type == UI_WIN_DESKTOP || type == UI_WIN_PANEL ||
           type == UI_WIN_POPUP || type == UI_WIN_TOOLTIP ||
           type == UI_WIN_TOAST || type == UI_WIN_OVERLAY;
}

static void fill_win_info(int win, ui_win_t *w, ui_win_info_t *out)
{
    int i;
    kmemset(out, 0, sizeof(*out));
    out->id = (uint16_t)win;
    out->pid = w->pid;
    out->type = w->type;
    out->flags = (uint16_t)w->flags;
    out->minimized = w->minimized;
    out->shaded = w->shaded;
    out->focused = (g_active_win == win) ? 1 : 0;
    out->state_flags = (uint8_t)((w->maximized ? UI_WINFO_MAXIMIZED : 0U) |
                                 (w->fullscreen ? UI_WINFO_FULLSCREEN : 0U) |
                                 (w->unsaved ? UI_WINFO_UNSAVED : 0U));
    kstrncpy(out->title, w->title, UI_WIN_INFO_TITLE - 1);
    out->title[UI_WIN_INFO_TITLE - 1] = '\0';
    for (i = 0; i < PROC_MAX; i++) {
        proc_t *p = proc_get(i);
        if (p && p->state != PROC_UNUSED && p->pid == w->pid) {
            kstrncpy(out->app, p->name, UI_WIN_INFO_APP - 1);
            out->app[UI_WIN_INFO_APP - 1] = '\0';
            break;
        }
    }
}

int ui_is_owner(void)
{
    proc_t *cur = proc_current();
    if (!cur || !g_active)
        return 0;
    return cur->pid == g_owner ? 1 : 0;
}

int ui_win_info(int win, ui_win_info_t *out)
{
    proc_t *cur = proc_current();
    ui_win_t *w = win_get(win);

    if (!cur || !out || !w)
        return -1;
    /* Desktop owner may inspect any window; apps may inspect their own. */
    if (cur->pid != g_owner && w->pid != cur->pid)
        return -1;
    fill_win_info(win, w, out);
    return 0;
}

int ui_win_set_unsaved(int win, int unsaved)
{
    proc_t *cur = proc_current();
    ui_win_t *w = win_get(win);

    if (!cur || !w || w->pid != cur->pid)
        return -1;
    w->unsaved = unsaved ? 1 : 0;
    return 0;
}

int ui_win_power_notify(int win, int action)
{
    proc_t *cur = proc_current();
    ui_win_t *w = win_get(win);
    ui_event_t ev;

    if (!cur || !w || !g_active || cur->pid != g_owner)
        return -1;
    if (w->power_pending)
        return -1;
    w->power_pending = 1;
    if (w->minimized) {
        w->minimized = 0;
        order_insert_layer(win - 1);
        damage_win(w);
    } else {
        raise_win_smart(win);
    }
    if (!(w->flags & UI_WF_NO_ACTIVATE))
        set_active_win(win);
    post_redraw();

    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_POWER_REQ;
    ev.win = (uint16_t)win;
    ev.key = (uint16_t)action;
    ev_push_client(ui_client_pid(w->pid), &ev);
    return 0;
}

int ui_win_power_reply(int win, int result)
{
    proc_t *cur = proc_current();
    ui_win_t *w = win_get(win);
    ui_event_t ev;

    if (!cur || !w || !g_active || w->pid != cur->pid)
        return -1;
    if (!w->power_pending)
        return -1;
    w->power_pending = 0;

    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_POWER_RESULT;
    ev.win = (uint16_t)win;
    ev.key = (uint16_t)(result == UI_POWER_CANCEL ? UI_POWER_CANCEL : UI_POWER_PROCEED);
    ev_push_client(ui_client_pid(g_owner), &ev);
    return 0;
}

static void power_win_gone(ui_win_t *w, int win)
{
    ui_event_t ev;

    if (!w || !w->power_pending)
        return;
    w->power_pending = 0;
    if (!g_active || !g_owner)
        return;
    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_POWER_RESULT;
    ev.win = (uint16_t)win;
    ev.key = UI_POWER_PROCEED;
    ev_push_client(ui_client_pid(g_owner), &ev);
}

int ui_session_list(ui_win_info_t *out, int max)
{
    proc_t *cur = proc_current();
    int i;
    int n = 0;

    if (!cur || !out || max <= 0 || cur->pid != g_owner)
        return -1;
    for (i = 0; i < UI_WIN_MAX && n < max; i++) {
        ui_win_t *w = &g_wins[i];
        if (!w->used || session_skip_type(w->type))
            continue;
        fill_win_info(i + 1, w, &out[n]);
        n++;
    }
    return n;
}

static int win_of_pid(uint16_t pid)
{
    int i;
    for (i = 0; i < UI_WIN_MAX; i++) {
        if (g_wins[i].used && g_wins[i].pid == pid)
            return i + 1;
    }
    return 0;
}

static void busy_cancel_interactions(void)
{
    if (g_menu_open)
        menu_close();
    if (g_drag_win || g_resize_win) {
        drag_erase_outline();
        g_drag_win = 0;
        g_resize_win = 0;
        g_resize_edges = 0;
    }
    g_capture_win = 0;
    g_implicit_cap = 0;
    g_armed_win = 0;
    g_armed_btn = BTN_NONE;
    gfx_float_label_hide();
}

static void busy_draw_box_locked(uint16_t snap_pid, const char *msg, int want_dim, int is_update)
{
    fb_info_t *fb = gfx_fb();
    gfx_text_req_t req;
    gfx_font_info_t fi;
    int font_id = ui_theme_font_chrome();
    int tw, fh, bw, bh, bx, by;
    int cancelable = (g_busy_flags & UI_BUSY_CANCELABLE) != 0;
    int show_progress = !cancelable && g_busy_progress_max > 0;
    int dimmed_now = 0;

    if (!msg || !msg[0] || !fb || !fb->width || !fb->height)
        return;

    kstrncpy(g_busy_msg, msg, sizeof(g_busy_msg) - 1);
    g_busy_msg[sizeof(g_busy_msg) - 1] = '\0';

    kmemset(&req, 0, sizeof(req));
    req.font_id = (int16_t)font_id;
    req.len = -1;
    req.style = GFX_TEXT_NORMAL;
    req.text = g_busy_msg;
    tw = gfx_measure_text_ex(&req);
    fh = (gfx_font_info(font_id, &fi) == 0 && fi.height > 0) ? (int)fi.height : 12;

    bw = tw + 40;
    if (bw < (cancelable || show_progress ? 200 : 180))
        bw = (cancelable || show_progress) ? 200 : 180;
    if (is_update && g_busy_box_shown && bw < g_busy_box_rect.w - 2)
        bw = g_busy_box_rect.w - 2;
    if (bw > (int)fb->width - 32)
        bw = (int)fb->width - 32;
    bh = cancelable ? (fh + 46) : (show_progress ? (fh + 40) : (fh + 26));
    bx = ((int)fb->width - bw) / 2;
    by = ((int)fb->height - bh) / 2;

    gfx_set_origin(0, 0);
    gfx_reset_clip();

    if (!is_update && want_dim && !g_sys_snap_ok && !g_busy_snap_owned) {
        gfx_flush_present();
        if (gfx_back_snapshot(snap_pid) == 0) {
            g_busy_snap_owned = 1;
            g_busy_painted = 0;
            gfx_dim_rect(0, 0, (int)fb->width, (int)fb->height);
            dimmed_now = 1;
        }
    }

    /* 2px Classic Mac drop shadow + solid white double-bordered box */
    gfx_fill_rect(bx + 2, by + bh, bw, 2, GFX_PAT_BLACK);
    gfx_fill_rect(bx + bw, by + 2, 2, bh, GFX_PAT_BLACK);
    gfx_fill_rect(bx, by, bw, bh, GFX_PAT_WHITE);
    gfx_box(bx, by, bw, bh, GFX_BOX_DOUBLE, GFX_PAT_WHITE);

    req.x = (int16_t)(bx + (bw - tw) / 2);
    req.y = (int16_t)((cancelable || show_progress) ? (by + 8) : (by + (bh - fh) / 2));
    gfx_draw_text_ex(&req);

    if (show_progress) {
        gfx_rect_t bar;
        ui_progress_t pb;
        char label[8];
        int pct = 0, li = 0;

        pct = (g_busy_progress * 100 + g_busy_progress_max / 2) / g_busy_progress_max;
        if (pct < 0)
            pct = 0;
        if (pct > 100)
            pct = 100;
        if (pct >= 100) {
            label[li++] = '1';
            label[li++] = '0';
            label[li++] = '0';
        } else {
            if (pct >= 10)
                label[li++] = (char)('0' + pct / 10);
            label[li++] = (char)('0' + pct % 10);
        }
        label[li++] = '%';
        label[li] = '\0';

        bar.x = (int16_t)(bx + 16);
        bar.y = (int16_t)(by + 8 + fh + 6);
        bar.w = (int16_t)(bw - 32);
        bar.h = 16;
        if (bar.w < 20)
            bar.w = 20;
        kmemset(&pb, 0, sizeof(pb));
        pb.value = g_busy_progress;
        pb.max = g_busy_progress_max;
        pb.label = label;
        ui_w_progress_draw(&bar, &pb);
    }

    if (cancelable) {
        g_busy_cancel_rect.x = (int16_t)(bx + (bw - 68) / 2);
        g_busy_cancel_rect.y = (int16_t)(by + 8 + fh + 6);
        g_busy_cancel_rect.w = 68;
        g_busy_cancel_rect.h = 16;
        ui_draw_button(&g_busy_cancel_rect, "Cancel", 0);
    } else {
        g_busy_cancel_rect.x = g_busy_cancel_rect.y = 0;
        g_busy_cancel_rect.w = g_busy_cancel_rect.h = 0;
    }

    g_busy_box_rect.x = (int16_t)bx;
    g_busy_box_rect.y = (int16_t)by;
    g_busy_box_rect.w = (int16_t)(bw + 2);
    g_busy_box_rect.h = (int16_t)(bh + 2);
    g_busy_box_shown = 1;

    if (dimmed_now)
        gfx_present_all();
    else
        gfx_present_rect(bx, by, bw + 2, bh + 2);
}

static void busy_repaint_lost(void)
{
    int i;

    if (!g_busy_painted)
        return;
    for (i = 0; i < UI_WIN_MAX; i++) {
        if ((g_busy_painted & (1UL << i)) && g_wins[i].used)
            damage_win(&g_wins[i]);
    }
    g_busy_painted = 0;
    post_redraw();
}

static void busy_hide_box_locked(void)
{
    if (!g_busy_box_shown)
        return;
    g_busy_box_shown = 0;
    if (g_busy_snap_owned) {
        g_busy_snap_owned = 0;
        if (gfx_back_restore_snapshot() == 0) {
            gfx_present_all();
            busy_repaint_lost();
            return;
        }
    }
    expose_screen_rect(&g_busy_box_rect);
    post_redraw();
    gfx_flush_present();
}

static void launch_wait_abort_locked(void)
{
    if (g_launch_wait_phase == 0)
        return;
    g_launch_wait_phase = 0;
    g_launch_wait_pid = 0;
    g_launch_timed_out = 0;
    if (g_busy_depth == 0)
        busy_hide_box_locked();
    mouse_flush();
    kbd_gui_flush();
    g_last_buttons = mouse_buttons();
    cursor_set_busy(g_busy_depth > 0);
}

int ui_is_busy_blocking(void)
{
    return g_active && (g_busy_depth > 0 || g_launch_wait_phase > 0);
}

int ui_busy_begin(const char *msg, uint32_t flags)
{
    proc_t *cur = proc_current();
    int show_box;

    if (!g_active || !cur || !ui_client_attached(cur->pid))
        return -1;

    ui_gui_lock();
    if (g_busy_depth > 0 && g_busy_pid != cur->pid) {
        ui_gui_unlock();
        return -1;
    }

    if (g_busy_depth == 0) {
        busy_cancel_interactions();
        g_busy_pid = cur->pid;
        g_busy_flags = flags;
        g_busy_depth = 1;
        g_busy_cancel = 0;
        g_busy_progress = 0;
        g_busy_progress_max = 0;
        g_busy_cancel_rect.x = g_busy_cancel_rect.y = 0;
        g_busy_cancel_rect.w = g_busy_cancel_rect.h = 0;
        g_auto_busy_ticks = 0;
        if (g_auto_busy) {
            g_auto_busy = 0;
            cursor_set_auto_busy(0);
        }
        cursor_set_busy(1);
        mouse_flush();
        kbd_gui_flush();
    } else {
        g_busy_depth++;
    }

    show_box = (msg && msg[0] && !(flags & UI_BUSY_CURSOR_ONLY));
    if (show_box) {
        busy_draw_box_locked(cur->pid, msg, !(flags & UI_BUSY_NO_DIM),
                             g_busy_box_shown ? 1 : 0);
    }
    ui_gui_unlock();
    return 0;
}

int ui_busy_update(const char *msg)
{
    proc_t *cur = proc_current();

    if (!g_active || !cur || g_busy_depth <= 0 || g_busy_pid != cur->pid)
        return -1;
    if (!msg || !msg[0])
        return 0;

    ui_gui_lock();
    g_busy_progress = 0;
    g_busy_progress_max = 0;
    if (!(g_busy_flags & UI_BUSY_CURSOR_ONLY)) {
        busy_draw_box_locked(cur->pid, msg, !(g_busy_flags & UI_BUSY_NO_DIM),
                             g_busy_box_shown ? 1 : 0);
    }
    ui_gui_unlock();
    return 0;
}

int ui_busy_progress(const char *msg, int value, int max)
{
    proc_t *cur = proc_current();

    if (!g_active || !cur || g_busy_depth <= 0 || g_busy_pid != cur->pid)
        return -1;
    if (max <= 0) {
        g_busy_progress = 0;
        g_busy_progress_max = 0;
    } else {
        if (value < 0)
            value = 0;
        if (value > max)
            value = max;
        g_busy_progress = value;
        g_busy_progress_max = max;
    }
    if (msg && msg[0]) {
        kstrncpy(g_busy_msg, msg, sizeof(g_busy_msg) - 1);
        g_busy_msg[sizeof(g_busy_msg) - 1] = '\0';
    }
    if (g_busy_msg[0] && !(g_busy_flags & UI_BUSY_CURSOR_ONLY)) {
        ui_gui_lock();
        busy_draw_box_locked(cur->pid, g_busy_msg, !(g_busy_flags & UI_BUSY_NO_DIM),
                             g_busy_box_shown ? 1 : 0);
        ui_gui_unlock();
    }
    return 0;
}

int ui_busy_cancelled(void)
{
    proc_t *cur = proc_current();

    if (!g_active || !cur || g_busy_depth <= 0 || g_busy_pid != cur->pid)
        return 0;
    return g_busy_cancel ? 1 : 0;
}

int ui_busy_end(void)
{
    proc_t *cur = proc_current();

    if (!g_active || !cur || g_busy_depth <= 0 || g_busy_pid != cur->pid)
        return -1;

    ui_gui_lock();
    g_busy_depth--;
    if (g_busy_depth == 0) {
        g_busy_pid = 0;
        g_busy_flags = 0;
        g_busy_cancel = 0;
        g_busy_progress = 0;
        g_busy_progress_max = 0;
        g_busy_cancel_rect.x = g_busy_cancel_rect.y = 0;
        g_busy_cancel_rect.w = g_busy_cancel_rect.h = 0;
        g_busy_msg[0] = '\0';
        if (g_launch_wait_phase == 0)
            busy_hide_box_locked();
        mouse_flush();
        kbd_gui_flush();
        g_last_buttons = mouse_buttons();
        cursor_set_busy(g_launch_wait_phase > 0);
    }
    ui_gui_unlock();
    return 0;
}

void ui_vbl_busy_tick(void)
{
    if (!g_active)
        return;

    /* Check app-launch safety deadline */
    if (g_launch_wait_phase > 0 &&
        (int32_t)(via_get_ticks() - g_launch_deadline) >= 0) {
        if (g_launch_wait_phase == 2) {
            g_launch_wait_phase = 0;
            g_launch_wait_pid = 0;
            g_launch_timed_out = 0;
            cursor_set_busy(g_busy_depth > 0);
        } else {
            g_launch_timed_out = 1;
        }
    }

    if (g_busy_depth > 0 || g_launch_wait_phase > 0) {
        g_auto_busy_ticks = 0;
        return;
    }

    if (g_drag_win || g_resize_win || g_menu_open || ui_dnd_active()) {
        g_auto_busy_ticks = 0;
        if (g_auto_busy) {
            g_auto_busy = 0;
            cursor_set_auto_busy(0);
        }
        return;
    }

    {
        int active_busy = 0;
        if (proc_is_cpu_busy()) {
            proc_t *cur = proc_current();
            ui_win_t *aw = g_active_win ? win_get(g_active_win) : NULL;
            if (cur && aw && cur->pid == aw->pid) {
                ui_client_t *cli = ui_client_pid(cur->pid);
                if (cli && cli->attached && !cli->waiting)
                    active_busy = 1;
            }
        }
        if (active_busy) {
            if (g_auto_busy_ticks < 600)
                g_auto_busy_ticks++;
            /* Wait 45 ticks (750 ms) before showing the auto-busy wait cursor
             * so quick UI redraws/hover interactions never flash a wait cursor. */
            if (g_auto_busy_ticks >= 45 && !g_auto_busy) {
                g_auto_busy = 1;
                cursor_set_auto_busy(1);
            }
        } else {
            g_auto_busy_ticks = 0;
            if (g_auto_busy) {
                g_auto_busy = 0;
                cursor_set_auto_busy(0);
            }
        }
    }
}

/* On 68020 systems prefer the /bin020 (or /apps/bin020) build of an app
 * when it exists. Both variants are installed by make; the 68000 build is the
 * fallback. */
static const char *launch_pick_020(const char *path, char *buf, uint32_t cap)
{
    const char *rest = NULL;
    const char *prefix = NULL;
    vfs_stat_t st;
    uint32_t n;

    if (!path)
        return path;
    if (!arch_is_68020())
        return path;
    if (kstrncmp(path, "/bin/", 5) == 0) {
        prefix = "/bin020/";
        rest = path + 5;
    } else if (kstrncmp(path, "/apps/bin/", 10) == 0) {
        prefix = "/apps/bin020/";
        rest = path + 10;
    } else {
        return path;
    }
    if (!rest[0])
        return path;
    n = (uint32_t)kstrlen(prefix);
    if (n + (uint32_t)kstrlen(rest) + 1U > cap)
        return path;
    kstrcpy(buf, prefix);
    kstrcpy(buf + n, rest);
    if (vfs_stat(buf, &st) == 0 && S_ISREG(st.mode))
        return buf;
    return path;
}

int ui_app_launch_arg(const char *path, const char *arg)
{
    proc_t *cur = proc_current();
    char *argv[3];
    char launch_path[128];
    char load_msg[64];
    const char *bn;
    int pid;
    int i;
    int argc;

    if (!path || !cur || !g_active || !ui_client_attached(cur->pid))
        return -1;
    path = launch_pick_020(path, launch_path, sizeof(launch_path));
    bn = kstrrchr(path, '/');
    bn = bn ? (bn + 1) : path;
    for (i = 0; i < PROC_MAX; i++) {
        proc_t *p = proc_get(i);
        if (p && p->state != PROC_UNUSED && p->state != PROC_ZOMBIE &&
            kstrcmp(p->name, bn) == 0) {
            if (arg && arg[0]) {
                int slot = ui_slot_of_pid(p->pid);
                ui_event_t ev;
                if (slot >= 0) {
                    size_t alen = kstrlen(arg);
                    if (alen >= UI_OPEN_ARG_MAX)
                        alen = UI_OPEN_ARG_MAX - 1U;
                    if (g_open_arg[slot]) {
                        kfree(g_open_arg[slot]);
                        g_open_arg[slot] = NULL;
                    }
                    g_open_arg[slot] = (char *)kmalloc((uint32_t)(alen + 1U));
                    if (g_open_arg[slot]) {
                        kmemcpy(g_open_arg[slot], arg, alen);
                        g_open_arg[slot][alen] = '\0';
                    }
                }
                kmemset(&ev, 0, sizeof(ev));
                ev.type = UI_EV_OPEN;
                ev.win = (uint16_t)win_of_pid(p->pid);
                ev_push_client(ui_client_pid(p->pid), &ev);
            }
            ui_app_focus(p->pid);
            return (int)p->pid;
        }
    }

    /* Build "Loading <APP_NAME>..." and show system-critical loading dialog */
    {
        static const char prefix[] = "Loading ";
        size_t pi = 0;
        size_t bi = 0;
        while (prefix[pi] && pi < sizeof(load_msg) - 5) {
            load_msg[pi] = prefix[pi];
            pi++;
        }
        while (bn[bi] && pi < sizeof(load_msg) - 4) {
            load_msg[pi++] = bn[bi++];
        }
        load_msg[pi++] = '.';
        load_msg[pi++] = '.';
        load_msg[pi++] = '.';
        load_msg[pi] = '\0';
    }

    ui_gui_lock();
    if (g_launch_wait_phase > 0)
        launch_wait_abort_locked();
    busy_cancel_interactions();
    g_launch_wait_phase = 1;
    g_launch_wait_pid = 0;
    g_launch_timed_out = 0;
    g_launch_deadline = via_get_ticks() + 600U;
    g_auto_busy_ticks = 0;
    if (g_auto_busy) {
        g_auto_busy = 0;
        cursor_set_auto_busy(0);
    }
    cursor_set_busy(1);
    mouse_flush();
    kbd_gui_flush();
    if (g_busy_depth == 0)
        busy_draw_box_locked(g_owner ? g_owner : cur->pid, load_msg, 1, 0);
    ui_gui_unlock();

    argv[0] = (char *)path;
    argc = 1;
    if (arg && arg[0]) {
        argv[1] = (char *)arg;
        argv[2] = NULL;
        argc = 2;
    } else {
        argv[1] = NULL;
    }
    pid = proc_spawn(path, argc, argv, false);
    if (pid > 0) {
        int is_gui = 1;
        ui_raise_gui_prio((uint16_t)pid);
        for (i = 0; i < PROC_MAX; i++) {
            proc_t *p = proc_get(i);
            if (p && p->state != PROC_UNUSED && p->pid == (uint16_t)pid) {
                is_gui = (p->flags == 1);
                break;
            }
        }
        if (is_gui) {
            g_launch_wait_pid = (uint16_t)pid;
            g_launch_deadline = via_get_ticks() + 600U;
        } else {
            ui_gui_lock();
            launch_wait_abort_locked();
            ui_gui_unlock();
        }
    } else {
        ui_gui_lock();
        launch_wait_abort_locked();
        ui_gui_unlock();
    }
    return pid;
}

int ui_app_launch(const char *path)
{
    return ui_app_launch_arg(path, NULL);
}

int ui_app_open_arg(char *out, int cap)
{
    proc_t *cur = proc_current();
    int slot;

    if (!out || cap <= 0 || !cur)
        return -1;
    out[0] = '\0';
    slot = ui_slot_of_pid(cur->pid);
    if (slot < 0 || !g_open_arg[slot] || !g_open_arg[slot][0])
        return 0;
    kstrncpy(out, g_open_arg[slot], (size_t)cap - 1U);
    out[cap - 1] = '\0';
    kfree(g_open_arg[slot]);
    g_open_arg[slot] = NULL;
    return (int)kstrlen(out);
}

int ui_app_focus(uint16_t pid)
{
    proc_t *cur = proc_current();
    int i;
    int found = 0;

    if (!cur || !g_active)
        return -1;
    if (cur->pid != pid && !ui_client_attached(cur->pid))
        return -1;
    for (i = (int)g_order_n - 1; i >= 0; i--) {
        ui_win_t *w = &g_wins[g_order[i]];
        int win = (int)g_order[i] + 1;
        if (!w->used || w->pid != pid)
            continue;
        if (w->minimized) {
            w->minimized = 0;
            order_insert_layer(win - 1);
            damage_win(w);
        }
        if (w->shaded)
            win_shade_internal(win, 0);
        raise_win_smart(win);
        if (!(w->flags & UI_WF_NO_ACTIVATE))
            set_active_win(win);
        found = win;
        break;
    }
    if (found)
        post_redraw();
    return found ? 0 : -1;
}

int ui_win_front(void)
{
    proc_t *cur = proc_current();
    if (!cur)
        return 0;
    if (g_active_win) {
        ui_win_t *w = win_get(g_active_win);
        if (w && w->pid == cur->pid)
            return g_active_win;
    }
    return find_next_activatable();
}

int ui_capture_set(int win)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    g_capture_win = win;
    return 0;
}

void ui_capture_release(void)
{
    g_capture_win = 0;
}

int ui_timer_set(int win, uint16_t id, uint32_t ms)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    uint32_t ticks;
    int i;
    int free_slot = -1;

    if (!w || !cur || w->pid != cur->pid)
        return -1;
    ticks = (ms * 60U + 999U) / 1000U;
    if (ticks == 0)
        ticks = 1;
    for (i = 0; i < UI_TIMER_MAX; i++) {
        if (g_timers[i].used && g_timers[i].win == (uint16_t)win && g_timers[i].id == id) {
            g_timers[i].fire_tick = via_get_ticks() + ticks;
            return 0;
        }
        if (!g_timers[i].used && free_slot < 0)
            free_slot = i;
    }
    if (free_slot < 0)
        return -1;
    g_timers[free_slot].used = true;
    g_timers[free_slot].win = (uint16_t)win;
    g_timers[free_slot].id = id;
    g_timers[free_slot].fire_tick = via_get_ticks() + ticks;
    return 0;
}

int ui_timer_cancel(int win, uint16_t id)
{
    int i;
    for (i = 0; i < UI_TIMER_MAX; i++) {
        if (g_timers[i].used && g_timers[i].win == (uint16_t)win && g_timers[i].id == id) {
            g_timers[i].used = false;
            return 0;
        }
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
    if ((flags & UI_BUTTON_DEFAULT) && r->w > 6 && h > 6)
        gfx_frame_rect(r->x + 2, r->y + 2, r->w - 4, h - 4);
    if (label) {
        gfx_text_req_t req;
        gfx_font_info_t fi;
        req.font_id = (int16_t)ui_theme_font_body();
        req.len = -1;
        req.style = (flags & UI_BUTTON_DEFAULT) ? GFX_TEXT_BOLD : GFX_TEXT_NORMAL;
        req.text = label;
        tw = gfx_measure_text_ex(&req);
        th = (gfx_font_info(ui_theme_font_body(), &fi) == 0) ? (int)fi.height : UI_FONT_H;
        tx = r->x + (r->w - tw) / 2;
        ty = r->y + (h - th) / 2;
        req.x = (int16_t)tx;
        req.y = (int16_t)ty;
        gfx_draw_text_ex(&req);
    }
    if (flags & UI_BUTTON_PRESSED)
        gfx_invert_rect(r->x, r->y, r->w, h);
}

static void sb_clamp_pos(ui_scrollbar_t *sb)
{
    int32_t max_pos = sb->content - sb->viewport;
    if (max_pos < 0) max_pos = 0;
    if (sb->pos < 0) sb->pos = 0;
    if (sb->pos > max_pos) sb->pos = max_pos;
}

static void sb_thumb_geom(const gfx_rect_t *r, const ui_scrollbar_t *sb,
                          int *track0, int *track_len, int *thumb0, int *thumb_len)
{
    int horiz = (sb->flags & UI_SB_HORIZONTAL) != 0;
    int btn = horiz ? r->h : r->w;
    int total = horiz ? r->w : r->h;
    int tlen = total - 2 * btn;
    int32_t max_pos = sb->content - sb->viewport;

    *track0 = (horiz ? r->x : r->y) + btn;
    *track_len = tlen > 0 ? tlen : 0;
    if (tlen <= 0 || max_pos <= 0 || sb->content <= 0) {
        *thumb0 = *track0;
        *thumb_len = 0;
        return;
    }

    *thumb_len = (int)((int32_t)tlen * sb->viewport / sb->content);
    if (*thumb_len < 16) *thumb_len = 16;
    if (*thumb_len > tlen) *thumb_len = tlen;
    if (tlen == *thumb_len) {
        *thumb0 = *track0;
    } else {
        int32_t pos = sb->pos;
        if (pos < 0) pos = 0;
        if (pos > max_pos) pos = max_pos;
        *thumb0 = *track0 + (int)((int32_t)(tlen - *thumb_len) * pos / max_pos);
    }
}

void ui_draw_scrollbar(const gfx_rect_t *r, const ui_scrollbar_t *sb)
{
    int horiz;
    int btn;
    int track0, track_len, thumb0, thumb_len;
    int i;

    if (!r || !sb || r->w < 6 || r->h < 6)
        return;
    horiz = (sb->flags & UI_SB_HORIZONTAL) != 0;
    btn = horiz ? r->h : r->w;
    if ((horiz ? r->w : r->h) < 2 * btn + 4)
        return;

    /* Track background */
    gfx_fill_rect(r->x, r->y, r->w, r->h, GFX_PAT_LTGRAY);
    gfx_frame_rect(r->x, r->y, r->w, r->h);

    if (!horiz) {
        int cx = r->x + btn / 2;
        int top_cy = r->y + btn / 2;
        int bot_y = r->y + r->h - btn;
        int bot_cy = bot_y + btn / 2;

        /* Top arrow button */
        gfx_fill_rect(r->x + 1, r->y + 1, r->w - 2, btn - 1, GFX_PAT_WHITE);
        gfx_hline(r->x, r->y + btn - 1, r->w);
        for (i = 0; i < 4; i++)
            gfx_hline(cx - i, top_cy - 2 + i, 2 * i + 1);
        if (sb->drag_part == 1)
            gfx_invert_rect(r->x + 1, r->y + 1, r->w - 2, btn - 2);

        /* Bottom arrow button */
        gfx_fill_rect(r->x + 1, bot_y, r->w - 2, btn - 1, GFX_PAT_WHITE);
        gfx_hline(r->x, bot_y, r->w);
        for (i = 0; i < 4; i++)
            gfx_hline(cx - i, bot_cy + 1 - i, 2 * i + 1);
        if (sb->drag_part == 2)
            gfx_invert_rect(r->x + 1, bot_y + 1, r->w - 2, btn - 2);

        sb_thumb_geom(r, sb, &track0, &track_len, &thumb0, &thumb_len);
        if (thumb_len > 0) {
            uint32_t tpat = (sb->flags & UI_SB_DEFERRING) ? GFX_PAT_DIAG : GFX_PAT_WHITE;
            gfx_fill_rect(r->x + 1, thumb0, r->w - 2, thumb_len, tpat);
            gfx_frame_rect(r->x + 1, thumb0, r->w - 2, thumb_len);
            if (sb->drag_part == 3 && !(sb->flags & UI_SB_DEFERRING))
                gfx_invert_rect(r->x + 2, thumb0 + 1, r->w - 4, thumb_len - 2);
        }
    } else {
        int cy = r->y + btn / 2;
        int left_cx = r->x + btn / 2;
        int right_x = r->x + r->w - btn;
        int right_cx = right_x + btn / 2;

        /* Left arrow button */
        gfx_fill_rect(r->x + 1, r->y + 1, btn - 1, r->h - 2, GFX_PAT_WHITE);
        gfx_vline(r->x + btn - 1, r->y, r->h);
        for (i = 0; i < 4; i++)
            gfx_vline(left_cx - 2 + i, cy - i, 2 * i + 1);
        if (sb->drag_part == 1)
            gfx_invert_rect(r->x + 1, r->y + 1, btn - 2, r->h - 2);

        /* Right arrow button */
        gfx_fill_rect(right_x, r->y + 1, btn - 1, r->h - 2, GFX_PAT_WHITE);
        gfx_vline(right_x, r->y, r->h);
        for (i = 0; i < 4; i++)
            gfx_vline(right_cx + 1 - i, cy - i, 2 * i + 1);
        if (sb->drag_part == 2)
            gfx_invert_rect(right_x + 1, r->y + 1, btn - 2, r->h - 2);

        sb_thumb_geom(r, sb, &track0, &track_len, &thumb0, &thumb_len);
        if (thumb_len > 0) {
            uint32_t tpat = (sb->flags & UI_SB_DEFERRING) ? GFX_PAT_DIAG : GFX_PAT_WHITE;
            gfx_fill_rect(thumb0, r->y + 1, thumb_len, r->h - 2, tpat);
            gfx_frame_rect(thumb0, r->y + 1, thumb_len, r->h - 2);
            if (sb->drag_part == 3 && !(sb->flags & UI_SB_DEFERRING))
                gfx_invert_rect(thumb0 + 1, r->y + 2, thumb_len - 2, r->h - 4);
        }
    }
}

int ui_scrollbar_event(const gfx_rect_t *r, ui_scrollbar_t *sb, const ui_event_t *ev)
{
    int horiz;
    int track0, track_len, thumb0, thumb_len;
    int p;
    int32_t step;
    int32_t max_pos;

    if (!r || !sb || !ev)
        return 0;
    horiz = (sb->flags & UI_SB_HORIZONTAL) != 0;
    step = sb->step > 0 ? sb->step : 1;
    max_pos = sb->content - sb->viewport;
    if (max_pos < 0) max_pos = 0;

    if (ev->type == UI_EV_MOUSE_UP) {
        if (sb->drag_part != 0) {
            sb->drag_part = 0;
            if (g_sb_hold == sb)
                g_sb_hold = 0;
            return 1;
        }
        return 0;
    }

    if (ev->type == UI_EV_MOUSE_MOVE && sb->drag_part == 3) {
        int32_t old_pos = sb->pos;
        sb_thumb_geom(r, sb, &track0, &track_len, &thumb0, &thumb_len);
        if (track_len > thumb_len && max_pos > 0) {
            int avail = track_len - thumb_len;
            int rel = (horiz ? ev->x : ev->y) - sb->drag_off - track0;
            if (rel < 0) rel = 0;
            if (rel > avail) rel = avail;
            sb->pos = (rel * max_pos + avail / 2) / avail;
            sb_clamp_pos(sb);
        }
        return sb->pos != old_pos;
    }

    if (ev->type == UI_EV_MOUSE_WHEEL) {
        int16_t delta = (int16_t)ev->key;
        int32_t old_pos = sb->pos;
        if (delta > 0)
            sb->pos -= step * (int32_t)delta;
        else
            sb->pos += step * (int32_t)(-delta);
        sb_clamp_pos(sb);
        return sb->pos != old_pos;
    }

    if (ev->type != UI_EV_MOUSE_DOWN)
        return 0;
    if (ev->x < r->x || ev->y < r->y || ev->x >= r->x + r->w || ev->y >= r->y + r->h)
        return 0;

    p = horiz ? ev->x : ev->y;
    sb_thumb_geom(r, sb, &track0, &track_len, &thumb0, &thumb_len);

    if (p < track0) {
        sb->drag_part = 1;
        sb->pos -= step;
        sb_clamp_pos(sb);
        if (!(sb->flags & UI_SB_DEFER)) {
            g_sb_hold = sb;
            g_sb_hold_next = via_get_ticks() + 18;
        }
        return 1;
    }
    if (p >= track0 + track_len) {
        sb->drag_part = 2;
        sb->pos += step;
        sb_clamp_pos(sb);
        if (!(sb->flags & UI_SB_DEFER)) {
            g_sb_hold = sb;
            g_sb_hold_next = via_get_ticks() + 18;
        }
        return 1;
    }
    if (thumb_len > 0 && p >= thumb0 && p < thumb0 + thumb_len) {
        sb->drag_part = 3;
        sb->drag_off = (int16_t)(p - thumb0);
        return 1;
    }
    if (thumb_len > 0) {
        if (p < thumb0)
            sb->pos -= sb->viewport > 0 ? sb->viewport : step;
        else
            sb->pos += sb->viewport > 0 ? sb->viewport : step;
        sb_clamp_pos(sb);
        return 1;
    }
    return 0;
}

static void note_input(void)
{
    g_input_tick = via_get_ticks();
}

static int blank_cursor_win(void)
{
    int i;
    for (i = (int)g_order_n - 1; i >= 0; i--) {
        ui_win_t *w = &g_wins[g_order[i]];
        if (!w->used || w->minimized)
            continue;
        if (w->flags & UI_WF_BLANK_CURSOR)
            return (int)g_order[i] + 1;
    }
    return 0;
}

static void blank_cursor_sync(void)
{
    int on = blank_cursor_win() != 0;
    if (on && !g_cursor_blanked) {
        cursor_set_blank(1);
        g_cursor_blanked = 1;
    } else if (!on && g_cursor_blanked) {
        cursor_set_blank(0);
        g_cursor_blanked = 0;
    }
}

static int deliver_to_blank(uint16_t key, int up)
{
    int win = blank_cursor_win();
    ui_win_t *w;
    ui_event_t ev;
    if (!win)
        return 0;
    w = win_get(win);
    if (!w)
        return 0;
    kmemset(&ev, 0, sizeof(ev));
    ev.type = up ? UI_EV_KEY_UP : UI_EV_KEY;
    ev.win = (uint16_t)win;
    ev.key = key;
    ev.mods = kbd_mods();
    ev.x = mouse_x();
    ev.y = mouse_y();
    ev.buttons = mouse_buttons();
    ev_push_client(ui_client_pid(w->pid), &ev);
    return 1;
}

void ui_idle_query(ui_idle_info_t *out)
{
    uint32_t now, dt;
    if (!out)
        return;
    now = via_get_ticks();
    dt = now - g_input_tick;
    out->idle_ms = (dt * 1000u) / 60u;
    out->busy = 0;
    out->pad[0] = out->pad[1] = out->pad[2] = 0;
    if (mouse_buttons() || g_drag_win || g_resize_win || g_menu_open ||
        g_busy_box_shown || ui_is_busy_blocking())
        out->busy = 1;
}

void ui_post_key(uint16_t key)
{
    ui_event_t ev;
    if (!g_active)
        return;
    note_input();
    if (deliver_to_blank(key, 0))
        return;
    if (ui_is_busy_blocking()) {
        proc_t *cur = proc_current();
        if (g_busy_depth > 0 && cur && g_busy_pid == cur->pid &&
            (g_busy_flags & UI_BUSY_CANCELABLE) &&
            (key == UI_KEY_ESC || key == 27))
            g_busy_cancel = 1;
        return;
    }

    /* Global hotkeys run before menu accelerators and widget keys. */
    {
        int i;
        uint16_t mods = kbd_mods();
        uint16_t k = key;
        if (k >= 'A' && k <= 'Z')
            k = (uint16_t)(k - 'A' + 'a');
        {
            int hit = -1;
            for (i = 0; i < UI_HOTKEY_MAX; i++) {
                uint16_t hk = g_hotkeys[i].key;
                if (!g_hotkeys[i].used)
                    continue;
                if (hk >= 'A' && hk <= 'Z')
                    hk = (uint16_t)(hk - 'A' + 'a');
                if (hk == k && g_hotkeys[i].mods == (mods & (UI_MOD_SHIFT | UI_MOD_CTRL | UI_MOD_CMD | UI_MOD_OPT))) {
                    if (hit < 0 || g_hotkeys[i].pid == g_owner)
                        hit = i;
                    if (g_hotkeys[i].pid == g_owner)
                        break;
                }
            }
            if (hit >= 0) {
                kmemset(&ev, 0, sizeof(ev));
                ev.type = UI_EV_HOTKEY;
                ev.win = (uint16_t)g_active_win;
                ev.key = key;
                ev.mods = mods;
                /* Deliver to the process that registered the hotkey, not the
                 * focused window. Prefer the GUI owner when it registered
                 * the same chord, so Cmd-Space still opens the desktop launcher. */
                ev_push_client(ui_client_pid(g_hotkeys[hit].pid), &ev);
                return;
            }
        }
    }

    if (menu_handle_key(key, 0))
        return;

    /* Esc unwinds topmost dismiss-outside layer (popup/overlay) first */
    if (key == UI_KEY_ESC) {
        int pop = top_dismiss_win();
        if (pop) {
            kmemset(&ev, 0, sizeof(ev));
            ev.type = UI_EV_CLOSE;
            ev.win = (uint16_t)pop;
            ev.x = mouse_x();
            ev.y = mouse_y();
            ev_push(&ev);
            return;
        }
    }

    if (menu_try_accel(key, kbd_mods()))
        return;

    /* Cmd-Q quits the focused app. Desktop chrome keeps the shortcut unused
     * so the Status Panel can own leaving the desktop. */
    {
        uint16_t mods = kbd_mods();
        uint16_t k = key;
        ui_win_t *fw;

        if (k >= 'A' && k <= 'Z')
            k = (uint16_t)(k - 'A' + 'a');
        fw = win_get(g_active_win);
        if ((mods & UI_MOD_CMD) && k == 'q' && fw && fw->pid != g_owner &&
            fw->type != UI_WIN_DESKTOP) {
            kmemset(&ev, 0, sizeof(ev));
            ev.type = UI_EV_CLOSE;
            ev.win = (uint16_t)g_active_win;
            ev.x = mouse_x();
            ev.y = mouse_y();
            ev_push(&ev);
            return;
        }
    }

    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_KEY;
    ev.win = (uint16_t)g_active_win;
    ev.key = key;
    ev.mods = kbd_mods();
    ev.x = mouse_x();
    ev.y = mouse_y();
    ev.buttons = mouse_buttons();
    ev_push(&ev);
}

static void ui_post_key_up(uint16_t key)
{
    ui_event_t ev;
    if (!g_active)
        return;
    note_input();
    if (deliver_to_blank(key, 1))
        return;
    if (ui_is_busy_blocking())
        return;
    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_KEY_UP;
    ev.win = (uint16_t)g_active_win;
    ev.key = key;
    ev.mods = kbd_mods();
    ev.x = mouse_x();
    ev.y = mouse_y();
    ev.buttons = mouse_buttons();
    ev_push(&ev);
}

static void to_content_coords(int win, int16_t sx, int16_t sy, int16_t *lx, int16_t *ly)
{
    ui_win_t *w = win_get(win);
    gfx_rect_t sr;
    if (!w) {
        *lx = sx;
        *ly = sy;
        return;
    }
    win_view_screen(w, &sr);
    *lx = (int16_t)(sx - sr.x + w->scroll_x);
    *ly = (int16_t)(sy - sr.y + w->scroll_y);
}

static int pt_in_r(const gfx_rect_t *r, int16_t x, int16_t y)
{
    return r && x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h;
}

static int win_overflow_mouse(int win, int16_t x, int16_t y, uint16_t buttons, int type)
{
    ui_win_t *w = win_get(win);
    gfx_rect_t vr, hr;
    ui_event_t ev;
    int hit_v;
    int hit_h;
    int changed = 0;

    if (!w || (!w->ov_v && !w->ov_h && g_ov_win != win))
        return 0;
    win_ov_bar_rects(w, &vr, &hr);
    win_sync_overflow_sb(w);
    hit_v = w->ov_v && pt_in_r(&vr, x, y);
    hit_h = w->ov_h && pt_in_r(&hr, x, y);
    if (g_ov_win != win && !hit_v && !hit_h)
        return 0;

    kmemset(&ev, 0, sizeof(ev));
    ev.type = (uint16_t)type;
    ev.win = (uint16_t)win;
    ev.x = x;
    ev.y = y;
    ev.buttons = buttons;

    if (g_ov_win == win) {
        if (g_ov_horiz)
            changed = ui_scrollbar_event(&hr, &w->sb_h, &ev);
        else
            changed = ui_scrollbar_event(&vr, &w->sb_v, &ev);
    } else if (hit_v) {
        g_ov_horiz = 0;
        changed = ui_scrollbar_event(&vr, &w->sb_v, &ev);
    } else {
        g_ov_horiz = 1;
        changed = ui_scrollbar_event(&hr, &w->sb_h, &ev);
    }

    if (type == UI_EV_MOUSE_DOWN)
        g_ov_win = win;
    if (type == UI_EV_MOUSE_UP) {
        g_ov_win = 0;
        g_sb_hold_win = 0;
    } else {
        g_sb_hold_win = win;
    }

    w->scroll_y = (int16_t)w->sb_v.pos;
    w->scroll_x = (int16_t)w->sb_h.pos;
    if (changed) {
        damage_win(w);
        post_redraw();
    }
    return 1;
}

static void handle_title_btn_action(int win, int btn, int16_t x, int16_t y)
{
    ui_win_t *w = win_get(win);
    ui_event_t ev;
    if (!w)
        return;

    if (btn == BTN_CLOSE) {
        if (g_toast_win == win) {
            ui_win_destroy(win);
            return;
        }
        kmemset(&ev, 0, sizeof(ev));
        ev.type = UI_EV_CLOSE;
        ev.win = (uint16_t)win;
        ev.x = x;
        ev.y = y;
        ev_push(&ev);
    } else if (btn == BTN_MIN) {
        win_minimize_internal(win, 1);
    } else if (btn == BTN_MAX) {
        win_maximize_internal(win, !w->maximized);
    } else if (btn == BTN_FULLSCREEN) {
        win_fullscreen_internal(win, w->fullscreen ? 0 : 1);
    } else if (btn == BTN_SHADE) {
        win_shade_internal(win, !w->shaded);
    } else if (btn == BTN_MENU) {
        ui_win_menus_t *m = win_menus(w);
        if (m)
            menu_show_internal(win, m->visible ? 0 : 1);
    } else if (btn == BTN_SETTINGS) {
        kmemset(&ev, 0, sizeof(ev));
        ev.type = UI_EV_SETTINGS;
        ev.win = (uint16_t)win;
        ev.x = x;
        ev.y = y;
        ev_push(&ev);
    }
}

static void menu_copy_label(char *dst, const char *src)
{
    int i = 0;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    while (src[i] && i < UI_MENU_LABEL_MAX) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void menu_free_items(ui_mi_store_t *items, int n)
{
    int i;
    if (!items)
        return;
    for (i = 0; i < n; i++) {
        if (items[i].sub) {
            menu_free_items(items[i].sub, items[i].nsub);
            kfree(items[i].sub);
            items[i].sub = NULL;
            items[i].nsub = 0;
        }
    }
}

static void menu_free_store(ui_win_menus_t *store)
{
    int i;
    if (!store)
        return;
    for (i = 0; i < (int)store->nmenus; i++)
        menu_free_items(store->menus[i].items, store->menus[i].nitems);
    menu_free_items(store->ctx, store->ctx_n);
}

static int menu_tree_ok(const ui_menu_item_t *items, int n, int depth)
{
    int i;
    if (n < 0 || n > UI_MENU_ITEM_MAX)
        return 0;
    if (n > 0 && !items)
        return 0;
    if (depth < 0 || depth >= UI_MENU_DEPTH_MAX)
        return 0;
    for (i = 0; i < n; i++) {
        int has_sub = (items[i].submenu != NULL && items[i].nsub > 0);
        if (items[i].nsub > 0 && !items[i].submenu)
            return 0;
        if (has_sub) {
            if (items[i].flags & UI_MI_SEPARATOR)
                return 0;
            if (depth + 1 >= UI_MENU_DEPTH_MAX)
                return 0;
            if (!menu_tree_ok(items[i].submenu, items[i].nsub, depth + 1))
                return 0;
        }
    }
    return 1;
}

static int menu_copy_items(ui_mi_store_t *dst, const ui_menu_item_t *src, int n,
                           uint16_t pid, int depth)
{
    int i;
    if (n <= 0)
        return 0;
    for (i = 0; i < n; i++) {
        kmemset(&dst[i], 0, sizeof(dst[i]));
        dst[i].id = src[i].id;
        dst[i].flags = src[i].flags;
        dst[i].accel_key = src[i].accel_key;
        dst[i].accel_mods = src[i].accel_mods;
        menu_copy_label(dst[i].label, src[i].label);
        if (dst[i].flags & UI_MI_SEPARATOR)
            dst[i].id = 0;
        if (src[i].submenu && src[i].nsub > 0 && depth + 1 < UI_MENU_DEPTH_MAX) {
            uint32_t bytes = (uint32_t)src[i].nsub * sizeof(ui_mi_store_t);
            dst[i].sub = (ui_mi_store_t *)kmalloc_pid(bytes, pid);
            if (!dst[i].sub) {
                menu_free_items(dst, i);
                return -1;
            }
            dst[i].nsub = (uint8_t)src[i].nsub;
            dst[i].flags = (uint16_t)(dst[i].flags | UI_MI_SUBMENU);
            if (menu_copy_items(dst[i].sub, src[i].submenu, src[i].nsub,
                                pid, depth + 1) != 0) {
                menu_free_items(dst, i + 1);
                return -1;
            }
        }
    }
    return 0;
}

static void menu_free_win(int win)
{
    int slot = win - 1;
    if (slot < 0 || slot >= UI_WIN_MAX)
        return;
    if (g_menu_open && g_menu_win == win)
        menu_close();
    if (g_menus[slot]) {
        menu_free_store(g_menus[slot]);
        kfree(g_menus[slot]);
        g_menus[slot] = NULL;
    }
}

static void post_content_resize(int win)
{
    ui_win_t *w = win_get(win);
    ui_event_t ev;
    gfx_rect_t c;
    if (!w)
        return;
    win_content_screen(w, &c);
    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_RESIZE;
    ev.win = (uint16_t)win;
    ev.x = c.w;
    ev.y = c.h;
    ev_push(&ev);
}

static int menu_item_h(void)
{
    int h = gfx_font_height() + 4;
    return h < 14 ? 14 : h;
}

static int menu_item_top(int depth, int item)
{
    int ih = menu_item_h();
    int iy;
    int i;
    if (depth < 0 || depth >= g_menu_depth)
        return 0;
    iy = g_menu_pane[depth].y + 2;
    for (i = 0; i < item && i < g_menu_nitems[depth]; i++)
        iy += (g_menu_items[depth][i].flags & UI_MI_SEPARATOR) ? 5 : ih;
    return iy;
}

static void menu_layout_pane(int depth, int x, int y, int nitems, ui_mi_store_t *items)
{
    fb_info_t *fb = gfx_fb();
    int ih = menu_item_h();
    int w = 48;
    int h;
    int i;

    for (i = 0; i < nitems; i++) {
        int tw;
        if (items[i].flags & UI_MI_SEPARATOR)
            continue;
        tw = gfx_measure_text(items[i].label) + 20;
        if (items[i].nsub > 0)
            tw += 10;
        if (tw > w)
            w = tw;
    }
    h = 4;
    for (i = 0; i < nitems; i++)
        h += (items[i].flags & UI_MI_SEPARATOR) ? 5 : ih;
    if (w > (int)fb->width - 4)
        w = (int)fb->width - 4;
    if (x + w > (int)fb->width)
        x = (int)fb->width - w;
    if (y + h > (int)fb->height)
        y = (int)fb->height - h;
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    g_menu_pane[depth].x = (int16_t)x;
    g_menu_pane[depth].y = (int16_t)y;
    g_menu_pane[depth].w = (int16_t)w;
    g_menu_pane[depth].h = (int16_t)h;
    g_menu_items[depth] = items;
    g_menu_nitems[depth] = nitems;
    g_menu_hover_at[depth] = -1;
    if (depth == 0) {
        g_menu_drop = g_menu_pane[0];
        g_menu_hover = -1;
    }
}

static void menu_save_under(int depth)
{
    uint8_t *back = gfx_back_base();
    fb_info_t *fb = gfx_fb();
    int x, y, w, h, bx0, bx1, bspan, row;
    uint8_t *buf;

    if (depth < 0 || depth >= UI_MENU_DEPTH_MAX)
        return;
    if (g_menu_save[depth].buf) {
        kfree(g_menu_save[depth].buf);
        g_menu_save[depth].buf = NULL;
    }
    if (!back || !fb->stride)
        return;
    x = g_menu_pane[depth].x;
    y = g_menu_pane[depth].y;
    w = g_menu_pane[depth].w + 1;
    h = g_menu_pane[depth].h + 1;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int)fb->width) w = (int)fb->width - x;
    if (y + h > (int)fb->height) h = (int)fb->height - y;
    if (w <= 0 || h <= 0)
        return;
    bx0 = x >> 3;
    bx1 = (x + w - 1) >> 3;
    bspan = bx1 - bx0 + 1;
    buf = (uint8_t *)kmalloc((uint32_t)bspan * (uint32_t)h);
    if (!buf)
        return;
    for (row = 0; row < h; row++) {
        kmemcpy(buf + (uint32_t)row * (uint32_t)bspan,
                back + (uint32_t)(y + row) * fb->stride + (uint32_t)bx0,
                (uint32_t)bspan);
    }
    g_menu_save[depth].buf = buf;
    g_menu_save[depth].bx0 = (uint16_t)bx0;
    g_menu_save[depth].bspan = (uint16_t)bspan;
    g_menu_save[depth].y0 = (uint16_t)y;
    g_menu_save[depth].h = (uint16_t)h;
}

static int menu_restore_under(int depth)
{
    uint8_t *back = gfx_back_base();
    fb_info_t *fb = gfx_fb();
    menu_save_t *sv;
    int row;

    if (depth < 0 || depth >= UI_MENU_DEPTH_MAX)
        return 0;
    sv = &g_menu_save[depth];
    if (!sv->buf)
        return 0;
    if (back && fb->stride) {
        for (row = 0; row < (int)sv->h; row++) {
            kmemcpy(back + (uint32_t)(sv->y0 + row) * fb->stride + (uint32_t)sv->bx0,
                    sv->buf + (uint32_t)row * (uint32_t)sv->bspan,
                    (uint32_t)sv->bspan);
        }
        gfx_present_rect((int)sv->bx0 << 3, (int)sv->y0,
                         (int)sv->bspan << 3, (int)sv->h);
    }
    kfree(sv->buf);
    sv->buf = NULL;
    return back ? 1 : 0;
}

static void menu_xor_item(int depth, int item)
{
    int ih, iy;
    gfx_rect_t *pane;
    ui_mi_store_t *it;

    if (depth < 0 || depth >= g_menu_depth)
        return;
    if (item < 0 || item >= g_menu_nitems[depth])
        return;
    it = &g_menu_items[depth][item];
    if (it->flags & (UI_MI_SEPARATOR | UI_MI_DISABLED))
        return;
    ih = menu_item_h();
    iy = menu_item_top(depth, item);
    pane = &g_menu_pane[depth];
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    gfx_invert_rect(pane->x + 1, iy, pane->w - 2, ih);
    gfx_present_rect(pane->x + 1, iy, pane->w - 2, ih);
}

static void menu_xor_strip_title(int win, int idx)
{
    ui_win_t *w = win_get(win);
    ui_win_menus_t *m = win_menus(w);
    int th, my, mx, i, tw, saved_font;
    gfx_rect_t tr;

    if (!w || !m || idx < 0 || idx >= (int)m->nmenus || !win_menu_visible(w))
        return;
    th = win_title_h(w);
    if (th <= 0 && !w->fullscreen)
        return;
    saved_font = gfx_get_font();
    gfx_set_font(win_chrome_uses_palette_slim(w) ? UI_FONT_BODY : UI_FONT_CHROME);
    my = win_menu_y(w);
    mx = win_menu_origin_x(w);
    for (i = 0; i < idx; i++)
        mx += gfx_measure_text(m->menus[i].title) + 12;
    tw = gfx_measure_text(m->menus[idx].title);
    gfx_set_font(saved_font);
    tr.x = (int16_t)(mx - 3);
    tr.y = (int16_t)(my + 1);
    tr.w = (int16_t)(tw + 6);
    tr.h = (int16_t)(UI_MENU_H - 2);
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    gfx_invert_rect(tr.x, tr.y, tr.w, tr.h);
    gfx_present_rect(tr.x, tr.y, tr.w, tr.h);
}

static void menu_close_from(int depth)
{
    int i;
    int need_redraw = 0;
    if (depth < 0)
        depth = 0;
    /* Restore from topmost submenu down so overlapping panes recover cleanly */
    for (i = g_menu_depth - 1; i >= depth; i--) {
        if (!menu_restore_under(i)) {
            gfx_rect_t r = g_menu_pane[i];
            r.w = (int16_t)(r.w + 1);
            r.h = (int16_t)(r.h + 1);
            expose_screen_rect(&r);
            need_redraw = 1;
        }
        g_menu_items[i] = NULL;
        g_menu_nitems[i] = 0;
        g_menu_hover_at[i] = -1;
    }
    if (g_menu_depth > depth)
        g_menu_depth = depth;
    if (g_menu_depth > 0) {
        g_menu_drop = g_menu_pane[0];
        g_menu_hover = g_menu_hover_at[0];
    }
    if (need_redraw)
        post_redraw();
}

static void menu_open_submenu(int depth, int item)
{
    ui_mi_store_t *it;
    int x, y;
    if (depth < 0 || depth >= g_menu_depth || depth + 1 >= UI_MENU_DEPTH_MAX)
        return;
    if (item < 0 || item >= g_menu_nitems[depth])
        return;
    it = &g_menu_items[depth][item];
    if (!it->sub || it->nsub == 0 || (it->flags & UI_MI_DISABLED))
        return;
    if (g_menu_depth >= depth + 2 && g_menu_hover_at[depth] == item &&
        g_menu_items[depth + 1] == it->sub) {
        if (g_menu_depth > depth + 2)
            menu_close_from(depth + 2);
        return;
    }
    menu_close_from(depth + 1);
    x = g_menu_pane[depth].x + g_menu_pane[depth].w - 2;
    y = menu_item_top(depth, item);
    g_menu_depth = depth + 2;
    menu_layout_pane(depth + 1, x, y, it->nsub, it->sub);
    /* Flip to the left if the cascade would otherwise sit on top of the parent. */
    if (g_menu_pane[depth + 1].x < g_menu_pane[depth].x + g_menu_pane[depth].w - 4) {
        x = g_menu_pane[depth].x - g_menu_pane[depth + 1].w + 2;
        menu_layout_pane(depth + 1, x, y, it->nsub, it->sub);
    }
    menu_save_under(depth + 1);
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    menu_draw_pane(depth + 1);
    gfx_present_rect(g_menu_pane[depth + 1].x, g_menu_pane[depth + 1].y,
                     g_menu_pane[depth + 1].w + 1, g_menu_pane[depth + 1].h + 1);
}

static int menu_strip_index_at(const ui_win_t *w, int win, int16_t x, int16_t y)
{
    ui_win_menus_t *m = win_menus(w);
    int th = win_title_h(w);
    int my;
    int mx;
    int i;
    int saved_font;

    (void)win;
    if (!m || !win_menu_visible(w) || (th <= 0 && !w->fullscreen))
        return -1;
    my = win_menu_y(w);
    if (y < my || y >= my + UI_MENU_H)
        return -1;
    if (win_fs_overlay_on(w)) {
        gfx_rect_t ov;
        win_fs_overlay_rect(w, &ov);
        if (x < ov.x || x >= ov.x + ov.w)
            return -1;
    } else if (x < w->x || x >= w->x + w->w)
        return -1;
    saved_font = gfx_get_font();
    gfx_set_font(win_chrome_uses_palette_slim(w) ? UI_FONT_BODY : UI_FONT_CHROME);
    mx = win_menu_origin_x(w);
    for (i = 0; i < (int)m->nmenus; i++) {
        int tw = gfx_measure_text(m->menus[i].title);
        if (x >= mx - 3 && x < mx + tw + 6) {
            gfx_set_font(saved_font);
            return i;
        }
        mx += tw + 12;
    }
    gfx_set_font(saved_font);
    return -1;
}

static int menu_item_in_pane(int depth, int16_t x, int16_t y)
{
    int ih = menu_item_h();
    int iy;
    int i;

    if (depth < 0 || depth >= g_menu_depth)
        return -1;
    if (x < g_menu_pane[depth].x || y < g_menu_pane[depth].y ||
        x >= g_menu_pane[depth].x + g_menu_pane[depth].w ||
        y >= g_menu_pane[depth].y + g_menu_pane[depth].h)
        return -1;
    iy = g_menu_pane[depth].y + 2;
    for (i = 0; i < g_menu_nitems[depth]; i++) {
        int h = (g_menu_items[depth][i].flags & UI_MI_SEPARATOR) ? 5 : ih;
        if (y >= iy && y < iy + h) {
            if (g_menu_items[depth][i].flags & (UI_MI_SEPARATOR | UI_MI_DISABLED))
                return -1;
            return i;
        }
        iy += h;
    }
    return -1;
}

static int menu_hit(int16_t x, int16_t y, int *depth_out, int *item_out)
{
    int d;
    for (d = g_menu_depth - 1; d >= 0; d--) {
        if (x >= g_menu_pane[d].x && y >= g_menu_pane[d].y &&
            x < g_menu_pane[d].x + g_menu_pane[d].w &&
            y < g_menu_pane[d].y + g_menu_pane[d].h) {
            if (depth_out)
                *depth_out = d;
            if (item_out)
                *item_out = menu_item_in_pane(d, x, y);
            return 1;
        }
    }
    return 0;
}

static void menu_close(void)
{
    int win, idx, kind;
    if (!g_menu_open)
        return;
    win = g_menu_win;
    idx = g_menu_idx;
    kind = g_menu_open;
    menu_close_from(0);
    g_menu_open = 0;
    g_menu_win = 0;
    g_menu_idx = -1;
    g_menu_hover = -1;
    g_menu_depth = 0;
    if (kind == 1 && idx >= 0)
        menu_xor_strip_title(win, idx);
}

static void menu_draw_pane(int depth)
{
    int ih = menu_item_h();
    int iy;
    int i;
    int font_h = gfx_font_height();
    gfx_rect_t *pane = &g_menu_pane[depth];

    gfx_fill_rect(pane->x, pane->y, pane->w, pane->h, GFX_PAT_WHITE);
    gfx_frame_rect(pane->x, pane->y, pane->w, pane->h);
    gfx_vline(pane->x + pane->w, pane->y + 2, pane->h - 1);
    gfx_hline(pane->x + 2, pane->y + pane->h, pane->w - 1);

    iy = pane->y + 2;
    for (i = 0; i < g_menu_nitems[depth]; i++) {
        ui_mi_store_t *it = &g_menu_items[depth][i];
        int hot = (i == g_menu_hover_at[depth] && !(it->flags & UI_MI_DISABLED));
        if (it->flags & UI_MI_SEPARATOR) {
            gfx_hline(pane->x + 4, iy + 2, pane->w - 8);
            iy += 5;
            continue;
        }
        if (it->flags & UI_MI_CHECKED)
            gfx_draw_text(pane->x + 4, iy + (ih - font_h) / 2, "*", 0);
        gfx_draw_text(pane->x + 12, iy + (ih - font_h) / 2, it->label, 0);
        if (it->nsub > 0) {
            int ax = pane->x + pane->w - 8;
            int ay = iy + ih / 2;
            gfx_hline(ax, ay - 2, 1);
            gfx_hline(ax, ay - 1, 2);
            gfx_hline(ax, ay, 3);
            gfx_hline(ax, ay + 1, 2);
            gfx_hline(ax, ay + 2, 1);
        }
        if (hot)
            gfx_invert_rect(pane->x + 1, iy, pane->w - 2, ih);
        iy += ih;
    }
}

static void menu_open_dropdown(int win, int idx)
{
    ui_win_t *w = win_get(win);
    ui_win_menus_t *m = win_menus(w);
    int mx, i, x, y, saved_font;

    if (!w || !m || idx < 0 || idx >= (int)m->nmenus)
        return;
    if (g_menu_open)
        menu_close();
    saved_font = gfx_get_font();
    gfx_set_font(win_chrome_uses_palette_slim(w) ? UI_FONT_BODY : UI_FONT_CHROME);
    mx = win_menu_origin_x(w);
    for (i = 0; i < idx; i++)
        mx += gfx_measure_text(m->menus[i].title) + 12;
    gfx_set_font(saved_font);
    x = mx - 3;
    y = win_menu_y(w) + UI_MENU_H + 1;
    g_menu_open = 1;
    g_menu_win = win;
    g_menu_idx = idx;
    g_menu_hover = -1;
    g_menu_depth = 1;
    menu_xor_strip_title(win, idx);
    menu_layout_pane(0, x, y, m->menus[idx].nitems, m->menus[idx].items);
    menu_save_under(0);
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    menu_draw_pane(0);
    gfx_present_rect(g_menu_pane[0].x, g_menu_pane[0].y,
                     g_menu_pane[0].w + 1, g_menu_pane[0].h + 1);
}

static void menu_open_context(int win, int16_t x, int16_t y)
{
    ui_win_t *w = win_get(win);
    ui_win_menus_t *m = win_menus(w);
    if (!w || !m || m->ctx_n == 0)
        return;
    if (g_menu_open)
        menu_close();
    g_menu_open = 2;
    g_menu_win = win;
    g_menu_idx = -1;
    g_menu_hover = -1;
    g_menu_depth = 1;
    menu_layout_pane(0, x, y, m->ctx_n, m->ctx);
    menu_save_under(0);
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    menu_draw_pane(0);
    gfx_present_rect(g_menu_pane[0].x, g_menu_pane[0].y,
                     g_menu_pane[0].w + 1, g_menu_pane[0].h + 1);
}

int ui_win_popup_context(int win, int16_t x, int16_t y)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    gfx_rect_t sr;
    int16_t sx, sy;

    if (!w || !cur || w->pid != cur->pid)
        return -1;
    win_view_screen(w, &sr);
    sx = (int16_t)(sr.x + x - w->scroll_x);
    sy = (int16_t)(sr.y + y - w->scroll_y);
    menu_open_context(win, sx, sy);
    return 0;
}

static void menu_activate_item(int depth, int item)
{
    ui_mi_store_t *it;
    ui_event_t ev;
    int win = g_menu_win;

    if (depth < 0 || depth >= g_menu_depth)
        return;
    if (item < 0 || item >= g_menu_nitems[depth])
        return;
    it = &g_menu_items[depth][item];
    if (it->flags & (UI_MI_SEPARATOR | UI_MI_DISABLED))
        return;
    if (it->nsub > 0) {
        menu_open_submenu(depth, item);
        return;
    }
    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_MENU;
    ev.win = (uint16_t)win;
    ev.key = it->id;
    menu_close();
    ev_push(&ev);
}

static int menu_accel_items(ui_mi_store_t *items, int n, uint16_t key, uint16_t mods)
{
    int i;
    uint16_t want = (uint16_t)(mods & (UI_MOD_SHIFT | UI_MOD_CTRL | UI_MOD_CMD | UI_MOD_OPT));
    for (i = 0; i < n; i++) {
        ui_mi_store_t *it = &items[i];
        uint16_t ak = it->accel_key;
        if (it->flags & UI_MI_DISABLED)
            continue;
        if (it->sub && it->nsub > 0) {
            if (menu_accel_items(it->sub, it->nsub, key, mods))
                return 1;
            continue;
        }
        if (!ak || (it->flags & (UI_MI_SEPARATOR | UI_MI_DISABLED)))
            continue;
        if (ak >= 'A' && ak <= 'Z')
            ak = (uint16_t)(ak - 'A' + 'a');
        if (ak == key && it->accel_mods == want) {
            ui_event_t ev;
            kmemset(&ev, 0, sizeof(ev));
            ev.type = UI_EV_MENU;
            ev.win = (uint16_t)g_active_win;
            ev.key = it->id;
            ev_push(&ev);
            return 1;
        }
    }
    return 0;
}

static int menu_try_accel(uint16_t key, uint16_t mods)
{
    ui_win_t *w = win_get(g_active_win);
    ui_win_menus_t *m = win_menus(w);
    int i;
    uint16_t k = key;

    if (!w || !m)
        return 0;
    if (k >= 'A' && k <= 'Z')
        k = (uint16_t)(k - 'A' + 'a');
    for (i = 0; i < (int)m->nmenus; i++) {
        if (menu_accel_items(m->menus[i].items, m->menus[i].nitems, k, mods))
            return 1;
    }
    return 0;
}

static int menu_handle_key(uint16_t key, int up)
{
    if (up)
        return 0;
    if (g_menu_open && key == UI_KEY_ESC) {
        if (g_menu_depth > 1)
            menu_close_from(g_menu_depth - 1);
        else
            menu_close();
        return 1;
    }
    return 0;
}

static int menu_handle_mouse(int16_t x, int16_t y, uint16_t buttons, int moved, int btn_changed)
{
    ui_win_t *w;
    int idx;
    int depth = -1;
    int item = -1;
    int hit;

    if (!g_menu_open)
        return 0;

    hit = menu_hit(x, y, &depth, &item);

    if (moved && hit) {
        int old_item = g_menu_hover_at[depth];
        int is_sub = (item >= 0 && g_menu_items[depth][item].nsub > 0);

        if (item != old_item) {
            if (old_item >= 0)
                menu_xor_item(depth, old_item);
            g_menu_hover_at[depth] = item;
            if (depth == 0)
                g_menu_hover = item;
            if (item >= 0)
                menu_xor_item(depth, item);
        }
        if (is_sub) {
            menu_open_submenu(depth, item);
        } else if (g_menu_depth > depth + 1) {
            menu_close_from(depth + 1);
        }
    } else if (moved && !hit && g_menu_depth > 0) {
        int leaf = g_menu_depth - 1;
        int old_item = g_menu_hover_at[leaf];
        if (old_item >= 0) {
            menu_xor_item(leaf, old_item);
            g_menu_hover_at[leaf] = -1;
            if (leaf == 0)
                g_menu_hover = -1;
        }
    }

    if (btn_changed && (buttons & 1) && !(g_last_buttons & 1)) {
        if (hit && item >= 0) {
            menu_activate_item(depth, item);
            return 1;
        }
        if (hit)
            return 1;
        w = win_get(g_menu_win);
        idx = w ? menu_strip_index_at(w, g_menu_win, x, y) : -1;
        if (idx >= 0) {
            if (idx == g_menu_idx && g_menu_open == 1)
                menu_close();
            else
                menu_open_dropdown(g_menu_win, idx);
            return 1;
        }
        menu_close();
        return 1;
    }
    return 1;
}

void ui_on_mouse(int16_t x, int16_t y, uint16_t buttons, int moved, int btn_changed)
{
    ui_event_t ev;
    int win;
    int target;
    int16_t lx, ly;

    if (!g_active)
        return;
    if (moved || btn_changed)
        note_input();
    if (ui_is_busy_blocking()) {
        if (btn_changed && (buttons & 1) && g_busy_depth > 0 &&
            (g_busy_flags & UI_BUSY_CANCELABLE) && g_busy_box_shown &&
            g_busy_cancel_rect.w > 0 && x >= g_busy_cancel_rect.x &&
            x < g_busy_cancel_rect.x + g_busy_cancel_rect.w &&
            y >= g_busy_cancel_rect.y &&
            y < g_busy_cancel_rect.y + g_busy_cancel_rect.h)
            g_busy_cancel = 1;
        if (btn_changed)
            g_last_buttons = buttons;
        return;
    }

    if (g_menu_open && menu_handle_mouse(x, y, buttons, moved, btn_changed)) {
        if (btn_changed)
            g_last_buttons = buttons;
        return;
    }

    win = hit_win(x, y);

    /* True fullscreen overlay title bar: reveal only in the top-center 30%. */
    if (moved && g_active_win) {
        ui_win_t *aw = win_get(g_active_win);
        ui_win_menus_t *am = aw ? win_menus(aw) : NULL;
        if (aw && win_is_fs_active(aw)) {
            int over = win_fs_overlay_hit(aw, x, y);
            int hot = win_fs_hot_zone(x, y);
            if (!aw->fs_chrome_hover && hot) {
                gfx_rect_t mr;
                aw->fs_chrome_hover = 1;
                aw->fs_menu_hover = 1;
                win_fs_overlay_rect(aw, &mr);
                gfx_set_origin(0, 0);
                gfx_set_clip(&mr);
                draw_fs_overlay(aw, g_active_win);
                gfx_reset_clip();
                gfx_present_rect(mr.x, mr.y, mr.w, mr.h);
            } else if (aw->fs_chrome_hover && !g_menu_open && !over && !hot) {
                gfx_rect_t mr;
                win_fs_overlay_rect(aw, &mr);
                aw->fs_chrome_hover = 0;
                aw->fs_menu_hover = 0;
                if (am)
                    aw->fs_saved_menu_vis = am->visible;
                expose_screen_rect(&mr);
                post_redraw();
            }
        }
    }

    if (ui_dnd_active()) {
        int16_t dlx, dly;
        const char *mime = ui_dnd_mime_str();
        int accept = win_accepts_dnd(win, mime);
        if (!g_dnd_src_win)
            g_dnd_src_win = g_active_win;
        if (moved) {
            if (g_dnd_over_win && (!accept || g_dnd_over_win != win)) {
                to_content_coords(g_dnd_over_win, x, y, &dlx, &dly);
                kmemset(&ev, 0, sizeof(ev));
                ev.type = UI_EV_DRAG_LEAVE;
                ev.win = (uint16_t)g_dnd_over_win;
                ev.x = dlx;
                ev.y = dly;
                ev_push(&ev);
                g_dnd_over_win = 0;
            }
            if (accept && win && win != g_dnd_over_win) {
                to_content_coords(win, x, y, &dlx, &dly);
                kmemset(&ev, 0, sizeof(ev));
                ev.type = UI_EV_DRAG_ENTER;
                ev.win = (uint16_t)win;
                ev.x = dlx;
                ev.y = dly;
                ev_push(&ev);
                g_dnd_over_win = win;
            }
            if (accept && win) {
                to_content_coords(win, x, y, &dlx, &dly);
                kmemset(&ev, 0, sizeof(ev));
                ev.type = UI_EV_DRAG_OVER;
                ev.win = (uint16_t)win;
                ev.x = dlx;
                ev.y = dly;
                ev.buttons = buttons;
                ev_push(&ev);
            }
            cursor_wm_default(accept ? UI_CURSOR_HAND : UI_CURSOR_NODROP, 1);
            cursor_commit();
            gfx_outline_show(x - 16, y - 16, 32, 32);
        }
        if (btn_changed && !(buttons & 1) && (g_last_buttons & 1)) {
            gfx_outline_hide();
            if (accept && win) {
                to_content_coords(win, x, y, &dlx, &dly);
                kmemset(&ev, 0, sizeof(ev));
                ev.type = UI_EV_DROP;
                ev.win = (uint16_t)win;
                ev.x = dlx;
                ev.y = dly;
                ev_push(&ev);
            }
            ui_dnd_end();
            g_dnd_over_win = 0;
            g_dnd_src_win = 0;
            cursor_wm_default(UI_CURSOR_ARROW, 0);
            cursor_commit();
            g_last_buttons = buttons;
            return;
        }
        if (btn_changed)
            g_last_buttons = buttons;
        return;
    }

    if (moved && !g_drag_win && !g_resize_win) {
        ui_win_t *hw = win_get(win);
        int edges = hw ? hit_resize(hw, x, y) : 0;
        if (edges)
            cursor_wm_default(resize_cursor_for_edges(edges), 1);
        else
            cursor_wm_default(UI_CURSOR_ARROW, 0);
    }

    if (moved) {
        if (g_ov_win) {
            win_overflow_mouse(g_ov_win, x, y, buttons, UI_EV_MOUSE_MOVE);
        } else if (g_drag_win && (buttons & 1)) {
            ui_win_t *w = win_get(g_drag_win);
            int16_t nx, ny;
            if (w) {
                drag_clamp(w, x - g_drag_dx, y - g_drag_dy, &nx, &ny);
                if (nx != g_drag_x || ny != g_drag_y) {
                    g_drag_x = nx;
                    g_drag_y = ny;
                    drag_draw_outline();
                }
            }
        } else if (g_resize_win && (buttons & 1)) {
            ui_win_t *w = win_get(g_resize_win);
            if (w) {
                int nx = w->x;
                int ny = w->y;
                int nw = w->w;
                int nh = w->h;
                int right = w->x + w->w;
                int bot = w->y + w->h;
                gfx_rect_t wa;
                if (g_resize_edges & RSZ_R)
                    nw = (x - w->x) + g_drag_dx;
                if (g_resize_edges & RSZ_B)
                    nh = (y - w->y) + g_drag_dy;
                if (g_resize_edges & RSZ_L) {
                    nx = x - g_drag_dx;
                    nw = right - nx;
                }
                if (g_resize_edges & RSZ_T) {
                    ny = y - g_drag_dy;
                    nh = bot - ny;
                }
                ui_get_work_area(&wa);
                win_clamp_size(w, &nw, &nh);
                if (g_resize_edges & RSZ_L)
                    nx = right - nw;
                if (g_resize_edges & RSZ_T)
                    ny = bot - nh;
                if (nx < wa.x) {
                    nw -= wa.x - nx;
                    nx = wa.x;
                }
                if (ny < wa.y) {
                    nh -= wa.y - ny;
                    ny = wa.y;
                }
                if (nx + nw > wa.x + wa.w) nw = wa.x + wa.w - nx;
                if (ny + nh > wa.y + wa.h) nh = wa.y + wa.h - ny;
                if ((int16_t)nx != g_drag_x || (int16_t)ny != g_drag_y ||
                    (int16_t)nw != g_drag_w || (int16_t)nh != g_drag_h) {
                    g_drag_x = (int16_t)nx;
                    g_drag_y = (int16_t)ny;
                    g_drag_w = (int16_t)nw;
                    g_drag_h = (int16_t)nh;
                    drag_draw_outline();
                }
            }
        } else if (!(g_focus_only_win && (buttons & 1))) {
            target = g_capture_win ? g_capture_win : (g_implicit_cap ? g_implicit_cap : win);
            to_content_coords(target, x, y, &lx, &ly);
            kmemset(&ev, 0, sizeof(ev));
            ev.type = UI_EV_MOUSE_MOVE;
            ev.win = (uint16_t)target;
            ev.x = lx;
            ev.y = ly;
            ev.buttons = buttons;
            ev_push(&ev);
        }
    }

    if (btn_changed) {
        if ((buttons & 1) && !(g_last_buttons & 1)) {
            int sys = top_sys_critical_win();
            g_focus_only_win = 0;
            int pop;
            int modal;

            /* System-wide critical modal blocks ALL other windows and desktop */
            if (sys && win != sys) {
                flash_modal(sys);
                g_last_buttons = buttons;
                return;
            }

            pop = top_dismiss_win();
            /* Click outside a popup/overlay dismisses it. A click on a window
             * stacked above that layer (for example a choice picker) is not
             * treated as an outside click, so the Status Panel can stay open. */
            if (pop && win != pop) {
                int zi_click = win_z_index(win);
                int zi_pop = win_z_index(pop);
                if (!(win && zi_click > zi_pop)) {
                    kmemset(&ev, 0, sizeof(ev));
                    ev.type = UI_EV_CLOSE;
                    ev.win = (uint16_t)pop;
                    ev.x = x;
                    ev.y = y;
                    ev_push(&ev);
                    g_last_buttons = buttons;
                    return;
                }
            }

            /* Standalone (parentless) modal blocks clicks on lower layers */
            modal = top_modal_win();
            if (modal && win != modal) {
                ui_win_t *mw = win_get(modal);
                ui_win_t *hw = win_get(win);
                if (!hw || (mw && hw->layer < mw->layer)) {
                    flash_modal(modal);
                    g_last_buttons = buttons;
                    return;
                }
            }

            if (win) {
                ui_win_t *w = win_get(win);
                int crit = find_critical_child(win);
                int btn;
                int was_active;

                /* Clicking a dimmed parent window raises it + its critical
                 * modal together, focuses the modal, and blocks parent input! */
                if (crit) {
                    raise_with_pair(win);
                    set_active_win(crit);
                    flash_modal(crit);
                    g_last_buttons = buttons;
                    return;
                }

                if (w) {
                    was_active = (g_active_win == win);
                    raise_with_pair(win);
                    if (!(w->flags & UI_WF_NO_ACTIVATE))
                        set_active_win(win);

                    /* First click in an inactive window only focuses it: do not
                     * also press buttons, drag, or send content clicks. */
                    if (!was_active && !(w->flags & UI_WF_NO_ACTIVATE)) {
                        g_focus_only_win = win;
                        g_last_click_win = 0;
                    } else {
                    btn = hit_title_btn(w, x, y);
                    if (btn != BTN_NONE) {
                        g_armed_win = win;
                        g_armed_btn = btn;
                        invert_armed_btn(win, btn);
                    } else if (hit_resize(w, x, y)) {
                        g_resize_win = win;
                        g_resize_edges = hit_resize(w, x, y);
                        g_drag_dx = (int16_t)((g_resize_edges & RSZ_L) ? (x - w->x) : ((w->x + w->w) - x));
                        g_drag_dy = (int16_t)((g_resize_edges & RSZ_T) ? (y - w->y) : ((w->y + w->h) - y));
                        g_drag_x = w->x;
                        g_drag_y = w->y;
                        g_drag_w = w->w;
                        g_drag_h = w->h;
                        drag_draw_outline();
                    } else if (win_overflow_mouse(win, x, y, buttons, UI_EV_MOUSE_DOWN)) {
                        g_implicit_cap = win;
                    } else if (menu_strip_index_at(w, win, x, y) >= 0) {
                        int midx = menu_strip_index_at(w, win, x, y);
                        menu_open_dropdown(win, midx);
                    } else if (win_fs_overlay_hit(w, x, y)) {
                        int oth = win_fs_overlay_title_h(w);
                        if (y >= 0 && y < oth && g_title_dblclick == UI_DBLCLICK_SHADE) {
                            uint32_t now = mouse_event_ticks();
                            int dx = x - g_last_title_x;
                            int dy = y - g_last_title_y;
                            if (dx < 0) dx = -dx;
                            if (dy < 0) dy = -dy;
                            if (g_last_title_win == win &&
                                (now - g_last_title_tick) <= 30U &&
                                dx <= 6 && dy <= 6) {
                                g_last_title_win = 0;
                                win_shade_internal(win, !w->shaded);
                            } else {
                                g_last_title_win = win;
                                g_last_title_tick = now;
                                g_last_title_x = x;
                                g_last_title_y = y;
                            }
                        }
                        /* Overlay chrome consumes the click so content does not shift. */
                    } else if ((w->flags & UI_WF_MOVABLE) && hit_title(w, x, y)) {
                        uint32_t now = mouse_event_ticks();
                        int dx = x - g_last_title_x;
                        int dy = y - g_last_title_y;
                        if (dx < 0) dx = -dx;
                        if (dy < 0) dy = -dy;
                        if (!(w->flags & UI_WF_MODAL) &&
                            g_last_title_win == win &&
                            (now - g_last_title_tick) <= 30U &&
                            dx <= 6 && dy <= 6 &&
                            g_title_dblclick != UI_DBLCLICK_NONE) {
                            g_last_title_win = 0;
                            if (g_title_dblclick == UI_DBLCLICK_SHADE)
                                win_shade_internal(win, !w->shaded);
                            else if (g_title_dblclick == UI_DBLCLICK_MAXIMIZE &&
                                     (w->flags & UI_WF_MAX_BTN))
                                win_maximize_internal(win, !w->maximized);
                        } else {
                            g_last_title_win = win;
                            g_last_title_tick = now;
                            g_last_title_x = x;
                            g_last_title_y = y;
                            g_drag_win = win;
                            g_drag_dx = (int16_t)(x - w->x);
                            g_drag_dy = (int16_t)(y - w->y);
                            g_drag_x = w->x;
                            g_drag_y = w->y;
                            g_drag_w = w->w;
                            g_drag_h = w->h;
                        }
                    } else {
                        uint32_t now = mouse_event_ticks();
                        int dx, dy;
                        g_implicit_cap = win;
                        to_content_coords(win, x, y, &lx, &ly);

                        if (kbd_mods() & UI_MOD_CTRL) {
                            ui_win_menus_t *m = win_menus(w);
                            if (m && m->ctx_n > 0) {
                                menu_open_context(win, x, y);
                            } else {
                                kmemset(&ev, 0, sizeof(ev));
                                ev.type = UI_EV_CONTEXT;
                                ev.win = (uint16_t)win;
                                ev.x = lx;
                                ev.y = ly;
                                ev.buttons = buttons;
                                ev_push(&ev);
                            }
                            g_last_click_win = 0;
                        } else {
                            kmemset(&ev, 0, sizeof(ev));
                            ev.type = UI_EV_MOUSE_DOWN;
                            ev.win = (uint16_t)win;
                            ev.x = lx;
                            ev.y = ly;
                            ev.buttons = buttons;
                            ev_push(&ev);

                            dx = x - g_last_click_x;
                            dy = y - g_last_click_y;
                            if (dx < 0) dx = -dx;
                            if (dy < 0) dy = -dy;
                            if (g_last_click_win == win &&
                                (now - g_last_click_tick) <= 30U &&
                                dx <= 6 && dy <= 6) {
                                kmemset(&ev, 0, sizeof(ev));
                                ev.type = UI_EV_DOUBLE_CLICK;
                                ev.win = (uint16_t)win;
                                ev.x = lx;
                                ev.y = ly;
                                ev.buttons = buttons;
                                ev_push(&ev);
                                g_last_click_win = 0;
                            } else {
                                g_last_click_win = win;
                                g_last_click_tick = now;
                                g_last_click_x = x;
                                g_last_click_y = y;
                            }
                        }
                    }
                    }
                }
            } else {
                kmemset(&ev, 0, sizeof(ev));
                ev.type = UI_EV_MOUSE_DOWN;
                ev.win = 0;
                ev.x = x;
                ev.y = y;
                ev.buttons = buttons;
                ev_push(&ev);
            }
        } else if (!(buttons & 1) && (g_last_buttons & 1)) {
            if (g_focus_only_win) {
                /* Focus-only activation click: swallow the matching release. */
                g_focus_only_win = 0;
            } else if (g_armed_win) {
                ui_win_t *w = win_get(g_armed_win);
                int hit_btn = w ? hit_title_btn(w, x, y) : BTN_NONE;
                int aw = g_armed_win;
                int ab = g_armed_btn;
                g_armed_win = 0;
                g_armed_btn = BTN_NONE;
                invert_armed_btn(aw, ab);
                if (hit_btn == ab)
                    handle_title_btn_action(aw, ab, x, y);
            } else if (g_drag_win) {
                ui_win_t *w = win_get(g_drag_win);
                int dw = g_drag_win;
                drag_erase_outline();
                g_drag_win = 0;
                if (w && (w->x != g_drag_x || w->y != g_drag_y)) {
                    gfx_rect_t old_r;
                    win_damage_rect(w, &old_r);
                    w->maximized = 0;
                    win_clamp_pos(w, g_drag_x, g_drag_y);
                    if (w->shaded) {
                        if (w->fullscreen) {
                            w->saved_x = w->x;
                            w->saved_y = w->y;
                        }
                        expose_screen_rect(&old_r);
                        redraw_title_only(dw);
                        post_redraw();
                    } else if (!win_move_blit_fast(dw, w, &old_r)) {
                        expose_screen_rect(&old_r);
                        damage_win(w);
                        post_redraw();
                    }
                }
            } else if (g_ov_win) {
                win_overflow_mouse(g_ov_win, x, y, buttons, UI_EV_MOUSE_UP);
                g_implicit_cap = 0;
            } else if (g_resize_win) {
                ui_win_t *w = win_get(g_resize_win);
                int rw = g_resize_win;
                drag_erase_outline();
                g_resize_win = 0;
                g_resize_edges = 0;
                if (w && (w->x != g_drag_x || w->y != g_drag_y ||
                          w->w != g_drag_w || w->h != g_drag_h)) {
                    gfx_rect_t old_r;
                    gfx_rect_t c;
                    win_damage_rect(w, &old_r);
                    w->maximized = 0;
                    w->x = g_drag_x;
                    w->y = g_drag_y;
                    w->w = g_drag_w;
                    w->h = g_drag_h;
                    w->ext_w = 0;
                    w->ext_h = 0;
                    expose_screen_rect(&old_r);
                    damage_win(w);
                    win_view_screen(w, &c);
                    kmemset(&ev, 0, sizeof(ev));
                    ev.type = UI_EV_RESIZE;
                    ev.win = (uint16_t)rw;
                    ev.x = c.w;
                    ev.y = c.h;
                    ev_push(&ev);
                    post_redraw();
                }
            } else {
                target = g_capture_win ? g_capture_win : (g_implicit_cap ? g_implicit_cap : win);
                if (g_toast_win > 0 && target == g_toast_win) {
                    if (win == g_toast_win && g_toast_action != UI_TOAST_ACT_NONE) {
                        g_toast_pend_pid = g_toast_sender_pid;
                        g_toast_pend_act = g_toast_action;
                        kstrncpy(g_toast_pend_app, g_toast_app, sizeof(g_toast_pend_app) - 1);
                        g_toast_pend_app[sizeof(g_toast_pend_app) - 1] = '\0';
                        kstrncpy(g_toast_pend_arg, g_toast_arg, sizeof(g_toast_pend_arg) - 1);
                        g_toast_pend_arg[sizeof(g_toast_pend_arg) - 1] = '\0';
                        g_toast_pending = 1;
                        ui_win_destroy(g_toast_win);
                    }
                    g_implicit_cap = 0;
                } else {
                    to_content_coords(target, x, y, &lx, &ly);
                    kmemset(&ev, 0, sizeof(ev));
                    ev.type = UI_EV_MOUSE_UP;
                    ev.win = (uint16_t)target;
                    ev.x = lx;
                    ev.y = ly;
                    ev.buttons = buttons;
                    ev_push(&ev);
                    g_implicit_cap = 0;
                }
            }
        }
        if ((buttons & UI_BTN_RIGHT) && !(g_last_buttons & UI_BTN_RIGHT)) {
            ui_win_t *rw = win_get(win);
            ui_win_menus_t *m = rw ? win_menus(rw) : NULL;
            if (rw && !(rw->flags & UI_WF_NO_ACTIVATE) && g_active_win != win) {
                int crit = find_critical_child(win);
                raise_with_pair(win);
                if (crit) {
                    set_active_win(crit);
                    flash_modal(crit);
                } else {
                    set_active_win(win);
                }
                g_last_buttons = buttons;
                return;
            }
            to_content_coords(win, x, y, &lx, &ly);
            if (m && m->ctx_n > 0) {
                menu_open_context(win, x, y);
            } else if (win) {
                kmemset(&ev, 0, sizeof(ev));
                ev.type = UI_EV_CONTEXT;
                ev.win = (uint16_t)win;
                ev.x = lx;
                ev.y = ly;
                ev.buttons = buttons;
                ev_push(&ev);
            }
        }
        g_last_buttons = buttons;
    }
}

void ui_on_wheel(int16_t x, int16_t y, int delta)
{
    ui_event_t ev;
    int win;
    int16_t lx, ly;

    if (!g_active || !delta)
        return;
    note_input();
    win = hit_win(x, y);
    if (!win)
        return;
    {
        ui_win_t *w = win_get(win);
        if (w && (w->ov_v || w->ov_h)) {
            gfx_rect_t vr, hr;
            ui_event_t wev;
            win_ov_bar_rects(w, &vr, &hr);
            win_sync_overflow_sb(w);
            kmemset(&wev, 0, sizeof(wev));
            wev.type = UI_EV_MOUSE_WHEEL;
            wev.win = (uint16_t)win;
            wev.x = x;
            wev.y = y;
            wev.key = (uint16_t)(int16_t)delta;
            if (w->ov_v && ui_scrollbar_event(&vr, &w->sb_v, &wev)) {
                w->scroll_y = (int16_t)w->sb_v.pos;
                damage_win(w);
                post_redraw();
            }
        }
    }
    to_content_coords(win, x, y, &lx, &ly);
    kmemset(&ev, 0, sizeof(ev));
    ev.type = UI_EV_MOUSE_WHEEL;
    ev.win = (uint16_t)win;
    ev.x = lx;
    ev.y = ly;
    ev.key = (uint16_t)(int16_t)delta;
    ev.buttons = mouse_buttons();
    ev_push(&ev);
}

static void ui_pump_timers(void)
{
    uint32_t now = via_get_ticks();
    int i;
    if (g_launch_timed_out)
        launch_wait_abort_locked();
    if (g_flash_win && (int32_t)(now - g_flash_until) >= 0) {
        int fw = g_flash_win;
        g_flash_win = 0;
        redraw_title_only(fw);
    }
    if (g_toast_win > 0 && g_toast_until && (int32_t)(now - g_toast_until) >= 0) {
        int tw = g_toast_win;
        if (ui_win_destroy(tw) == 0)
            g_toast_until = 0;
    }
    for (i = 0; i < UI_TIMER_MAX; i++) {
        if (g_timers[i].used && (int32_t)(now - g_timers[i].fire_tick) >= 0) {
            ui_event_t ev;
            kmemset(&ev, 0, sizeof(ev));
            ev.type = UI_EV_TIMER;
            ev.win = g_timers[i].win;
            ev.key = g_timers[i].id;
            g_timers[i].used = false;
            ev_push(&ev);
        }
    }
}

static void ui_pump_input(void)
{
    uint16_t key;
    uint16_t mods;
    int up;

    g_in_pump = 1;
    mouse_poll_tick();
    ui_pump_timers();
    ui_sb_repeat_tick();
    while (kbd_gui_poll(&key, &mods, &up)) {
        (void)mods;
        if (up)
            ui_post_key_up(key);
        else
            ui_post_key(key);
    }
    /* Serial belongs to the shell/TTY. GUI apps read ADB via kbd_gui_poll. */
    g_in_pump = 0;
}

static void ui_flush_frame(void)
{
    gfx_flush_present();
}

static int cur_redraw_queued(void)
{
    ui_client_t *c = ui_client_cur();
    return c ? (int)c->redraw_queued : g_redraw_queued;
}

static void toast_fire_pending(void)
{
    uint16_t act;
    uint16_t pid;
    char app[64];
    char arg[64];

    if (!g_toast_pending)
        return;
    act = g_toast_pend_act;
    pid = g_toast_pend_pid;
    kstrncpy(app, g_toast_pend_app, sizeof(app) - 1);
    app[sizeof(app) - 1] = '\0';
    kstrncpy(arg, g_toast_pend_arg, sizeof(arg) - 1);
    arg[sizeof(arg) - 1] = '\0';
    g_toast_pending = 0;
    g_toast_pend_act = UI_TOAST_ACT_NONE;
    g_toast_pend_pid = 0;
    g_toast_pend_app[0] = '\0';
    g_toast_pend_arg[0] = '\0';

    if (act == UI_TOAST_ACT_FOCUS && pid) {
        ui_app_focus(pid);
    } else if (act == UI_TOAST_ACT_LAUNCH && app[0]) {
        ui_app_launch_arg(app, arg[0] ? arg : NULL);
    }
}

int ui_poll_event(ui_event_t *out)
{
    if (!out)
        return -1;
    cursor_commit();
    ui_gui_lock();
    if (g_frame_depth == 0 && !cur_redraw_queued())
        ui_flush_frame();
    ui_pump_input();
    if (g_frame_depth == 0 && !cur_redraw_queued())
        ui_flush_frame();
    ui_gui_unlock();
    toast_fire_pending();
    if (!ev_pop(out)) {
        kmemset(out, 0, sizeof(*out));
        return 0;
    }
    if (out->type == UI_EV_MOUSE_MOVE)
        cursor_move_delivered();
    return 1;
}

static uint32_t ui_wait_ticks(void)
{
    uint32_t now = via_get_ticks();
    uint32_t best = 60;
    int i;

    if (g_flash_win) {
        int32_t d = (int32_t)(g_flash_until - now);
        if (d < 1)
            d = 1;
        if ((uint32_t)d < best)
            best = (uint32_t)d;
    }
    for (i = 0; i < UI_TIMER_MAX; i++) {
        int32_t d;
        if (!g_timers[i].used)
            continue;
        d = (int32_t)(g_timers[i].fire_tick - now);
        if (d < 1)
            d = 1;
        if ((uint32_t)d < best)
            best = (uint32_t)d;
    }
    return best;
}

static int ui_wait_event_filtered(int win, ui_event_t *out, uint32_t ms)
{
    ui_client_t *c;
    uint32_t start;
    uint32_t limit;
    if (!out)
        return -1;
    c = ui_client_cur();
    start = via_get_ticks();
    limit = (ms * 60U + 999U) / 1000U;
    if (ms > 0 && limit == 0)
        limit = 1;
    for (;;) {
        cursor_commit();
        ui_gui_lock();
        if (g_frame_depth == 0 && !cur_redraw_queued())
            ui_flush_frame();
        ui_pump_input();
        if (g_frame_depth == 0 && !cur_redraw_queued())
            ui_flush_frame();
        ui_gui_unlock();
        toast_fire_pending();
        if (ev_pop_wait(win, out)) {
            if (out->type == UI_EV_MOUSE_MOVE)
                cursor_move_delivered();
            return 1;
        }
        if (c) {
            c->waiting = 1;
            g_auto_busy_ticks = 0;
            if (g_auto_busy) {
                g_auto_busy = 0;
                cursor_set_auto_busy(0);
            }
        }
        if (ev_pop_wait(win, out)) {
            if (c)
                c->waiting = 0;
            if (out->type == UI_EV_MOUSE_MOVE)
                cursor_move_delivered();
            return 1;
        }
        /* A dirty window with no queued REDRAW would otherwise sit until the
         * idle timeout. Re-post so typing and first paint stay prompt. */
        if (c) {
            ui_gui_lock();
            if (c->redraw_queued && c->count == 0)
                c->redraw_queued = 0;
            if (!c->redraw_queued &&
                (win > 0 ? win_is_dirty(win) : pid_has_dirty(c->pid)))
                post_redraw();
            ui_gui_unlock();
            if (ev_pop_wait(win, out)) {
                if (c)
                    c->waiting = 0;
                if (out->type == UI_EV_MOUSE_MOVE)
                    cursor_move_delivered();
                return 1;
            }
        }
        if (ms > 0 && (via_get_ticks() - start) >= limit) {
            if (c)
                c->waiting = 0;
            kmemset(out, 0, sizeof(*out));
            return 0;
        }
        /* A key can land in the GUI ring while this client is asleep.
         * Do not sit out the idle timeout if input is already waiting. */
        if (kbd_gui_pending() || ev_has_for(c, win)) {
            ui_gui_lock();
            ui_pump_input();
            ui_gui_unlock();
            toast_fire_pending();
            continue;
        }
        /* Block until input/redraw/timer wake instead of polling every VBL. */
        {
            uint32_t sl = ui_wait_ticks();
            uint16_t sr;
            if (ms > 0) {
                uint32_t left = limit - (via_get_ticks() - start);
                if (left < 1)
                    left = 1;
                if (left < sl)
                    sl = left;
            }
            /* Close the lost-wakeup window between the pending check and sleep.
             * A stale redraw_queued flag with an empty queue must not spin. */
            sr = irq_save();
            if (c && c->redraw_queued && c->count == 0)
                c->redraw_queued = 0;
            if (kbd_gui_pending() || ev_has_for(c, win)) {
                irq_restore(sr);
                continue;
            }
            irq_restore(sr);
            proc_sleep_ticks(sl);
        }
        if (c)
            c->waiting = 0;
    }
}

int ui_wait_event_timeout(ui_event_t *out, uint32_t ms)
{
    return ui_wait_event_filtered(0, out, ms);
}

int ui_wait_event(ui_event_t *out)
{
    return ui_wait_event_filtered(0, out, 0);
}

int ui_wait_event_for(int win, ui_event_t *out)
{
    return ui_wait_event_filtered(win, out, 0);
}

static void ui_drop_pid_windows(uint16_t pid)
{
    int i;
    for (i = UI_WIN_MAX - 1; i >= 0; i--) {
        ui_win_t *w = &g_wins[i];
        gfx_rect_t old_r;
        int win = i + 1;
        if (!w->used || w->pid != pid)
            continue;
        if (g_drag_win == win || g_resize_win == win) {
            drag_erase_outline();
            g_drag_win = 0;
            g_resize_win = 0;
        }
        if (g_capture_win == win) g_capture_win = 0;
        if (g_implicit_cap == win) g_implicit_cap = 0;
        if (g_armed_win == win) { g_armed_win = 0; g_armed_btn = BTN_NONE; }
        if (g_focus_only_win == win) g_focus_only_win = 0;
        if (g_flash_win == win) g_flash_win = 0;
        if (g_toast_win == win)
            toast_clear_state();
        power_win_gone(w, win);
        cancel_win_timers(win);
        menu_free_win(win);
        win_damage_rect(w, &old_r);
        w->used = false;
        order_remove(i);
        expose_screen_rect(&old_r);
        if (g_active_win == win)
            set_active_win(find_next_activatable());
    }
    blank_cursor_sync();
}

void ui_proc_exit(uint16_t pid)
{
    int i;
    ui_client_t *c;

    if (!g_active)
        return;

    for (i = 0; i < UI_HOTKEY_MAX; i++) {
        if (g_hotkeys[i].used && g_hotkeys[i].pid == pid)
            g_hotkeys[i].used = 0;
    }
    if (ui_dnd_active())
        ui_dnd_end();

    {
        int slot = ui_slot_of_pid(pid);
        if (slot >= 0 && g_open_arg[slot]) {
            kfree(g_open_arg[slot]);
            g_open_arg[slot] = NULL;
        }
    }

    if (g_owner != pid) {
        c = ui_client_pid(pid);
        if (!c || !c->attached) {
            if (g_launch_wait_phase > 0 && g_launch_wait_pid == pid) {
                ui_gui_lock();
                launch_wait_abort_locked();
                ui_gui_unlock();
            }
            return;
        }
        ui_gui_drop_pid(pid);
        ui_gui_lock();
        if (g_busy_depth > 0 && g_busy_pid == pid) {
            g_busy_depth = 0;
            g_busy_pid = 0;
            g_busy_flags = 0;
            g_busy_msg[0] = '\0';
            if (g_launch_wait_phase == 0)
                busy_hide_box_locked();
            mouse_flush();
            kbd_gui_flush();
            g_last_buttons = mouse_buttons();
            cursor_set_busy(g_launch_wait_phase > 0);
        }
        if (g_launch_wait_phase > 0 && g_launch_wait_pid == pid)
            launch_wait_abort_locked();
        ui_drop_pid_windows(pid);
        kmemset(c, 0, sizeof(*c));
        post_redraw();
        gfx_flush_present();
        ui_gui_unlock();
        return;
    }

    ui_gui_drop_pid(pid);
    g_busy_pid = 0;
    g_busy_depth = 0;
    g_busy_flags = 0;
    g_busy_box_shown = 0;
    g_busy_snap_owned = 0;
    g_launch_wait_pid = 0;
    g_launch_wait_phase = 0;
    g_launch_timed_out = 0;
    g_auto_busy_ticks = 0;
    g_auto_busy = 0;
    cursor_set_busy(0);
    cursor_set_auto_busy(0);
    for (i = 0; i < UI_WIN_MAX; i++) {
        if (g_wins[i].used && g_wins[i].pid == pid) {
            menu_free_win(i + 1);
            g_wins[i].used = false;
        }
    }
    g_order_n = 0;
    g_menu_open = 0;
    chrome_save_clear();
    toast_clear_state();
    g_toast_pending = 0;
    kmemset(g_timers, 0, sizeof(g_timers));
    kmemset(g_cli, 0, sizeof(g_cli));
    drag_erase_outline();
    g_drag_win = 0;
    g_resize_win = 0;
    g_capture_win = 0;
    g_implicit_cap = 0;
    g_active_win = 0;
    g_cursor_blanked = 0;
    cursor_set_blank(0);
    cursor_enable(false);
    g_active = false;
    g_owner = 0;
    gfx_backbuffer_disable();
    gfx_set_origin(0, 0);
    gfx_reset_clip();
    if (!boot_splash_active()) {
        fb_console_resume();
        fb_console_set_cursor(true);
    }
}

static void win_adjust_for_menu_strip(ui_win_t *w, int had_strip, int now_strip)
{
    int delta;
    if (!w || had_strip == now_strip || (w->flags & UI_WF_RESIZABLE) || w->shaded)
        return;
    delta = now_strip ? (UI_MENU_H + 1) : -(UI_MENU_H + 1);
    if ((int)w->h + delta >= 40)
        w->h = (int16_t)(w->h + delta);
}

static void expose_diff_rects(const gfx_rect_t *old_r, const gfx_rect_t *new_r)
{
    gfx_rect_t parts[4];
    int n = rect_subtract(old_r, new_r, parts);
    int i;
    for (i = 0; i < n; i++)
        expose_screen_rect(&parts[i]);
}

static int menu_show_internal(int win, int visible)
{
    ui_win_t *w = win_get(win);
    ui_win_menus_t *m = win_menus(w);
    gfx_rect_t old_r, new_r;
    int had_strip;

    if (!w || !m || m->nmenus == 0)
        return -1;
    if (menu_store_close_only(m))
        visible = 0;
    else if (m->flags & UI_MENU_FIXED)
        visible = 1;
    visible = visible ? 1 : 0;
    if (m->visible == (uint8_t)visible)
        return 0;
    if (g_menu_open && g_menu_win == win)
        menu_close();
    had_strip = win_menu_visible(w);
    win_damage_rect(w, &old_r);
    m->visible = (uint8_t)visible;
    if (w->fullscreen)
        w->fs_saved_menu_vis = (uint8_t)visible;
    win_adjust_for_menu_strip(w, had_strip, win_menu_visible(w));
    win_damage_rect(w, &new_r);
    expose_diff_rects(&old_r, &new_r);
    if (w->shaded) {
        redraw_title_only(win);
        gfx_flush_present();
    } else {
        damage_win(w);
        post_content_resize(win);
        post_redraw();
    }
    return 0;
}

int ui_win_set_menu(int win, const ui_menu_t *menus, int nmenus, uint32_t flags)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    ui_win_menus_t *store;
    int slot = win - 1;
    int i, j;
    gfx_rect_t old_r;
    int had_strip;

    if (!w || !cur || w->pid != cur->pid)
        return -1;
    if (nmenus < 0 || nmenus > UI_MENU_MAX)
        return -1;
    if (nmenus > 0 && !menus)
        return -1;
    for (i = 0; i < nmenus; i++) {
        if (menus[i].nitems > UI_MENU_ITEM_MAX)
            return -1;
        if (menus[i].nitems > 0 && !menus[i].items)
            return -1;
        if (!menu_tree_ok(menus[i].items, menus[i].nitems, 0))
            return -1;
    }

    had_strip = win_menu_visible(w);
    if (g_menu_open && g_menu_win == win)
        menu_close();

    if (nmenus == 0) {
        gfx_rect_t new_r;
        win_damage_rect(w, &old_r);
        menu_free_win(win);
        win_adjust_for_menu_strip(w, had_strip, 0);
        win_damage_rect(w, &new_r);
        expose_diff_rects(&old_r, &new_r);
        if (w->shaded) {
            redraw_title_only(win);
            gfx_flush_present();
        } else {
            damage_win(w);
            if (had_strip)
                post_content_resize(win);
            post_redraw();
        }
        return 0;
    }

    store = g_menus[slot];
    if (!store) {
        store = (ui_win_menus_t *)kmalloc_pid(sizeof(ui_win_menus_t), cur->pid);
        if (!store)
            return -1;
        kmemset(store, 0, sizeof(*store));
        g_menus[slot] = store;
    } else {
        for (i = 0; i < (int)store->nmenus; i++)
            menu_free_items(store->menus[i].items, store->menus[i].nitems);
        kmemset(store->menus, 0, sizeof(store->menus));
        store->nmenus = 0;
    }
    {
        uint8_t keep_visible = store->visible;
        store->nmenus = (uint8_t)nmenus;
        store->flags = (uint8_t)flags;
        if (flags & UI_MENU_FIXED)
            store->visible = 1;
        else if (keep_visible)
            store->visible = 1;
        else
            store->visible = 0;
    }

    for (i = 0; i < nmenus; i++) {
        int nitems = menus[i].nitems;
        menu_copy_label(store->menus[i].title, menus[i].title);
        store->menus[i].nitems = (uint8_t)nitems;
        if (menu_copy_items(store->menus[i].items, menus[i].items, nitems,
                            cur->pid, 0) != 0) {
            for (j = 0; j <= i; j++)
                menu_free_items(store->menus[j].items, store->menus[j].nitems);
            kmemset(store->menus, 0, sizeof(store->menus));
            store->nmenus = 0;
            return -1;
        }
    }

    if (menu_store_close_only(store))
        store->visible = 0;

    if (had_strip != win_menu_visible(w)) {
        gfx_rect_t new_r;
        win_damage_rect(w, &old_r);
        win_adjust_for_menu_strip(w, had_strip, win_menu_visible(w));
        win_damage_rect(w, &new_r);
        expose_diff_rects(&old_r, &new_r);
        if (w->shaded) {
            redraw_title_only(win);
            gfx_flush_present();
        } else {
            damage_win(w);
            post_content_resize(win);
            post_redraw();
        }
    } else if (win_menu_visible(w)) {
        /* Strip height unchanged: only repaint the title+menu strip chrome */
        int bw = win_border_w(w);
        int th = win_title_h(w);
        gfx_rect_t sr;
        int p, n;
        sr.x = w->x;
        sr.y = (int16_t)(w->y + bw + th + 1);
        sr.w = w->w;
        sr.h = (int16_t)(UI_MENU_H + 1);
        n = build_visible_pieces(win, &sr);
        gfx_set_origin(0, 0);
        for (p = 0; p < n; p++) {
            gfx_set_clip(&g_pieces[p]);
            draw_window(w, win, 0);
            gfx_queue_present(g_pieces[p].x, g_pieces[p].y,
                              g_pieces[p].w, g_pieces[p].h);
        }
        gfx_reset_clip();
    }
    return 0;
}

static int menu_set_flags_walk(ui_mi_store_t *items, int n, uint16_t item_id, uint16_t flags)
{
    int i;
    for (i = 0; i < n; i++) {
        if (items[i].id == item_id && !(items[i].flags & UI_MI_SEPARATOR)) {
            items[i].flags = (uint16_t)(flags & (UI_MI_DISABLED | UI_MI_CHECKED));
            return 1;
        }
        if (items[i].sub && items[i].nsub > 0) {
            if (menu_set_flags_walk(items[i].sub, items[i].nsub, item_id, flags))
                return 1;
        }
    }
    return 0;
}

int ui_win_menu_set_item_flags(int win, uint16_t item_id, uint16_t flags)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    ui_win_menus_t *store;
    int i;

    if (!w || !cur || w->pid != cur->pid)
        return -1;
    store = win_menus(w);
    if (!store)
        return -1;
    for (i = 0; i < (int)store->nmenus; i++) {
        if (menu_set_flags_walk(store->menus[i].items, store->menus[i].nitems, item_id, flags))
            return 0;
    }
    if (store->ctx_n > 0) {
        if (menu_set_flags_walk(store->ctx, store->ctx_n, item_id, flags))
            return 0;
    }
    return -1;
}

int ui_win_menu_show(int win, int visible)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    if (!w || !cur || w->pid != cur->pid)
        return -1;
    return menu_show_internal(win, visible);
}

int ui_win_set_context_menu(int win, const ui_menu_item_t *items, int nitems)
{
    ui_win_t *w = win_get(win);
    proc_t *cur = proc_current();
    ui_win_menus_t *store;
    int slot = win - 1;

    if (!w || !cur || w->pid != cur->pid)
        return -1;
    if (nitems < 0 || nitems > UI_MENU_ITEM_MAX)
        return -1;
    if (nitems > 0 && !items)
        return -1;
    if (!menu_tree_ok(items, nitems, 0))
        return -1;

    store = g_menus[slot];
    if (!store) {
        if (nitems == 0)
            return 0;
        store = (ui_win_menus_t *)kmalloc_pid(sizeof(ui_win_menus_t), cur->pid);
        if (!store)
            return -1;
        kmemset(store, 0, sizeof(*store));
        g_menus[slot] = store;
    }
    if (g_menu_open && g_menu_win == win && g_menu_open == 2)
        menu_close();
    menu_free_items(store->ctx, store->ctx_n);
    kmemset(store->ctx, 0, sizeof(store->ctx));
    store->ctx_n = 0;
    if (nitems == 0)
        return 0;
    if (menu_copy_items(store->ctx, items, nitems, cur->pid, 0) != 0) {
        menu_free_items(store->ctx, nitems);
        kmemset(store->ctx, 0, sizeof(store->ctx));
        return -1;
    }
    store->ctx_n = (uint8_t)nitems;
    return 0;
}

static int theme_pat_equal(const gfx_pattern_t *a, const gfx_pattern_t *b)
{
    int i;
    if (a == b)
        return 1;
    if (!a || !b)
        return 0;
    if (a->w != b->w || a->h != b->h)
        return 0;
    if (!a->rows || !b->rows)
        return a->rows == b->rows;
    for (i = 0; i < (int)a->h && i < 32; i++) {
        if (a->rows[i] != b->rows[i])
            return 0;
    }
    return 1;
}

static const gfx_pattern_t *theme_pat_store(int slot, const gfx_pattern_t *src)
{
    int i, h;
    if (!src || !src->rows || (src->h != 8 && src->h != 16 && src->h != 32))
        return NULL;
    h = (int)src->h;
    for (i = 0; i < h; i++)
        g_theme_pat_rows[slot][i] = src->rows[i];
    g_theme_pat_copy[slot].w = src->w;
    g_theme_pat_copy[slot].h = src->h;
    g_theme_pat_copy[slot].reserved = 0;
    g_theme_pat_copy[slot].rows = g_theme_pat_rows[slot];
    return &g_theme_pat_copy[slot];
}

int ui_set_theme_pats(const ui_theme_pats_t *pats)
{
    int i;
    int title_changed;
    int desk_changed;

    if (!pats)
        return -1;
    ui_gui_lock();
    title_changed = (pats->active_title_pat != g_theme_pats.active_title_pat ||
                     pats->inactive_title_pat != g_theme_pats.inactive_title_pat ||
                     pats->slim_title_pat != g_theme_pats.slim_title_pat ||
                     !theme_pat_equal(pats->active_title_custom, g_theme_pats.active_title_custom) ||
                     !theme_pat_equal(pats->inactive_title_custom, g_theme_pats.inactive_title_custom) ||
                     !theme_pat_equal(pats->slim_title_custom, g_theme_pats.slim_title_custom));
    desk_changed = (pats->desktop_pat != g_theme_pats.desktop_pat ||
                    !theme_pat_equal(pats->desktop_custom, g_theme_pats.desktop_custom));
    if (!title_changed && !desk_changed) {
        ui_gui_unlock();
        return 0;
    }
    g_theme_pats.active_title_pat = pats->active_title_pat;
    g_theme_pats.inactive_title_pat = pats->inactive_title_pat;
    g_theme_pats.slim_title_pat = pats->slim_title_pat;
    g_theme_pats.desktop_pat = pats->desktop_pat;
    g_theme_pats.active_title_custom = theme_pat_store(0, pats->active_title_custom);
    g_theme_pats.inactive_title_custom = theme_pat_store(1, pats->inactive_title_custom);
    g_theme_pats.slim_title_custom = theme_pat_store(2, pats->slim_title_custom);
    g_theme_pats.desktop_custom = theme_pat_store(3, pats->desktop_custom);
    if (title_changed) {
        for (i = 0; i < (int)g_order_n; i++) {
            int slot = (int)g_order[i];
            ui_win_t *w = &g_wins[slot];
            if (!w->used || w->minimized)
                continue;
            if (win_title_h(w) > 0)
                redraw_title_only(slot + 1);
        }
        if (g_frame_depth == 0)
            gfx_flush_present();
    }
    if (desk_changed) {
        int any_desk = 0;
        for (i = 0; i < UI_WIN_MAX; i++) {
            if (g_wins[i].used && !g_wins[i].minimized &&
                g_wins[i].type == UI_WIN_DESKTOP) {
                damage_win(&g_wins[i]);
                any_desk = 1;
            }
        }
        if (any_desk) {
            post_redraw();
        } else {
            redraw_all();
        }
    }
    ui_gui_unlock();
    return 0;
}

void ui_get_theme_pats(ui_theme_pats_t *out)
{
    if (!out)
        return;
    *out = g_theme_pats;
}

int ui_set_theme_fonts(const ui_theme_fonts_t *fonts)
{
    int cnt = gfx_font_count();
    ui_theme_fonts_t next;
    int i;

    if (!fonts)
        return -1;
    next = g_theme_fonts;
    if (fonts->body_font >= 0 && fonts->body_font < cnt)
        next.body_font = fonts->body_font;
    if (fonts->header_font >= 0 && fonts->header_font < cnt)
        next.header_font = fonts->header_font;
    if (fonts->chrome_font >= 0 && fonts->chrome_font < cnt)
        next.chrome_font = fonts->chrome_font;
    if (fonts->mono_font >= 0 && fonts->mono_font < cnt)
        next.mono_font = fonts->mono_font;

    ui_gui_lock();
    if (next.body_font == g_theme_fonts.body_font &&
        next.header_font == g_theme_fonts.header_font &&
        next.chrome_font == g_theme_fonts.chrome_font &&
        next.mono_font == g_theme_fonts.mono_font) {
        ui_gui_unlock();
        return 0;
    }
    g_theme_fonts = next;
    gfx_set_font((int)g_theme_fonts.body_font);
    for (i = 0; i < UI_WIN_MAX; i++) {
        if (g_wins[i].used && !g_wins[i].minimized)
            damage_win(&g_wins[i]);
    }
    post_redraw();
    ui_gui_unlock();
    return 0;
}

void ui_get_theme_fonts(ui_theme_fonts_t *out)
{
    if (!out)
        return;
    *out = g_theme_fonts;
}

int ui_win_set_bg_pat(int win, uint32_t pat_id, const gfx_pattern_t *custom)
{
    ui_win_t *w = win_get(win);
    if (!w)
        return -1;
    ui_gui_lock();
    w->bg_pat_id = (uint16_t)pat_id;
    w->bg_pat_custom = custom;
    w->chrome_dirty = 1;
    damage_win(w);
    post_redraw();
    ui_gui_unlock();
    return 0;
}

int ui_win_set_title_pat(int win, const ui_title_pats_t *pats)
{
    ui_win_t *w = win_get(win);
    if (!w || !pats)
        return -1;
    ui_gui_lock();
    w->title_active_pat = pats->active_pat;
    w->title_inactive_pat = pats->inactive_pat;
    w->title_active_custom = pats->active_custom;
    w->title_inactive_custom = pats->inactive_custom;
    if (!w->minimized) {
        redraw_title_only(win);
        gfx_flush_present();
    }
    ui_gui_unlock();
    return 0;
}

int ui_win_set_icon(int win, const gfx_icon_set_t *icon)
{
    ui_win_t *w = win_get(win);
    if (!w)
        return -1;
    w->icon = icon;
    return 0;
}

int ui_win_set_drop_enabled(int win, int enabled)
{
    ui_win_t *w = win_get(win);
    if (!w)
        return -1;
    w->drop_enabled = enabled ? 1 : 0;
    return 0;
}

int ui_win_accept_drop_mime(int win, const char *mime)
{
    ui_win_t *w = win_get(win);
    int i;
    if (!w)
        return -1;
    if (!mime || !mime[0]) {
        w->drop_mime_count = 0;
        return 0;
    }
    for (i = 0; i < (int)w->drop_mime_count; i++) {
        if (kstrcmp(w->drop_mimes[i], mime) == 0)
            return 0;
    }
    if (w->drop_mime_count >= UI_DROP_MIME_MAX)
        return -1;
    kstrncpy(w->drop_mimes[w->drop_mime_count], mime, UI_MIME_MAX_LEN - 1);
    w->drop_mimes[w->drop_mime_count][UI_MIME_MAX_LEN - 1] = '\0';
    w->drop_mime_count++;
    return 0;
}

int ui_outline_show(int win, const gfx_rect_t *r)
{
    int x, y;
    if (!r || r->w <= 0 || r->h <= 0) {
        gfx_outline_hide();
        return 0;
    }
    x = r->x;
    y = r->y;
    if (win > 0) {
        ui_win_t *w = win_get(win);
        gfx_rect_t content;
        if (!w)
            return -1;
        win_view_screen(w, &content);
        x += content.x - w->scroll_x;
        y += content.y - w->scroll_y;
    }
    gfx_outline_show(x, y, r->w, r->h);
    return 0;
}

void ui_outline_hide(void)
{
    gfx_outline_hide();
}

int ui_float_label_show(int cx, int bottom_y, const char *text)
{
    ui_gui_lock();
    gfx_float_label_show(cx, bottom_y, text);
    ui_gui_unlock();
    return 0;
}

static void toast_clip_text(char *dst, int cap, const char *src, int max_w)
{
    int n = 0;
    if (!dst || cap <= 0)
        return;
    dst[0] = '\0';
    if (!src || max_w <= 0)
        return;
    while (src[n] && n + 1 < cap) {
        dst[n] = src[n];
        dst[n + 1] = '\0';
        if (gfx_measure_text(dst) > max_w) {
            dst[n] = '\0';
            break;
        }
        n++;
    }
}

static void toast_paint_locked(void)
{
    ui_win_t *w;
    gfx_rect_t c;
    int saved;
    int th, bh, y0, close_reserve, title_w;
    char tbuf[40];
    char mbuf[56];

    if (g_toast_win <= 0)
        return;
    w = win_get(g_toast_win);
    if (!w || !w->used) {
        g_toast_win = 0;
        return;
    }
    win_paint_chrome_now(g_toast_win);
    win_view_screen(w, &c);
    gfx_set_origin(c.x, c.y);
    gfx_set_clip(&c);
    gfx_fill_rect(0, 0, c.w, c.h, GFX_PAT_WHITE);
    saved = gfx_get_font();

    gfx_set_font(UI_FONT_BODY);
    th = gfx_font_height();
    if (th < 8) th = 8;
    bh = th;
    y0 = (c.h - (th + 1 + bh)) / 2;
    if (y0 < 1) y0 = 1;

    close_reserve = (w->flags & UI_WF_CLOSE_BTN) ? 18 : 0;
    title_w = c.w - 10 - close_reserve;
    toast_clip_text(tbuf, (int)sizeof(tbuf),
                    g_toast_title[0] ? g_toast_title : "Notice", title_w - 1);
    {
        gfx_text_req_t req;
        kmemset(&req, 0, sizeof(req));
        req.x = 5;
        req.y = (int16_t)y0;
        req.font_id = UI_FONT_BODY;
        req.len = -1;
        req.style = GFX_TEXT_BOLD;
        req.text = tbuf;
        gfx_draw_text_ex(&req);

        toast_clip_text(mbuf, (int)sizeof(mbuf), g_toast_msg, c.w - 10);
        req.x = 5;
        req.y = (int16_t)(y0 + th + 1);
        req.style = GFX_TEXT_NORMAL;
        req.text = mbuf;
        gfx_draw_text_ex(&req);
    }
    gfx_set_font(saved);
    gfx_reset_clip();
    gfx_set_origin(0, 0);
    if (w->flags & UI_WF_CLOSE_BTN)
        draw_chrome_btn(w, g_toast_win, BTN_CLOSE);
    gfx_queue_present(w->x, w->y, w->w + 1, w->h + 1);
    gfx_flush_present();
    w->dirty_on = 0;
    w->chrome_dirty = 0;
}

int ui_toast_ex(const ui_toast_desc_t *desc)
{
    ui_win_desc_t d;
    gfx_rect_t wa;
    proc_t *cur = proc_current();
    int win;

    if (!g_active || !cur || !desc)
        return -1;
    if (g_toast_win > 0)
        ui_win_destroy(g_toast_win);

    kmemset(g_toast_title, 0, sizeof(g_toast_title));
    kmemset(g_toast_msg, 0, sizeof(g_toast_msg));
    kmemset(g_toast_app, 0, sizeof(g_toast_app));
    kmemset(g_toast_arg, 0, sizeof(g_toast_arg));
    if (desc->title)
        kstrncpy(g_toast_title, desc->title, sizeof(g_toast_title) - 1);
    if (desc->msg)
        kstrncpy(g_toast_msg, desc->msg, sizeof(g_toast_msg) - 1);
    if (desc->app_path)
        kstrncpy(g_toast_app, desc->app_path, sizeof(g_toast_app) - 1);
    if (desc->app_arg)
        kstrncpy(g_toast_arg, desc->app_arg, sizeof(g_toast_arg) - 1);

    ui_get_work_area(&wa);
    kmemset(&d, 0, sizeof(d));
    d.type = UI_WIN_TOAST;
    d.w = 156;
    d.h = 30;
    d.x = (int16_t)(wa.x + wa.w - d.w - 10);
    d.y = (int16_t)(wa.y + 10);
    win = ui_win_create(&d);
    if (win < 0)
        return -1;
    g_toast_win = win;
    g_toast_until = via_get_ticks() + 240U; /* ~4s at 60 Hz */
    g_toast_sender_pid = cur->pid;
    g_toast_action = desc->action;
    ui_gui_lock();
    toast_paint_locked();
    ui_gui_unlock();
    return 0;
}

int ui_toast(const char *title, const char *msg)
{
    ui_toast_desc_t td;
    kmemset(&td, 0, sizeof(td));
    td.title = title;
    td.msg = msg;
    td.action = UI_TOAST_ACT_NONE;
    return ui_toast_ex(&td);
}

void ui_float_label_hide(void)
{
    ui_gui_lock();
    gfx_float_label_hide();
    ui_gui_unlock();
}

const gfx_icon_set_t *ui_app_icon(const char *name)
{
    if (!name || !name[0])
        return &g_icon_app;
    if (kstrcmp(name, "crisp-files") == 0 || kstrcmp(name, "files") == 0)
        return &g_icon_files;
    if (kstrcmp(name, "crisp-settings") == 0 || kstrcmp(name, "settings") == 0)
        return &g_icon_settings;
    if (kstrcmp(name, "crisp-desktop") == 0 || kstrcmp(name, "desktop") == 0)
        return &g_icon_desktop;
    if (kstrcmp(name, "crisp-gui-lab") == 0)
        return &g_icon_gui_lab;
    if (kstrcmp(name, "crisp-terminal") == 0 || kstrcmp(name, "terminal") == 0)
        return &g_icon_terminal;
    if (kstrcmp(name, "crisp-text-edit") == 0 || kstrcmp(name, "editor") == 0)
        return &g_icon_editor;
    if (kstrcmp(name, "crisp-book") == 0 || kstrcmp(name, "epubReader") == 0)
        return &g_icon_epub;
    if (kstrcmp(name, "crisp-wordle") == 0 || kstrcmp(name, "wordle") == 0)
        return &g_icon_wordle;
    if (kstrcmp(name, "crisp-minesweeper") == 0 || kstrcmp(name, "minesweeper") == 0 ||
        kstrcmp(name, "crisp-minesweep") == 0 || kstrcmp(name, "the crisp minesweep") == 0)
        return &g_icon_minesweeper;
    if (kstrcmp(name, "crisp-picross") == 0 || kstrcmp(name, "picross") == 0 ||
        kstrcmp(name, "the crisp picross") == 0)
        return &g_icon_picross;
    if (kstrcmp(name, "crisp-monitor") == 0 || kstrcmp(name, "monitor") == 0)
        return &g_icon_monitor;
    if (kstrcmp(name, "crisp-browser") == 0 || kstrcmp(name, "browser") == 0)
        return &g_icon_browser;
    if (kstrcmp(name, "crisp-wiki") == 0 || kstrcmp(name, "wiki") == 0)
        return &g_icon_wiki;
    if (kstrcmp(name, "folder") == 0)
        return &g_icon_folder;
    if (kstrcmp(name, "file_txt") == 0)
        return &g_icon_file_txt;
    if (kstrcmp(name, "file_bin") == 0)
        return &g_icon_file_bin;
    if (kstrcmp(name, "trash") == 0)
        return &g_icon_trash;
    if (kstrcmp(name, "disk") == 0 || kstrcmp(name, "crisp-disk") == 0)
        return &g_icon_disk;
    if (kstrcmp(name, "apps") == 0)
        return &g_icon_apps;
    if (kstrcmp(name, "up") == 0)
        return &g_icon_up;
    if (kstrcmp(name, "panel_nub") == 0)
        return &g_icon_panel_nub;
    return &g_icon_app;
}

static int ext_ci_eq(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb)
            return 0;
    }
    return *a == '\0' && *b == '\0';
}

const gfx_icon_set_t *ui_file_icon(const char *name, uint16_t mode)
{
    const char *dot;
    if (S_ISDIR(mode))
        return &g_icon_folder;
    if (!name || !name[0])
        return &g_icon_file_bin;
    dot = kstrrchr(name, '.');
    if (dot) {
        if (ext_ci_eq(dot, ".txt") || ext_ci_eq(dot, ".md") ||
            ext_ci_eq(dot, ".log") || ext_ci_eq(dot, ".c") ||
            ext_ci_eq(dot, ".h") || ext_ci_eq(dot, ".sh") ||
            ext_ci_eq(dot, ".conf") || ext_ci_eq(dot, ".cfg") ||
            ext_ci_eq(dot, ".ini") || ext_ci_eq(dot, ".pat") ||
            ext_ci_eq(dot, ".thm") || ext_ci_eq(dot, ".json"))
            return &g_icon_file_txt;
        if (ext_ci_eq(dot, ".epub"))
            return &g_icon_epub;
    }
    return &g_icon_file_bin;
}
