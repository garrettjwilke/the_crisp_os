/*
 * the crisp kernel — resident graphics, window, mouse, and IPC internals
 */
#ifndef THE_CRISP_GUI_H
#define THE_CRISP_GUI_H

#include "crisp.h"
#include "crisp_api.h"

void     gfx_init(const fb_info_t *fb);
void     gfx_get_info(gfx_info_t *out);
int      gfx_backbuffer_enable(uint16_t pid);
void     gfx_backbuffer_disable(void);
int      gfx_back_snapshot(uint16_t pid);
int      gfx_back_restore_snapshot(void);
void     gfx_back_free_snapshot(void);
void     gfx_present_rect(int x, int y, int w, int h);
void     gfx_present_all(void);
void     gfx_queue_present(int x, int y, int w, int h);
void     gfx_flush_present(void);
void     gfx_dirty_begin(void);
int      gfx_dirty_end(gfx_rect_t *out);
void     gfx_clear(uint32_t pattern);
void     gfx_set_clip(const gfx_rect_t *r);
void     gfx_reset_clip(void);
int      gfx_push_clip(const gfx_rect_t *r);
int      gfx_pop_clip(void);
void     gfx_set_origin(int x, int y);
void     gfx_get_origin(int *x, int *y);
void     gfx_scroll_rect(const gfx_rect_t *r, int dx, int dy);
void     gfx_fill_rect(int x, int y, int w, int h, uint32_t pattern);
void     gfx_frame_rect(int x, int y, int w, int h);
void     gfx_box(int x, int y, int w, int h, uint32_t style, uint32_t fill);
void     gfx_separator(int x, int y, int len, uint32_t flags);
void     gfx_xor_dither_frame(int x, int y, int w, int h);
void     gfx_outline_show(int x, int y, int w, int h);
void     gfx_outline_hide(void);
void     gfx_hline(int x, int y, int w);
void     gfx_vline(int x, int y, int h);
void     gfx_invert_rect(int x, int y, int w, int h);
void     gfx_dim_rect(int x, int y, int w, int h);
void     gfx_draw_text(int x, int y, const char *s, int invert);
int      gfx_measure_text(const char *s);
int      gfx_font_height(void);
int      gfx_font_count(void);
int      gfx_font_info(int id, gfx_font_info_t *out);
int      gfx_font_find(const char *name);
int      gfx_set_font(int id);
int      gfx_get_font(void);
void     gfx_draw_text_ex(const gfx_text_req_t *req);
int      gfx_measure_text_ex(const gfx_text_req_t *req);
int      rt_layout(rt_doc_t *doc, int width);
void     rt_draw(const rt_doc_t *doc, const gfx_rect_t *view, int32_t scroll_y);
void     rt_scroll(const rt_doc_t *doc, const gfx_rect_t *view, int32_t old_y, int32_t new_y);
int      rt_hit_test(const rt_hit_req_t *req);
void     rt_select_update(const rt_sel_req_t *req);
fb_info_t *gfx_fb(void);

void     ui_kernel_init(void);
int      ui_init(void);
int      ui_shutdown(void);
int      ui_win_create(const ui_win_desc_t *desc);
int      ui_win_destroy(int win);
int      ui_win_move(int win, int x, int y);
int      ui_win_resize(int win, int w, int h);
int      ui_win_invalidate(int win, const gfx_rect_t *r);
int      ui_win_set_flags(int win, uint32_t flags);
int      ui_win_set_title(int win, const char *title);
int      ui_win_minimize(int win, int minimized);
int      ui_win_maximize(int win, int maximized);
int      ui_win_shade(int win, int shaded);
int      ui_win_get(int win, ui_win_desc_t *out);
int      ui_win_content(int win, gfx_rect_t *out);
int      ui_win_raise(int win);
int      ui_win_front(void);
int      ui_win_begin_draw(int win);
int      ui_win_begin_scroll(int win);
int      ui_win_more_draw(int win);
void     ui_win_end_draw(void);
int      ui_win_order(int *ids, int max);
void     ui_get_work_area(gfx_rect_t *out);
void     ui_get_metrics(ui_metrics_t *out);
int      ui_set_title_btn_side(int side);
int      ui_set_title_dblclick(int action);
void     ui_frame_begin(void);
void     ui_frame_end(void);
int      ui_capture_set(int win);
void     ui_capture_release(void);
int      ui_timer_set(int win, uint16_t id, uint32_t ms);
int      ui_timer_cancel(int win, uint16_t id);
void     ui_draw_button(const gfx_rect_t *r, const char *label, uint32_t flags);
void     ui_draw_scrollbar(const gfx_rect_t *r, const ui_scrollbar_t *sb);
int      ui_scrollbar_event(const gfx_rect_t *r, ui_scrollbar_t *sb, const ui_event_t *ev);
void     ui_w_focus_ring(const gfx_rect_t *r);
void     ui_w_checkbox_draw(const gfx_rect_t *r, const ui_checkbox_t *cb);
int      ui_w_checkbox_event(const gfx_rect_t *r, ui_checkbox_t *cb, const ui_event_t *ev);
void     ui_w_radio_draw(const gfx_rect_t *r, const ui_radio_t *rb, int16_t group_val);
int      ui_w_radio_event(const gfx_rect_t *r, ui_radio_t *rb, int16_t *group_val, const ui_event_t *ev);
void     ui_w_textfield_draw(const gfx_rect_t *r, const ui_textfield_t *tf);
int      ui_w_textfield_event(const gfx_rect_t *r, ui_textfield_t *tf, const ui_event_t *ev);
void     ui_w_list_draw(const gfx_rect_t *r, ui_list_t *list);
int      ui_w_list_event(const gfx_rect_t *r, ui_list_t *list, const ui_event_t *ev);
void     ui_w_progress_draw(const gfx_rect_t *r, const ui_progress_t *pb);
void     ui_w_dropdown_draw(const gfx_rect_t *r, const ui_dropdown_t *dd);
void     ui_w_dropdown_draw_popup(const gfx_rect_t *r, const ui_dropdown_t *dd);
int      ui_w_dropdown_event(const gfx_rect_t *r, ui_dropdown_t *dd, const ui_event_t *ev);
int      ui_poll_event(ui_event_t *out);
int      ui_wait_event(ui_event_t *out);
int      ui_win_set_menu(int win, const ui_menu_t *menus, int nmenus, uint32_t flags);
int      ui_win_menu_show(int win, int visible);
int      ui_win_set_context_menu(int win, const ui_menu_item_t *items, int nitems);
void     ui_post_key(uint16_t key);
void     ui_on_mouse(int16_t x, int16_t y, uint16_t buttons, int moved, int btn_changed);
void     ui_proc_exit(uint16_t pid);
bool     ui_gui_active(void);

void     ipc_init(void);
int      ipc_send(uint16_t dest_pid, const ipc_msg_t *msg);
int      ipc_recv(ipc_msg_t *out, int wait);
void     ipc_proc_exit(uint16_t pid);
void     crisp_lock_acquire(volatile uint8_t *lock);
void     crisp_lock_release(volatile uint8_t *lock);

void     mouse_init(bool use_adb);
void     mouse_poll_tick(void);
void     mouse_adb_report(const uint8_t *data, int len);
void     mouse_get(mouse_state_t *out);
int16_t  mouse_x(void);
int16_t  mouse_y(void);
uint16_t mouse_buttons(void);

void     cursor_init(void);
void     cursor_show(void);
void     cursor_hide(void);
void     cursor_lock(void);
void     cursor_unlock(void);
int      cursor_shield_rect(int x, int y, int w, int h);
void     cursor_unshield(int shielded);
void     cursor_vbl(void);
bool     cursor_visible(void);
void     cursor_enable(bool on);

void     fb_console_suspend(void);
void     fb_console_resume(void);
void     fb_console_get_fb(fb_info_t *out);
bool     fb_console_is_suspended(void);

int32_t  api_dispatch(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);

#endif /* THE_CRISP_GUI_H */
