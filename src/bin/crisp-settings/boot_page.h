#ifndef SETTINGS_BOOT_PAGE_H
#define SETTINGS_BOOT_PAGE_H

#include <crisp_gui.h>

void settings_boot_init(void);
void settings_boot_draw(const gfx_rect_t *page);
void settings_boot_draw_overlay(const gfx_rect_t *page);
int  settings_boot_overlay_open(void);
int  settings_boot_event(const gfx_rect_t *page, const ui_event_t *ev);

#endif
