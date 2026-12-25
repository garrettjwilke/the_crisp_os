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
int      gfx_frame_rect(const gfx_rect_t *r);
int      gfx_hline(int x, int y, int w);
int      gfx_vline(int x, int y, int h);
int      gfx_draw_text(int x, int y, const char *s);
int      gfx_measure_text(const char *s);
int      gfx_set_clip(const gfx_rect_t *r);
int      gfx_reset_clip(void);
int      gfx_invert_rect(const gfx_rect_t *r);
int      gfx_box(const gfx_rect_t *r, uint32_t style, uint32_t fill);
int      gfx_separator(int x, int y, int len, uint32_t flags);

int      ui_init(void);
int      ui_shutdown(void);
int      ui_win_create(const ui_win_desc_t *desc);
int      ui_win_destroy(int win);
int      ui_win_move(int win, int x, int y);
int      ui_win_get(int win, ui_win_desc_t *out);
int      ui_win_content(int win, gfx_rect_t *out);
int      ui_win_raise(int win);
int      ui_win_front(void);
int      ui_win_begin_draw(int win);
int      ui_win_more_draw(int win);
int      ui_win_end_draw(void);
int      ui_win_order(int *ids, int max);
int      ui_draw_button(const gfx_rect_t *r, const char *label, uint32_t flags);
int      ui_poll_event(ui_event_t *out);
int      ui_wait_event(ui_event_t *out);

int      ipc_send(uint16_t dest_pid, const ipc_msg_t *msg);
int      ipc_recv(ipc_msg_t *out, int wait);
void     crisp_lock_acquire(volatile uint8_t *lock);
void     crisp_lock_release(volatile uint8_t *lock);

int      mouse_get(mouse_state_t *out);

#endif /* _CRISP_GUI_H */
