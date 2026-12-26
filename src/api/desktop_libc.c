/*
 * the crisp OS — GUI app catalog and desktop ~/.config helpers
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include "crisp_desktop.h"
#include "crisp_config.h"
#include "crisp_gui.h"
#include "crisp_xdg.h"
#include "syscall.h"
#include "gen_icons.h"

static int read_crx1_flags(const char *path, uint32_t *flags_out)
{
    int fd;
    crx1_hdr_t hdr;
    int n;

    fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    n = (int)read(fd, &hdr, sizeof(hdr));
    close(fd);
    if (n < (int)sizeof(hdr) || hdr.magic != CRX1_MAGIC)
        return -1;
    if (flags_out)
        *flags_out = hdr.flags;
    return 0;
}

int crisp_app_is_gui(const char *path)
{
    uint32_t flags = 0;
    if (!path || read_crx1_flags(path, &flags) != 0)
        return 0;
    return flags == 1;
}

static int catalog_has(const crisp_app_ent_t *out, int n, const char *name)
{
    int i;
    for (i = 0; i < n; i++) {
        if (strcmp(out[i].name, name) == 0)
            return 1;
    }
    return 0;
}

static int catalog_add_dir(const char *dir, crisp_app_ent_t *out, int max, int n)
{
    DIR *d;
    struct dirent *ent;

    if (!dir || n >= max)
        return n;
    d = opendir(dir);
    if (!d)
        return n;
    while ((ent = readdir(d)) != NULL && n < max) {
        char path[512];
        if (ent->d_name[0] == '.')
            continue;
        if (S_ISDIR(ent->d_mode))
            continue;
        snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
        if (!crisp_app_is_gui(path))
            continue;
        if (catalog_has(out, n, ent->d_name))
            continue;
        strncpy(out[n].name, ent->d_name, CRISP_APP_NAME - 1);
        out[n].name[CRISP_APP_NAME - 1] = '\0';
        strncpy(out[n].path, path, CRISP_APP_PATH - 1);
        out[n].path[CRISP_APP_PATH - 1] = '\0';
        n++;
    }
    closedir(d);
    return n;
}

static void catalog_sort(crisp_app_ent_t *out, int n)
{
    int i, j;
    for (i = 1; i < n; i++) {
        crisp_app_ent_t t = out[i];
        for (j = i; j > 0 && strcmp(out[j - 1].name, t.name) > 0; j--)
            out[j] = out[j - 1];
        out[j] = t;
    }
}

const gfx_icon_set_t *crisp_app_icon(const char *name)
{
    if (!name || !name[0])
        return &g_icon_app;
    if (!strcmp(name, "files"))
        return &g_icon_files;
    if (!strcmp(name, "settings"))
        return &g_icon_settings;
    if (!strcmp(name, "desktop"))
        return &g_icon_desktop;
    if (!strcmp(name, "crisp-gui-lab"))
        return &g_icon_gui_lab;
    if (!strcmp(name, "terminal"))
        return &g_icon_terminal;
    if (!strcmp(name, "editor"))
        return &g_icon_editor;
    if (!strcmp(name, "epubReader"))
        return &g_icon_file_txt;
    if (!strcmp(name, "monitor"))
        return &g_icon_monitor;
    return &g_icon_app;
}

int crisp_app_scan(crisp_app_ent_t *out, int max)
{
    static crisp_app_ent_t cache[CRISP_APP_MAX];
    static int cache_n = -1;
    char local[512];
    int n = 0;
    int i;

    if (!out || max <= 0)
        return -1;
    if (cache_n < 0) {
        n = catalog_add_dir("/bin", cache, CRISP_APP_MAX, 0);
        if (crisp_xdg_bin(local, sizeof(local)) == 0)
            n = catalog_add_dir(local, cache, CRISP_APP_MAX, n);
        catalog_sort(cache, n);
        cache_n = n;
    }
    n = cache_n < max ? cache_n : max;
    for (i = 0; i < n; i++)
        out[i] = cache[i];
    return n;
}

void crisp_desk_prefs_defaults(crisp_desk_prefs_t *p)
{
    if (!p)
        return;
    p->wallpaper = GFX_PAT_LTGRAY;
    p->dock_icon = CRISP_DOCK_ICON_32;
    p->dock_edit_side = 1;
    p->dock_autohide = 0;
    p->dock_autohide_delay = 1;
    p->title_side = 0;
    p->title_dbl = UI_DBLCLICK_SHADE;
    p->mouse_speed = 1;
    p->panel_corner = CRISP_PANEL_TL;
    p->panel_indicator = 1;
    p->panel_hotkey = '/';
}

static int parse_int_key(const char *path, const char *key, int fallback)
{
    char val[16];
    if (crisp_config_get(path, key, val, sizeof(val)) != 0 || !val[0])
        return fallback;
    return atoi(val);
}

int crisp_desk_prefs_load(crisp_desk_prefs_t *p)
{
    char path[512];

    if (!p)
        return -1;
    crisp_desk_prefs_defaults(p);
    if (crisp_config_app_path("desktop", "prefs", path, sizeof(path)) != 0)
        return -1;
    p->wallpaper = parse_int_key(path, "wallpaper", p->wallpaper);
    p->dock_icon = parse_int_key(path, "dock_icon", p->dock_icon);
    if (p->dock_icon != CRISP_DOCK_ICON_16)
        p->dock_icon = CRISP_DOCK_ICON_32;
    p->dock_edit_side = parse_int_key(path, "dock_edit_side", p->dock_edit_side) ? 1 : 0;
    p->dock_autohide = parse_int_key(path, "dock_autohide", p->dock_autohide) ? 1 : 0;
    p->dock_autohide_delay = parse_int_key(path, "dock_autohide_delay", p->dock_autohide_delay);
    if (p->dock_autohide_delay < 0)
        p->dock_autohide_delay = 0;
    if (p->dock_autohide_delay > 2)
        p->dock_autohide_delay = 2;
    p->title_side = parse_int_key(path, "title_side", p->title_side) ? 1 : 0;
    p->title_dbl = parse_int_key(path, "title_dbl", p->title_dbl);
    p->mouse_speed = parse_int_key(path, "mouse_speed", p->mouse_speed);
    if (p->mouse_speed < 0)
        p->mouse_speed = 0;
    if (p->mouse_speed > 3)
        p->mouse_speed = 3;
    if (p->wallpaper < 0 || p->wallpaper >= GFX_PAT_COUNT)
        p->wallpaper = GFX_PAT_LTGRAY;
    p->panel_corner = parse_int_key(path, "panel_corner", p->panel_corner);
    if (p->panel_corner < CRISP_PANEL_TL || p->panel_corner > CRISP_PANEL_OFF)
        p->panel_corner = CRISP_PANEL_TL;
    p->panel_indicator = parse_int_key(path, "panel_indicator", p->panel_indicator) ? 1 : 0;
    p->panel_hotkey = parse_int_key(path, "panel_hotkey", p->panel_hotkey);
    if (p->panel_hotkey < 0 || p->panel_hotkey > 126)
        p->panel_hotkey = '/';
    return 0;
}

int crisp_desk_prefs_save(const crisp_desk_prefs_t *p)
{
    char path[512];
    char body[320];

    if (!p)
        return -1;
    if (crisp_config_app_path("desktop", "prefs", path, sizeof(path)) != 0)
        return -1;
    snprintf(body, sizeof(body),
             "wallpaper=%d\n"
             "dock_icon=%d\n"
             "dock_edit_side=%d\n"
             "dock_autohide=%d\n"
             "dock_autohide_delay=%d\n"
             "title_side=%d\n"
             "title_dbl=%d\n"
             "mouse_speed=%d\n"
             "panel_corner=%d\n"
             "panel_indicator=%d\n"
             "panel_hotkey=%d\n",
             p->wallpaper, p->dock_icon, p->dock_edit_side,
             p->dock_autohide, p->dock_autohide_delay,
             p->title_side, p->title_dbl, p->mouse_speed,
             p->panel_corner, p->panel_indicator, p->panel_hotkey);
    return crisp_config_write(path, body);
}

int crisp_desk_prefs_apply(const crisp_desk_prefs_t *p)
{
    ui_theme_pats_t pats;

    if (!p)
        return -1;
    ui_get_theme_pats(&pats);
    if (pats.desktop_pat != (uint16_t)p->wallpaper || pats.desktop_custom != 0) {
        pats.desktop_pat = (uint16_t)p->wallpaper;
        pats.desktop_custom = 0;
        ui_set_theme_pats(&pats);
    }
    ui_set_title_btn_side(p->title_side);
    ui_set_title_dblclick(p->title_dbl);
    ui_mouse_set_speed(p->mouse_speed);
    return 0;
}

int crisp_dock_load(char pins[][CRISP_APP_PATH], int max)
{
    char path[512];
    FILE *fp;
    char line[80];
    int n = 0;

    if (!pins || max <= 0)
        return -1;
    if (crisp_config_app_path("desktop", "dock", path, sizeof(path)) != 0)
        return 0;
    fp = fopen(path, "r");
    if (!fp)
        return 0;
    while (n < max && fgets(line, sizeof(line), fp)) {
        char *p = line;
        size_t len;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#' || *p == '\0' || *p == '\n')
            continue;
        len = strlen(p);
        while (len > 0 && (p[len - 1] == '\n' || p[len - 1] == '\r'))
            p[--len] = '\0';
        if (!len)
            continue;
        strncpy(pins[n], p, CRISP_APP_PATH - 1);
        pins[n][CRISP_APP_PATH - 1] = '\0';
        n++;
    }
    fclose(fp);
    return n;
}

int crisp_dock_save(char pins[][CRISP_APP_PATH], int n)
{
    char path[512];
    char body[768];
    size_t used = 0;
    int i;

    if (!pins || n < 0)
        return -1;
    if (crisp_config_app_path("desktop", "dock", path, sizeof(path)) != 0)
        return -1;
    body[0] = '\0';
    for (i = 0; i < n; i++) {
        int w = snprintf(body + used, sizeof(body) - used, "%s\n", pins[i]);
        if (w < 0 || used + (size_t)w >= sizeof(body))
            break;
        used += (size_t)w;
    }
    return crisp_config_write(path, body);
}

int crisp_launch_uses_load(char names[][CRISP_APP_NAME], uint16_t *counts, int max)
{
    char path[512];
    FILE *fp;
    char line[48];
    int n = 0;

    if (!names || !counts || max <= 0)
        return -1;
    if (crisp_config_app_path("desktop", "launch", path, sizeof(path)) != 0)
        return 0;
    fp = fopen(path, "r");
    if (!fp)
        return 0;
    while (n < max && fgets(line, sizeof(line), fp)) {
        unsigned c = 0;
        char nm[CRISP_APP_NAME];
        char *p = line;
        char *end = 0;
        int k = 0;
        while (*p == ' ' || *p == '\t')
            p++;
        c = (unsigned)strtoul(p, &end, 10);
        if (!end || end == p)
            continue;
        p = end;
        while (*p == ' ' || *p == '\t')
            p++;
        while (*p && *p != '\n' && *p != '\r' && k < CRISP_APP_NAME - 1)
            nm[k++] = *p++;
        nm[k] = '\0';
        if (!k)
            continue;
        strncpy(names[n], nm, CRISP_APP_NAME - 1);
        names[n][CRISP_APP_NAME - 1] = '\0';
        counts[n] = (uint16_t)(c > 65535U ? 65535U : c);
        n++;
    }
    fclose(fp);
    return n;
}

int crisp_launch_uses_save(char names[][CRISP_APP_NAME], const uint16_t *counts, int n)
{
    char path[512];
    char body[1024];
    size_t used = 0;
    int i;

    if (!names || !counts || n < 0)
        return -1;
    if (crisp_config_app_path("desktop", "launch", path, sizeof(path)) != 0)
        return -1;
    body[0] = '\0';
    for (i = 0; i < n; i++) {
        int w;
        if (!names[i][0] || !counts[i])
            continue;
        w = snprintf(body + used, sizeof(body) - used, "%u %s\n",
                     (unsigned)counts[i], names[i]);
        if (w < 0 || used + (size_t)w >= sizeof(body))
            break;
        used += (size_t)w;
    }
    return crisp_config_write(path, body);
}

int crisp_launch_uses_bump(const char *name)
{
    char names[CRISP_LAUNCH_MAX][CRISP_APP_NAME];
    uint16_t counts[CRISP_LAUNCH_MAX];
    int n, i, slot = -1;

    if (!name || !name[0])
        return -1;
    n = crisp_launch_uses_load(names, counts, CRISP_LAUNCH_MAX);
    if (n < 0)
        n = 0;
    for (i = 0; i < n; i++) {
        if (strcmp(names[i], name) == 0) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        if (n < CRISP_LAUNCH_MAX)
            slot = n++;
        else {
            slot = 0;
            for (i = 1; i < n; i++) {
                if (counts[i] < counts[slot])
                    slot = i;
            }
        }
        strncpy(names[slot], name, CRISP_APP_NAME - 1);
        names[slot][CRISP_APP_NAME - 1] = '\0';
        counts[slot] = 0;
    }
    if (counts[slot] < 65535)
        counts[slot]++;
    return crisp_launch_uses_save(names, counts, n);
}

static const crisp_panel_setting_t g_panel_catalog[] = {
    { "dock_autohide", "Dock auto-hide",      CRISP_POPT_TOGGLE },
    { "wallpaper",     "Wallpaper",           CRISP_POPT_CYCLE  },
    { "dock_icon",     "Compact dock (16px)", CRISP_POPT_TOGGLE },
    { "mouse_speed",   "Mouse speed",         CRISP_POPT_CYCLE  },
    { "title_side",    "Title buttons right", CRISP_POPT_TOGGLE },
    { "title_dbl",     "Title double-click",  CRISP_POPT_CYCLE  },
    { "sound_beep",    "Test alert beep",     CRISP_POPT_ACTION }
};

int crisp_panel_settings_catalog(const crisp_panel_setting_t **out)
{
    if (out)
        *out = g_panel_catalog;
    return (int)(sizeof(g_panel_catalog) / sizeof(g_panel_catalog[0]));
}

int crisp_panel_pins_load(char ids[][CRISP_PANEL_ID_MAX], int max)
{
    static const char *const defaults[] = {
        "dock_autohide", "wallpaper", "dock_icon", "mouse_speed"
    };
    char path[512];
    FILE *fp;
    char line[48];
    int n = 0;

    if (!ids || max <= 0)
        return -1;
    if (crisp_config_app_path("desktop", "panel", path, sizeof(path)) == 0) {
        fp = fopen(path, "r");
        if (fp) {
            while (n < max && fgets(line, sizeof(line), fp)) {
                char *p = line;
                size_t len;
                while (*p == ' ' || *p == '\t')
                    p++;
                if (*p == '#' || *p == '\0' || *p == '\n')
                    continue;
                len = strlen(p);
                while (len > 0 && (p[len - 1] == '\n' || p[len - 1] == '\r'))
                    p[--len] = '\0';
                if (!len)
                    continue;
                strncpy(ids[n], p, CRISP_PANEL_ID_MAX - 1);
                ids[n][CRISP_PANEL_ID_MAX - 1] = '\0';
                n++;
            }
            fclose(fp);
            return n;
        }
    }
    for (n = 0; n < (int)(sizeof(defaults) / sizeof(defaults[0])) && n < max; n++) {
        strncpy(ids[n], defaults[n], CRISP_PANEL_ID_MAX - 1);
        ids[n][CRISP_PANEL_ID_MAX - 1] = '\0';
    }
    return n;
}

int crisp_panel_pins_save(char ids[][CRISP_PANEL_ID_MAX], int n)
{
    char path[512];
    char body[256];
    size_t used = 0;
    int i;

    if (!ids || n < 0)
        return -1;
    if (crisp_config_app_path("desktop", "panel", path, sizeof(path)) != 0)
        return -1;
    body[0] = '\0';
    for (i = 0; i < n; i++) {
        int w;
        if (!ids[i][0])
            continue;
        w = snprintf(body + used, sizeof(body) - used, "%s\n", ids[i]);
        if (w < 0 || used + (size_t)w >= sizeof(body))
            break;
        used += (size_t)w;
    }
    return crisp_config_write(path, body);
}

int crisp_app_panel_publish(const char *app_name,
                            const crisp_app_panel_opt_t *opts, int count)
{
    char path[48];
    char body[512];
    size_t used = 0;
    int i, fd;

    if (!app_name || !app_name[0] || !opts || count <= 0)
        return crisp_app_panel_clear();
    if (count > CRISP_APP_PANEL_MAX)
        count = CRISP_APP_PANEL_MAX;
    snprintf(path, sizeof(path), "/tmp/panel.%d", (int)getpid());
    used = (size_t)snprintf(body, sizeof(body), "app=%s\n", app_name);
    for (i = 0; i < count; i++) {
        int w = snprintf(body + used, sizeof(body) - used, "%u|%u|%u|%s\n",
                         (unsigned)opts[i].id, (unsigned)opts[i].kind,
                         (unsigned)opts[i].value, opts[i].label);
        if (w < 0 || used + (size_t)w >= sizeof(body))
            break;
        used += (size_t)w;
    }
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    write(fd, body, used);
    close(fd);
    return 0;
}

int crisp_app_panel_clear(void)
{
    char path[48];
    snprintf(path, sizeof(path), "/tmp/panel.%d", (int)getpid());
    return unlink(path);
}

int crisp_app_panel_poll(uint16_t *opt_id_out, uint8_t *val_out)
{
    ipc_msg_t msg;
    while (ipc_recv(&msg, 0) == 0) {
        if (msg.type == CRISP_IPC_PANEL_OPT) {
            if (opt_id_out)
                *opt_id_out = (uint16_t)msg.a;
            if (val_out)
                *val_out = (uint8_t)msg.b;
            return 1;
        }
    }
    return 0;
}

int crisp_app_panel_read(uint16_t pid, char *app_out, int app_cap,
                         crisp_app_panel_opt_t *opts, int max)
{
    char path[48];
    FILE *fp;
    char line[64];
    int n = 0;

    if (!opts || max <= 0)
        return 0;
    if (app_out && app_cap > 0)
        app_out[0] = '\0';
    snprintf(path, sizeof(path), "/tmp/panel.%u", (unsigned)pid);
    fp = fopen(path, "r");
    if (!fp)
        return 0;
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (!len)
            continue;
        if (strncmp(line, "app=", 4) == 0) {
            if (app_out && app_cap > 0) {
                strncpy(app_out, line + 4, (size_t)(app_cap - 1));
                app_out[app_cap - 1] = '\0';
            }
            continue;
        }
        if (n >= max)
            break;
        {
            char *p1 = strchr(line, '|');
            char *p2 = p1 ? strchr(p1 + 1, '|') : 0;
            char *p3 = p2 ? strchr(p2 + 1, '|') : 0;
            if (!p1 || !p2 || !p3)
                continue;
            *p1 = *p2 = *p3 = '\0';
            opts[n].id = (uint16_t)atoi(line);
            opts[n].kind = (uint8_t)atoi(p1 + 1);
            opts[n].value = (uint8_t)atoi(p2 + 1);
            strncpy(opts[n].label, p3 + 1, sizeof(opts[n].label) - 1);
            opts[n].label[sizeof(opts[n].label) - 1] = '\0';
            n++;
        }
    }
    fclose(fp);
    return n;
}
