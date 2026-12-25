/* the crisp OS — desktop prefs, dock pins, launcher counts, and GUI app catalog */
#ifndef THE_CRISP_DESKTOP_H
#define THE_CRISP_DESKTOP_H

#include <stdint.h>
#include "crisp_api.h"

#define CRISP_APP_MAX      32
#define CRISP_APP_NAME     16
#define CRISP_APP_PATH     64
#define CRISP_DOCK_MAX     10
#define CRISP_LAUNCH_MAX   32

#define CRISP_DOCK_ICON_16 16
#define CRISP_DOCK_ICON_32 32

typedef struct {
    char name[CRISP_APP_NAME];
    char path[CRISP_APP_PATH];
} crisp_app_ent_t;

typedef struct {
    int  wallpaper;           /* GFX_PAT_* */
    int  dock_icon;           /* 16 or 32 */
    int  dock_edit_side;      /* 0 = left, 1 = right */
    int  dock_autohide;       /* 0 = always visible, 1 = auto-hide */
    int  dock_autohide_delay; /* 0 = 1s, 1 = 2s, 2 = 3s */
    int  title_side;          /* 0 = left, 1 = right */
    int  title_dbl;           /* UI_DBLCLICK_* */
    int  clock;               /* 0/1 */
    int  mouse_speed;         /* 0..3 */
} crisp_desk_prefs_t;

int crisp_app_is_gui(const char *path);
int crisp_app_scan(crisp_app_ent_t *out, int max);
const gfx_icon_set_t *crisp_app_icon(const char *name);

void crisp_desk_prefs_defaults(crisp_desk_prefs_t *p);
int  crisp_desk_prefs_load(crisp_desk_prefs_t *p);
int  crisp_desk_prefs_save(const crisp_desk_prefs_t *p);
int  crisp_desk_prefs_apply(const crisp_desk_prefs_t *p);

int  crisp_dock_load(char pins[][CRISP_APP_PATH], int max);
int  crisp_dock_save(char pins[][CRISP_APP_PATH], int n);

int  crisp_launch_uses_load(char names[][CRISP_APP_NAME], uint16_t *counts, int max);
int  crisp_launch_uses_save(char names[][CRISP_APP_NAME], const uint16_t *counts, int n);
int  crisp_launch_uses_bump(const char *name);

#endif
