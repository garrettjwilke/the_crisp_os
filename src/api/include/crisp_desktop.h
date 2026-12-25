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

#define CRISP_PANEL_TL     0
#define CRISP_PANEL_TR     1
#define CRISP_PANEL_BL     2
#define CRISP_PANEL_BR     3
#define CRISP_PANEL_OFF    4

#define CRISP_PANEL_PIN_MAX 8
#define CRISP_PANEL_ID_MAX  20

#define CRISP_POPT_TOGGLE  0
#define CRISP_POPT_CYCLE   1
#define CRISP_POPT_ACTION  2

#define CRISP_IPC_PANEL_OPT 0x504E4C31UL /* 'PNL1' */
#define CRISP_APP_PANEL_MAX 6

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
    int  mouse_speed;         /* 0..3 */
    int  panel_corner;        /* CRISP_PANEL_* */
    int  panel_indicator;     /* 0/1 */
    int  panel_hotkey;        /* Cmd+<char> key (default '/'), 0 = off */
} crisp_desk_prefs_t;

typedef struct {
    const char *id;
    const char *label;
    uint8_t     kind;     /* CRISP_POPT_* */
} crisp_panel_setting_t;

typedef struct {
    uint16_t id;
    uint8_t  kind;        /* CRISP_POPT_TOGGLE / CRISP_POPT_ACTION */
    uint8_t  value;       /* 0/1 for toggle */
    char     label[24];
} crisp_app_panel_opt_t;

int crisp_app_is_gui(const char *path);
int crisp_app_scan(crisp_app_ent_t *out, int max);
const gfx_icon_set_t *crisp_app_icon(const char *name);

void crisp_desk_prefs_defaults(crisp_desk_prefs_t *p);
int  crisp_desk_prefs_load(crisp_desk_prefs_t *p);
int  crisp_desk_prefs_save(const crisp_desk_prefs_t *p);
int  crisp_desk_prefs_apply(const crisp_desk_prefs_t *p);

int  crisp_panel_settings_catalog(const crisp_panel_setting_t **out);
int  crisp_panel_pins_load(char ids[][CRISP_PANEL_ID_MAX], int max);
int  crisp_panel_pins_save(char ids[][CRISP_PANEL_ID_MAX], int n);

int  crisp_app_panel_publish(const char *app_name,
                             const crisp_app_panel_opt_t *opts, int count);
int  crisp_app_panel_clear(void);
int  crisp_app_panel_poll(uint16_t *opt_id_out, uint8_t *val_out);
int  crisp_app_panel_read(uint16_t pid, char *app_out, int app_cap,
                          crisp_app_panel_opt_t *opts, int max);

int  crisp_dock_load(char pins[][CRISP_APP_PATH], int max);
int  crisp_dock_save(char pins[][CRISP_APP_PATH], int n);

int  crisp_launch_uses_load(char names[][CRISP_APP_NAME], uint16_t *counts, int max);
int  crisp_launch_uses_save(char names[][CRISP_APP_NAME], const uint16_t *counts, int n);
int  crisp_launch_uses_bump(const char *name);

#endif
