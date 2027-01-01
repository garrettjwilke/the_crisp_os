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
#include "crisp_disk.h"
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

int crisp_app_is_hidden(const char *name)
{
    if (!name)
        return 0;
    return strcmp(name, "crisp-desktop") == 0 || strcmp(name, "desktop") == 0;
}

static const struct {
    const char *bin;
    const char *title;
} g_app_titles[] = {
    { "crisp-desktop",     "Desktop"     },
    { "desktop",           "Desktop"     },
    { "crisp-files",       "Files"       },
    { "files",             "Files"       },
    { "crisp-terminal",    "Terminal"    },
    { "terminal",          "Terminal"    },
    { "crisp-text-edit",   "Editor"      },
    { "editor",            "Editor"      },
    { "crisp-settings",    "Settings"    },
    { "settings",          "Settings"    },
    { "crisp-monitor",     "Monitor"     },
    { "monitor",           "Monitor"     },
    { "crisp-disk",        "Disks"       },
    { "crisp-browser",     "Browser"     },
    { "crisp-book",        "Books"       },
    { "epubReader",        "Books"       },
    { "crisp-wiki",        "Wiki"        },
    { "crisp-wordle",      "Wordle"      },
    { "crisp-minesweeper", "Minesweeper" },
    { "crisp-picross",     "Picross"     },
    { "crisp-gui-lab",     "GUI Lab"     },
    { "crisp-share",       "File Share"  },
    { "crisp-ota",         "OTA Update"  },
    { "crisp-ssh",         "SSH"         },
};

void crisp_app_display_name(const char *name, char *out, size_t cap)
{
    unsigned i;
    size_t o = 0;
    const char *p;
    int word = 1;

    if (!out || cap == 0)
        return;
    out[0] = '\0';
    if (!name || !name[0])
        return;
    for (i = 0; i < sizeof(g_app_titles) / sizeof(g_app_titles[0]); i++) {
        if (strcmp(g_app_titles[i].bin, name) == 0) {
            strncpy(out, g_app_titles[i].title, cap - 1);
            out[cap - 1] = '\0';
            return;
        }
    }
    if (strncmp(name, "crisp-", 6) == 0)
        name += 6;
    for (p = name; *p && o + 1 < cap; p++) {
        char c = *p;
        if (c == '-' || c == '_') {
            if (o > 0 && out[o - 1] != ' ')
                out[o++] = ' ';
            word = 1;
            continue;
        }
        if (word && c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        out[o++] = c;
        word = 0;
    }
    out[o] = '\0';
    if (o == 0) {
        strncpy(out, name, cap - 1);
        out[cap - 1] = '\0';
    }
}

static void set_app_title(crisp_app_ent_t *e, const char *explicit_title)
{
    if (explicit_title && explicit_title[0]) {
        strncpy(e->title, explicit_title, CRISP_APP_TITLE - 1);
        e->title[CRISP_APP_TITLE - 1] = '\0';
    } else {
        crisp_app_display_name(e->name, e->title, sizeof(e->title));
    }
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
        if (strcmp(ent->d_name, "crisp-setup") == 0)
            continue;
        if (S_ISDIR(ent->d_mode))
            continue;
        snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
        if (!crisp_app_is_gui(path))
            continue;
        if (catalog_has(out, n, ent->d_name))
            continue;
        memset(&out[n], 0, sizeof(out[n]));
        strncpy(out[n].name, ent->d_name, CRISP_APP_NAME - 1);
        out[n].name[CRISP_APP_NAME - 1] = '\0';
        set_app_title(&out[n], NULL);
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
    return ui_app_icon(name);
}

static __attribute__((noinline)) int catalog_load_index(const char *idx_path, crisp_app_ent_t *out, int max, int n)
{
    FILE *fp = fopen(idx_path, "r");
    char line[128];
    int loaded = 0;

    if (!fp)
        return -1;
    while (n < max && fgets(line, sizeof(line), fp)) {
        char *p = line;
        char *sp, *path, *title, *end;
        size_t len;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#' || *p == '\0' || *p == '\n' || *p == '\r')
            continue;
        len = strlen(p);
        while (len > 0 && (p[len - 1] == '\n' || p[len - 1] == '\r'))
            p[--len] = '\0';
        sp = p;
        while (*sp && *sp != ' ' && *sp != '\t')
            sp++;
        if (!*sp)
            continue;
        *sp++ = '\0';
        if (strcmp(p, "crisp-setup") == 0)
            continue;
        if (catalog_has(out, n, p))
            continue;
        while (*sp == ' ' || *sp == '\t')
            sp++;
        if (!*sp)
            continue;
        path = sp;
        end = path;
        while (*end && *end != ' ' && *end != '\t')
            end++;
        title = end;
        if (*end) {
            *end++ = '\0';
            while (*end == ' ' || *end == '\t')
                end++;
            title = end;
        } else {
            title = NULL;
        }
        while (title && (*title == '\r' || *title == '\n'))
            *title = '\0';
        memset(&out[n], 0, sizeof(out[n]));
        strncpy(out[n].name, p, CRISP_APP_NAME - 1);
        out[n].name[CRISP_APP_NAME - 1] = '\0';
        set_app_title(&out[n], title);
        strncpy(out[n].path, path, CRISP_APP_PATH - 1);
        out[n].path[CRISP_APP_PATH - 1] = '\0';
        n++;
        loaded = 1;
    }
    fclose(fp);
    return loaded ? n : -1;
}

/* ---- Floppy app catalog ----
 * A floppy volume may contain /etc/floppy_apps lines:
 *   appname|/apps/bin/appname
 * or from the root /etc/floppy_apps:
 *   appname|Floppy Label|/apps/bin/appname
 * Entries discovered on an inserted floppy remain in the catalog after it is
 * ejected, with the floppy label recorded so the launcher can ask for it. */
#define KNOWN_MAX CRISP_APP_MAX
static crisp_app_ent_t g_known[KNOWN_MAX];
static int g_known_n;
static crisp_app_ent_t g_cache[CRISP_APP_MAX];
static int g_cache_n = -1;
static uint32_t g_cache_gen = 1;
static uint32_t g_cache_built;

static char *trim_ws(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t')
        s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'))
        e--;
    *e = '\0';
    return s;
}

static void floppy_label_path(char *out, size_t cap, const char *label)
{
    size_t n = 0;
    const char *p = label ? label : "";

    while (*p && n + 1 < cap) {
        char c = *p++;
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_')
            out[n++] = c;
    }
    if (n == 0 && cap > 1)
        out[n++] = 'd';
    out[n] = '\0';
}

static void known_add(const char *name, const char *label, const char *rel,
                      const char *title)
{
    crisp_app_ent_t *e = NULL;
    char slabel[CRISP_APP_FLOPPY];
    char path[CRISP_APP_PATH];
    int i;

    if (!name || !name[0] || !label || !label[0] || !rel || rel[0] != '/')
        return;
    if (strlen(name) >= CRISP_APP_NAME || strlen(label) >= CRISP_APP_FLOPPY)
        return;
    if (strcmp(name, "crisp-setup") == 0)
        return;
    floppy_label_path(slabel, sizeof(slabel), label);
    snprintf(path, sizeof(path), "/media/%s%s", slabel, rel);
    for (i = 0; i < g_known_n; i++) {
        if (strcmp(g_known[i].name, name) == 0) {
            e = &g_known[i];
            break;
        }
    }
    if (!e) {
        if (g_known_n >= KNOWN_MAX)
            return;
        e = &g_known[g_known_n++];
        memset(e, 0, sizeof(*e));
        strncpy(e->name, name, CRISP_APP_NAME - 1);
    }
    set_app_title(e, title);
    memset(e->floppy, 0, sizeof(e->floppy));
    strncpy(e->floppy, label, CRISP_APP_FLOPPY - 1);
    strncpy(e->path, path, CRISP_APP_PATH - 1);
    e->path[CRISP_APP_PATH - 1] = '\0';
}

static void manifest_line(char *line, const char *default_label)
{
    char *p = trim_ws(line);
    char *bar, *name, *label, *rel, *title = NULL;

    if (!p[0] || p[0] == '#')
        return;
    bar = strchr(p, '|');
    if (!bar)
        return;
    *bar++ = '\0';
    name = trim_ws(p);
    if (default_label) {
        char *bar2;
        label = (char *)default_label;
        bar2 = strchr(bar, '|');
        if (bar2) {
            *bar2++ = '\0';
            title = trim_ws(bar2);
        }
        rel = trim_ws(bar);
    } else {
        char *bar2 = strchr(bar, '|');
        char *bar3;
        if (!bar2)
            return;
        *bar2++ = '\0';
        label = trim_ws(bar);
        bar3 = strchr(bar2, '|');
        if (bar3) {
            *bar3++ = '\0';
            title = trim_ws(bar3);
        }
        rel = trim_ws(bar2);
    }
    known_add(name, label, rel, title);
}

static void manifest_read(const char *file_path, const char *default_label)
{
    FILE *fp = fopen(file_path, "r");
    char line[160];

    if (!fp)
        return;
    while (fgets(line, sizeof(line), fp))
        manifest_line(line, default_label);
    fclose(fp);
}

static void scan_floppy_manifest(const char *vol_path, const char *label)
{
    char path[192];

    if (!vol_path || !label || !label[0])
        return;
    snprintf(path, sizeof(path), "%s/etc/floppy_apps", vol_path);
    manifest_read(path, label);
}

static void scan_floppy_dir(const char *vol_path, const char *rel_dir,
                            const char *label)
{
    char dir[192];
    DIR *d;
    struct dirent *ent;

    if (!vol_path || !rel_dir || !label)
        return;
    snprintf(dir, sizeof(dir), "%s%s", vol_path, rel_dir);
    d = opendir(dir);
    if (!d)
        return;
    while ((ent = readdir(d)) != NULL) {
        char full[224], rel[CRISP_APP_PATH];
        if (ent->d_name[0] == '.' || S_ISDIR(ent->d_mode))
            continue;
        snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name);
        if (!crisp_app_is_gui(full))
            continue;
        snprintf(rel, sizeof(rel), "%s/%s", rel_dir, ent->d_name);
        known_add(ent->d_name, label, rel, NULL);
    }
    closedir(d);
}

static void catalog_scan_floppies(void)
{
    vol_info_t vols[16];
    int n, i;

    /* Root manifest declares optional floppies that are not inserted yet. */
    manifest_read("/etc/floppy_apps", NULL);

    n = vol_list(vols, 16);
    if (n < 0)
        n = 0;
    for (i = 0; i < n; i++) {
        const char *label;
        if (strncmp(vols[i].path, "/media/", 7) != 0)
            continue;
        label = vols[i].label[0] ? vols[i].label : vols[i].dev;
        scan_floppy_manifest(vols[i].path, label);
        scan_floppy_dir(vols[i].path, "/apps/bin", label);
        scan_floppy_dir(vols[i].path, "/bin", label);
    }
}

static void catalog_ensure(void)
{
    char local[512];
    int n, i;

    if (g_cache_n >= 0)
        return;
    memset(g_cache, 0, sizeof(g_cache));
    n = catalog_load_index("/etc/gui_apps", g_cache, CRISP_APP_MAX, 0);
    if (n < 0)
        n = catalog_add_dir("/bin", g_cache, CRISP_APP_MAX, 0);
    /* Live scan /apps/bin so persistent & drag-and-drop CRX1 apps appear automatically */
    n = catalog_add_dir("/apps/bin", g_cache, CRISP_APP_MAX, n);
    if (crisp_xdg_bin(local, sizeof(local)) == 0)
        n = catalog_add_dir(local, g_cache, CRISP_APP_MAX, n);

    catalog_scan_floppies();
    for (i = 0; i < g_known_n && n < CRISP_APP_MAX; i++) {
        if (catalog_has(g_cache, n, g_known[i].name))
            continue;
        g_cache[n++] = g_known[i];
    }
    catalog_sort(g_cache, n);
    g_cache_n = n;
    g_cache_built = g_cache_gen;
}

const crisp_app_ent_t *crisp_app_catalog(int *count)
{
    catalog_ensure();
    if (count)
        *count = g_cache_n;
    return g_cache;
}

uint32_t crisp_app_catalog_gen(void)
{
    return g_cache_gen;
}

uint32_t crisp_app_catalog_built(void)
{
    return g_cache_built;
}

int crisp_app_scan(crisp_app_ent_t *out, int max)
{
    int n, i;

    if (!out || max <= 0)
        return -1;
    catalog_ensure();
    n = g_cache_n < max ? g_cache_n : max;
    for (i = 0; i < n; i++)
        out[i] = g_cache[i];
    return n;
}

void crisp_app_catalog_invalidate(void)
{
    g_cache_n = -1;
    g_cache_gen++;
}

int crisp_app_find(const char *name, const char *path, crisp_app_ent_t *out)
{
    int i;

    catalog_ensure();
    for (i = 0; i < g_cache_n; i++) {
        if ((name && name[0] && strcmp(g_cache[i].name, name) == 0) ||
            (path && path[0] && strcmp(g_cache[i].path, path) == 0)) {
            if (out)
                *out = g_cache[i];
            return 0;
        }
    }
    return -1;
}

void crisp_desk_prefs_defaults(crisp_desk_prefs_t *p)
{
    if (!p)
        return;
    memset(p, 0, sizeof(*p));
    p->wallpaper = GFX_PAT_LTGRAY;
    p->dock_icon = CRISP_DOCK_ICON_32;
    p->dock_edit_side = 1;
    p->dock_apps_view = 1;
    p->dock_autohide = 0;
    p->dock_autohide_delay = 1;
    p->dock_hide_on_max = 1;
    p->title_side = 0;
    p->title_dbl = UI_DBLCLICK_SHADE;
    p->thin_title = 1;
    p->mouse_speed = 1;
    p->panel_corner = CRISP_PANEL_TL;
    p->panel_hotkey = '/';
    p->boot_desktop = 0;
    p->clock_24 = 0;
    p->date_fmt = CRISP_DATE_FMT_MON_DAY;
    strcpy(p->theme_name, "Compact");
    snprintf(p->desktop_pat, sizeof(p->desktop_pat), "%d", GFX_PAT_LTGRAY);
    snprintf(p->active_title_pat, sizeof(p->active_title_pat), "%d", GFX_PAT_WHITE);
    snprintf(p->inactive_title_pat, sizeof(p->inactive_title_pat), "%d", GFX_PAT_LTGRAY);
    snprintf(p->slim_title_pat, sizeof(p->slim_title_pat), "%d", GFX_PAT_LTGRAY);
    p->body_font[0] = '\0';
    p->header_font[0] = '\0';
    p->chrome_font[0] = '\0';
    p->saver_delay = 300;
    strcpy(p->saver_id, "checker");
    p->saver_param[0][0] = 5;
    p->saver_param[0][1] = 4;
    p->saver_param[1][0] = 16;
    p->saver_param[1][1] = 4;
    p->saver_param[2][0] = 4;
    p->saver_param[2][1] = 42;
    p->saver_param[3][0] = 64;
    p->saver_param[3][1] = 5;
}

static __attribute__((noinline)) int parse_int_key(const char *buf, const char *key, int fallback)
{
    char val[16];
    if (crisp_config_buf_get(buf, key, val, sizeof(val)) != 0 || !val[0])
        return fallback;
    return atoi(val);
}

static __attribute__((noinline)) void parse_pair_key(const char *buf, const char *key, int *a, int *b)
{
    char val[32];
    char *comma;
    if (!a || !b)
        return;
    if (crisp_config_buf_get(buf, key, val, sizeof(val)) != 0 || !val[0])
        return;
    comma = strchr(val, ',');
    if (!comma)
        return;
    *comma = '\0';
    *a = atoi(val);
    *b = atoi(comma + 1);
}

static __attribute__((noinline)) void parse_str_key(const char *buf, const char *key, char *dst, size_t cap)
{
    char val[64];
    if (!dst || cap == 0)
        return;
    if (crisp_config_buf_get(buf, key, val, sizeof(val)) != 0 || !val[0])
        return;
    strncpy(dst, val, cap - 1);
    dst[cap - 1] = '\0';
}

uint32_t crisp_pat_tile_bits(uint8_t size, uint32_t raw_bits)
{
    if (size == 8) {
        uint32_t b = raw_bits & 0xFFU;
        return (b << 24) | (b << 16) | (b << 8) | b;
    }
    if (size == 16) {
        uint32_t s = raw_bits & 0xFFFFU;
        return (s << 16) | s;
    }
    return raw_bits;
}

int crisp_pat_dir(char *out, size_t cap)
{
    if (!out || cap == 0)
        return -1;
    if (crisp_config_app_path("desktop", "patterns", out, cap) != 0)
        return -1;
    crisp_config_mkdirs(out);
    return 0;
}

int crisp_pat_list(char names[][CRISP_PAT_NAME_MAX], int max)
{
    char dir[128];
    DIR *dp;
    struct dirent *de;
    int n = 0;

    if (!names || max <= 0)
        return 0;
    if (crisp_pat_dir(dir, sizeof(dir)) != 0)
        return 0;
    dp = opendir(dir);
    if (!dp)
        return 0;
    while (n < max && (de = readdir(dp)) != 0) {
        size_t len;
        if (de->d_name[0] == '.')
            continue;
        len = strlen(de->d_name);
        if (len <= 4 || strcmp(de->d_name + len - 4, ".pat") != 0)
            continue;
        len -= 4;
        if (len >= CRISP_PAT_NAME_MAX)
            len = CRISP_PAT_NAME_MAX - 1;
        memcpy(names[n], de->d_name, len);
        names[n][len] = '\0';
        n++;
    }
    closedir(dp);
    return n;
}

static uint32_t parse_hex_u32(const char *s)
{
    uint32_t v = 0;
    while (*s) {
        char c = *s++;
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else break;
        v = (v << 4) | d;
    }
    return v;
}

int crisp_pat_load(const char *name, crisp_pat_t *out)
{
    char dir[128], path[168], line[48];
    FILE *fp;
    int size = 8;
    int row = 0;

    if (!name || !name[0] || !out)
        return -1;
    if (crisp_pat_dir(dir, sizeof(dir)) != 0)
        return -1;
    snprintf(path, sizeof(path), "%s/%s.pat", dir, name);
    fp = fopen(path, "r");
    if (!fp)
        return -1;
    memset(out, 0, sizeof(*out));
    strncpy(out->name, name, sizeof(out->name) - 1);
    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '\0' || *p == '\n' || *p == '\r' || *p == '#')
            continue;
        if (strncmp(p, "size=", 5) == 0) {
            size = atoi(p + 5);
            if (size != 8 && size != 16 && size != 32)
                size = 8;
            continue;
        }
        if (row < size && row < 32) {
            out->rows[row] = crisp_pat_tile_bits((uint8_t)size, parse_hex_u32(p));
            row++;
        }
    }
    fclose(fp);
    out->size = (uint8_t)size;
    out->pat.w = (uint8_t)size;
    out->pat.h = (uint8_t)size;
    out->pat.reserved = 0;
    out->pat.rows = out->rows;
    return 0;
}

int crisp_pat_save(const char *name, const crisp_pat_t *pat)
{
    char dir[128], path[168], body[512];
    int size, i, pos = 0;

    if (!name || !name[0] || !pat)
        return -1;
    size = pat->size;
    if (size != 8 && size != 16 && size != 32)
        size = 8;
    if (crisp_pat_dir(dir, sizeof(dir)) != 0)
        return -1;
    snprintf(path, sizeof(path), "%s/%s.pat", dir, name);
    pos += snprintf(body + pos, sizeof(body) - (size_t)pos, "size=%d\n", size);
    for (i = 0; i < size && pos < (int)sizeof(body) - 12; i++) {
        if (size == 8)
            pos += snprintf(body + pos, sizeof(body) - (size_t)pos, "%02X\n",
                            (unsigned)((pat->rows[i] >> 24) & 0xFFU));
        else if (size == 16)
            pos += snprintf(body + pos, sizeof(body) - (size_t)pos, "%04X\n",
                            (unsigned)((pat->rows[i] >> 16) & 0xFFFFU));
        else
            pos += snprintf(body + pos, sizeof(body) - (size_t)pos, "%08X\n",
                            (unsigned)pat->rows[i]);
    }
    return crisp_config_write(path, body);
}

void crisp_pat_parse_ref(const char *ref, char *base_out, size_t base_cap,
                         crisp_pat_xform_t *xf_out)
{
    const char *bar;
    size_t blen;

    if (xf_out)
        memset(xf_out, 0, sizeof(*xf_out));
    if (base_out && base_cap > 0)
        base_out[0] = '\0';
    if (!ref || !ref[0])
        return;

    bar = strchr(ref, '|');
    blen = bar ? (size_t)(bar - ref) : strlen(ref);
    if (base_out && base_cap > 0) {
        if (blen >= base_cap)
            blen = base_cap - 1;
        memcpy(base_out, ref, blen);
        base_out[blen] = '\0';
    }
    if (bar && xf_out) {
        const char *p = bar + 1;
        while (*p) {
            if (*p == 'h' || *p == 'H') {
                xf_out->hflip = 1;
                p++;
            } else if (*p == 'v' || *p == 'V') {
                xf_out->vflip = 1;
                p++;
            } else if (*p == 'r' || *p == 'R') {
                int deg = atoi(p + 1);
                if (deg == 90) xf_out->rot = 1;
                else if (deg == 180) xf_out->rot = 2;
                else if (deg == 270) xf_out->rot = 3;
                else xf_out->rot = 0;
                p++;
                while (*p >= '0' && *p <= '9')
                    p++;
            } else {
                p++;
            }
        }
    }
}

void crisp_pat_format_ref(const char *base, const crisp_pat_xform_t *xf,
                          char *out, size_t cap)
{
    char flags[16];
    int pos = 0;

    if (!out || cap == 0)
        return;
    if (!base)
        base = "3";
    if (!xf || (!xf->hflip && !xf->vflip && (xf->rot & 3) == 0)) {
        snprintf(out, cap, "%s", base);
        return;
    }
    if (xf->hflip)
        flags[pos++] = 'h';
    if (xf->vflip)
        flags[pos++] = 'v';
    if ((xf->rot & 3) == 1)
        pos += snprintf(flags + pos, sizeof(flags) - (size_t)pos, "r90");
    else if ((xf->rot & 3) == 2)
        pos += snprintf(flags + pos, sizeof(flags) - (size_t)pos, "r180");
    else if ((xf->rot & 3) == 3)
        pos += snprintf(flags + pos, sizeof(flags) - (size_t)pos, "r270");
    flags[pos] = '\0';
    snprintf(out, cap, "%s|%s", base, flags);
}

void crisp_pat_transform(crisp_pat_t *pat, const crisp_pat_xform_t *xf)
{
    uint32_t dst_raw[32];
    int n, x, y;
    uint8_t rot;

    if (!pat || !xf)
        return;
    rot = xf->rot & 3;
    if (!xf->hflip && !xf->vflip && rot == 0)
        return;
    n = (int)pat->size;
    if (n != 8 && n != 16 && n != 32)
        return;
    memset(dst_raw, 0, sizeof(dst_raw));
    for (y = 0; y < n; y++) {
        for (x = 0; x < n; x++) {
            int bit = (int)((pat->rows[y] >> (31 - x)) & 1U);
            int tx, ty, dx, dy;
            if (!bit)
                continue;
            tx = xf->hflip ? (n - 1 - x) : x;
            ty = xf->vflip ? (n - 1 - y) : y;
            if (rot == 1) {
                dx = n - 1 - ty;
                dy = tx;
            } else if (rot == 2) {
                dx = n - 1 - tx;
                dy = n - 1 - ty;
            } else if (rot == 3) {
                dx = ty;
                dy = n - 1 - tx;
            } else {
                dx = tx;
                dy = ty;
            }
            dst_raw[dy] |= (1U << (n - 1 - dx));
        }
    }
    for (y = 0; y < n; y++)
        pat->rows[y] = crisp_pat_tile_bits(pat->size, dst_raw[y]);
    pat->pat.w = pat->size;
    pat->pat.h = pat->size;
    pat->pat.reserved = 0;
    pat->pat.rows = pat->rows;
}

int crisp_pat_load_ref(const char *ref, uint16_t *builtin_id_out, crisp_pat_t *custom_out)
{
    char base[CRISP_PAT_REF_MAX];
    crisp_pat_xform_t xf;
    int id = GFX_PAT_LTGRAY;
    int has_xf;

    if (builtin_id_out)
        *builtin_id_out = GFX_PAT_LTGRAY;
    if (!ref || !ref[0])
        return 0;
    crisp_pat_parse_ref(ref, base, sizeof(base), &xf);
    has_xf = (xf.hflip || xf.vflip || (xf.rot & 3) != 0);

    if (strncmp(base, "custom:", 7) == 0 && base[7]) {
        if (custom_out && crisp_pat_load(base + 7, custom_out) == 0) {
            if (has_xf)
                crisp_pat_transform(custom_out, &xf);
            return 1;
        }
        return 0;
    }
    id = atoi(base);
    if (id < 0 || id >= GFX_PAT_COUNT)
        id = GFX_PAT_LTGRAY;
    if (builtin_id_out)
        *builtin_id_out = (uint16_t)id;
    if (has_xf && custom_out) {
        gfx_pattern_t bp;
        memset(custom_out, 0, sizeof(*custom_out));
        if (gfx_get_builtin_pat(id, &bp, custom_out->rows) == 0 &&
            (bp.h == 8 || bp.h == 16 || bp.h == 32)) {
            custom_out->size = bp.h;
            custom_out->pat.w = bp.w;
            custom_out->pat.h = bp.h;
            custom_out->pat.rows = custom_out->rows;
            crisp_pat_transform(custom_out, &xf);
            return 1;
        }
    }
    return 0;
}

static const crisp_theme_t g_builtin_themes[] = {
    { "Classic",    "3", "0", "3", "3", "Geneva 9", "Geneva 12", "Chicago 12", 0 },
    { "Dark Title", "3", "1", "4", "4", "Geneva 9", "Geneva 12", "Chicago 12", 0 },
    { "Light",      "0", "0", "0", "0", "Geneva 9", "Geneva 12", "Chicago 12", 0 },
    { "Diagonal",   "6", "5", "3", "3", "Geneva 9", "Geneva 12", "Chicago 12", 0 },
    { "Compact",    "3", "0", "3", "3", "Geneva 9", "Geneva 12", "Chicago 12", 1 }
};

int crisp_theme_dir(char *out, size_t cap)
{
    if (!out || cap == 0)
        return -1;
    if (crisp_config_app_path("desktop", "themes", out, cap) != 0)
        return -1;
    crisp_config_mkdirs(out);
    return 0;
}

int crisp_theme_list(char names[][CRISP_THEME_NAME_MAX], int max)
{
    char dir[128];
    DIR *dp;
    struct dirent *de;
    int n = 0, i;
    int nbi = (int)(sizeof(g_builtin_themes) / sizeof(g_builtin_themes[0]));

    if (!names || max <= 0)
        return 0;
    for (i = 0; i < nbi && n < max; i++) {
        strncpy(names[n], g_builtin_themes[i].name, CRISP_THEME_NAME_MAX - 1);
        names[n][CRISP_THEME_NAME_MAX - 1] = '\0';
        n++;
    }
    if (crisp_theme_dir(dir, sizeof(dir)) != 0)
        return n;
    dp = opendir(dir);
    if (!dp)
        return n;
    while (n < max && (de = readdir(dp)) != 0) {
        size_t len;
        char nm[CRISP_THEME_NAME_MAX];
        int dup = 0;
        if (de->d_name[0] == '.')
            continue;
        len = strlen(de->d_name);
        if (len <= 4 || strcmp(de->d_name + len - 4, ".thm") != 0)
            continue;
        len -= 4;
        if (len >= sizeof(nm))
            len = sizeof(nm) - 1;
        memcpy(nm, de->d_name, len);
        nm[len] = '\0';
        for (i = 0; i < n; i++) {
            if (strcmp(names[i], nm) == 0) {
                dup = 1;
                break;
            }
        }
        if (!dup) {
            strcpy(names[n], nm);
            n++;
        }
    }
    closedir(dp);
    return n;
}

int crisp_theme_load(const char *name, crisp_theme_t *out)
{
    char dir[128], path[168];
    int i;
    int nbi = (int)(sizeof(g_builtin_themes) / sizeof(g_builtin_themes[0]));

    if (!name || !name[0] || !out)
        return -1;
    *out = g_builtin_themes[0];
    strncpy(out->name, name, sizeof(out->name) - 1);
    out->name[sizeof(out->name) - 1] = '\0';

    if (crisp_theme_dir(dir, sizeof(dir)) == 0) {
        char buf[1024];
        snprintf(path, sizeof(path), "%s/%s.thm", dir, name);
        if (crisp_config_read_file(path, buf, sizeof(buf)) >= 0) {
            parse_str_key(buf, "desktop_pat", out->desktop_pat, sizeof(out->desktop_pat));
            parse_str_key(buf, "active_title_pat", out->active_title_pat, sizeof(out->active_title_pat));
            parse_str_key(buf, "inactive_title_pat", out->inactive_title_pat, sizeof(out->inactive_title_pat));
            parse_str_key(buf, "slim_title_pat", out->slim_title_pat, sizeof(out->slim_title_pat));
            parse_str_key(buf, "body_font", out->body_font, sizeof(out->body_font));
            parse_str_key(buf, "header_font", out->header_font, sizeof(out->header_font));
            parse_str_key(buf, "chrome_font", out->chrome_font, sizeof(out->chrome_font));
            out->thin_title = parse_int_key(buf, "thin_title", out->thin_title) ? 1 : 0;
            return 0;
        }
    }
    for (i = 0; i < nbi; i++) {
        if (strcmp(g_builtin_themes[i].name, name) == 0) {
            *out = g_builtin_themes[i];
            return 0;
        }
    }
    return -1;
}

int crisp_theme_save(const char *name, const crisp_theme_t *th)
{
    char dir[128], path[168], body[384];
    if (!name || !name[0] || !th)
        return -1;
    if (crisp_theme_dir(dir, sizeof(dir)) != 0)
        return -1;
    snprintf(path, sizeof(path), "%s/%s.thm", dir, name);
    snprintf(body, sizeof(body),
             "desktop_pat=%s\n"
             "active_title_pat=%s\n"
             "inactive_title_pat=%s\n"
             "slim_title_pat=%s\n"
             "body_font=%s\n"
             "header_font=%s\n"
             "chrome_font=%s\n"
             "thin_title=%d\n",
             th->desktop_pat, th->active_title_pat,
             th->inactive_title_pat, th->slim_title_pat,
             th->body_font, th->header_font, th->chrome_font,
             th->thin_title ? 1 : 0);
    return crisp_config_write(path, body);
}

void crisp_theme_to_prefs(const crisp_theme_t *th, crisp_desk_prefs_t *p)
{
    uint16_t bid = GFX_PAT_LTGRAY;
    if (!th || !p)
        return;
    strncpy(p->theme_name, th->name, sizeof(p->theme_name) - 1);
    p->theme_name[sizeof(p->theme_name) - 1] = '\0';
    strncpy(p->desktop_pat, th->desktop_pat, sizeof(p->desktop_pat) - 1);
    p->desktop_pat[sizeof(p->desktop_pat) - 1] = '\0';
    strncpy(p->active_title_pat, th->active_title_pat, sizeof(p->active_title_pat) - 1);
    p->active_title_pat[sizeof(p->active_title_pat) - 1] = '\0';
    strncpy(p->inactive_title_pat, th->inactive_title_pat, sizeof(p->inactive_title_pat) - 1);
    p->inactive_title_pat[sizeof(p->inactive_title_pat) - 1] = '\0';
    strncpy(p->slim_title_pat, th->slim_title_pat, sizeof(p->slim_title_pat) - 1);
    p->slim_title_pat[sizeof(p->slim_title_pat) - 1] = '\0';
    strncpy(p->body_font, th->body_font, sizeof(p->body_font) - 1);
    p->body_font[sizeof(p->body_font) - 1] = '\0';
    strncpy(p->header_font, th->header_font, sizeof(p->header_font) - 1);
    p->header_font[sizeof(p->header_font) - 1] = '\0';
    strncpy(p->chrome_font, th->chrome_font, sizeof(p->chrome_font) - 1);
    p->chrome_font[sizeof(p->chrome_font) - 1] = '\0';
    p->thin_title = th->thin_title ? 1 : 0;
    if (crisp_pat_load_ref(th->desktop_pat, &bid, 0) == 0)
        p->wallpaper = (int)bid;
}

void crisp_theme_from_prefs(const crisp_desk_prefs_t *p, crisp_theme_t *th)
{
    if (!p || !th)
        return;
    memset(th, 0, sizeof(*th));
    strncpy(th->name, p->theme_name, sizeof(th->name) - 1);
    strncpy(th->desktop_pat, p->desktop_pat, sizeof(th->desktop_pat) - 1);
    strncpy(th->active_title_pat, p->active_title_pat, sizeof(th->active_title_pat) - 1);
    strncpy(th->inactive_title_pat, p->inactive_title_pat, sizeof(th->inactive_title_pat) - 1);
    strncpy(th->slim_title_pat, p->slim_title_pat, sizeof(th->slim_title_pat) - 1);
    strncpy(th->body_font, p->body_font, sizeof(th->body_font) - 1);
    strncpy(th->header_font, p->header_font, sizeof(th->header_font) - 1);
    strncpy(th->chrome_font, p->chrome_font, sizeof(th->chrome_font) - 1);
    th->thin_title = p->thin_title ? 1 : 0;
}

int crisp_desk_prefs_load(crisp_desk_prefs_t *p)
{
    char path[512];
    char buf[2048];

    if (!p)
        return -1;
    crisp_desk_prefs_defaults(p);
    if (crisp_config_app_path("desktop", "prefs", path, sizeof(path)) != 0)
        return -1;
    if (crisp_config_read_file(path, buf, sizeof(buf)) < 0)
        buf[0] = '\0';
    p->wallpaper = parse_int_key(buf, "wallpaper", p->wallpaper);
    p->dock_icon = parse_int_key(buf, "dock_icon", p->dock_icon);
    if (p->dock_icon != CRISP_DOCK_ICON_16)
        p->dock_icon = CRISP_DOCK_ICON_32;
    p->dock_edit_side = parse_int_key(buf, "dock_edit_side", p->dock_edit_side) ? 1 : 0;
    p->dock_apps_view = parse_int_key(buf, "dock_apps_view", p->dock_apps_view) ? 1 : 0;
    p->dock_autohide = parse_int_key(buf, "dock_autohide", p->dock_autohide) ? 1 : 0;
    p->dock_autohide_delay = parse_int_key(buf, "dock_autohide_delay", p->dock_autohide_delay);
    if (p->dock_autohide_delay < 0)
        p->dock_autohide_delay = 0;
    if (p->dock_autohide_delay > 2)
        p->dock_autohide_delay = 2;
    p->dock_hide_on_max = parse_int_key(buf, "dock_hide_on_max", p->dock_hide_on_max) ? 1 : 0;
    p->title_side = parse_int_key(buf, "title_side", p->title_side) ? 1 : 0;
    p->title_dbl = parse_int_key(buf, "title_dbl", p->title_dbl);
    p->thin_title = parse_int_key(buf, "thin_title", p->thin_title) ? 1 : 0;
    p->mouse_speed = parse_int_key(buf, "mouse_speed", p->mouse_speed);
    if (p->mouse_speed < 0)
        p->mouse_speed = 0;
    if (p->mouse_speed > 3)
        p->mouse_speed = 3;
    if (p->wallpaper < 0 || p->wallpaper >= GFX_PAT_COUNT)
        p->wallpaper = GFX_PAT_LTGRAY;
    snprintf(p->desktop_pat, sizeof(p->desktop_pat), "%d", p->wallpaper);
    p->panel_corner = parse_int_key(buf, "panel_corner", p->panel_corner);
    if (p->panel_corner < CRISP_PANEL_TL || p->panel_corner > CRISP_PANEL_BR)
        p->panel_corner = CRISP_PANEL_TL;
    p->panel_hotkey = parse_int_key(buf, "panel_hotkey", p->panel_hotkey);
    if (p->panel_hotkey < 0 || p->panel_hotkey > 126)
        p->panel_hotkey = '/';
    p->boot_desktop = parse_int_key(buf, "boot_desktop", p->boot_desktop) ? 1 : 0;
    p->clock_24 = parse_int_key(buf, "clock_24", p->clock_24) ? 1 : 0;
    p->date_fmt = parse_int_key(buf, "date_fmt", p->date_fmt);
    if (p->date_fmt < 0 || p->date_fmt > CRISP_DATE_FMT_MAX)
        p->date_fmt = CRISP_DATE_FMT_MON_DAY;
    parse_str_key(buf, "theme_name", p->theme_name, sizeof(p->theme_name));
    parse_str_key(buf, "desktop_pat", p->desktop_pat, sizeof(p->desktop_pat));
    parse_str_key(buf, "active_title_pat", p->active_title_pat, sizeof(p->active_title_pat));
    parse_str_key(buf, "inactive_title_pat", p->inactive_title_pat, sizeof(p->inactive_title_pat));
    parse_str_key(buf, "slim_title_pat", p->slim_title_pat, sizeof(p->slim_title_pat));
    parse_str_key(buf, "body_font", p->body_font, sizeof(p->body_font));
    parse_str_key(buf, "header_font", p->header_font, sizeof(p->header_font));
    parse_str_key(buf, "chrome_font", p->chrome_font, sizeof(p->chrome_font));
    p->saver_delay = parse_int_key(buf, "saver_delay", p->saver_delay);
    if (p->saver_delay < 0)
        p->saver_delay = 0;
    if (p->saver_delay > 86400)
        p->saver_delay = 86400;
    parse_str_key(buf, "saver_id", p->saver_id, sizeof(p->saver_id));
    if (!p->saver_id[0])
        strcpy(p->saver_id, "checker");
    parse_pair_key(buf, "saver_checker", &p->saver_param[0][0], &p->saver_param[0][1]);
    parse_pair_key(buf, "saver_bars", &p->saver_param[1][0], &p->saver_param[1][1]);
    parse_pair_key(buf, "saver_ball", &p->saver_param[2][0], &p->saver_param[2][1]);
    parse_pair_key(buf, "saver_stars", &p->saver_param[3][0], &p->saver_param[3][1]);
    return 0;
}

int crisp_desk_prefs_save(const crisp_desk_prefs_t *p)
{
    char path[512];
    char body[1408];

    if (!p)
        return -1;
    if (crisp_config_app_path("desktop", "prefs", path, sizeof(path)) != 0)
        return -1;
    snprintf(body, sizeof(body),
             "wallpaper=%d\n"
             "dock_icon=%d\n"
             "dock_edit_side=%d\n"
             "dock_apps_view=%d\n"
             "dock_autohide=%d\n"
             "dock_autohide_delay=%d\n"
             "dock_hide_on_max=%d\n"
             "title_side=%d\n"
             "title_dbl=%d\n"
             "thin_title=%d\n"
             "mouse_speed=%d\n"
             "panel_corner=%d\n"
             "panel_hotkey=%d\n"
             "boot_desktop=%d\n"
             "clock_24=%d\n"
             "date_fmt=%d\n"
             "theme_name=%s\n"
             "desktop_pat=%s\n"
             "active_title_pat=%s\n"
             "inactive_title_pat=%s\n"
             "slim_title_pat=%s\n"
             "body_font=%s\n"
             "header_font=%s\n"
             "chrome_font=%s\n"
             "saver_delay=%d\n"
             "saver_id=%s\n"
             "saver_checker=%d,%d\n"
             "saver_bars=%d,%d\n"
             "saver_ball=%d,%d\n"
             "saver_stars=%d,%d\n",
             p->wallpaper, p->dock_icon, p->dock_edit_side, p->dock_apps_view,
             p->dock_autohide, p->dock_autohide_delay, p->dock_hide_on_max,
             p->title_side, p->title_dbl, p->thin_title, p->mouse_speed,
             p->panel_corner, p->panel_hotkey,
             p->boot_desktop,
             p->clock_24, p->date_fmt,
             p->theme_name, p->desktop_pat, p->active_title_pat,
             p->inactive_title_pat, p->slim_title_pat,
             p->body_font, p->header_font, p->chrome_font,
             p->saver_delay, p->saver_id,
             p->saver_param[0][0], p->saver_param[0][1],
             p->saver_param[1][0], p->saver_param[1][1],
             p->saver_param[2][0], p->saver_param[2][1],
             p->saver_param[3][0], p->saver_param[3][1]);
    return crisp_config_write(path, body);
}

void crisp_desk_format_clock(char *out, size_t cap, const struct tm *tm,
                             const crisp_desk_prefs_t *p)
{
    char tbuf[16];
    char dbuf[20];
    int hour12;
    int fmt;

    if (!out || cap == 0)
        return;
    out[0] = '\0';
    if (!tm) {
        strncpy(out, "--:--", cap - 1);
        out[cap - 1] = '\0';
        return;
    }
    if (p && p->clock_24) {
        strftime(tbuf, sizeof(tbuf), "%H:%M", tm);
    } else {
        hour12 = tm->tm_hour % 12;
        if (hour12 == 0)
            hour12 = 12;
        snprintf(tbuf, sizeof(tbuf), "%d:%02d %s",
                 hour12, tm->tm_min, tm->tm_hour < 12 ? "AM" : "PM");
    }
    fmt = p ? p->date_fmt : CRISP_DATE_FMT_MON_DAY;
    switch (fmt) {
    case CRISP_DATE_FMT_DAY_MON:
        strftime(dbuf, sizeof(dbuf), "%d %b", tm);
        break;
    case CRISP_DATE_FMT_MD:
        strftime(dbuf, sizeof(dbuf), "%m/%d", tm);
        break;
    case CRISP_DATE_FMT_DM:
        strftime(dbuf, sizeof(dbuf), "%d/%m", tm);
        break;
    case CRISP_DATE_FMT_ISO:
        strftime(dbuf, sizeof(dbuf), "%Y-%m-%d", tm);
        break;
    default:
        strftime(dbuf, sizeof(dbuf), "%b %d", tm);
        break;
    }
    snprintf(out, cap, "%s  %s", tbuf, dbuf);
}

static int resolve_font_id(const char *name, int fallback)
{
    int id;
    if (!name || !name[0])
        return fallback;
    id = gfx_font_find(name);
    return id >= 0 ? id : fallback;
}

int crisp_desk_prefs_apply(const crisp_desk_prefs_t *p)
{
    ui_theme_pats_t pats;
    ui_theme_fonts_t fonts;
    crisp_pat_t dp, ap, ip, sp;

    if (!p)
        return -1;
    memset(&pats, 0, sizeof(pats));
    if (crisp_pat_load_ref(p->desktop_pat, &pats.desktop_pat, &dp))
        pats.desktop_custom = &dp.pat;
    if (crisp_pat_load_ref(p->active_title_pat, &pats.active_title_pat, &ap))
        pats.active_title_custom = &ap.pat;
    if (crisp_pat_load_ref(p->inactive_title_pat, &pats.inactive_title_pat, &ip))
        pats.inactive_title_custom = &ip.pat;
    if (crisp_pat_load_ref(p->slim_title_pat, &pats.slim_title_pat, &sp))
        pats.slim_title_custom = &sp.pat;
    ui_set_theme_pats(&pats);

    fonts.body_font = (int16_t)resolve_font_id(p->body_font, UI_FONT_BODY);
    fonts.header_font = (int16_t)resolve_font_id(p->header_font, UI_FONT_HEADER);
    fonts.chrome_font = (int16_t)resolve_font_id(p->chrome_font, UI_FONT_CHROME);
    fonts.mono_font = UI_FONT_MONO;
    ui_set_theme_fonts(&fonts);

    ui_set_title_btn_side(p->title_side);
    ui_set_title_dblclick(p->title_dbl);
    ui_set_thin_title(p->thin_title);
    ui_set_dock_hide_on_max(p->dock_hide_on_max);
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
    char body[1024];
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

int crisp_folder_sort_get(const char *folder_path)
{
    char cfg[128], val[16];
    size_t len;

    if (!folder_path || !folder_path[0])
        return 0;
    if (crisp_config_app_path("desktop", "folder_sorts", cfg, sizeof(cfg)) == 0 &&
        crisp_config_get(cfg, folder_path, val, sizeof(val)) == 0 && val[0]) {
        return atoi(val) ? 1 : 0;
    }
    len = strlen(folder_path);
    if (len >= 10 && strcmp(folder_path + len - 10, "/Downloads") == 0)
        return 1;
    return 0;
}

int crisp_folder_sort_set(const char *folder_path, int recent)
{
    char cfg[128];
    if (!folder_path || !folder_path[0])
        return -1;
    if (crisp_config_app_path("desktop", "folder_sorts", cfg, sizeof(cfg)) != 0)
        return -1;
    return crisp_config_set(cfg, folder_path, recent ? "1" : "0");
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

static uint32_t g_uses_gen = 1;

uint32_t crisp_launch_uses_gen(void)
{
    return g_uses_gen;
}

int crisp_launch_uses_save(char names[][CRISP_APP_NAME], const uint16_t *counts, int n)
{
    char path[512];
    char body[1024];
    size_t used = 0;
    int i;

    if (!names || !counts || n < 0)
        return -1;
    g_uses_gen++;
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
    { "theme",         "Theme",               CRISP_POPT_CHOICE },
    { "dock_autohide", "Dock auto-hide",      CRISP_POPT_TOGGLE },
    { "title_side",    "Title buttons right", CRISP_POPT_TOGGLE },
    { "title_dbl",     "Title double-click",  CRISP_POPT_CHOICE },
    { "sound_beep",    "Test alert beep",     CRISP_POPT_ACTION }
};

static int panel_catalog_has(const char *id)
{
    int i;
    int n = (int)(sizeof(g_panel_catalog) / sizeof(g_panel_catalog[0]));
    if (!id || !id[0])
        return 0;
    for (i = 0; i < n; i++) {
        if (strcmp(g_panel_catalog[i].id, id) == 0)
            return 1;
    }
    return 0;
}

int crisp_panel_settings_catalog(const crisp_panel_setting_t **out)
{
    if (out)
        *out = g_panel_catalog;
    return (int)(sizeof(g_panel_catalog) / sizeof(g_panel_catalog[0]));
}

int crisp_panel_pins_load(char ids[][CRISP_PANEL_ID_MAX], int max)
{
    static const char *const defaults[] = {
        "dock_autohide", "theme"
    };
    char path[512];
    FILE *fp;
    char line[48];
    int n = 0;
    int saw = 0;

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
                saw = 1;
                if (!panel_catalog_has(p))
                    continue;
                strncpy(ids[n], p, CRISP_PANEL_ID_MAX - 1);
                ids[n][CRISP_PANEL_ID_MAX - 1] = '\0';
                n++;
            }
            fclose(fp);
            if (n > 0 || !saw)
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
