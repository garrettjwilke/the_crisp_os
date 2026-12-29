/* Kernel-side deferred scroll filter shared by retained-lite widgets. */
#ifndef _CRISP_WIDGET_SCROLL_H
#define _CRISP_WIDGET_SCROLL_H

#include "gui.h"

typedef int (*ui_w_scroll_event_fn)(const gfx_rect_t *r, void *obj,
                                    const ui_event_t *ev);
typedef void (*ui_w_scroll_redraw_fn)(uint16_t win, const gfx_rect_t *r,
                                      void *obj, int32_t from_pos,
                                      int16_t old_sel);

void ui_w_scroll_draw_sync(ui_w_scroll_t *sc, ui_scrollbar_t *sb);
int ui_w_scroll_filter(ui_w_scroll_t *sc, ui_scrollbar_t *sb,
                       const gfx_rect_t *r, const gfx_rect_t *sb_r,
                       const ui_event_t *ev, void *obj, int16_t old_sel,
                       uint16_t no_redraw_mask,
                       ui_w_scroll_event_fn event_fn,
                       ui_w_scroll_redraw_fn redraw_fn);

#endif
