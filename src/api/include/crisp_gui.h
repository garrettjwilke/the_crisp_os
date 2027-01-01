/*
 * the crisp OS — shared graphics & window API (<crisp_gui.h>)
 *
 * Thin TRAP #1 stubs. Drawing, fonts, windows, and input live once in RAM.
 */
#ifndef _CRISP_GUI_H
#define _CRISP_GUI_H

#include <stdint.h>
#include "crisp_api.h"

int      crisp_api_version(void);

int      gfx_get_info(gfx_info_t *out);
int      gfx_clear(uint32_t pattern);
int      gfx_fill_rect(const gfx_rect_t *r, uint32_t pattern);
int      gfx_fill_pattern(const gfx_rect_t *r, const gfx_pattern_t *pat);
/* 1-bit rounded rectangle: pattern fill or outline of 1..n px. Corners follow
 * a quarter-circle of `radius` px (clamped to half the smaller side). */
int      gfx_fill_round_rect(const gfx_rect_t *r, int radius, uint32_t pattern);
int      gfx_frame_round_rect(const gfx_rect_t *r, int radius, int thickness);
int      gfx_get_builtin_pat(int id, gfx_pattern_t *out, uint32_t *rows_out);
int      gfx_frame_rect(const gfx_rect_t *r);
int      gfx_hline(int x, int y, int w);
int      gfx_vline(int x, int y, int h);
int      gfx_draw_text(int x, int y, const char *s);
int      gfx_measure_text(const char *s);
int      gfx_font_count(void);
int      gfx_font_info(int id, gfx_font_info_t *out);
int      gfx_font_find(const char *name);
int      gfx_set_font(int id);
int      gfx_get_font(void);
int      gfx_font_height(void);
int      gfx_draw_text_ex(int x, int y, const char *s, int len, int font_id, uint32_t style);
int      gfx_measure_text_ex(const char *s, int len, int font_id, uint32_t style);

static inline int gfx_draw_bold(int x, int y, const char *s)
{
    return gfx_draw_text_ex(x, y, s, -1, UI_FONT_BODY, GFX_TEXT_BOLD);
}

static inline int gfx_draw_header(int x, int y, const char *s)
{
    return gfx_draw_text_ex(x, y, s, -1, UI_FONT_HEADER, GFX_TEXT_BOLD);
}
int      rt_layout(rt_doc_t *doc, int width);
int      rt_draw(const rt_doc_t *doc, const gfx_rect_t *view, int32_t scroll_y);
int      rt_scroll(const rt_doc_t *doc, const gfx_rect_t *view, int32_t old_y, int32_t new_y);
int      rt_hit_test(const rt_doc_t *doc, const gfx_rect_t *view, int32_t scroll_y,
                     int x, int y, rt_hit_t *out);
int      rt_select_update(rt_doc_t *doc, const gfx_rect_t *view, int32_t scroll_y,
                          int32_t new_start, int32_t new_end);
int      gfx_set_clip(const gfx_rect_t *r);
int      gfx_reset_clip(void);
int      gfx_push_clip(const gfx_rect_t *r);
int      gfx_pop_clip(void);
int      gfx_scroll_rect(const gfx_rect_t *r, int dx, int dy);
int      gfx_bitblt(const gfx_bitblt_req_t *req);
/* Apply count bitblt requests in one TRAP (fewer calls for tile/key repaints). */
int      gfx_blit_many(const gfx_bitblt_req_t *reqs, int count);

/* Shared client-side blit batcher: collect tile/key/sprite blits and flush
 * them through gfx_blit_many(). Keeps fast-redraw code identical in every app. */
#define GFX_BLIT_BATCH_MAX 64
typedef struct {
    gfx_bitblt_req_t req[GFX_BLIT_BATCH_MAX];
    int              count;
} gfx_blit_batch_t;

void     gfx_blit_batch_reset(gfx_blit_batch_t *b);
void     gfx_blit_batch_add(gfx_blit_batch_t *b, const uint8_t *src,
                            int src_stride, int x, int y, int w, int h, int mode);
void     gfx_blit_batch_flush(gfx_blit_batch_t *b);

/* Shared dirty-bbox tracker. The WM clears the whole dirty bbox before the
 * app paints, so painters must redraw every item intersecting this union. */
typedef struct {
    gfx_rect_t box;
    uint8_t    any;
    uint8_t    pad[3];
} ui_dirty_t;

void     ui_dirty_reset(ui_dirty_t *d);
void     ui_dirty_add(ui_dirty_t *d, const gfx_rect_t *r);
int      ui_dirty_invalidate(ui_dirty_t *d, int win, const gfx_rect_t *r);

static inline int ui_dirty_intersects(const ui_dirty_t *d, const gfx_rect_t *r)
{
    if (!d || !r || !d->any)
        return 0;
    return r->x < d->box.x + d->box.w && r->x + r->w > d->box.x &&
           r->y < d->box.y + d->box.h && r->y + r->h > d->box.y;
}
int      gfx_draw_icon(int x, int y, const gfx_icon_t *icon);
int      gfx_draw_icon_size(int x, int y, const gfx_icon_set_t *set, int size);
int      gfx_draw_icon_label(int cx, int y, const char *s, int selected);
int      gfx_set_origin(int x, int y);
int      gfx_invert_rect(const gfx_rect_t *r);
int      gfx_xor_segs(const gfx_seg_t *segs, int n);
int      gfx_box(const gfx_rect_t *r, uint32_t style, uint32_t fill);
int      gfx_box_pattern(const gfx_rect_t *r, uint32_t style, const gfx_pattern_t *pat);
int      gfx_separator(int x, int y, int len, uint32_t flags);

int      ui_init(void);
int      ui_shutdown(void);
int      ui_win_create(const ui_win_desc_t *desc);
int      ui_win_destroy(int win);
int      ui_win_move(int win, int x, int y);
int      ui_win_resize(int win, int w, int h);
int      ui_win_set_geom(int win, const gfx_rect_t *r);
int      ui_win_invalidate(int win, const gfx_rect_t *r);
int      ui_win_set_flags(int win, uint32_t flags);
int      ui_win_set_title(int win, const char *title);
int      ui_perf_get(ui_perf_t *out);
/* Client-side switch used by benchmarks/tests; batching is on by default. */
void     ui_draw_batch_set(int enabled);
int      ui_win_set_unsaved(int win, int unsaved);
int      ui_win_power_notify(int win, int action);
int      ui_win_power_reply(int win, int result);
int      ui_win_minimize(int win, int minimized);
int      ui_win_maximize(int win, int maximized);
int      ui_win_fullscreen(int win, int fullscreen);
int      ui_set_dock_hide_on_max(int enabled);
int      ui_win_geom_restore(ui_win_desc_t *desc, const char *app_id);
int      ui_win_geom_watch(int win, const char *app_id);
int      ui_win_geom_apply(int win, const char *app_id); /* no-op if create already restored state */
int      ui_win_shade(int win, int shaded);
int      ui_win_set_geom(int win, const gfx_rect_t *r);
int      ui_win_get(int win, ui_win_desc_t *out);
int      ui_win_content(int win, gfx_rect_t *out);
int      ui_win_raise(int win);
int      ui_win_front(void);
int      ui_win_begin_draw(int win);
int      ui_win_begin_scroll(int win);
/* Redraw-only scroll transaction: succeeds on partially covered windows and
 * clips the app's paint to each visible piece (use with ui_win_more_draw). */
int      ui_win_begin_scroll_redraw(int win);
/* Widget events already repaint with ui_win_begin_scroll(). After a widget
 * handles an event, ui_win_begin_draw() skips a redundant full-window paint
 * unless the app invalidated damage. */
int      ui_win_more_draw(int win);
int      ui_win_end_draw(void);
int      ui_win_order(int *ids, int max);
int      ui_win_list(int *ids, int max);
int      ui_session_list(ui_win_info_t *out, int max);
int      ui_win_info(int win, ui_win_info_t *out);
int      ui_is_owner(void);
int      ui_app_launch(const char *path);
int      ui_app_launch_arg(const char *path, const char *arg);
int      ui_app_open_arg(char *out, int cap);
int      ui_app_focus(uint16_t pid);
int      ui_mouse_set_speed(int speed);
int      ui_mouse_get_speed(void);
int      ui_open_wombat_get(crisp_open_wombat_t *out);
int      ui_open_wombat_set(const crisp_open_wombat_t *in);
int      ui_open_wombat_gamepad_info(crisp_gamepad_info_t *out);
int      ui_open_wombat_gamepad_read(int id, crisp_gamepad_profile_t *out);
int      ui_open_wombat_gamepad_save(int id, const crisp_gamepad_profile_t *in);
int      ui_open_wombat_gamepad_set_active(int id);
int      ui_open_wombat_refresh(void);
int      ui_get_work_area(gfx_rect_t *out);
int      ui_get_metrics(ui_metrics_t *out);
int      ui_set_title_btn_side(int side);
int      ui_set_title_dblclick(int action);
int      ui_set_thin_title(int on);
int      ui_frame_begin(void);
int      ui_frame_end(void);
int      ui_capture_set(int win);
int      ui_capture_release(void);
int      ui_timer_set(int win, uint16_t id, uint32_t ms);
void     ui_idle_query(ui_idle_info_t *out);
int      ui_timer_cancel(int win, uint16_t id);
int      ui_draw_button(const gfx_rect_t *r, const char *label, uint32_t flags);
void     ui_draw_glyph(int x, int y, const gfx_icon_t *ic, int inverted);
void     ui_draw_icon_button(const gfx_rect_t *r, const gfx_icon_t *ic, uint32_t flags);
void     ui_draw_icon_label_button(const gfx_rect_t *r, const gfx_icon_t *ic,
                                   const char *label, uint32_t flags);
int      ui_draw_scrollbar(const gfx_rect_t *r, const ui_scrollbar_t *sb);
int      ui_scrollbar_event(const gfx_rect_t *r, ui_scrollbar_t *sb, const ui_event_t *ev);

/* Shared scroll controller. It owns rapid-input coalescing, thumb dragging,
 * arrow-hold repeat, settle timers and the strip/full commit split. Apps only
 * paint clipped content at a committed offset and draw their own chrome.
 * paint_content(ctx, clip, pos) paints only the visible clip in window/content
 * coordinates. paint_chrome(ctx, preview) paints scrollbar/status overlays. */
typedef void (*ui_scroll_paint_fn)(void *ctx, const gfx_rect_t *clip, int32_t pos);
typedef void (*ui_scroll_chrome_fn)(void *ctx, int preview);
typedef void (*ui_scroll_redraw_fn)(void *ctx);

typedef struct {
    int             win;
    ui_scrollbar_t *sb;
    uint16_t        timer_id;
    uint16_t        rapid_ms;     /* 0 = 180 ms */
    uint16_t        settle_ms;    /* 0 = 180 ms */
    uint16_t        repeat_ms;    /* 0 = 50 ms */
    uint8_t         pending;
    uint8_t         holding;
    uint8_t         pad[2];
    uint32_t        last_tick;
    int32_t         rendered_pos;
    int32_t         unit;         /* pixels per scrollbar/content unit (1 = px) */
    gfx_rect_t      view_r;       /* scrolling viewport, window coords */
    gfx_rect_t      sb_r;         /* scrollbar rect, window coords */
    ui_scroll_paint_fn paint_content;
    ui_scroll_chrome_fn paint_chrome;
    ui_scroll_redraw_fn redraw_all;
    void           *ctx;
} ui_scroll_view_t;

void     ui_scroll_view_init(ui_scroll_view_t *v, int win, uint16_t timer_id,
                             ui_scrollbar_t *sb, const gfx_rect_t *view_r,
                             const gfx_rect_t *sb_r,
                             ui_scroll_paint_fn paint_content,
                             ui_scroll_chrome_fn paint_chrome,
                             ui_scroll_redraw_fn redraw_all, void *ctx);
void     ui_scroll_view_set_geometry(ui_scroll_view_t *v,
                                     const gfx_rect_t *view_r,
                                     const gfx_rect_t *sb_r);
/* For list/line scrollbars whose positions are row indexes instead of pixels. */
void     ui_scroll_view_set_unit(ui_scroll_view_t *v, int32_t pixels_per_unit);
/* Returns the currently rendered scroll offset on screen. Always use this
 * (not sb->pos) for hit-testing, hover highlights, XOR overlays, and selection
 * so deferred scrolling cannot desynchronize on-screen pixels from sb->pos. */
int32_t  ui_scroll_view_pos(const ui_scroll_view_t *v);
void     ui_scroll_view_sync(ui_scroll_view_t *v, int32_t rendered_pos);
void     ui_scroll_view_cancel(ui_scroll_view_t *v);
void     ui_scroll_view_commit(ui_scroll_view_t *v);
int      ui_scroll_view_scroll(ui_scroll_view_t *v, int32_t new_pos);
int      ui_scroll_view_event(ui_scroll_view_t *v, const ui_event_t *ev);

int      ui_w_focus_ring(const gfx_rect_t *r);
int      ui_w_checkbox_draw(const gfx_rect_t *r, const ui_checkbox_t *cb);
/* Handles input and immediately repaints the control with the fast in-place path. */
int      ui_w_checkbox_event(const gfx_rect_t *r, ui_checkbox_t *cb, const ui_event_t *ev);
int      ui_w_radio_draw(const gfx_rect_t *r, const ui_radio_t *rb, int16_t group_val);
/* Handles input and immediately repaints the control with the fast in-place path. */
int      ui_w_radio_event(const gfx_rect_t *r, ui_radio_t *rb, int16_t *group_val, const ui_event_t *ev);
int      ui_w_textfield_draw(const gfx_rect_t *r, const ui_textfield_t *tf);
/* Handles input and immediately repaints the field with the fast in-place path. */
int      ui_w_textfield_event(const gfx_rect_t *r, ui_textfield_t *tf, const ui_event_t *ev);
int      ui_w_list_draw(const gfx_rect_t *r, ui_list_t *list);
/* Handles input and immediately repaints the list; scrolling uses strip blit. */
int      ui_w_list_event(const gfx_rect_t *r, ui_list_t *list, const ui_event_t *ev);
int      ui_w_progress_draw(const gfx_rect_t *r, const ui_progress_t *pb);
int      ui_w_dropdown_draw(const gfx_rect_t *r, const ui_dropdown_t *dd);
int      ui_w_dropdown_draw_popup(const gfx_rect_t *r, const ui_dropdown_t *dd);
/* Handles input and immediately repaints the control with the fast in-place path. */
int      ui_w_dropdown_event(const gfx_rect_t *r, ui_dropdown_t *dd, const ui_event_t *ev);
int      ui_w_button_draw(const gfx_rect_t *r, const ui_button_t *bt);
/* Handles input and immediately repaints the control with the fast in-place path. */
int      ui_w_button_event(const gfx_rect_t *r, ui_button_t *bt, const ui_event_t *ev);
int      ui_w_textview_draw(const gfx_rect_t *r, ui_textview_t *tv);
/* Handles input and immediately repaints the view with the fast in-place path. */
int      ui_w_textview_event(const gfx_rect_t *r, ui_textview_t *tv, const ui_event_t *ev);
int      ui_w_term_reset(ui_term_t *t, int cols, int rows);
int      ui_w_term_feed(ui_term_t *t, const char *buf, int len);
int      ui_w_term_draw(const gfx_rect_t *r, ui_term_t *t);
int      ui_w_term_key(ui_term_t *t, uint16_t key, uint16_t mods, char *out, int cap);
int      ui_w_term_fit(const gfx_rect_t *r, int *cols, int *rows);
int      ui_w_table_draw(const gfx_rect_t *r, ui_table_t *tb);
/* Handles input and immediately repaints the table; scrolling uses strip blit. */
int      ui_w_table_event(const gfx_rect_t *r, ui_table_t *tb, const ui_event_t *ev);
int      ui_w_sidebar_draw(const gfx_rect_t *r, ui_sidebar_t *sb);
/* Handles input and immediately repaints the sidebar; scrolling uses strip blit. */
int      ui_w_sidebar_event(const gfx_rect_t *r, ui_sidebar_t *sb, const ui_event_t *ev);
static inline int ui_w_sidebar_width(const ui_sidebar_t *sb, int expanded_w)
{
    if (!sb)
        return 0;
    if (sb->flags & UI_W_COLLAPSED)
        return (sb->flags & UI_W_COLLAPSIBLE) ? UI_SIDEBAR_COLLAPSED_W : 0;
    return sb->width > 0 ? sb->width : expanded_w;
}
int      ui_w_tabs_draw(const gfx_rect_t *r, ui_tabs_t *tb);
int      ui_w_tabs_event(const gfx_rect_t *r, ui_tabs_t *tb, const ui_event_t *ev);
int      ui_w_split_draw(const gfx_rect_t *r, const ui_split_t *sp);
int      ui_w_split_event(const gfx_rect_t *r, ui_split_t *sp, const ui_event_t *ev);
int      ui_w_toolbar_draw(const gfx_rect_t *r, const ui_toolbar_t *tb);
int      ui_w_toolbar_event(const gfx_rect_t *r, ui_toolbar_t *tb, const ui_event_t *ev);
int      ui_w_statusbar_draw(const gfx_rect_t *r, const ui_statusbar_t *st);
int      ui_w_breadcrumb_draw(const gfx_rect_t *r, const ui_breadcrumb_t *bc);
int      ui_w_breadcrumb_event(const gfx_rect_t *r, ui_breadcrumb_t *bc, const ui_event_t *ev);
int      ui_w_disclose_draw(const gfx_rect_t *r, const ui_disclose_t *ds);
int      ui_w_disclose_event(const gfx_rect_t *r, ui_disclose_t *ds, const ui_event_t *ev);
static inline int ui_w_pages_set(ui_pages_t *p, int idx)
{
    if (!p || p->count <= 0)
        return -1;
    if (idx < 0) idx = 0;
    if (idx >= p->count) idx = p->count - 1;
    p->selected = (int16_t)idx;
    return p->selected;
}
int      ui_w_tabsidebar_layout(const gfx_rect_t *r, ui_tabsidebar_t *ts);
int      ui_w_tabsidebar_draw(const gfx_rect_t *r, ui_tabsidebar_t *ts);
int      ui_w_tabsidebar_event(const gfx_rect_t *r, ui_tabsidebar_t *ts, const ui_event_t *ev);
int      ui_set_cursor(int shape);
int      ui_busy_begin(const char *msg, uint32_t flags);
int      ui_busy_update(const char *msg);
/* Update the busy box with an optional progress bar (value 0..max; max <= 0 hides it). */
int      ui_busy_progress(const char *msg, int32_t value, int32_t max);
int      ui_busy_end(void);
int      ui_busy_cancelled(void);
int      ui_win_set_overflow(int win, int mode);
int      ui_win_set_content_size(int win, int w, int h);
int      ui_win_get_scroll(int win, int *x, int *y);
int      ui_win_set_scroll(int win, int x, int y);
int      ui_clip_set(int mime, const void *data, uint16_t len);
int      ui_clip_get(int mime, void *out, uint16_t cap);
int      ui_clip_has(int mime);
int      ui_hotkey_register(uint16_t key, uint16_t mods);
int      ui_hotkey_unregister(uint16_t key, uint16_t mods);
int      ui_dnd_begin(int mime, const void *data, uint16_t len);
int      ui_dnd_get(void *out, uint16_t cap, uint16_t *mime);
int      ui_dnd_begin_ex(const char *mime, const void *data, uint16_t len);
int      ui_dnd_get_ex(void *out, uint16_t cap, char *mime_out, uint16_t mime_cap);
int      ui_set_theme_pats(const ui_theme_pats_t *pats);
int      ui_get_theme_pats(ui_theme_pats_t *out);
int      ui_set_theme_fonts(const ui_theme_fonts_t *fonts);
int      ui_get_theme_fonts(ui_theme_fonts_t *out);
int      ui_win_set_bg_pat(int win, uint32_t pat_id, const gfx_pattern_t *custom);
int      ui_win_set_title_pat(int win, const ui_title_pats_t *pats);
int      ui_win_set_icon(int win, const gfx_icon_set_t *icon);
int      ui_win_set_drop_enabled(int win, int enabled);
int      ui_win_accept_drop_mime(int win, const char *mime);
int      ui_outline_show(int win, const gfx_rect_t *r);
int      ui_outline_hide(void);
int      ui_float_label_show(int cx, int bottom_y, const char *text);
int      ui_float_label_hide(void);
int      rt_copy_selection(rt_doc_t *doc);
int      rt_handle_key(rt_doc_t *doc, uint16_t key, uint16_t mods);
int      rt_search(rt_doc_t *doc, const char *needle);
int      crisp_beep(void);
int      crisp_snd_play(const uint8_t *pcm, uint16_t len);
int      ui_toast(const char *title, const char *msg);
int      ui_toast_ex(const ui_toast_desc_t *desc);
int      ui_alert(const char *title, const char *msg);
int      ui_confirm(const char *title, const char *msg);
int      ui_confirm_ex(const char *title, const char *msg,
                       const char *ok_label, const char *cancel_label);
int      ui_sys_confirm(const char *title, const char *msg,
                        const char *ok_label, const char *cancel_label);

#define UI_SAVE_CANCEL  0
#define UI_SAVE_YES     1
#define UI_SAVE_DISCARD 2

int      ui_confirm_save(const char *doc_name, const char *action);
/* Three-button dialog. Returns UI_SAVE_YES (ok), UI_SAVE_DISCARD (alt),
 * or UI_SAVE_CANCEL. */
int      ui_confirm3(const char *title, const char *msg, const char *ok_label,
                     const char *alt_label, const char *cancel_label);

typedef int (*ui_doc_save_fn)(void *ctx);

typedef struct {
    int            win;
    int            dirty;
    char           path[512];
    char           untitled[32];
    char           title[48];
    ui_doc_save_fn save_fn;
    void          *save_ctx;
} ui_doc_t;

void        ui_doc_init(ui_doc_t *doc, int win, const char *untitled,
                        ui_doc_save_fn save_fn, void *save_ctx);
void        ui_doc_set_win(ui_doc_t *doc, int win);
void        ui_doc_set_path(ui_doc_t *doc, const char *path);
void        ui_doc_set_dirty(ui_doc_t *doc, int dirty);
void        ui_doc_sync_title(ui_doc_t *doc);
const char *ui_doc_name(const ui_doc_t *doc);
int         ui_doc_can_discard(ui_doc_t *doc, const char *action);
int         ui_doc_handle_power(ui_doc_t *doc, uint16_t power_action);
int      ui_open_file(char *path, int cap);
int      ui_save_file(char *path, int cap);
int      ui_save_file_in_dir(const char *title, const char *dir,
                             const char *ext, char *name_buf, int cap);

typedef struct {
    const char *label;
    const char *mime;
    const char *ext;
} ui_file_type_t;

typedef struct {
    int      icon_view;
    int      sort_col;
    int      sort_desc;
    uint8_t  col_mask;
    int16_t  col_w[4];
    char     last_open_dir[512];
    char     last_save_dir[512];
} ui_file_browser_prefs_t;

int      ui_open_file_types(char *path, int cap, const ui_file_type_t *types, int ntypes);
int      ui_save_file_types(char *path, int cap, const ui_file_type_t *types, int ntypes);
void     ui_file_browser_set_app(const char *app);
int      ui_file_browser_prefs_load(const char *app, ui_file_browser_prefs_t *prefs);
int      ui_file_browser_prefs_save(const char *app, const ui_file_browser_prefs_t *prefs);
int      ui_file_browser_last_dir(const char *app, int save, char *dir, int cap);
int      ui_file_browser_set_last_dir(const char *app, int save, const char *dir);
int      ui_show_hidden_files(void);
void     ui_set_show_hidden_files(int show);
int      ui_name_is_hidden(const char *name);
int      ui_prompt(const char *title, const char *label, char *buf, int cap);
int      ui_progress_dialog(const char *title);
int      ui_progress_set(int win, int32_t value, int32_t max);
void     ui_progress_close(int win);

#define UI_SYS_PROGRESS_HIDDEN_MAX 8

/* System-critical progress: hide leftover windows, dither the screen, block
 * other apps, and offer Cancel. poll() returns 1 if the user cancelled. */
typedef struct {
    int win;
    int cancelled;
    int hidden_n;
    int hidden[UI_SYS_PROGRESS_HIDDEN_MAX];
    int32_t value;
    int32_t max;
    char title[32];
    char note[80];
    char stage[96];
    ui_button_t cancel_btn;
} ui_sys_progress_t;

int  ui_sys_progress_begin(ui_sys_progress_t *p, const char *title, const char *note);
int  ui_sys_progress_set(ui_sys_progress_t *p, const char *stage, int32_t value, int32_t max);
int  ui_sys_progress_poll(ui_sys_progress_t *p);
void ui_sys_progress_end(ui_sys_progress_t *p);

/* Shared visual font picker modal (with live rendered preview) */
int  ui_font_picker(const char *title, char *cur_font, int cap, int fallback_id,
                    void (*redraw_parent)(void *ctx), void *ctx);

/* Popup list for exclusive choices. anchor is optional screen-space placement.
 * Returns the chosen index, or -1 if cancelled. */
int  ui_choice_picker(const char *title, const char *const *items, int count,
                      int selected, const gfx_rect_t *anchor);

/* Reusable declarative multi-page Settings window (matches System Settings) */
#define UI_SET_HEADER  0
#define UI_SET_CHECK   1
#define UI_SET_RADIO   2
#define UI_SET_FONT    3
#define UI_SET_ACTION  4
#define UI_SET_INFO    5
#define UI_SET_TEXT    6

typedef struct {
    uint8_t     kind;        /* UI_SET_* */
    uint8_t     nopts;       /* UI_SET_RADIO: 2..4 options */
    uint16_t    id;          /* UI_SET_ACTION: action id */
    const char *label;       /* label or section header */
    int        *int_val;     /* UI_SET_CHECK / UI_SET_RADIO */
    const char *const *opts; /* UI_SET_RADIO option labels */
    char       *str_val;     /* UI_SET_FONT / UI_SET_INFO */
    int         str_cap;     /* UI_SET_FONT buffer cap */
    int         fallback;    /* UI_SET_FONT fallback font ID */
} ui_setting_item_t;

typedef struct {
    const char              *title;
    const ui_setting_item_t *items;
    int                      nitems;
} ui_setting_page_t;

typedef struct {
    const char              *title;
    int                      parent_win;
    const ui_setting_page_t *pages;
    int                      npages;
    void                   (*on_change)(void *ctx);
    void                   (*on_action)(uint16_t id, void *ctx);
    void                   (*redraw_parent)(void *ctx);
    void                    *ctx;
} ui_settings_desc_t;

int  ui_settings_run(const ui_settings_desc_t *desc);

/* Inline Tab / Shift-Tab focus traversal helper */
static inline int ui_focus_handle_key(ui_focus_t *f, const ui_event_t *ev)
{
    if (!f || !ev || ev->type != UI_EV_KEY || ev->key != UI_KEY_TAB || f->count <= 0)
        return 0;
    if (ev->mods & UI_MOD_SHIFT) {
        if (f->focused <= 0) f->focused = (int16_t)(f->count - 1);
        else f->focused--;
    } else {
        if (f->focused < 0 || f->focused + 1 >= f->count) f->focused = 0;
        else f->focused++;
    }
    return 1;
}
int      ui_poll_event(ui_event_t *out);
int      ui_wait_event(ui_event_t *out);
int      ui_wait_event_timeout(ui_event_t *out, uint32_t ms);
int      ui_wait_event_for(int win, ui_event_t *out);
int      ui_win_set_menu(int win, const ui_menu_t *menus, int nmenus, uint32_t flags);
int      ui_win_menu_show(int win, int visible);
int      ui_win_set_context_menu(int win, const ui_menu_item_t *items, int nitems);
int      ui_win_popup_context(int win, int16_t x, int16_t y);

/* Inline geometry helpers (zero syscall overhead) */
static inline int gfx_rect_empty(const gfx_rect_t *r)
{
    return !r || r->w <= 0 || r->h <= 0;
}

static inline int gfx_rect_contains(const gfx_rect_t *r, int x, int y)
{
    return r && x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h;
}

static inline gfx_rect_t gfx_rect_inset(const gfx_rect_t *r, int dx, int dy)
{
    gfx_rect_t out;
    out.x = (int16_t)(r->x + dx);
    out.y = (int16_t)(r->y + dy);
    out.w = (int16_t)(r->w - 2 * dx);
    out.h = (int16_t)(r->h - 2 * dy);
    if (out.w < 0) out.w = 0;
    if (out.h < 0) out.h = 0;
    return out;
}

static inline int gfx_rect_intersect(gfx_rect_t *out, const gfx_rect_t *a, const gfx_rect_t *b)
{
    int x0 = a->x > b->x ? a->x : b->x;
    int y0 = a->y > b->y ? a->y : b->y;
    int x1 = (a->x + a->w) < (b->x + b->w) ? (a->x + a->w) : (b->x + b->w);
    int y1 = (a->y + a->h) < (b->y + b->h) ? (a->y + a->h) : (b->y + b->h);
    if (x0 >= x1 || y0 >= y1) {
        if (out) out->x = out->y = out->w = out->h = 0;
        return 0;
    }
    if (out) {
        out->x = (int16_t)x0;
        out->y = (int16_t)y0;
        out->w = (int16_t)(x1 - x0);
        out->h = (int16_t)(y1 - y0);
    }
    return 1;
}

/* Rect-carving layout helpers (carve a slice + gap from a remaining rect) */
static inline gfx_rect_t gfx_rect_split_top(gfx_rect_t *rem, int h, int gap)
{
    gfx_rect_t out;
    int take = h < rem->h ? h : rem->h;
    if (take < 0) take = 0;
    out.x = rem->x;
    out.y = rem->y;
    out.w = rem->w;
    out.h = (int16_t)take;
    rem->y = (int16_t)(rem->y + take + gap);
    rem->h = (int16_t)(rem->h - take - gap);
    if (rem->h < 0) rem->h = 0;
    return out;
}

static inline gfx_rect_t gfx_rect_split_bottom(gfx_rect_t *rem, int h, int gap)
{
    gfx_rect_t out;
    int take = h < rem->h ? h : rem->h;
    if (take < 0) take = 0;
    out.x = rem->x;
    out.y = (int16_t)(rem->y + rem->h - take);
    out.w = rem->w;
    out.h = (int16_t)take;
    rem->h = (int16_t)(rem->h - take - gap);
    if (rem->h < 0) rem->h = 0;
    return out;
}

static inline gfx_rect_t gfx_rect_split_left(gfx_rect_t *rem, int w, int gap)
{
    gfx_rect_t out;
    int take = w < rem->w ? w : rem->w;
    if (take < 0) take = 0;
    out.x = rem->x;
    out.y = rem->y;
    out.w = (int16_t)take;
    out.h = rem->h;
    rem->x = (int16_t)(rem->x + take + gap);
    rem->w = (int16_t)(rem->w - take - gap);
    if (rem->w < 0) rem->w = 0;
    return out;
}

static inline gfx_rect_t gfx_rect_split_right(gfx_rect_t *rem, int w, int gap)
{
    gfx_rect_t out;
    int take = w < rem->w ? w : rem->w;
    if (take < 0) take = 0;
    out.x = (int16_t)(rem->x + rem->w - take);
    out.y = rem->y;
    out.w = (int16_t)take;
    out.h = rem->h;
    rem->w = (int16_t)(rem->w - take - gap);
    if (rem->w < 0) rem->w = 0;
    return out;
}

int      ui_win_xor_rect(int win, const gfx_rect_t *r);
int      ui_win_menu_set_item_flags(int win, uint16_t item_id, uint16_t flags);

int      ipc_send(uint16_t dest_pid, const ipc_msg_t *msg);
int      ipc_recv(ipc_msg_t *out, int wait);
void     crisp_lock_acquire(volatile uint8_t *lock);
void     crisp_lock_release(volatile uint8_t *lock);

int      mouse_get(mouse_state_t *out);

/* Delayed hover tooltip helper (uses ui_timer_set so rapid mouse sweeps
 * across buttons/controls do not spam window creation or redraws). */
#define UI_TOOLTIP_DELAY_MS    450
#define UI_TOOLTIP_TIMER_ID    0x7F01

typedef struct {
    int        owner_win;
    int        tip_win;
    int        pending_id;
    int        shown_id;
    uint16_t   timer_id;
    uint16_t   delay_ms;
    gfx_rect_t anchor;
    char       text[64];
} ui_tooltip_t;

void     ui_tooltip_init(ui_tooltip_t *tt, int owner_win);
void     ui_tooltip_hover(ui_tooltip_t *tt, int target_id,
                          const char *text, const gfx_rect_t *anchor);
void     ui_tooltip_hide(ui_tooltip_t *tt);
int      ui_tooltip_handle_event(ui_tooltip_t *tt, const ui_event_t *ev);

/* Resident icon & text truncation helpers */
const gfx_icon_set_t *ui_app_icon(const char *name);
const gfx_icon_set_t *ui_file_icon(const char *name, uint16_t mode);
int      gfx_truncate_text(const char *src, char *dst, int cap, int max_w,
                           const char *ellipsis);

/* Shared font & geometry convenience helpers */
int      gfx_font_resolve(const char *name, int fallback_id);
const char *gfx_font_display_name(const char *stored, int fallback_id,
                                  char *buf, int cap);
gfx_rect_t gfx_rect_from_drag(const gfx_rect_t *bounds,
                              int x0, int y0, int x1, int y1);
void     ui_win_center(ui_win_desc_t *d, int w, int h);

/* Fast 68k ASM helpers (asm_fast.S) */
int      crisp_find_fmt_run(const uint8_t *fmt, int len, uint8_t val);
uint32_t crisp_scan_wiki_plain(const char *p, uint32_t n);
int      crisp_wiki_title_cmp(const char *a, int alen, const char *b, int blen);

#endif /* _CRISP_GUI_H */
