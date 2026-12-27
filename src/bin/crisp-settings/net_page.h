#ifndef SETTINGS_NET_PAGE_H
#define SETTINGS_NET_PAGE_H

#include <crisp_gui.h>

void settings_net_init(void);
void settings_net_draw(const gfx_rect_t *page);
int  settings_net_event(const gfx_rect_t *page, const ui_event_t *ev);

#endif
