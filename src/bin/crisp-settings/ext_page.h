/* Dynamic app settings pages discovered from /apps/etc/settings .conf files */
#ifndef CRISP_SETTINGS_EXT_PAGE_H
#define CRISP_SETTINGS_EXT_PAGE_H

#include <crisp_gui.h>

#define EXT_PAGE_MAX 8

void ext_pages_init(void);
int  ext_pages_count(void);
const char *ext_page_title(int idx);
int  ext_page_find_by_id(const char *id);

void ext_page_draw(int idx, const gfx_rect_t *page);
int  ext_page_click(int idx, const gfx_rect_t *page, int x, int y);

#endif
