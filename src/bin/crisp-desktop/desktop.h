/* /bin/desktop — shared state for the crisp desktop shell */
#ifndef THE_CRISP_DESKTOP_APP_H
#define THE_CRISP_DESKTOP_APP_H

#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <stdint.h>

#define DESK_TIMER_PREFS    1
#define DESK_TIMER_CARET    3
#define DESK_TIMER_AUTOHIDE 4
#define DESK_TIMER_PANEL    6
#define DESK_TIMER_NETSTART 7
#define DESK_TIMER_NETPOLL  8

#define LAUNCH_ROWS 7
#define LAUNCH_QMAX 40

typedef struct {
    char     path[CRISP_APP_PATH];
    char     name[CRISP_APP_NAME];
    uint16_t pid;
    uint8_t  pinned;
    uint8_t  running;
    uint8_t  minimized;
    uint8_t  focused;
    uint8_t  avail;
    uint8_t  is_dir;
} dock_ent_t;

extern int g_desk;
extern int g_dock;
extern int g_launch;
extern int g_apps_win;
extern int g_panel;
extern int g_nub;
extern int g_quit;
extern crisp_desk_prefs_t g_prefs;
extern ui_metrics_t g_m;
extern gfx_info_t g_fb;

void desk_prefs_reload(int apply_theme);
void desk_draw(void);
void desk_event(const ui_event_t *ev);

void dock_create(void);
void dock_place(void);
void dock_rebuild(void);
void dock_refresh_running(void);
void dock_draw(void);
void dock_event(const ui_event_t *ev);
void dock_clear_hot(void);
void dock_autohide_apply(void);
void dock_autohide_tick(void);
void dock_hide_now(void);
int  dock_is_hidden(void);
int  dock_height(void);
int  dock_width(void);
void dock_geom(int *x, int *y, int *w, int *h);

void apps_popup_toggle(void);
void apps_popup_toggle_dir(const char *dir_path, int anchor_x);
void apps_popup_close(void);
int  apps_popup_is_open(void);
int  apps_popup_is_apps_mode(void);
void apps_popup_draw(void);
void apps_popup_event(const ui_event_t *ev);

void launch_toggle(void);
void launch_close(void);
void launch_draw(void);
void launch_event(const ui_event_t *ev);
int  launch_is_open(void);

int  panel_is_open(void);
void panel_open(void);
void panel_close(void);
void panel_toggle(void);
void panel_draw(void);
void panel_event(const ui_event_t *ev);
void panel_refresh(void);
void panel_draw_indicator(const gfx_rect_t *c);
int  panel_hit_indicator(const gfx_rect_t *c, int x, int y);
void panel_nub_sync(void);
void panel_nub_draw(void);
void panel_nub_event(const ui_event_t *ev);
void panel_nub_close(void);

void desk_launch_path(const char *path, const char *name);
void desk_redraw_now(void);

#endif
