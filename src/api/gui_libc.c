/*
 * the crisp OS — TRAP #1 GUI/GFX userland stubs (libcrisp.a)
 */
#include <stdint.h>
#include "crisp_gui.h"

extern int32_t api_call0(uint32_t num);
extern int32_t api_call1(uint32_t num, uint32_t a1);
extern int32_t api_call2(uint32_t num, uint32_t a1, uint32_t a2);
extern int32_t api_call3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);
extern int32_t api_call4(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);

int crisp_api_version(void)
{
    return (int)api_call0(API_VERSION);
}

int gfx_get_info(gfx_info_t *out)
{
    return (int)api_call1(API_GFX_GET_INFO, (uint32_t)(uintptr_t)out);
}

int gfx_clear(uint32_t pattern)
{
    return (int)api_call1(API_GFX_CLEAR, pattern);
}

int gfx_fill_rect(const gfx_rect_t *r, uint32_t pattern)
{
    return (int)api_call2(API_GFX_FILL_RECT, (uint32_t)(uintptr_t)r, pattern);
}

int gfx_frame_rect(const gfx_rect_t *r)
{
    return (int)api_call1(API_GFX_FRAME_RECT, (uint32_t)(uintptr_t)r);
}

int gfx_hline(int x, int y, int w)
{
    return (int)api_call3(API_GFX_HLINE, (uint32_t)x, (uint32_t)y, (uint32_t)w);
}

int gfx_vline(int x, int y, int h)
{
    return (int)api_call3(API_GFX_VLINE, (uint32_t)x, (uint32_t)y, (uint32_t)h);
}

int gfx_draw_text(int x, int y, const char *s)
{
    return (int)api_call4(API_GFX_DRAW_TEXT, (uint32_t)x, (uint32_t)y,
                          (uint32_t)(uintptr_t)s, 0);
}

int gfx_measure_text(const char *s)
{
    return (int)api_call1(API_GFX_MEASURE, (uint32_t)(uintptr_t)s);
}

int gfx_font_count(void)
{
    return (int)api_call0(API_GFX_FONT_COUNT);
}

int gfx_font_info(int id, gfx_font_info_t *out)
{
    return (int)api_call2(API_GFX_FONT_INFO, (uint32_t)id, (uint32_t)(uintptr_t)out);
}

int gfx_font_find(const char *name)
{
    return (int)api_call1(API_GFX_FONT_FIND, (uint32_t)(uintptr_t)name);
}

int gfx_set_font(int id)
{
    return (int)api_call1(API_GFX_SET_FONT, (uint32_t)id);
}

int gfx_get_font(void)
{
    return (int)api_call0(API_GFX_GET_FONT);
}

int gfx_font_height(void)
{
    return (int)api_call0(API_GFX_FONT_HEIGHT);
}

int gfx_draw_text_ex(int x, int y, const char *s, int len, int font_id, uint32_t style)
{
    gfx_text_req_t req;
    req.x = (int16_t)x;
    req.y = (int16_t)y;
    req.font_id = (int16_t)font_id;
    req.len = (int16_t)len;
    req.style = style;
    req.text = s;
    return (int)api_call1(API_GFX_DRAW_TEXT_EX, (uint32_t)(uintptr_t)&req);
}

int gfx_measure_text_ex(const char *s, int len, int font_id, uint32_t style)
{
    gfx_text_req_t req;
    req.x = 0;
    req.y = 0;
    req.font_id = (int16_t)font_id;
    req.len = (int16_t)len;
    req.style = style;
    req.text = s;
    return (int)api_call1(API_GFX_MEASURE_EX, (uint32_t)(uintptr_t)&req);
}

int rt_layout(rt_doc_t *doc, int width)
{
    return (int)api_call2(API_RT_LAYOUT, (uint32_t)(uintptr_t)doc, (uint32_t)width);
}

int rt_draw(const rt_doc_t *doc, const gfx_rect_t *view, int32_t scroll_y)
{
    return (int)api_call3(API_RT_DRAW, (uint32_t)(uintptr_t)doc,
                          (uint32_t)(uintptr_t)view, (uint32_t)scroll_y);
}

int rt_scroll(const rt_doc_t *doc, const gfx_rect_t *view, int32_t old_y, int32_t new_y)
{
    return (int)api_call4(API_RT_SCROLL, (uint32_t)(uintptr_t)doc,
                          (uint32_t)(uintptr_t)view, (uint32_t)old_y, (uint32_t)new_y);
}

int rt_hit_test(const rt_doc_t *doc, const gfx_rect_t *view, int32_t scroll_y,
                int x, int y, rt_hit_t *out)
{
    rt_hit_req_t req;
    req.doc = doc;
    req.view = view;
    req.scroll_y = scroll_y;
    req.x = (int16_t)x;
    req.y = (int16_t)y;
    req.out = out;
    return (int)api_call1(API_RT_HIT_TEST, (uint32_t)(uintptr_t)&req);
}

int rt_select_update(rt_doc_t *doc, const gfx_rect_t *view, int32_t scroll_y,
                     int32_t new_start, int32_t new_end)
{
    rt_sel_req_t req;
    req.doc = doc;
    req.view = view;
    req.scroll_y = scroll_y;
    req.new_start = new_start;
    req.new_end = new_end;
    return (int)api_call1(API_RT_SELECT_UPDATE, (uint32_t)(uintptr_t)&req);
}

int gfx_set_clip(const gfx_rect_t *r)
{
    return (int)api_call1(API_GFX_SET_CLIP, (uint32_t)(uintptr_t)r);
}

int gfx_reset_clip(void)
{
    return (int)api_call0(API_GFX_RESET_CLIP);
}

int gfx_push_clip(const gfx_rect_t *r)
{
    return (int)api_call1(API_GFX_PUSH_CLIP, (uint32_t)(uintptr_t)r);
}

int gfx_pop_clip(void)
{
    return (int)api_call0(API_GFX_POP_CLIP);
}

int gfx_scroll_rect(const gfx_rect_t *r, int dx, int dy)
{
    return (int)api_call3(API_GFX_SCROLL_RECT, (uint32_t)(uintptr_t)r,
                          (uint32_t)dx, (uint32_t)dy);
}

int gfx_set_origin(int x, int y)
{
    return (int)api_call2(API_GFX_SET_ORIGIN, (uint32_t)x, (uint32_t)y);
}

int gfx_invert_rect(const gfx_rect_t *r)
{
    return (int)api_call1(API_GFX_INVERT, (uint32_t)(uintptr_t)r);
}

int gfx_box(const gfx_rect_t *r, uint32_t style, uint32_t fill)
{
    return (int)api_call3(API_GFX_BOX, (uint32_t)(uintptr_t)r, style, fill);
}

int gfx_separator(int x, int y, int len, uint32_t flags)
{
    return (int)api_call4(API_GFX_SEP, (uint32_t)x, (uint32_t)y,
                          (uint32_t)len, flags);
}

int ui_init(void)
{
    return (int)api_call0(API_UI_INIT);
}

int ui_shutdown(void)
{
    return (int)api_call0(API_UI_SHUTDOWN);
}

int ui_win_create(const ui_win_desc_t *desc)
{
    return (int)api_call1(API_UI_WIN_CREATE, (uint32_t)(uintptr_t)desc);
}

int ui_win_destroy(int win)
{
    return (int)api_call1(API_UI_WIN_DESTROY, (uint32_t)win);
}

int ui_win_move(int win, int x, int y)
{
    return (int)api_call3(API_UI_WIN_MOVE, (uint32_t)win, (uint32_t)x, (uint32_t)y);
}

int ui_win_resize(int win, int w, int h)
{
    return (int)api_call3(API_UI_WIN_RESIZE, (uint32_t)win, (uint32_t)w, (uint32_t)h);
}

int ui_win_invalidate(int win, const gfx_rect_t *r)
{
    return (int)api_call2(API_UI_WIN_INVALIDATE, (uint32_t)win, (uint32_t)(uintptr_t)r);
}

int ui_win_set_flags(int win, uint32_t flags)
{
    return (int)api_call2(API_UI_WIN_SET_FLAGS, (uint32_t)win, flags);
}

int ui_win_set_title(int win, const char *title)
{
    return (int)api_call2(API_UI_WIN_SET_TITLE, (uint32_t)win, (uint32_t)(uintptr_t)title);
}

int ui_win_minimize(int win, int minimized)
{
    return (int)api_call2(API_UI_WIN_MINIMIZE, (uint32_t)win, (uint32_t)minimized);
}

int ui_win_maximize(int win, int maximized)
{
    return (int)api_call2(API_UI_WIN_MAXIMIZE, (uint32_t)win, (uint32_t)maximized);
}

int ui_win_shade(int win, int shaded)
{
    return (int)api_call2(API_UI_WIN_SHADE, (uint32_t)win, (uint32_t)shaded);
}

int ui_win_get(int win, ui_win_desc_t *out)
{
    return (int)api_call2(API_UI_WIN_GET, (uint32_t)win, (uint32_t)(uintptr_t)out);
}

int ui_win_content(int win, gfx_rect_t *out)
{
    return (int)api_call2(API_UI_WIN_CONTENT, (uint32_t)win, (uint32_t)(uintptr_t)out);
}

int ui_win_raise(int win)
{
    return (int)api_call1(API_UI_WIN_RAISE, (uint32_t)win);
}

int ui_win_front(void)
{
    return (int)api_call0(API_UI_WIN_FRONT);
}

int ui_win_begin_draw(int win)
{
    return (int)api_call1(API_UI_WIN_BEGIN, (uint32_t)win);
}

int ui_win_begin_scroll(int win)
{
    return (int)api_call1(API_UI_WIN_BEGIN_SCR, (uint32_t)win);
}

int ui_win_more_draw(int win)
{
    return (int)api_call1(API_UI_WIN_MORE, (uint32_t)win);
}

int ui_win_end_draw(void)
{
    return (int)api_call0(API_UI_WIN_END);
}

int ui_win_order(int *ids, int max)
{
    return (int)api_call2(API_UI_WIN_ORDER, (uint32_t)(uintptr_t)ids, (uint32_t)max);
}

int ui_get_work_area(gfx_rect_t *out)
{
    return (int)api_call1(API_UI_GET_WORK_AREA, (uint32_t)(uintptr_t)out);
}

int ui_get_metrics(ui_metrics_t *out)
{
    return (int)api_call1(API_UI_GET_METRICS, (uint32_t)(uintptr_t)out);
}

int ui_set_title_btn_side(int side)
{
    return (int)api_call1(API_UI_SET_BTN_SIDE, (uint32_t)side);
}

int ui_set_title_dblclick(int action)
{
    return (int)api_call1(API_UI_SET_DBLCLICK, (uint32_t)action);
}

int ui_frame_begin(void)
{
    return (int)api_call0(API_UI_FRAME_BEGIN);
}

int ui_frame_end(void)
{
    return (int)api_call0(API_UI_FRAME_END);
}

int ui_capture_set(int win)
{
    return (int)api_call1(API_UI_CAPTURE_SET, (uint32_t)win);
}

int ui_capture_release(void)
{
    return (int)api_call0(API_UI_CAPTURE_REL);
}

int ui_timer_set(int win, uint16_t id, uint32_t ms)
{
    return (int)api_call3(API_UI_TIMER_SET, (uint32_t)win, (uint32_t)id, ms);
}

int ui_timer_cancel(int win, uint16_t id)
{
    return (int)api_call2(API_UI_TIMER_CANCEL, (uint32_t)win, (uint32_t)id);
}

int ui_draw_button(const gfx_rect_t *r, const char *label, uint32_t flags)
{
    return (int)api_call3(API_UI_DRAW_BUTTON, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)label, flags);
}

int ui_draw_scrollbar(const gfx_rect_t *r, const ui_scrollbar_t *sb)
{
    return (int)api_call2(API_UI_DRAW_SCROLLBAR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)sb);
}

int ui_scrollbar_event(const gfx_rect_t *r, ui_scrollbar_t *sb, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_SCROLLBAR_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)sb, (uint32_t)(uintptr_t)ev);
}

int ui_w_focus_ring(const gfx_rect_t *r)
{
    return (int)api_call1(API_UI_W_FOCUS_RING, (uint32_t)(uintptr_t)r);
}

int ui_w_checkbox_draw(const gfx_rect_t *r, const ui_checkbox_t *cb)
{
    return (int)api_call2(API_UI_W_CHECKBOX_DR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)cb);
}

int ui_w_checkbox_event(const gfx_rect_t *r, ui_checkbox_t *cb, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_CHECKBOX_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)cb, (uint32_t)(uintptr_t)ev);
}

int ui_w_radio_draw(const gfx_rect_t *r, const ui_radio_t *rb, int16_t group_val)
{
    return (int)api_call3(API_UI_W_RADIO_DR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)rb, (uint32_t)(int32_t)group_val);
}

int ui_w_radio_event(const gfx_rect_t *r, ui_radio_t *rb, int16_t *group_val, const ui_event_t *ev)
{
    return (int)api_call4(API_UI_W_RADIO_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)rb, (uint32_t)(uintptr_t)group_val,
                          (uint32_t)(uintptr_t)ev);
}

int ui_w_textfield_draw(const gfx_rect_t *r, const ui_textfield_t *tf)
{
    return (int)api_call2(API_UI_W_TEXT_DR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)tf);
}

int ui_w_textfield_event(const gfx_rect_t *r, ui_textfield_t *tf, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_TEXT_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)tf, (uint32_t)(uintptr_t)ev);
}

int ui_w_list_draw(const gfx_rect_t *r, ui_list_t *list)
{
    return (int)api_call2(API_UI_W_LIST_DR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)list);
}

int ui_w_list_event(const gfx_rect_t *r, ui_list_t *list, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_LIST_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)list, (uint32_t)(uintptr_t)ev);
}

int ui_w_progress_draw(const gfx_rect_t *r, const ui_progress_t *pb)
{
    return (int)api_call2(API_UI_W_PROGRESS_DR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)pb);
}

int ui_w_dropdown_draw(const gfx_rect_t *r, const ui_dropdown_t *dd)
{
    return (int)api_call2(API_UI_W_DROPDOWN_DR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)dd);
}

int ui_w_dropdown_draw_popup(const gfx_rect_t *r, const ui_dropdown_t *dd)
{
    return (int)api_call2(API_UI_W_DROPDOWN_POP, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)dd);
}

int ui_w_dropdown_event(const gfx_rect_t *r, ui_dropdown_t *dd, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_DROPDOWN_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)dd, (uint32_t)(uintptr_t)ev);
}

int ui_win_set_menu(int win, const ui_menu_t *menus, int nmenus, uint32_t flags)
{
    return (int)api_call4(API_UI_WIN_SET_MENU, (uint32_t)win,
                          (uint32_t)(uintptr_t)menus, (uint32_t)nmenus, flags);
}

int ui_win_menu_show(int win, int visible)
{
    return (int)api_call2(API_UI_WIN_MENU_SHOW, (uint32_t)win, (uint32_t)visible);
}

int ui_win_set_context_menu(int win, const ui_menu_item_t *items, int nitems)
{
    return (int)api_call3(API_UI_WIN_SET_CTX, (uint32_t)win,
                          (uint32_t)(uintptr_t)items, (uint32_t)nitems);
}

int ui_poll_event(ui_event_t *out)
{
    return (int)api_call1(API_UI_POLL_EVENT, (uint32_t)(uintptr_t)out);
}

int ui_wait_event(ui_event_t *out)
{
    return (int)api_call1(API_UI_WAIT_EVENT, (uint32_t)(uintptr_t)out);
}

int ipc_send(uint16_t dest_pid, const ipc_msg_t *msg)
{
    return (int)api_call2(API_IPC_SEND, (uint32_t)dest_pid, (uint32_t)(uintptr_t)msg);
}

int ipc_recv(ipc_msg_t *out, int wait)
{
    return (int)api_call2(API_IPC_RECV, (uint32_t)(uintptr_t)out, (uint32_t)wait);
}

void crisp_lock_acquire(volatile uint8_t *lock)
{
    api_call1(API_LOCK_ACQUIRE, (uint32_t)(uintptr_t)lock);
}

void crisp_lock_release(volatile uint8_t *lock)
{
    api_call1(API_LOCK_RELEASE, (uint32_t)(uintptr_t)lock);
}

int mouse_get(mouse_state_t *out)
{
    return (int)api_call1(API_MOUSE_GET, (uint32_t)(uintptr_t)out);
}
