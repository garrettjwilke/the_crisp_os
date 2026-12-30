/* the crisp OS — desktop prefs, dock pins, launcher counts, and GUI app catalog */
#ifndef THE_CRISP_DESKTOP_H
#define THE_CRISP_DESKTOP_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include "crisp_api.h"

#define CRISP_APP_MAX      32
#define CRISP_APP_NAME     16
#define CRISP_APP_TITLE    28
#define CRISP_APP_PATH     96
#define CRISP_APP_FLOPPY   32
#define CRISP_DOCK_MAX_32  10
#define CRISP_DOCK_MAX_16  14
#define CRISP_DOCK_MAX     CRISP_DOCK_MAX_16
#define CRISP_LAUNCH_MAX   32

#define CRISP_DOCK_ICON_16 16
#define CRISP_DOCK_ICON_32 32

static inline int crisp_dock_max_slots(int dock_icon)
{
    return (dock_icon == CRISP_DOCK_ICON_16) ? CRISP_DOCK_MAX_16 : CRISP_DOCK_MAX_32;
}

#define CRISP_PANEL_TL     0
#define CRISP_PANEL_TR     1
#define CRISP_PANEL_BL     2
#define CRISP_PANEL_BR     3
#define CRISP_PANEL_OFF    4 /* legacy prefs value; treated as Top-Left */

#define CRISP_PANEL_PIN_MAX 8
#define CRISP_PANEL_ID_MAX  20

#define CRISP_PAT_NAME_MAX   28
#define CRISP_PAT_REF_MAX    44
#define CRISP_THEME_NAME_MAX 28
#define CRISP_FONT_NAME_MAX  20

#define CRISP_DATE_FMT_MON_DAY  0 /* Dec 27 */
#define CRISP_DATE_FMT_DAY_MON  1 /* 27 Dec */
#define CRISP_DATE_FMT_MD       2 /* 12/27 */
#define CRISP_DATE_FMT_DM       3 /* 27/12 */
#define CRISP_DATE_FMT_ISO      4 /* 2026-12-27 */
#define CRISP_DATE_FMT_MAX      4

#define CRISP_POPT_TOGGLE  0
#define CRISP_POPT_CHOICE  1
#define CRISP_POPT_ACTION  2

#define CRISP_IPC_PANEL_OPT 0x504E4C31UL /* 'PNL1' */
#define CRISP_APP_PANEL_MAX 6

typedef struct {
    char name[CRISP_APP_NAME];      /* binary name, e.g. "crisp-browser" */
    char title[CRISP_APP_TITLE];    /* display name, e.g. "Browser" */
    char path[CRISP_APP_PATH];
    char floppy[CRISP_APP_FLOPPY];  /* required floppy volume label, or "" */
} crisp_app_ent_t;

typedef struct {
    int  wallpaper;           /* GFX_PAT_* (legacy fallback) */
    int  dock_icon;           /* 16 or 32 */
    int  dock_edit_side;      /* 0 = left, 1 = right */
    int  dock_apps_view;      /* 0 = icons, 1 = list */
    int  dock_autohide;       /* 0 = always visible, 1 = auto-hide */
    int  dock_autohide_delay; /* 0 = 1s, 1 = 2s, 2 = 3s */
    int  dock_hide_on_max;    /* 1 = auto-hide dock when a window is maximized */
    int  title_side;          /* 0 = left, 1 = right */
    int  title_dbl;           /* UI_DBLCLICK_* */
    int  thin_title;          /* 1 = slim 14px titlebars */
    int  mouse_speed;         /* 0..3 */
    int  panel_corner;        /* CRISP_PANEL_TL..BR; card placement */
    int  panel_indicator;     /* unused leftover from the old corner nub */
    int  panel_indicator_size; /* unused leftover from the old corner nub */
    int  panel_hotkey;        /* Cmd+<char> key (default '/'), 0 = off */
    int  boot_desktop;        /* 1 = start desktop at boot, skip login TTY */
    int  clock_24;            /* 1 = 24-hour clock, 0 = 12-hour (default) */
    int  date_fmt;            /* CRISP_DATE_FMT_* */
    char theme_name[CRISP_THEME_NAME_MAX];
    char desktop_pat[CRISP_PAT_REF_MAX];
    char active_title_pat[CRISP_PAT_REF_MAX];
    char inactive_title_pat[CRISP_PAT_REF_MAX];
    char slim_title_pat[CRISP_PAT_REF_MAX];
    char body_font[CRISP_FONT_NAME_MAX];
    char header_font[CRISP_FONT_NAME_MAX];
    char chrome_font[CRISP_FONT_NAME_MAX];
    int  saver_delay;          /* seconds, 0 = never. Default 300. */
    char saver_id[16];         /* "checker" is the default */
    int  saver_param[4][2];    /* checker, bars, ball, stars */
} crisp_desk_prefs_t;

typedef struct {
    uint8_t hflip;  /* 0 or 1 */
    uint8_t vflip;  /* 0 or 1 */
    uint8_t rot;    /* 0=0, 1=90, 2=180, 3=270 */
} crisp_pat_xform_t;

typedef struct {
    uint8_t       size;        /* 8, 16, or 32 */
    char          name[CRISP_PAT_NAME_MAX];
    uint32_t      rows[32];    /* pre-tiled to 32 pixels wide */
    gfx_pattern_t pat;
} crisp_pat_t;

typedef struct {
    char name[CRISP_THEME_NAME_MAX];
    char desktop_pat[CRISP_PAT_REF_MAX];
    char active_title_pat[CRISP_PAT_REF_MAX];
    char inactive_title_pat[CRISP_PAT_REF_MAX];
    char slim_title_pat[CRISP_PAT_REF_MAX];
    char body_font[CRISP_FONT_NAME_MAX];
    char header_font[CRISP_FONT_NAME_MAX];
    char chrome_font[CRISP_FONT_NAME_MAX];
    int  thin_title;          /* 1 = slim 14px titlebars */
} crisp_theme_t;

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
int crisp_app_is_hidden(const char *name);
void crisp_app_display_name(const char *name, char *out, size_t cap);
int crisp_app_scan(crisp_app_ent_t *out, int max);
int crisp_app_find(const char *name, const char *path, crisp_app_ent_t *out);
void crisp_app_catalog_invalidate(void);
/* Read-only view of the cached catalog. Entries stay valid until the catalog
 * is rebuilt, which changes crisp_app_catalog_built(). */
const crisp_app_ent_t *crisp_app_catalog(int *count);
uint32_t crisp_app_catalog_gen(void);    /* changes on every invalidation */
uint32_t crisp_app_catalog_built(void);  /* generation of the loaded entries */
const gfx_icon_set_t *crisp_app_icon(const char *name);

void crisp_desk_prefs_defaults(crisp_desk_prefs_t *p);
int  crisp_desk_prefs_load(crisp_desk_prefs_t *p);
int  crisp_desk_prefs_save(const crisp_desk_prefs_t *p);
int  crisp_desk_prefs_apply(const crisp_desk_prefs_t *p);
void crisp_desk_format_clock(char *out, size_t cap, const struct tm *tm,
                             const crisp_desk_prefs_t *p);

int  crisp_pat_dir(char *out, size_t cap);
int  crisp_pat_list(char names[][CRISP_PAT_NAME_MAX], int max);
int  crisp_pat_load(const char *name, crisp_pat_t *out);
int  crisp_pat_save(const char *name, const crisp_pat_t *pat);
int  crisp_pat_load_ref(const char *ref, uint16_t *builtin_id_out, crisp_pat_t *custom_out);
void crisp_pat_parse_ref(const char *ref, char *base_out, size_t base_cap, crisp_pat_xform_t *xf_out);
void crisp_pat_format_ref(const char *base, const crisp_pat_xform_t *xf, char *out, size_t cap);
void crisp_pat_transform(crisp_pat_t *pat, const crisp_pat_xform_t *xf);
uint32_t crisp_pat_tile_bits(uint8_t size, uint32_t raw_bits);

int  crisp_theme_dir(char *out, size_t cap);
int  crisp_theme_list(char names[][CRISP_THEME_NAME_MAX], int max);
int  crisp_theme_load(const char *name, crisp_theme_t *out);
int  crisp_theme_save(const char *name, const crisp_theme_t *th);
void crisp_theme_to_prefs(const crisp_theme_t *th, crisp_desk_prefs_t *p);
void crisp_theme_from_prefs(const crisp_desk_prefs_t *p, crisp_theme_t *th);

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
int  crisp_folder_sort_get(const char *path);
int  crisp_folder_sort_set(const char *path, int recent);

int  crisp_launch_uses_load(char names[][CRISP_APP_NAME], uint16_t *counts, int max);
int  crisp_launch_uses_save(char names[][CRISP_APP_NAME], const uint16_t *counts, int n);
int  crisp_launch_uses_bump(const char *name);
uint32_t crisp_launch_uses_gen(void);    /* changes on every save */

#endif
