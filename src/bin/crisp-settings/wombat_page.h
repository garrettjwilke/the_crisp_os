#ifndef SETTINGS_WOMBAT_PAGE_H
#define SETTINGS_WOMBAT_PAGE_H

#include <crisp_gui.h>

void settings_wombat_init(void);
int  settings_wombat_present(void);
void settings_wombat_draw(const gfx_rect_t *page);
int  settings_wombat_event(const gfx_rect_t *page, const ui_event_t *ev);

#endif
