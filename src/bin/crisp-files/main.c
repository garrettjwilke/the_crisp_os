/*
 * /bin/files — Finder-like file manager for the crisp desktop
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_xdg.h>
#include <crisp_config.h>
#include <crisp_desktop.h>
#include <crisp_help.h>
#include <gen_icons.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include <crisp_disk.h>

#define FILES_MAX 128
#define FILES_MAX_WINS 4
#define PATH_MAX_F 512
#define SB_W 14

enum { PL_HOME = 0, PL_ROOT, PL_VOL0, PL_MAX = 16 };

static ui_sidebar_item_t g_places[PL_MAX];
static char g_place_label[PL_MAX][32];
static char g_place_path[PL_MAX][PATH_MAX_F];
static int g_place_n;
static int g_place_trash;

typedef struct {
    char name[256];
    char icon_label[32];
    const gfx_icon_set_t *icon;
    uint16_t mode;
    uint32_t size;
    uint32_t mtime;
} file_ent_t;

enum {
    FCOL_NAME = 0,
    FCOL_TYPE = 1,
    FCOL_SIZE = 2,
    FCOL_DATE = 3,
    FCOL_COUNT = 4
};

#define FCOL_BIT_NAME (1U << FCOL_NAME)
#define FCOL_BIT_TYPE (1U << FCOL_TYPE)
#define FCOL_BIT_SIZE (1U << FCOL_SIZE)
#define FCOL_BIT_DATE (1U << FCOL_DATE)
#define FCOL_MASK_ALL (FCOL_BIT_NAME | FCOL_BIT_TYPE | FCOL_BIT_SIZE | FCOL_BIT_DATE)

typedef struct {
    int used;
    int win;
    int menus_init;
    ui_sidebar_t sb;
    file_ent_t ents[FILES_MAX];
    int nents;
    int sel;
    uint8_t sel_map[FILES_MAX];
    int top;
    int icon_view;
    int sort_col;
    int sort_desc;
    uint8_t col_mask;
    int16_t col_w[FCOL_COUNT];
    ui_table_t table;
    const char *tbl_headers[UI_TABLE_COLS_MAX];
    uint8_t tbl_col_ids[UI_TABLE_COLS_MAX];
    const char *tbl_cells[FILES_MAX * UI_TABLE_COLS_MAX];
    char tbl_name[FILES_MAX][64];
    char tbl_type[FILES_MAX][12];
    char tbl_size[FILES_MAX][16];
    char tbl_date[FILES_MAX][16];
    int last_table_w;
    char cwd[PATH_MAX_F];
    int up_pressed;
    int marquee;
    int marquee_moved;
    int16_t marquee_x0;
    int16_t marquee_y0;
    uint8_t marquee_base[FILES_MAX];
    int drag_idx;
    int16_t drag_x0;
    int16_t drag_y0;
    int sb_drag;
    int16_t sb_drag_x0;
    int16_t sb_drag_y0;
    ui_scrollbar_t list_sb;
    ui_scroll_view_t list_view;
    ui_breadcrumb_t bc;
    const char *bc_parts[UI_CRUMB_MAX];
    char bc_store[UI_CRUMB_MAX][256];
    char bc_paths[UI_CRUMB_MAX][PATH_MAX_F];
    int truncated;
} files_win_t;

static files_win_t *g_fwins[FILES_MAX_WINS];
static files_win_t *W;
static ui_metrics_t g_m;
static char g_clip[1024];
static int g_clip_cut;
static int g_reload_quiet;
static int g_pref_icon_view = 1;
static int g_pref_sort_col = FCOL_NAME;
static int g_pref_sort_desc = 0;
static uint8_t g_pref_col_mask = FCOL_MASK_ALL;
static int16_t g_pref_col_w[FCOL_COUNT] = { 160, 64, 56, 72 };
static int g_pref_save_valid;
static int g_pref_save_icon_view;
static int g_pref_save_sort_col;
static int g_pref_save_sort_desc;
static uint8_t g_pref_save_col_mask;
static int16_t g_pref_save_col_w[FCOL_COUNT];

#define g_win (W->win)
#define g_menus_init (W->menus_init)
#define g_sb (W->sb)
#define g_ents (W->ents)
#define g_nents (W->nents)
#define g_sel (W->sel)
#define g_sel_map (W->sel_map)
#define g_top (W->top)
#define g_icon_view (W->icon_view)
#define g_sort_col (W->sort_col)
#define g_sort_desc (W->sort_desc)
#define g_col_mask (W->col_mask)
#define g_col_w (W->col_w)
#define g_table (W->table)
#define g_tbl_headers (W->tbl_headers)
#define g_tbl_col_ids (W->tbl_col_ids)
#define g_tbl_cells (W->tbl_cells)
#define g_tbl_name (W->tbl_name)
#define g_tbl_type (W->tbl_type)
#define g_tbl_size (W->tbl_size)
#define g_tbl_date (W->tbl_date)
#define g_last_table_w (W->last_table_w)
#define g_cwd (W->cwd)
#define g_up_pressed (W->up_pressed)
#define g_marquee (W->marquee)
#define g_marquee_moved (W->marquee_moved)
#define g_marquee_x0 (W->marquee_x0)
#define g_marquee_y0 (W->marquee_y0)
#define g_marquee_base (W->marquee_base)
#define g_drag_idx (W->drag_idx)
#define g_drag_x0 (W->drag_x0)
#define g_drag_y0 (W->drag_y0)
#define g_sb_drag (W->sb_drag)
#define g_sb_drag_x0 (W->sb_drag_x0)
#define g_sb_drag_y0 (W->sb_drag_y0)
#define g_list_sb (W->list_sb)
#define g_bc (W->bc)
#define g_bc_parts (W->bc_parts)
#define g_bc_store (W->bc_store)
#define g_bc_paths (W->bc_paths)

static void sync_sidebar(void);
static void load_dir(void);
static int hit_entry(const gfx_rect_t *list, int x, int y);
static int files_open_window(const char *path, int cascade);
static files_win_t *files_find_win(uint16_t win_id);
static int files_win_count(void);
static void files_close_win(files_win_t *fw);
static void files_draw_all(void);
static void files_reload_all(void);
static void files_begin_drag(int idx);
static void files_show_props(void);
static void files_eject_selected_vol(void);
static void apply_open_arg(const char *arg);
static void go_place(int idx);
static void refresh_menus(void);
static void publish_panel_opts(void);
static void draw(void);
static void files_list_paint(void *ctx, const gfx_rect_t *clip, int32_t pos);
static void files_list_chrome(void *ctx, int preview);
static void files_list_redraw(void *ctx);

enum {
    CMD_OPEN = 1,
    CMD_UP,
    CMD_CLOSE,
    CMD_CUT,
    CMD_COPY,
    CMD_PASTE,
    CMD_TRASH,
    CMD_RENAME,
    CMD_PUTBACK,
    CMD_EMPTY,
    CMD_SELECT_ALL,
    CMD_VIEW_ICONS,
    CMD_VIEW_LIST,
    CMD_VIEW_HIDDEN,
    CMD_SETTINGS,
    CMD_NEW_WIN,
    CMD_NEW_FOLDER,
    CMD_PROPS,
    CMD_EJECT,
    CMD_COL_NAME,
    CMD_COL_TYPE,
    CMD_COL_SIZE,
    CMD_COL_DATE
};

static ui_menu_item_t g_file_items[] = {
    { CMD_NEW_WIN, 0, "New Window", 'n', UI_MOD_CMD, 0, 0 },
    { CMD_NEW_FOLDER, 0, "New Folder", 0, 0, 0, 0 },
    { CMD_OPEN,  0, "Open",  0, 0, 0, 0 },
    { CMD_UP,    0, "Up",    0, 0, 0, 0 },
    { CMD_RENAME, 0, "Rename", 0, 0, 0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_CLOSE, 0, "Close", 'w', UI_MOD_CMD, 0, 0 }
};

static ui_menu_item_t g_edit_items[] = {
    { CMD_CUT,   0, "Cut",   'x', UI_MOD_CMD, 0, 0 },
    { CMD_COPY,  0, "Copy",  'c', UI_MOD_CMD, 0, 0 },
    { CMD_PASTE, 0, "Paste", 'v', UI_MOD_CMD, 0, 0 },
    { CMD_SELECT_ALL, 0, "Select All", 'a', UI_MOD_CMD, 0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_TRASH, 0, "Move to Trash", 0, 0, 0, 0 },
    { CMD_PUTBACK, 0, "Put Back", 0, 0, 0, 0 },
    { CMD_EMPTY, 0, "Empty Trash", 0, 0, 0, 0 }
};

static ui_menu_item_t g_view_items[] = {
    { CMD_VIEW_ICONS, UI_MI_CHECKED, "as Icons", 0, 0, 0, 0 },
    { CMD_VIEW_LIST,  0, "as List",  0, 0, 0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_VIEW_HIDDEN, 0, "Show Hidden Files", 0, 0, 0, 0 }
};

static ui_menu_t g_menus[] = {
    { "File", g_file_items, 7 },
    { "Edit", g_edit_items, 8 },
    { "View", g_view_items, 4 }
};

static ui_menu_item_t g_ctx_file[] = {
    { CMD_OPEN, 0, "Open", 0, 0, 0, 0 },
    { CMD_COPY, 0, "Copy", 0, 0, 0, 0 },
    { CMD_CUT, 0, "Cut", 0, 0, 0, 0 },
    { CMD_RENAME, 0, "Rename", 0, 0, 0, 0 },
    { CMD_TRASH, 0, "Move to Trash", 0, 0, 0, 0 },
    { CMD_PUTBACK, 0, "Put Back", 0, 0, 0, 0 },
    { CMD_PROPS, 0, "Properties", 0, 0, 0, 0 }
};

static ui_menu_item_t g_ctx_empty[] = {
    { CMD_NEW_FOLDER, 0, "New Folder", 0, 0, 0, 0 },
    { CMD_PASTE, 0, "Paste", 0, 0, 0, 0 },
    { CMD_SELECT_ALL, 0, "Select All", 0, 0, 0, 0 },
    { CMD_PROPS, 0, "Properties", 0, 0, 0, 0 }
};

static ui_menu_item_t g_ctx_vol[] = {
    { CMD_OPEN, 0, "Open", 0, 0, 0, 0 },
    { CMD_EJECT, 0, "Eject", 0, 0, 0, 0 },
    { CMD_PROPS, 0, "Properties", 0, 0, 0, 0 }
};

static ui_menu_item_t g_ctx_cols[] = {
    { CMD_COL_NAME, UI_MI_CHECKED | UI_MI_DISABLED, "Name", 0, 0, 0, 0 },
    { CMD_COL_TYPE, 0, "Type", 0, 0, 0, 0 },
    { CMD_COL_SIZE, 0, "Size", 0, 0, 0, 0 },
    { CMD_COL_DATE, 0, "Date", 0, 0, 0, 0 }
};

static void trash_dir(char *out, size_t cap)
{
    char data[512];
    crisp_xdg_data(data, sizeof(data));
    snprintf(out, cap, "%s/Trash", data);
}

static void trash_files_dir(char *out, size_t cap)
{
    char t[PATH_MAX_F];
    trash_dir(t, sizeof(t));
    snprintf(out, cap, "%s/files", t);
}

static void trash_info_dir(char *out, size_t cap)
{
    char t[PATH_MAX_F];
    trash_dir(t, sizeof(t));
    snprintf(out, cap, "%s/info", t);
}

static void ensure_trash(void)
{
    char home[512], local[512], data[512], t[PATH_MAX_F], f[PATH_MAX_F], inf[PATH_MAX_F];
    crisp_xdg_home(home, sizeof(home));
    snprintf(local, sizeof(local), "%s/.local", home);
    crisp_xdg_data(data, sizeof(data));
    trash_dir(t, sizeof(t));
    trash_files_dir(f, sizeof(f));
    trash_info_dir(inf, sizeof(inf));
    mkdir(local, 0755);
    mkdir(data, 0755);
    mkdir(t, 0755);
    mkdir(f, 0755);
    mkdir(inf, 0755);
}

static int in_trash(void)
{
    char trash[PATH_MAX_F];
    trash_files_dir(trash, sizeof(trash));
    return strcmp(g_cwd, trash) == 0;
}

static int is_dir_mode(uint16_t mode)
{
    return S_ISDIR(mode);
}

static void fit_icon_label(char *out, size_t cap, const char *name, int max_w);

static void files_prefs_load(void)
{
    char path[128], fb_path[160], val[32];
    struct stat st;

    g_pref_icon_view = 1;
    g_pref_sort_col = FCOL_NAME;
    g_pref_sort_desc = 0;
    g_pref_col_mask = FCOL_MASK_ALL;
    g_pref_col_w[FCOL_NAME] = 160;
    g_pref_col_w[FCOL_TYPE] = 64;
    g_pref_col_w[FCOL_SIZE] = 56;
    g_pref_col_w[FCOL_DATE] = 72;

    if (crisp_config_app_path("files", "filebrowser", fb_path, sizeof(fb_path)) == 0 &&
        stat(fb_path, &st) == 0) {
        ui_file_browser_prefs_t fb;
        if (ui_file_browser_prefs_load("files", &fb) == 0) {
            g_pref_icon_view = fb.icon_view ? 1 : 0;
            if (fb.sort_col >= FCOL_NAME && fb.sort_col < FCOL_COUNT)
                g_pref_sort_col = fb.sort_col;
            g_pref_sort_desc = fb.sort_desc ? 1 : 0;
            g_pref_col_mask = (uint8_t)((fb.col_mask & FCOL_MASK_ALL) | FCOL_BIT_NAME);
            memcpy(g_pref_col_w, fb.col_w, sizeof(g_pref_col_w));
            if (!(g_pref_col_mask & (uint8_t)(1U << g_pref_sort_col))) {
                g_pref_sort_col = FCOL_NAME;
                g_pref_sort_desc = 0;
            }
            return;
        }
    }

    if (crisp_config_app_path("files", "prefs", path, sizeof(path)) != 0)
        return;
    {
        char buf[1024];
        if (crisp_config_read_file(path, buf, sizeof(buf)) < 0)
            return;
        if (crisp_config_buf_get(buf, "view", val, sizeof(val)) == 0 && val[0])
            g_pref_icon_view = atoi(val) ? 1 : 0;
        if (crisp_config_buf_get(buf, "sort_col", val, sizeof(val)) == 0 && val[0]) {
            int c = atoi(val);
            if (c >= FCOL_NAME && c < FCOL_COUNT)
                g_pref_sort_col = c;
        }
        if (crisp_config_buf_get(buf, "sort_desc", val, sizeof(val)) == 0 && val[0])
            g_pref_sort_desc = atoi(val) ? 1 : 0;
        if (crisp_config_buf_get(buf, "cols", val, sizeof(val)) == 0 && val[0]) {
            int m = atoi(val);
            g_pref_col_mask = (uint8_t)((m & FCOL_MASK_ALL) | FCOL_BIT_NAME);
        }
        if (crisp_config_buf_get(buf, "colw_name", val, sizeof(val)) == 0 && val[0])
            g_pref_col_w[FCOL_NAME] = (int16_t)atoi(val);
        if (crisp_config_buf_get(buf, "colw_type", val, sizeof(val)) == 0 && val[0])
            g_pref_col_w[FCOL_TYPE] = (int16_t)atoi(val);
        if (crisp_config_buf_get(buf, "colw_size", val, sizeof(val)) == 0 && val[0])
            g_pref_col_w[FCOL_SIZE] = (int16_t)atoi(val);
        if (crisp_config_buf_get(buf, "colw_date", val, sizeof(val)) == 0 && val[0])
            g_pref_col_w[FCOL_DATE] = (int16_t)atoi(val);
    }
    if (!(g_pref_col_mask & (uint8_t)(1U << g_pref_sort_col))) {
        g_pref_sort_col = FCOL_NAME;
        g_pref_sort_desc = 0;
    }
}

static void files_apply_prefs(files_win_t *fw)
{
    fw->icon_view = g_pref_icon_view;
    fw->sort_col = g_pref_sort_col;
    fw->sort_desc = g_pref_sort_desc;
    fw->col_mask = g_pref_col_mask;
    memcpy(fw->col_w, g_pref_col_w, sizeof(fw->col_w));
    fw->last_table_w = 260;
    fw->drag_idx = -1;
    fw->sb_drag = -1;
}

static void files_prefs_save(void)
{
    ui_file_browser_prefs_t fb;

    g_pref_icon_view = g_icon_view;
    g_pref_sort_col = g_sort_col;
    g_pref_sort_desc = g_sort_desc;
    g_pref_col_mask = g_col_mask;
    memcpy(g_pref_col_w, g_col_w, sizeof(g_pref_col_w));

    if (g_pref_save_valid &&
        g_pref_save_icon_view == g_pref_icon_view &&
        g_pref_save_sort_col == g_pref_sort_col &&
        g_pref_save_sort_desc == g_pref_sort_desc &&
        g_pref_save_col_mask == g_pref_col_mask &&
        memcmp(g_pref_save_col_w, g_pref_col_w, sizeof(g_pref_col_w)) == 0)
        return;

    ui_file_browser_prefs_load("files", &fb);
    fb.icon_view = g_icon_view ? 1 : 0;
    fb.sort_col = g_sort_col;
    fb.sort_desc = g_sort_desc ? 1 : 0;
    fb.col_mask = (uint8_t)(g_col_mask | FCOL_BIT_NAME);
    memcpy(fb.col_w, g_col_w, sizeof(fb.col_w));
    if (ui_file_browser_prefs_save("files", &fb) == 0) {
        g_pref_save_valid = 1;
        g_pref_save_icon_view = g_pref_icon_view;
        g_pref_save_sort_col = g_pref_sort_col;
        g_pref_save_sort_desc = g_pref_sort_desc;
        g_pref_save_col_mask = g_pref_col_mask;
        memcpy(g_pref_save_col_w, g_pref_col_w, sizeof(g_pref_save_col_w));
    }
}

static int ci_cmp(const char *a, const char *b)
{
    return strcasecmp(a, b);
}

static const char *file_type_label(const file_ent_t *e)
{
    const char *dot;
    if (is_dir_mode(e->mode))
        return "Folder";
    dot = strrchr(e->name, '.');
    if (dot) {
        if (!strcmp(dot, ".txt") || !strcmp(dot, ".md") || !strcmp(dot, ".log") ||
            !strcmp(dot, ".cfg") || !strcmp(dot, ".ini"))
            return "Text";
        if (!strcmp(dot, ".pat"))
            return "Pattern";
        if (!strcmp(dot, ".thm"))
            return "Theme";
        if (!strcmp(dot, ".c") || !strcmp(dot, ".h"))
            return "Code";
    }
    if (e->mode & 0111)
        return "App";
    return "File";
}

static void format_size(const file_ent_t *e, char *out, size_t cap)
{
    if (is_dir_mode(e->mode)) {
        snprintf(out, cap, "--");
    } else if (e->size < 1024U) {
        snprintf(out, cap, "%u B", (unsigned)e->size);
    } else if (e->size < 1024U * 1024U) {
        snprintf(out, cap, "%u KB", (unsigned)((e->size + 512U) / 1024U));
    } else {
        snprintf(out, cap, "%u MB", (unsigned)((e->size + 524288U) / (1024U * 1024U)));
    }
}

static void format_date(uint32_t mtime, char *out, size_t cap)
{
    time_t t;
    struct tm *tm;
    if (mtime == 0) {
        snprintf(out, cap, "--");
        return;
    }
    t = (time_t)mtime;
    tm = localtime(&t);
    if (!tm) {
        snprintf(out, cap, "--");
        return;
    }
    snprintf(out, cap, "%02d/%02d/%02d",
             tm->tm_mon + 1, tm->tm_mday, (tm->tm_year + 1900) % 100);
}

static int file_ent_cmp(const file_ent_t *a, const file_ent_t *b)
{
    int d = 0;

    if (g_sort_col == FCOL_TYPE) {
        d = strcmp(file_type_label(a), file_type_label(b));
    } else if (g_sort_col == FCOL_SIZE) {
        uint32_t sa = is_dir_mode(a->mode) ? 0U : a->size;
        uint32_t sb = is_dir_mode(b->mode) ? 0U : b->size;
        if (sa < sb) d = -1;
        else if (sa > sb) d = 1;
    } else if (g_sort_col == FCOL_DATE) {
        if (a->mtime < b->mtime) d = -1;
        else if (a->mtime > b->mtime) d = 1;
    } else {
        int da = is_dir_mode(a->mode) ? 1 : 0;
        int db = is_dir_mode(b->mode) ? 1 : 0;
        if (da != db)
            d = db - da;
    }
    if (d == 0)
        d = ci_cmp(a->name, b->name);
    return g_sort_desc ? -d : d;
}

static void sort_entries(void)
{
    char keep_name[28];
    uint8_t order[FILES_MAX];
    uint8_t dest[FILES_MAX];
    int i, n = g_nents, gap;

    keep_name[0] = '\0';
    if (g_sel >= 0 && g_sel < g_nents) {
        strncpy(keep_name, g_ents[g_sel].name, sizeof(keep_name) - 1);
        keep_name[sizeof(keep_name) - 1] = '\0';
    }
    if (n > 1) {
        for (i = 0; i < n; i++)
            order[i] = (uint8_t)i;
        for (gap = n / 2; gap > 0; gap /= 2) {
            for (i = gap; i < n; i++) {
                uint8_t cur = order[i];
                int j = i;
                while (j >= gap &&
                       file_ent_cmp(&g_ents[order[j - gap]], &g_ents[cur]) > 0) {
                    order[j] = order[j - gap];
                    j -= gap;
                }
                order[j] = cur;
            }
        }
        for (i = 0; i < n; i++)
            dest[order[i]] = (uint8_t)i;
        for (i = 0; i < n; i++) {
            while (dest[i] != (uint8_t)i) {
                int j = dest[i];
                file_ent_t tmp = g_ents[i];
                uint8_t t = dest[i];
                g_ents[i] = g_ents[j];
                g_ents[j] = tmp;
                dest[i] = dest[j];
                dest[j] = t;
            }
        }
    }
    if (keep_name[0]) {
        memset(g_sel_map, 0, sizeof(g_sel_map));
        g_sel = -1;
        for (i = 0; i < g_nents; i++) {
            if (strcmp(g_ents[i].name, keep_name) == 0) {
                g_sel = i;
                g_sel_map[i] = 1;
                break;
            }
        }
    }
}

static void rebuild_table(int table_w)
{
    int ncols = 0;
    int vis_sort = 0;
    int col_w;
    int i, c;
    uint8_t desc_mask = 0;

    if (table_w > 40)
        g_last_table_w = table_w;
    g_col_mask |= FCOL_BIT_NAME;

    if (g_col_mask & FCOL_BIT_NAME) {
        g_tbl_col_ids[ncols] = FCOL_NAME;
        g_tbl_headers[ncols] = "Name";
        ncols++;
    }
    if (g_col_mask & FCOL_BIT_TYPE) {
        g_tbl_col_ids[ncols] = FCOL_TYPE;
        g_tbl_headers[ncols] = "Type";
        ncols++;
    }
    if (g_col_mask & FCOL_BIT_SIZE) {
        g_tbl_col_ids[ncols] = FCOL_SIZE;
        g_tbl_headers[ncols] = "Size";
        desc_mask |= (uint8_t)(1U << ncols);
        ncols++;
    }
    if (g_col_mask & FCOL_BIT_DATE) {
        g_tbl_col_ids[ncols] = FCOL_DATE;
        g_tbl_headers[ncols] = "Date";
        desc_mask |= (uint8_t)(1U << ncols);
        ncols++;
    }

    vis_sort = 0;
    for (c = 0; c < ncols; c++) {
        if (g_tbl_col_ids[c] == (uint8_t)g_sort_col) {
            vis_sort = c;
            break;
        }
    }
    {
        int used = 0;
        for (c = 0; c < ncols; c++) {
            uint8_t cid = g_tbl_col_ids[c];
            int w = g_col_w[cid] > 0 ? g_col_w[cid] : 32;
            if (w < 32)
                w = 32;
            g_table.col_w[c] = (int16_t)w;
            if (c > 0)
                used += w;
        }
        col_w = (g_last_table_w - SB_W - 4) - used;
        if (col_w < 32)
            col_w = 32;
        if (ncols > 0)
            g_table.col_w[0] = (int16_t)col_w;
        for (c = ncols; c < UI_TABLE_COLS_MAX; c++)
            g_table.col_w[c] = 0;
    }

    for (i = 0; i < g_nents; i++) {
        fit_icon_label(g_tbl_name[i], sizeof(g_tbl_name[0]), g_ents[i].name, col_w - 6);
        strncpy(g_tbl_type[i], file_type_label(&g_ents[i]), sizeof(g_tbl_type[0]) - 1);
        g_tbl_type[i][sizeof(g_tbl_type[0]) - 1] = '\0';
        format_size(&g_ents[i], g_tbl_size[i], sizeof(g_tbl_size[0]));
        format_date(g_ents[i].mtime, g_tbl_date[i], sizeof(g_tbl_date[0]));

        for (c = 0; c < ncols; c++) {
            uint8_t cid = g_tbl_col_ids[c];
            const char *s = g_tbl_name[i];
            if (cid == FCOL_TYPE) s = g_tbl_type[i];
            else if (cid == FCOL_SIZE) s = g_tbl_size[i];
            else if (cid == FCOL_DATE) s = g_tbl_date[i];
            g_tbl_cells[i * ncols + c] = s;
        }
    }

    g_table.headers = g_tbl_headers;
    g_table.cells = g_tbl_cells;
    g_table.cols = (int16_t)ncols;
    g_table.rows = (int16_t)g_nents;
    g_table.row_h = 16;
    g_table.flags = UI_W_SORTABLE | UI_W_FOCUSED;
    g_table.sort_col = (int8_t)vis_sort;
    g_table.sort_desc = g_sort_desc ? 1 : 0;
    g_table.sort_desc_mask = desc_mask;
    g_table.selected = (int16_t)(g_sel >= 0 && g_sel < g_nents ? g_sel : -1);
    if (g_table.sb.pos > g_nents)
        g_table.sb.pos = 0;
}

static void files_fast_redraw_table(const gfx_rect_t *table_r)
{
    if (!table_r)
        return;
    if (ui_win_begin_scroll(g_win) == 0) {
        ui_w_table_draw(table_r, &g_table);
        ui_win_end_draw();
    } else {
        ui_win_invalidate(g_win, table_r);
    }
}

static void files_store_table_widths(void)
{
    int c;
    for (c = 0; c < g_table.cols && c < UI_TABLE_COLS_MAX; c++) {
        uint8_t cid = g_tbl_col_ids[c];
        if (cid < FCOL_COUNT && g_table.col_w[c] > 0)
            g_col_w[cid] = g_table.col_w[c];
    }
}

static void files_apply_col_mask(void)
{
    g_col_mask |= FCOL_BIT_NAME;
    if (!(g_col_mask & (uint8_t)(1U << g_sort_col))) {
        g_sort_col = FCOL_NAME;
        g_sort_desc = 0;
    }
    files_prefs_save();
    sort_entries();
    rebuild_table(g_last_table_w);
    refresh_menus();
    publish_panel_opts();
}

static void files_refresh_col_menu(void)
{
    g_ctx_cols[0].flags = UI_MI_CHECKED | UI_MI_DISABLED;
    g_ctx_cols[1].flags = (g_col_mask & FCOL_BIT_TYPE) ? UI_MI_CHECKED : 0;
    g_ctx_cols[2].flags = (g_col_mask & FCOL_BIT_SIZE) ? UI_MI_CHECKED : 0;
    g_ctx_cols[3].flags = (g_col_mask & FCOL_BIT_DATE) ? UI_MI_CHECKED : 0;
}

static void fill_breadcrumb(void)
{
    char tmp[PATH_MAX_F];
    char *p;
    int n = 0;
    int i;

    strncpy(tmp, g_cwd, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    strncpy(g_bc_store[0], "/", sizeof(g_bc_store[0]) - 1);
    strcpy(g_bc_paths[0], "/");
    g_bc_parts[0] = g_bc_store[0];
    n = 1;
    p = tmp;
    if (*p == '/')
        p++;
    while (*p && n < UI_CRUMB_MAX) {
        char *slash = strchr(p, '/');
        size_t len;
        if (slash)
            *slash = '\0';
        len = strlen(p);
        if (len >= sizeof(g_bc_store[0]))
            len = sizeof(g_bc_store[0]) - 1;
        memcpy(g_bc_store[n], p, len);
        g_bc_store[n][len] = '\0';
        if (n == 1)
            snprintf(g_bc_paths[n], sizeof(g_bc_paths[n]), "/%s", p);
        else
            snprintf(g_bc_paths[n], sizeof(g_bc_paths[n]), "%s/%s", g_bc_paths[n - 1], p);
        g_bc_parts[n] = g_bc_store[n];
        n++;
        if (!slash)
            break;
        p = slash + 1;
    }
    g_bc.parts = g_bc_parts;
    g_bc.count = (int16_t)n;
    g_bc.selected = (int16_t)(n - 1);
    for (i = 0; i < n; i++)
        (void)i;
}

static void load_dir(void)
{
    DIR *d;
    struct dirent *ent;

    g_nents = 0;
    g_sel = -1;
    memset(g_sel_map, 0, sizeof(g_sel_map));
    g_top = 0;
    W->truncated = 0;
    d = opendir(g_cwd);
    if (!d)
        return;
    while ((ent = readdir(d)) != NULL) {
        if (g_nents >= FILES_MAX) {
            W->truncated = 1;
            break;
        }
        if (ent->d_name[0] == '.' &&
            (ent->d_name[1] == '\0' ||
             (ent->d_name[1] == '.' && ent->d_name[2] == '\0')))
            continue;
        if (!ui_show_hidden_files() && ui_name_is_hidden(ent->d_name))
            continue;
        strncpy(g_ents[g_nents].name, ent->d_name, sizeof(g_ents[0].name) - 1);
        g_ents[g_nents].name[sizeof(g_ents[0].name) - 1] = '\0';
        g_ents[g_nents].mode = ent->d_mode;
        g_ents[g_nents].size = ent->d_size;
        g_ents[g_nents].mtime = ent->d_mtime;
        g_ents[g_nents].icon = ui_file_icon(g_ents[g_nents].name,
                                            g_ents[g_nents].mode);
        fit_icon_label(g_ents[g_nents].icon_label,
                       sizeof(g_ents[g_nents].icon_label),
                       g_ents[g_nents].name, 74);
        g_nents++;
    }
    closedir(d);
    g_table.sb.pos = 0;
    sort_entries();
    if (!g_icon_view)
        rebuild_table(g_last_table_w);
    sync_sidebar();
    fill_breadcrumb();
    if (W->truncated && !g_reload_quiet)
        ui_alert("Files", "This folder has more items than Files can list.");
}

static void files_rebuild_places(void)
{
    vol_info_t vols[16];
    char home[512];
    int n, i, p = 0;

    disk_automount();
    crisp_xdg_home(home, sizeof(home));
    strcpy(g_place_label[p], "Home");
    strcpy(g_place_path[p], home);
    g_places[p].label = g_place_label[p];
    g_places[p].header = 0;
    g_places[p].flags = 0;
    p++;
    strcpy(g_place_label[p], "Root");
    strcpy(g_place_path[p], "/");
    g_places[p].label = g_place_label[p];
    g_places[p].header = 0;
    g_places[p].flags = 0;
    p++;
    n = vol_list(vols, 16);
    for (i = 0; i < n && p < PL_MAX - 1; i++) {
        if (!vols[i].ejectable)
            continue;
        if (!strcmp(vols[i].path, "/") || !strcmp(vols[i].path, "/dev") ||
            !strcmp(vols[i].path, "/home") || !strcmp(vols[i].path, home))
            continue;
        strncpy(g_place_label[p], vols[i].label[0] ? vols[i].label : vols[i].dev,
                sizeof(g_place_label[p]) - 1);
        g_place_label[p][sizeof(g_place_label[p]) - 1] = '\0';
        strncpy(g_place_path[p], vols[i].path, sizeof(g_place_path[p]) - 1);
        g_place_path[p][sizeof(g_place_path[p]) - 1] = '\0';
        g_places[p].label = g_place_label[p];
        g_places[p].header = 0;
        g_places[p].flags = vols[i].ejectable ? UI_SB_EJECT : 0;
        p++;
    }
    strcpy(g_place_label[p], "Trash");
    trash_files_dir(g_place_path[p], sizeof(g_place_path[p]));
    g_places[p].label = g_place_label[p];
    g_places[p].header = 0;
    g_places[p].flags = 0;
    g_place_trash = p;
    g_place_n = p + 1;
}

static void go_place(int idx)
{
    if (idx < 0 || idx >= g_place_n)
        return;
    g_sb.selected = (int16_t)idx;
    if (idx == g_place_trash)
        ensure_trash();
    strncpy(g_cwd, g_place_path[idx], sizeof(g_cwd) - 1);
    g_cwd[sizeof(g_cwd) - 1] = '\0';
    load_dir();
}

static void sync_sidebar(void)
{
    int i;
    g_sb.items = g_places;
    g_sb.count = (int16_t)g_place_n;
    g_sb.selected = -1;
    for (i = 0; i < g_place_n; i++) {
        if (!strcmp(g_cwd, g_place_path[i])) {
            g_sb.selected = (int16_t)i;
            break;
        }
    }
}

static void go_path(const char *path)
{
    struct stat st;

    if (!path || path[0] != '/')
        return;
    if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode))
        return;
    strncpy(g_cwd, path, sizeof(g_cwd) - 1);
    g_cwd[sizeof(g_cwd) - 1] = '\0';
    load_dir();
}

static void apply_open_arg(const char *arg)
{
    if (!arg || !arg[0])
        return;
    if (!strcmp(arg, "--trash")) {
        files_rebuild_places();
        go_place(g_place_trash);
    }
    else if (arg[0] == '/')
        go_path(arg);
}

static void join_path(char *out, size_t cap, const char *dir, const char *name)
{
    if (!strcmp(dir, "/"))
        snprintf(out, cap, "/%s", name);
    else
        snprintf(out, cap, "%s/%s", dir, name);
}

static const gfx_icon_set_t *icon_for(const file_ent_t *e)
{
    if (e->icon)
        return e->icon;
    return ui_file_icon(e->name, e->mode);
}

static void layout(const gfx_rect_t *c, gfx_rect_t *up_btn, gfx_rect_t *bc,
                   gfx_rect_t *side, gfx_rect_t *list_box, gfx_rect_t *list,
                   gfx_rect_t *sb)
{
    gfx_rect_t rem = *c;
    gfx_rect_t top = gfx_rect_split_top(&rem, 16, 2);
    up_btn->x = (int16_t)(top.x + 2);
    up_btn->y = (int16_t)(top.y + 1);
    up_btn->w = 13;
    up_btn->h = 13;
    *bc = top;
    bc->x = (int16_t)(up_btn->x + up_btn->w + 4);
    bc->w = (int16_t)(top.x + top.w - bc->x);
    if (bc->w < 0)
        bc->w = 0;
    *side = rem;
    side->w = 92;
    *sb = rem;
    sb->x = (int16_t)(rem.x + rem.w - SB_W);
    sb->w = SB_W;
    list_box->x = (int16_t)(rem.x + 96);
    list_box->y = rem.y;
    list_box->w = (int16_t)(sb->x - list_box->x + 1);
    list_box->h = rem.h;
    if (list_box->w < 0)
        list_box->w = 0;
    *list = gfx_rect_inset(list_box, 1, 1);
}

#define ICON_CELL_W 80
#define ICON_CELL_H 52

static int icon_cols(const gfx_rect_t *list)
{
    int cols = list->w / ICON_CELL_W;
    return cols < 1 ? 1 : cols;
}

static void fit_icon_label(char *out, size_t cap, const char *name, int max_w)
{
    gfx_truncate_text(name, out, (int)cap, max_w, "..");
}

static void draw_up_button(const gfx_rect_t *r, int pressed)
{
    int cx = r->x + r->w / 2;
    int ay = r->y + 2;
    gfx_rect_t fill = *r;

    gfx_fill_rect(&fill, GFX_PAT_WHITE);
    gfx_frame_rect(r);
    /* Crisp 7x8 upward arrow */
    gfx_hline(cx, ay, 1);
    gfx_hline(cx - 1, ay + 1, 3);
    gfx_hline(cx - 2, ay + 2, 5);
    gfx_hline(cx - 3, ay + 3, 7);
    gfx_hline(cx - 1, ay + 4, 3);
    gfx_hline(cx - 1, ay + 5, 3);
    gfx_hline(cx - 1, ay + 6, 3);
    gfx_hline(cx - 1, ay + 7, 3);
    if (pressed)
        gfx_invert_rect(r);
}

static int sel_count(void)
{
    int i, n = 0;
    for (i = 0; i < g_nents; i++) {
        if (g_sel_map[i])
            n++;
    }
    return n;
}

static int sel_first(void)
{
    int i;
    for (i = 0; i < g_nents; i++) {
        if (g_sel_map[i])
            return i;
    }
    return -1;
}

static void refresh_menus(void)
{
    int trash = in_trash();
    int nsel = sel_count();
    uint16_t ren_flag = (nsel == 1) ? 0 : UI_MI_DISABLED;
    g_file_items[4].flags = ren_flag;
    g_view_items[0].flags = g_icon_view ? UI_MI_CHECKED : 0;
    g_view_items[1].flags = g_icon_view ? 0 : UI_MI_CHECKED;
    g_view_items[3].flags = ui_show_hidden_files() ? UI_MI_CHECKED : 0;
    g_edit_items[5].flags = trash ? UI_MI_DISABLED : 0;
    g_edit_items[6].flags = trash ? 0 : UI_MI_DISABLED;
    g_edit_items[7].flags = trash ? 0 : UI_MI_DISABLED;
    g_ctx_file[3].flags = ren_flag;
    g_ctx_file[4].flags = trash ? UI_MI_DISABLED : 0;
    g_ctx_file[5].flags = trash ? 0 : UI_MI_DISABLED;
    if (g_win > 0) {
        if (!g_menus_init) {
            ui_win_set_menu(g_win, g_menus, 3, 0);
            ui_win_set_context_menu(g_win, 0, 0);
            g_menus_init = 1;
        } else {
            ui_win_menu_set_item_flags(g_win, CMD_RENAME, ren_flag);
            ui_win_menu_set_item_flags(g_win, CMD_VIEW_ICONS, g_view_items[0].flags);
            ui_win_menu_set_item_flags(g_win, CMD_VIEW_LIST, g_view_items[1].flags);
            ui_win_menu_set_item_flags(g_win, CMD_VIEW_HIDDEN, g_view_items[3].flags);
            ui_win_menu_set_item_flags(g_win, CMD_TRASH, g_edit_items[5].flags);
            ui_win_menu_set_item_flags(g_win, CMD_PUTBACK, g_edit_items[6].flags);
            ui_win_menu_set_item_flags(g_win, CMD_EMPTY, g_edit_items[7].flags);
        }
    }
}

static int vis_rows(const gfx_rect_t *list)
{
    int rows = g_icon_view ? (list->h / ICON_CELL_H) : (list->h / 18);
    return rows < 1 ? 1 : rows;
}

static void sync_scroll(const gfx_rect_t *list)
{
    int cols = g_icon_view ? icon_cols(list) : 1;
    int rows = vis_rows(list);
    int content = g_icon_view ? ((g_nents + cols - 1) / cols) : g_nents;
    g_list_sb.content = content;
    g_list_sb.viewport = rows;
    g_list_sb.step = 1;
    if (g_icon_view && W->list_view.pending) {
        if (g_list_sb.pos < 0)
            g_list_sb.pos = 0;
        if (g_list_sb.pos > content - rows)
            g_list_sb.pos = content > rows ? content - rows : 0;
        return;
    }
    g_list_sb.pos = g_icon_view ? (g_top / cols) : g_top;
    if (g_list_sb.pos < 0)
        g_list_sb.pos = 0;
}

static void files_list_geom(const gfx_rect_t *list, const gfx_rect_t *sb)
{
    ui_scroll_view_set_geometry(&W->list_view, list, sb);
    ui_scroll_view_set_unit(&W->list_view, g_icon_view ? ICON_CELL_H : 18);
}

static void files_list_paint(void *ctx, const gfx_rect_t *clip, int32_t pos)
{
    gfx_rect_t view = W->list_view.view_r;
    int cols = icon_cols(&view);
    int row0, row1, r, c;
    (void)ctx;

    if (!g_icon_view || clip->w <= 0 || clip->h <= 0)
        return;
    g_top = (int)pos * cols;
    row0 = ((int)clip->y - (int)view.y) / ICON_CELL_H;
    row1 = ((int)clip->y + (int)clip->h - (int)view.y + ICON_CELL_H - 1) /
           ICON_CELL_H;
    if (row0 < 0)
        row0 = 0;
    if (row1 > vis_rows(&view))
        row1 = vis_rows(&view);
    gfx_push_clip(clip);
    gfx_fill_rect(clip, GFX_PAT_WHITE);
    for (r = row0; r < row1; r++) {
        int base = ((int)pos + r) * cols;
        int y = view.y + r * ICON_CELL_H;
        for (c = 0; c < cols; c++) {
            int ri = base + c;
            int cx, sel;
            gfx_rect_t ir;
            if (ri < 0 || ri >= g_nents)
                break;
            cx = view.x + c * ICON_CELL_W + ICON_CELL_W / 2;
            sel = g_sel_map[ri] != 0;
            gfx_draw_icon_size(cx - 16, y + 2, icon_for(&g_ents[ri]),
                               GFX_ICON_LARGE);
            if (sel) {
                ir.x = (int16_t)(cx - 16);
                ir.y = (int16_t)(y + 2);
                ir.w = 32;
                ir.h = 32;
                gfx_invert_rect(&ir);
            }
            gfx_draw_icon_label(cx, y + 36, g_ents[ri].icon_label, sel);
        }
    }
    gfx_pop_clip();
}

static void files_list_chrome(void *ctx, int preview)
{
    (void)ctx;
    (void)preview;
    if (W->list_view.sb_r.w > 0)
        ui_draw_scrollbar(&W->list_view.sb_r, &g_list_sb);
}

static void files_list_redraw(void *ctx)
{
    gfx_rect_t c, br, bc, side, list_box, list, sb;
    (void)ctx;
    if (ui_win_content(g_win, &c) != 0)
        return;
    layout(&c, &br, &bc, &side, &list_box, &list, &sb);
    {
        int cols = icon_cols(&list);
        g_top = (int)g_list_sb.pos * cols;
    }
    draw();
}

static int entry_rect(const gfx_rect_t *list, int idx, gfx_rect_t *out)
{
    int rel = idx - g_top;
    if (idx < 0 || idx >= g_nents || rel < 0)
        return 0;
    if (g_icon_view) {
        int cols = icon_cols(list);
        int col = rel % cols;
        int row = rel / cols;
        out->x = (int16_t)(list->x + col * ICON_CELL_W);
        out->y = (int16_t)(list->y + row * ICON_CELL_H);
        out->w = ICON_CELL_W;
        out->h = ICON_CELL_H;
        return out->y < list->y + list->h;
    }
    out->x = list->x;
    out->y = (int16_t)(list->y + rel * 18);
    out->w = list->w;
    out->h = 18;
    return out->y < list->y + list->h;
}

static int entry_hit_bounds(const gfx_rect_t *list, int idx, gfx_rect_t *out)
{
    gfx_rect_t cell;
    if (!entry_rect(list, idx, &cell))
        return 0;
    if (g_icon_view) {
        out->x = (int16_t)(cell.x + 12);
        out->y = (int16_t)(cell.y + 2);
        out->w = (int16_t)(ICON_CELL_W - 24);
        out->h = (int16_t)(ICON_CELL_H - 4);
        return 1;
    }
    *out = cell;
    return 1;
}

static void sel_apply_map(const gfx_rect_t *list, const uint8_t *next, int primary)
{
    int i;
    gfx_rect_t r;

    for (i = 0; i < g_nents; i++) {
        uint8_t nv = next ? next[i] : 0;
        if (g_sel_map[i] != nv) {
            g_sel_map[i] = nv;
            if (list && entry_rect(list, i, &r))
                ui_win_invalidate(g_win, &r);
        }
    }
    if (primary >= 0 && primary < g_nents && g_sel_map[primary])
        g_sel = primary;
    else
        g_sel = sel_first();
}

static void select_entry(const gfx_rect_t *list, int new_sel)
{
    uint8_t next[FILES_MAX];
    memset(next, 0, sizeof(next));
    if (new_sel >= 0 && new_sel < g_nents)
        next[new_sel] = 1;
    sel_apply_map(list, next, new_sel);
}

static void select_toggle(const gfx_rect_t *list, int idx)
{
    gfx_rect_t r;
    if (idx < 0 || idx >= g_nents)
        return;
    g_sel_map[idx] = g_sel_map[idx] ? 0 : 1;
    if (list && entry_rect(list, idx, &r))
        ui_win_invalidate(g_win, &r);
    g_sel = g_sel_map[idx] ? idx : sel_first();
}

static void select_all(const gfx_rect_t *list)
{
    uint8_t next[FILES_MAX];
    int i;
    memset(next, 0, sizeof(next));
    for (i = 0; i < g_nents; i++)
        next[i] = 1;
    sel_apply_map(list, next, g_nents > 0 ? 0 : -1);
}

static void marquee_rect(const gfx_rect_t *list, int x0, int y0, int x1, int y1,
                         gfx_rect_t *out)
{
    *out = gfx_rect_from_drag(list, x0, y0, x1, y1);
    if (out->w == 0) out->w = 1;
    if (out->h == 0) out->h = 1;
}

static void draw(void)
{
    gfx_rect_t c, br, bc, side, list_box, list, sb, table_r;
    int i, y;

    if (ui_win_begin_draw(g_win) != 0)
        return;
    if (ui_win_content(g_win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        layout(&c, &br, &bc, &side, &list_box, &list, &sb);
        {
            gfx_rect_t fill = c;
            gfx_fill_rect(&fill, GFX_PAT_WHITE);
        }
        draw_up_button(&br, g_up_pressed);
        ui_w_breadcrumb_draw(&bc, &g_bc);
        ui_w_sidebar_draw(&side, &g_sb);
        if (g_icon_view) {
            ui_scroll_view_cancel(&W->list_view);
            sync_scroll(&list);
            files_list_geom(&list, &sb);
            ui_scroll_view_sync(&W->list_view, g_list_sb.pos);
        }
        if (g_icon_view) {
            int cols = icon_cols(&list);
            int vis = cols * vis_rows(&list);
            gfx_fill_rect(&list_box, GFX_PAT_WHITE);
            gfx_push_clip(&list);
            for (i = 0; i < vis && g_top + i < g_nents; i++) {
                int ri = g_top + i;
                int col = i % cols;
                int row = i / cols;
                int cx = list.x + col * ICON_CELL_W + ICON_CELL_W / 2;
                int sel = g_sel_map[ri] != 0;
                y = list.y + row * ICON_CELL_H;
                gfx_draw_icon_size(cx - 16, y + 2, icon_for(&g_ents[ri]), GFX_ICON_LARGE);
                if (sel) {
                    gfx_rect_t ir = { (int16_t)(cx - 16), (int16_t)(y + 2), 32, 32 };
                    gfx_invert_rect(&ir);
                }
                gfx_draw_icon_label(cx, y + 36, g_ents[ri].icon_label, sel);
            }
            gfx_pop_clip();
            gfx_frame_rect(&list_box);
            sync_scroll(&list);
            ui_draw_scrollbar(&sb, &g_list_sb);
        } else {
            table_r.x = list_box.x;
            table_r.y = list_box.y;
            table_r.w = (int16_t)(sb.x + sb.w - list_box.x);
            table_r.h = list_box.h;
            if (table_r.w != g_last_table_w)
                rebuild_table(table_r.w);
            ui_w_table_draw(&table_r, &g_table);
        }
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
}

static void go_up(void)
{
    char *slash;
    if (!strcmp(g_cwd, "/"))
        return;
    slash = strrchr(g_cwd, '/');
    if (!slash)
        return;
    if (slash == g_cwd)
        g_cwd[1] = '\0';
    else
        *slash = '\0';
    load_dir();
}

static void open_sel(void)
{
    char path[PATH_MAX_F];
    struct stat st;
    int nsel = sel_count();
    int i;

    if (nsel <= 0)
        return;
    if (nsel == 1) {
        int idx = sel_first();
        join_path(path, sizeof(path), g_cwd, g_ents[idx].name);
        if (stat(path, &st) != 0)
            return;
        if (S_ISDIR(st.st_mode) || is_dir_mode(g_ents[idx].mode)) {
            strncpy(g_cwd, path, sizeof(g_cwd) - 1);
            g_cwd[sizeof(g_cwd) - 1] = '\0';
            load_dir();
        } else {
            crisp_open_file(path);
        }
        return;
    }
    /* Multiple items selected: open all selected regular files, or enter first dir */
    {
        int opened = 0;
        int first_dir = -1;
        for (i = 0; i < g_nents; i++) {
            if (!g_sel_map[i])
                continue;
            join_path(path, sizeof(path), g_cwd, g_ents[i].name);
            if (stat(path, &st) != 0)
                continue;
            if (S_ISDIR(st.st_mode) || is_dir_mode(g_ents[i].mode)) {
                if (first_dir < 0)
                    first_dir = i;
            } else if (crisp_open_file(path) == 0) {
                opened++;
            }
        }
        if (!opened && first_dir >= 0) {
            join_path(path, sizeof(path), g_cwd, g_ents[first_dir].name);
            strncpy(g_cwd, path, sizeof(g_cwd) - 1);
            g_cwd[sizeof(g_cwd) - 1] = '\0';
            load_dir();
        }
    }
}

static void copy_sel(int cut)
{
    int i, count = 0;
    size_t pos = 0;
    char path[PATH_MAX_F];

    if (sel_count() <= 0)
        return;
    g_clip[0] = '\0';
    for (i = 0; i < g_nents; i++) {
        size_t len;
        if (!g_sel_map[i])
            continue;
        join_path(path, sizeof(path), g_cwd, g_ents[i].name);
        len = strlen(path);
        if (pos + len + (pos > 0 ? 1 : 0) + 1 >= sizeof(g_clip))
            break;
        if (pos > 0)
            g_clip[pos++] = '\n';
        memcpy(g_clip + pos, path, len);
        pos += len;
        g_clip[pos] = '\0';
        count++;
    }
    if (count <= 0)
        return;
    g_clip_cut = cut;
    ui_clip_set(UI_CLIP_URI, g_clip, (uint16_t)pos);
}

static int copy_file(const char *src, const char *dst)
{
    int in, out;
    char buf[256];
    int n;
    in = open(src, O_RDONLY);
    if (in < 0)
        return -1;
    out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        close(in);
        return -1;
    }
    while ((n = (int)read(in, buf, sizeof(buf))) > 0)
        write(out, buf, (size_t)n);
    close(in);
    close(out);
    return 0;
}

static int copy_tree(const char *src, const char *dst)
{
    struct stat st;
    DIR *d;
    struct dirent *ent;

    if (stat(src, &st) != 0)
        return -1;
    if (S_ISREG(st.st_mode))
        return copy_file(src, dst);
    if (!S_ISDIR(st.st_mode))
        return -1;
    if (mkdir(dst, 0755) != 0) {
        struct stat ds;
        if (stat(dst, &ds) != 0 || !S_ISDIR(ds.st_mode))
            return -1;
    }
    d = opendir(src);
    if (!d)
        return -1;
    while ((ent = readdir(d)) != NULL) {
        char s[PATH_MAX_F], t[PATH_MAX_F];
        if (ent->d_name[0] == '.' &&
            (ent->d_name[1] == '\0' ||
             (ent->d_name[1] == '.' && ent->d_name[2] == '\0')))
            continue;
        join_path(s, sizeof(s), src, ent->d_name);
        join_path(t, sizeof(t), dst, ent->d_name);
        if (copy_tree(s, t) != 0) {
            closedir(d);
            return -1;
        }
    }
    closedir(d);
    return 0;
}

static void unique_dest(char *dst, size_t cap, const char *dir, const char *name)
{
    struct stat st;
    char stem[256], ext[64];
    const char *dot;
    int n;

    join_path(dst, cap, dir, name);
    if (stat(dst, &st) != 0)
        return;
    dot = strrchr(name, '.');
    if (dot && dot != name) {
        size_t sl = (size_t)(dot - name);
        if (sl >= sizeof(stem))
            sl = sizeof(stem) - 1;
        memcpy(stem, name, sl);
        stem[sl] = '\0';
        strncpy(ext, dot, sizeof(ext) - 1);
        ext[sizeof(ext) - 1] = '\0';
    } else {
        strncpy(stem, name, sizeof(stem) - 1);
        stem[sizeof(stem) - 1] = '\0';
        ext[0] = '\0';
    }
    for (n = 0; n < 100; n++) {
        char cand[256];
        if (n == 0)
            snprintf(cand, sizeof(cand), "%s copy%s", stem, ext);
        else
            snprintf(cand, sizeof(cand), "%s copy %d%s", stem, n + 1, ext);
        join_path(dst, cap, dir, cand);
        if (stat(dst, &st) != 0)
            return;
    }
}

static int clip_item_count(const char *clip)
{
    int n = 0;
    const char *p = clip;
    if (!p || !p[0])
        return 0;
    n = 1;
    while (*p) {
        if (*p == '\n' && p[1])
            n++;
        p++;
    }
    return n;
}

static int transfer_one(const char *src, const char *dst_dir, int cut)
{
    char dst[PATH_MAX_F];
    const char *nm;
    struct stat st;

    if (!src || !src[0] || stat(src, &st) != 0)
        return -1;
    nm = strrchr(src, '/');
    nm = nm ? nm + 1 : src;
    unique_dest(dst, sizeof(dst), dst_dir, nm);
    {
        char plain[PATH_MAX_F];
        join_path(plain, sizeof(plain), dst_dir, nm);
        if (!strcmp(plain, src))
            return 0;
    }
    if (cut)
        return rename(src, dst);
    return copy_tree(src, dst);
}

static void paste_clip_into(const char *dst_dir, int force_copy)
{
    char src[PATH_MAX_F];
    char *p;
    int ok = 0, fail = 0, total, done = 0;
    int cut = force_copy ? 0 : g_clip_cut;
    int prog = -1;

    if (!g_clip[0]) {
        int n = ui_clip_get(UI_CLIP_URI, g_clip, sizeof(g_clip) - 1);
        if (n > 0)
            g_clip[n] = '\0';
        g_clip_cut = 0;
    }
    if (!g_clip[0] || !dst_dir)
        return;
    total = clip_item_count(g_clip);
    if (total > 1)
        prog = ui_progress_dialog(cut ? "Moving" : "Copying");
    p = g_clip;
    while (*p) {
        char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len > 0) {
            if (len >= sizeof(src))
                len = sizeof(src) - 1;
            memcpy(src, p, len);
            src[len] = '\0';
            while (len > 0 && src[len - 1] == '\r')
                src[--len] = '\0';
            if (len > 0) {
                if (transfer_one(src, dst_dir, cut) == 0)
                    ok++;
                else
                    fail++;
            }
        }
        done++;
        if (prog >= 0)
            ui_progress_set(prog, done, total);
        if (!nl)
            break;
        p = nl + 1;
    }
    if (prog >= 0)
        ui_progress_close(prog);
    if (cut) {
        g_clip[0] = '\0';
        g_clip_cut = 0;
    }
    if (fail)
        ui_alert("Files", "Some items could not be copied or moved.");
    (void)ok;
    files_reload_all();
}

static void paste_clip(void)
{
    int n = ui_clip_get(UI_CLIP_URI, g_clip, sizeof(g_clip) - 1);
    if (n > 0)
        g_clip[n] = '\0';
    paste_clip_into(g_cwd, 0);
}

static void new_folder(void)
{
    char name[256];
    char dst[PATH_MAX_F];

    strncpy(name, "untitled folder", sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    if (ui_prompt("New Folder", "Folder name:", name, (int)sizeof(name)) != 0)
        return;
    if (!name[0] || strchr(name, '/'))
        return;
    unique_dest(dst, sizeof(dst), g_cwd, name);
    if (mkdir(dst, 0755) != 0)
        ui_alert("Files", "Could not create the folder.");
    files_reload_all();
}

static void handle_drop(int x, int y, uint16_t mods)
{
    char buf[1024];
    char mime[UI_MIME_MAX_LEN];
    gfx_rect_t c, br, bc, side, list_box, list, sb;
    int n, hit, copy;
    char dest[PATH_MAX_F];

    n = ui_dnd_get_ex(buf, sizeof(buf) - 1, mime, sizeof(mime));
    if (n <= 0)
        return;
    buf[n] = '\0';
    if (ui_win_content(g_win, &c) != 0)
        return;
    layout(&c, &br, &bc, &side, &list_box, &list, &sb);
    strncpy(dest, g_cwd, sizeof(dest) - 1);
    dest[sizeof(dest) - 1] = '\0';
    if (gfx_rect_contains(&side, x, y)) {
        int idx = (int)g_sb.sb.pos + (y - (side.y + 2)) / 16;
        if (idx == g_place_trash) {
            char *p = buf;
            while (*p) {
                char *nl = strchr(p, '\n');
                int i;
                if (nl)
                    *nl = '\0';
                for (i = 0; i < g_place_n; i++) {
                    if ((g_places[i].flags & UI_SB_EJECT) &&
                        !strcmp(p, g_place_path[i])) {
                        vol_eject(g_place_path[i]);
                        files_rebuild_places();
                        go_place(PL_HOME);
                        files_reload_all();
                        return;
                    }
                }
                if (!nl)
                    break;
                p = nl + 1;
            }
        }
    }
    hit = hit_entry(&list, x, y);
    if (hit >= 0 && is_dir_mode(g_ents[hit].mode))
        join_path(dest, sizeof(dest), g_cwd, g_ents[hit].name);
    copy = (mods & UI_MOD_OPT) ? 1 : 0;
    strncpy(g_clip, buf, sizeof(g_clip) - 1);
    g_clip[sizeof(g_clip) - 1] = '\0';
    g_clip_cut = copy ? 0 : 1;
    paste_clip_into(dest, copy);
}

static void files_begin_drag(int idx)
{
    char dpath[PATH_MAX_F];
    char list[1024];
    size_t pos = 0;
    int i, n = 0;

    if (idx < 0 || idx >= g_nents)
        return;
    if (sel_count() > 1 && g_sel_map[idx]) {
        list[0] = '\0';
        for (i = 0; i < g_nents; i++) {
            size_t len;
            if (!g_sel_map[i])
                continue;
            join_path(dpath, sizeof(dpath), g_cwd, g_ents[i].name);
            len = strlen(dpath);
            if (pos + len + (pos > 0 ? 1 : 0) + 1 >= sizeof(list))
                break;
            if (pos > 0)
                list[pos++] = '\n';
            memcpy(list + pos, dpath, len);
            pos += len;
            list[pos] = '\0';
            n++;
        }
        if (n > 0)
            ui_dnd_begin_ex("text/uri-list", list, (uint16_t)pos);
        return;
    }
    join_path(dpath, sizeof(dpath), g_cwd, g_ents[idx].name);
    ui_dnd_begin_ex("text/uri-list", dpath, (uint16_t)strlen(dpath));
}

static void files_begin_vol_drag(int idx)
{
    if (idx < 0 || idx >= g_place_n)
        return;
    if (!(g_places[idx].flags & UI_SB_EJECT))
        return;
    ui_dnd_begin_ex("text/uri-list", g_place_path[idx],
                    (uint16_t)strlen(g_place_path[idx]));
}

static void write_origin(const char *name, const char *src)
{
    char inf[PATH_MAX_F], path[PATH_MAX_F];
    int fd;
    trash_info_dir(inf, sizeof(inf));
    join_path(path, sizeof(path), inf, name);
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return;
    write(fd, src, strlen(src));
    close(fd);
}

static int read_origin(const char *name, char *out, size_t cap)
{
    char inf[PATH_MAX_F], path[PATH_MAX_F];
    int fd, n;
    trash_info_dir(inf, sizeof(inf));
    join_path(path, sizeof(path), inf, name);
    fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    n = (int)read(fd, out, cap - 1);
    close(fd);
    if (n < 0)
        n = 0;
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r'))
        out[--n] = '\0';
    return n > 0 ? 0 : -1;
}

static void trash_sel(void)
{
    char src[PATH_MAX_F], dst[PATH_MAX_F], files[PATH_MAX_F];
    int i;

    if (sel_count() <= 0 || in_trash())
        return;
    ensure_trash();
    trash_files_dir(files, sizeof(files));
    for (i = 0; i < g_nents; i++) {
        if (!g_sel_map[i])
            continue;
        join_path(src, sizeof(src), g_cwd, g_ents[i].name);
        join_path(dst, sizeof(dst), files, g_ents[i].name);
        if (rename(src, dst) == 0)
            write_origin(g_ents[i].name, src);
    }
    files_reload_all();
}

static void put_back(void)
{
    char src[PATH_MAX_F], dst[PATH_MAX_F], inf[PATH_MAX_F], ipath[PATH_MAX_F];
    int i;

    if (sel_count() <= 0 || !in_trash())
        return;
    trash_info_dir(inf, sizeof(inf));
    for (i = 0; i < g_nents; i++) {
        if (!g_sel_map[i])
            continue;
        join_path(src, sizeof(src), g_cwd, g_ents[i].name);
        if (read_origin(g_ents[i].name, dst, sizeof(dst)) != 0)
            continue;
        if (rename(src, dst) == 0) {
            join_path(ipath, sizeof(ipath), inf, g_ents[i].name);
            unlink(ipath);
        }
    }
    files_reload_all();
}

static int remove_tree(const char *path)
{
    struct stat st;
    DIR *d;
    struct dirent *ent;

    if (stat(path, &st) != 0)
        return -1;
    if (!S_ISDIR(st.st_mode))
        return unlink(path);
    d = opendir(path);
    if (!d)
        return -1;
    while ((ent = readdir(d)) != NULL) {
        char child[PATH_MAX_F];
        if (ent->d_name[0] == '.' &&
            (ent->d_name[1] == '\0' ||
             (ent->d_name[1] == '.' && ent->d_name[2] == '\0')))
            continue;
        join_path(child, sizeof(child), path, ent->d_name);
        remove_tree(child);
    }
    closedir(d);
    return rmdir(path);
}

static void empty_trash(void)
{
    char files[PATH_MAX_F], inf[PATH_MAX_F];
    DIR *d;
    struct dirent *ent;

    if (!ui_confirm("Empty Trash", "Permanently delete Trash items?"))
        return;
    ensure_trash();
    trash_files_dir(files, sizeof(files));
    trash_info_dir(inf, sizeof(inf));
    d = opendir(files);
    if (d) {
        while ((ent = readdir(d)) != NULL) {
            char path[PATH_MAX_F];
            if (ent->d_name[0] == '.' &&
                (ent->d_name[1] == '\0' ||
                 (ent->d_name[1] == '.' && ent->d_name[2] == '\0')))
                continue;
            join_path(path, sizeof(path), files, ent->d_name);
            remove_tree(path);
        }
        closedir(d);
    }
    d = opendir(inf);
    if (d) {
        while ((ent = readdir(d)) != NULL) {
            char path[PATH_MAX_F];
            if (ent->d_name[0] == '.' &&
                (ent->d_name[1] == '\0' ||
                 (ent->d_name[1] == '.' && ent->d_name[2] == '\0')))
                continue;
            join_path(path, sizeof(path), inf, ent->d_name);
            unlink(path);
        }
        closedir(d);
    }
    files_reload_all();
}

static void rename_sel(void)
{
    char name[256];
    char src[PATH_MAX_F], dst[PATH_MAX_F];
    int idx;

    if (sel_count() != 1)
        return;
    idx = sel_first();
    strncpy(name, g_ents[idx].name, sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    if (ui_prompt("Rename", "New name:", name, (int)sizeof(name)) != 0)
        return;
    if (!name[0] || strchr(name, '/'))
        return;
    join_path(src, sizeof(src), g_cwd, g_ents[idx].name);
    join_path(dst, sizeof(dst), g_cwd, name);
    rename(src, dst);
    files_reload_all();
}

enum {
    POPT_LIST_VIEW = 1,
    POPT_EMPTY_TRASH = 2
};

static int g_panel_pub_valid;
static uint8_t g_panel_pub_list;

static void publish_panel_opts(void)
{
    crisp_app_panel_opt_t opts[2];
    uint8_t list_val = g_icon_view ? 0 : 1;

    if (g_panel_pub_valid && g_panel_pub_list == list_val)
        return;

    memset(opts, 0, sizeof(opts));
    opts[0].id = POPT_LIST_VIEW;
    opts[0].kind = CRISP_POPT_TOGGLE;
    opts[0].value = list_val;
    strcpy(opts[0].label, "List view");

    opts[1].id = POPT_EMPTY_TRASH;
    opts[1].kind = CRISP_POPT_ACTION;
    opts[1].value = 0;
    strcpy(opts[1].label, "Empty Trash");

    if (crisp_app_panel_publish("Files", opts, 2) == 0) {
        g_panel_pub_valid = 1;
        g_panel_pub_list = list_val;
    }
}

static void files_settings_modal(void)
{
    ui_radio_t r_icons, r_list;
    int16_t view_val = g_icon_view ? 1 : 0;
    ui_checkbox_t cb_type, cb_size, cb_date;
    ui_button_t b_done;
    ui_win_desc_t d;
    gfx_rect_t wa, mc, ri_r, rl_r, ct_r, cs_r, cd_r, bd_r;
    ui_event_t ev;
    int mw;

    memset(&r_icons, 0, sizeof(r_icons));
    r_icons.label = "Icons";
    r_icons.value = 1;

    memset(&r_list, 0, sizeof(r_list));
    r_list.label = "List";
    r_list.value = 0;

    memset(&cb_type, 0, sizeof(cb_type));
    cb_type.label = "Type";
    cb_type.checked = (g_col_mask & FCOL_BIT_TYPE) ? 1 : 0;

    memset(&cb_size, 0, sizeof(cb_size));
    cb_size.label = "Size";
    cb_size.checked = (g_col_mask & FCOL_BIT_SIZE) ? 1 : 0;

    memset(&cb_date, 0, sizeof(cb_date));
    cb_date.label = "Date";
    cb_date.checked = (g_col_mask & FCOL_BIT_DATE) ? 1 : 0;

    memset(&b_done, 0, sizeof(b_done));
    b_done.label = "Done";
    b_done.flags = UI_W_DEFAULT;

    ui_get_work_area(&wa);
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.w = 216;
    d.h = 184;
    d.x = (int16_t)(wa.x + (wa.w - d.w) / 2);
    d.y = (int16_t)(wa.y + (wa.h - d.h) / 2);
    d.title = "Files Settings";
    mw = ui_win_create(&d);
    if (mw < 0)
        return;

    for (;;) {
        if (ui_wait_event_for(mw, &ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)mw)
            break;
        if (ev.type == UI_EV_KEY && (ev.key == UI_KEY_ESC || ev.key == UI_KEY_ENTER))
            break;
        if (ev.type == UI_EV_REDRAW) {
            files_draw_all();
            if (ui_win_begin_draw(mw) == 0) {
                if (ui_win_content(mw, &mc) == 0) {
                    do {
                        gfx_rect_t fill = mc;
                        int16_t sep_y = (int16_t)(mc.y + mc.h - 28);
                        gfx_fill_rect(&fill, GFX_PAT_WHITE);
                        gfx_draw_header(mc.x + 8, mc.y + 6, "Default View");
                        ri_r.x = (int16_t)(mc.x + 12);
                        ri_r.y = (int16_t)(mc.y + 22);
                        ri_r.w = (int16_t)(mc.w - 24);
                        ri_r.h = 16;
                        rl_r = ri_r;
                        rl_r.y = (int16_t)(ri_r.y + 18);
                        ui_w_radio_draw(&ri_r, &r_icons, view_val);
                        ui_w_radio_draw(&rl_r, &r_list, view_val);

                        gfx_draw_header(mc.x + 8, mc.y + 62, "List Columns");
                        ct_r.x = (int16_t)(mc.x + 12);
                        ct_r.y = (int16_t)(mc.y + 78);
                        ct_r.w = (int16_t)(mc.w - 24);
                        ct_r.h = 16;
                        cs_r = ct_r;
                        cs_r.y = (int16_t)(ct_r.y + 18);
                        cd_r = ct_r;
                        cd_r.y = (int16_t)(cs_r.y + 18);
                        ui_w_checkbox_draw(&ct_r, &cb_type);
                        ui_w_checkbox_draw(&cs_r, &cb_size);
                        ui_w_checkbox_draw(&cd_r, &cb_date);

                        gfx_hline(mc.x + 6, sep_y, mc.w - 12);
                        bd_r.w = 64;
                        bd_r.h = 20;
                        bd_r.x = (int16_t)(mc.x + mc.w - bd_r.w - 8);
                        bd_r.y = (int16_t)(sep_y + 5);
                        ui_w_button_draw(&bd_r, &b_done);
                    } while (ui_win_more_draw(mw));
                }
                ui_win_end_draw();
            }
            continue;
        }
        if (ev.win != (uint16_t)mw)
            continue;
        if (ui_win_content(mw, &mc) != 0)
            continue;
        {
            int16_t sep_y = (int16_t)(mc.y + mc.h - 28);
            int changed = 0;

            ri_r.x = (int16_t)(mc.x + 12);
            ri_r.y = (int16_t)(mc.y + 22);
            ri_r.w = (int16_t)(mc.w - 24);
            ri_r.h = 16;
            rl_r = ri_r;
            rl_r.y = (int16_t)(ri_r.y + 18);
            ct_r.x = (int16_t)(mc.x + 12);
            ct_r.y = (int16_t)(mc.y + 78);
            ct_r.w = (int16_t)(mc.w - 24);
            ct_r.h = 16;
            cs_r = ct_r;
            cs_r.y = (int16_t)(ct_r.y + 18);
            cd_r = ct_r;
            cd_r.y = (int16_t)(cs_r.y + 18);
            bd_r.w = 64;
            bd_r.h = 20;
            bd_r.x = (int16_t)(mc.x + mc.w - bd_r.w - 8);
            bd_r.y = (int16_t)(sep_y + 5);

            if (ui_w_radio_event(&ri_r, &r_icons, &view_val, &ev) ||
                ui_w_radio_event(&rl_r, &r_list, &view_val, &ev)) {
                g_icon_view = view_val ? 1 : 0;
                g_top = 0;
                changed = 1;
            } else if (ui_w_checkbox_event(&ct_r, &cb_type, &ev)) {
                if (cb_type.checked) g_col_mask |= FCOL_BIT_TYPE;
                else g_col_mask &= (uint8_t)~FCOL_BIT_TYPE;
                changed = 1;
            } else if (ui_w_checkbox_event(&cs_r, &cb_size, &ev)) {
                if (cb_size.checked) g_col_mask |= FCOL_BIT_SIZE;
                else g_col_mask &= (uint8_t)~FCOL_BIT_SIZE;
                changed = 1;
            } else if (ui_w_checkbox_event(&cd_r, &cb_date, &ev)) {
                if (cb_date.checked) g_col_mask |= FCOL_BIT_DATE;
                else g_col_mask &= (uint8_t)~FCOL_BIT_DATE;
                changed = 1;
            } else if (ui_w_button_event(&bd_r, &b_done, &ev) == 2) {
                break;
            }

            if (changed) {
                g_col_mask |= FCOL_BIT_NAME;
                if (!(g_col_mask & (uint8_t)(1U << g_sort_col))) {
                    g_sort_col = FCOL_NAME;
                    g_sort_desc = 0;
                }
                files_prefs_save();
                sort_entries();
                if (!g_icon_view)
                    rebuild_table(g_last_table_w);
                refresh_menus();
                publish_panel_opts();
                ui_win_invalidate(g_win, 0);
                ui_win_invalidate(mw, 0);
            }
        }
    }

    ui_win_destroy(mw);
    files_prefs_save();
    ui_win_invalidate(g_win, 0);
}

static void handle_menu(uint16_t id)
{
    if (id == CMD_NEW_WIN)
        files_open_window(g_cwd, 1);
    else if (id == CMD_NEW_FOLDER)
        new_folder();
    else if (id == CMD_OPEN)
        open_sel();
    else if (id == CMD_UP)
        go_up();
    else if (id == CMD_CUT)
        copy_sel(1);
    else if (id == CMD_COPY)
        copy_sel(0);
    else if (id == CMD_PASTE)
        paste_clip();
    else if (id == CMD_TRASH)
        trash_sel();
    else if (id == CMD_RENAME)
        rename_sel();
    else if (id == CMD_PUTBACK)
        put_back();
    else if (id == CMD_EMPTY)
        empty_trash();
    else if (id == CMD_SELECT_ALL)
        select_all(0);
    else if (id == CMD_VIEW_ICONS) {
        g_icon_view = 1;
        g_top = 0;
        files_prefs_save();
        refresh_menus();
        publish_panel_opts();
    } else if (id == CMD_VIEW_LIST) {
        g_icon_view = 0;
        g_top = 0;
        rebuild_table(g_last_table_w);
        files_prefs_save();
        refresh_menus();
        publish_panel_opts();
    } else if (id == CMD_VIEW_HIDDEN) {
        ui_set_show_hidden_files(!ui_show_hidden_files());
        load_dir();
        refresh_menus();
    } else if (id == CMD_SETTINGS) {
        files_settings_modal();
    } else if (id == CMD_PROPS) {
        files_show_props();
    } else if (id == CMD_EJECT) {
        files_eject_selected_vol();
    } else if (id == CMD_COL_TYPE) {
        g_col_mask ^= FCOL_BIT_TYPE;
        files_apply_col_mask();
    } else if (id == CMD_COL_SIZE) {
        g_col_mask ^= FCOL_BIT_SIZE;
        files_apply_col_mask();
    } else if (id == CMD_COL_DATE) {
        g_col_mask ^= FCOL_BIT_DATE;
        files_apply_col_mask();
    }
}

static void files_eject_selected_vol(void)
{
    int idx = g_sb.selected;
    if (idx < 0 || idx >= g_place_n)
        return;
    if (!(g_places[idx].flags & UI_SB_EJECT))
        return;
    if (disk_eject_ui(g_place_path[idx]) != 0)
        return;
    files_rebuild_places();
    go_place(PL_HOME);
    files_reload_all();
}

static void files_show_props(void)
{
    char msg[256];
    char date[16];
    int idx = sel_first();

    if (idx >= 0 && idx < g_nents) {
        format_date(g_ents[idx].mtime, date, (int)sizeof(date));
        snprintf(msg, sizeof(msg), "%s\n%s\n%lu bytes\n%s\n%s/%s",
                 g_ents[idx].name,
                 is_dir_mode(g_ents[idx].mode) ? "Folder" : "File",
                 (unsigned long)g_ents[idx].size,
                 date, g_cwd, g_ents[idx].name);
    } else {
        snprintf(msg, sizeof(msg), "Folder\n%s\n%d items", g_cwd, g_nents);
    }
    ui_alert("Properties", msg);
}

static void files_context(int x, int y)
{
    gfx_rect_t c, br, bc, side, list_box, list, sb;
    int hit;

    if (ui_win_content(g_win, &c) != 0)
        return;
    layout(&c, &br, &bc, &side, &list_box, &list, &sb);
    if (gfx_rect_contains(&side, x, y)) {
        int idx = (int)g_sb.sb.pos + (y - (side.y + 2)) / 16;
        if (idx >= 0 && idx < (int)g_sb.count && g_sb.items &&
            (g_sb.items[idx].flags & UI_SB_EJECT)) {
            g_sb.selected = (int16_t)idx;
            ui_win_set_context_menu(g_win, g_ctx_vol, 3);
            ui_win_popup_context(g_win, (int16_t)x, (int16_t)y);
        }
        return;
    }
    if (!g_icon_view && gfx_rect_contains(&list_box, x, y) && y < list_box.y + 16) {
        files_refresh_col_menu();
        ui_win_set_context_menu(g_win, g_ctx_cols, 4);
        ui_win_popup_context(g_win, (int16_t)x, (int16_t)y);
        return;
    }
    hit = hit_entry(&list, x, y);
    if (hit >= 0) {
        if (!g_sel_map[hit])
            select_entry(&list, hit);
        refresh_menus();
        ui_win_set_context_menu(g_win, g_ctx_file, 7);
    } else {
        select_entry(&list, -1);
        refresh_menus();
        ui_win_set_context_menu(g_win, g_ctx_empty, 4);
    }
    ui_win_popup_context(g_win, (int16_t)x, (int16_t)y);
}

static int hit_entry(const gfx_rect_t *list, int x, int y)
{
    int idx;
    if (x < list->x || x >= list->x + list->w ||
        y < list->y || y >= list->y + list->h)
        return -1;
    if (g_icon_view) {
        int cols = icon_cols(list);
        int col = (x - list->x) / ICON_CELL_W;
        int row = (y - list->y) / ICON_CELL_H;
        gfx_rect_t hb;
        if (col < 0 || col >= cols)
            return -1;
        idx = g_top + row * cols + col;
        if (idx < 0 || idx >= g_nents)
            return -1;
        if (entry_hit_bounds(list, idx, &hb) && gfx_rect_contains(&hb, x, y))
            return idx;
        return -1;
    }
    idx = g_top + (y - list->y) / 18;
    return (idx >= 0 && idx < g_nents) ? idx : -1;
}

static int hit_entry_name(const gfx_rect_t *list, int x, int y)
{
    int idx = hit_entry(list, x, y);
    if (idx < 0 || g_icon_view)
        return idx;
    if (x < list->x + 22 + gfx_measure_text(g_ents[idx].name) + 8)
        return idx;
    return -1;
}

static int files_win_count(void)
{
    int i, n = 0;
    for (i = 0; i < FILES_MAX_WINS; i++) {
        if (g_fwins[i] && g_fwins[i]->used)
            n++;
    }
    return n;
}

static files_win_t *files_find_win(uint16_t win_id)
{
    int i;
    if (win_id != 0) {
        for (i = 0; i < FILES_MAX_WINS; i++) {
            if (g_fwins[i] && g_fwins[i]->used &&
                (uint16_t)g_fwins[i]->win == win_id)
                return g_fwins[i];
        }
    }
    {
        int front = ui_win_front();
        if (front > 0) {
            for (i = 0; i < FILES_MAX_WINS; i++) {
                if (g_fwins[i] && g_fwins[i]->used &&
                    g_fwins[i]->win == front)
                    return g_fwins[i];
            }
        }
    }
    for (i = 0; i < FILES_MAX_WINS; i++) {
        if (g_fwins[i] && g_fwins[i]->used)
            return g_fwins[i];
    }
    return 0;
}

static void files_close_win(files_win_t *fw)
{
    int i;
    if (!fw || !fw->used)
        return;
    if (fw->win > 0) {
        ui_scroll_view_cancel(&fw->list_view);
        ui_win_destroy(fw->win);
    }
    for (i = 0; i < FILES_MAX_WINS; i++) {
        if (g_fwins[i] == fw)
            g_fwins[i] = 0;
    }
    if (W == fw)
        W = 0;
    free(fw);
    if (!W)
        W = files_find_win(0);
}

static void files_draw_all(void)
{
    files_win_t *save = W;
    int i;

    for (i = 0; i < FILES_MAX_WINS; i++) {
        if (!g_fwins[i] || !g_fwins[i]->used)
            continue;
        W = g_fwins[i];
        draw();
    }
    W = save;
}

static void files_reload_all(void)
{
    files_win_t *save = W;
    int i;

    g_reload_quiet = 1;
    for (i = 0; i < FILES_MAX_WINS; i++) {
        if (!g_fwins[i] || !g_fwins[i]->used)
            continue;
        W = g_fwins[i];
        load_dir();
        if (g_win > 0)
            ui_win_invalidate(g_win, 0);
    }
    g_reload_quiet = 0;
    W = save;
}

static int files_open_window(const char *path, int cascade)
{
    int i, slot = -1;
    int n = files_win_count();
    files_win_t *fw;
    ui_win_desc_t d;
    gfx_rect_t wa;

    if (n >= FILES_MAX_WINS) {
        ui_alert("Files", "Files can open at most four windows.");
        return -1;
    }
    for (i = 0; i < FILES_MAX_WINS; i++) {
        if (!g_fwins[i]) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return -1;
    fw = (files_win_t *)malloc(sizeof(files_win_t));
    if (!fw)
        return -1;
    memset(fw, 0, sizeof(*fw));
    g_fwins[slot] = fw;
    fw->used = 1;
    files_rebuild_places();
    fw->sb.items = g_places;
    fw->sb.count = (int16_t)g_place_n;
    fw->drag_idx = -1;
    fw->sb_drag = -1;
    files_apply_prefs(fw);
    W = fw;

    ui_get_work_area(&wa);
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_DOCUMENT;
    d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_CLOSE_BTN |
              UI_WF_MIN_BTN | UI_WF_MAX_BTN | UI_WF_FULLSCREEN_BTN |
              UI_WF_SETTINGS_BTN | UI_WF_RESIZABLE | UI_WF_MOVABLE |
              UI_WF_BORDER | UI_WF_SHADOW;
    d.x = (int16_t)(wa.x + 24 + (cascade ? n * 16 : 0));
    d.y = (int16_t)(wa.y + 20 + (cascade ? n * 16 : 0));
    d.w = 360;
    d.h = 240;
    d.min_w = 260;
    d.min_h = 160;
    d.title = "Files";
    if (!cascade)
        ui_win_geom_restore(&d, "files");
    fw->win = ui_win_create(&d);
    if (fw->win < 0) {
        g_fwins[slot] = 0;
        W = files_find_win(0);
        free(fw);
        return -1;
    }
    ui_win_set_icon(fw->win, crisp_app_icon("files"));
    if (!cascade) {
        ui_win_geom_watch(fw->win, "files");
        ui_win_geom_apply(fw->win, "files");
    }
    ui_win_set_overflow(fw->win, UI_OVERFLOW_CLIP);
    {
        gfx_rect_t z = { 0, 0, 0, 0 };
        ui_scroll_view_init(&fw->list_view, fw->win, 0x7E20, &fw->list_sb,
                            &z, &z, files_list_paint, files_list_chrome,
                            files_list_redraw, 0);
    }
    ui_win_set_drop_enabled(fw->win, 1);
    ui_win_accept_drop_mime(fw->win, "text/uri-list");
    if (path && path[0])
        apply_open_arg(path);
    if (!g_cwd[0])
        go_place(PL_HOME);
    refresh_menus();
    ui_win_menu_show(fw->win, 1);
    publish_panel_opts();
    ui_win_invalidate(fw->win, 0);
    return fw->win;
}

int main(int argc, char **argv)
{
    ui_event_t ev;
    gfx_rect_t c, br, bc, side, list_box, list, sb;
    int rows;
    int i;

    if (crisp_maybe_help(argc, argv, "files"))
        return 0;
    if (ui_init() != 0)
        return 1;
    ui_get_metrics(&g_m);
    files_prefs_load();
    if (files_open_window((argc > 1 && argv[1]) ? argv[1] : 0, 0) < 0) {
        ui_shutdown();
        return 1;
    }

    while (files_win_count() > 0) {
        uint16_t pid_opt;
        uint8_t pval;
        int got = ui_wait_event_timeout(&ev, 1000);
        files_win_t *fw;

        if (got <= 0) {
            int old_n = g_place_n;
            files_rebuild_places();
            if (old_n != g_place_n) {
                files_reload_all();
                files_draw_all();
            }
            continue;
        }
        fw = files_find_win(0);
        if (fw)
            W = fw;
        while (crisp_app_panel_poll(&pid_opt, &pval)) {
            if (!W)
                break;
            if (pid_opt == POPT_LIST_VIEW) {
                g_icon_view = pval ? 0 : 1;
                g_top = 0;
                files_prefs_save();
                if (!g_icon_view)
                    rebuild_table(g_last_table_w);
                refresh_menus();
                publish_panel_opts();
                ui_win_invalidate(g_win, 0);
            } else if (pid_opt == POPT_EMPTY_TRASH) {
                empty_trash();
                refresh_menus();
                ui_win_invalidate(g_win, 0);
            }
        }
        if (got <= 0)
            continue;
        if (ev.type == UI_EV_OPEN) {
            char arg[512];
            ui_app_open_arg(arg, (int)sizeof(arg));
            if (files_win_count() > 0) {
                if (files_open_window(arg, 1) < 0 && W) {
                    apply_open_arg(arg);
                    refresh_menus();
                    ui_win_invalidate(g_win, 0);
                }
            } else if (files_open_window(arg, 0) < 0) {
                break;
            }
            continue;
        }
        fw = files_find_win(ev.win);
        if (!fw)
            continue;
        W = fw;
        if (ev.type == UI_EV_CLOSE) {
            files_close_win(fw);
            continue;
        }
        if (ev.type == UI_EV_SETTINGS) {
            files_settings_modal();
            draw();
            continue;
        }
        if (ev.type == UI_EV_CONTEXT) {
            files_context(ev.x, ev.y);
            continue;
        }
        if (ev.type == UI_EV_MENU) {
            if (ev.key == CMD_CLOSE) {
                files_close_win(fw);
                continue;
            }
            handle_menu(ev.key);
            if (W && W->used) {
                refresh_menus();
                if (ev.key == CMD_COL_TYPE || ev.key == CMD_COL_SIZE ||
                    ev.key == CMD_COL_DATE) {
                    gfx_rect_t c2, br2, bc2, side2, list_box2, list2, sb2, table_r;
                    if (ui_win_content(g_win, &c2) == 0) {
                        layout(&c2, &br2, &bc2, &side2, &list_box2, &list2, &sb2);
                        table_r.x = list_box2.x;
                        table_r.y = list_box2.y;
                        table_r.w = (int16_t)(sb2.x + sb2.w - list_box2.x);
                        table_r.h = list_box2.h;
                        files_fast_redraw_table(&table_r);
                    } else {
                        ui_win_invalidate(g_win, 0);
                    }
                } else {
                    ui_win_invalidate(g_win, 0);
                }
            }
            continue;
        }
        if (ev.type == UI_EV_REDRAW) {
            files_draw_all();
            continue;
        }
        if (ev.type == UI_EV_RESIZE) {
            draw();
            continue;
        }
        if (ev.type == UI_EV_DROP) {
            handle_drop(ev.x, ev.y, ev.mods);
            continue;
        }
        if (ui_win_content(g_win, &c) != 0)
            continue;
        layout(&c, &br, &bc, &side, &list_box, &list, &sb);
        if (g_drag_idx >= 0 && ev.win == (uint16_t)g_win) {
            if (ev.type == UI_EV_MOUSE_MOVE) {
                if (!(ev.buttons & 1)) {
                    g_drag_idx = -1;
                    ui_capture_release();
                } else {
                    int dx = ev.x - g_drag_x0;
                    int dy = ev.y - g_drag_y0;
                    if (dx < 0) dx = -dx;
                    if (dy < 0) dy = -dy;
                    if (dx >= 4 || dy >= 4) {
                        int idx = g_drag_idx;
                        g_drag_idx = -1;
                        ui_capture_release();
                        files_begin_drag(idx);
                    }
                }
                continue;
            }
            if (ev.type == UI_EV_MOUSE_UP) {
                g_drag_idx = -1;
                ui_capture_release();
                continue;
            }
        }
        if (g_sb_drag >= 0 && ev.win == (uint16_t)g_win) {
            if (ev.type == UI_EV_MOUSE_MOVE) {
                if (!(ev.buttons & 1)) {
                    g_sb_drag = -1;
                    ui_capture_release();
                } else {
                    int dx = ev.x - g_sb_drag_x0;
                    int dy = ev.y - g_sb_drag_y0;
                    if (dx < 0) dx = -dx;
                    if (dy < 0) dy = -dy;
                    if (dx >= 4 || dy >= 4) {
                        int idx = g_sb_drag;
                        g_sb_drag = -1;
                        ui_capture_release();
                        files_begin_vol_drag(idx);
                    }
                }
                continue;
            }
            if (ev.type == UI_EV_MOUSE_UP) {
                g_sb_drag = -1;
                ui_capture_release();
                continue;
            }
        }
        if (g_marquee && ev.win == (uint16_t)g_win) {
            if (ev.type == UI_EV_MOUSE_MOVE) {
                if (!(ev.buttons & 1)) {
                    ui_outline_hide();
                    ui_capture_release();
                    g_marquee = 0;
                    g_marquee_moved = 0;
                    refresh_menus();
                } else {
                    gfx_rect_t box;
                    uint8_t next[FILES_MAX];
                    int i, vis_end;
                    int cols = g_icon_view ? icon_cols(&list) : 1;
                    marquee_rect(&list, g_marquee_x0, g_marquee_y0, ev.x, ev.y, &box);
                    if (!g_marquee_moved && box.w < 3 && box.h < 3)
                        continue;
                    g_marquee_moved = 1;
                    ui_outline_show(g_win, &box);
                    memcpy(next, g_marquee_base, sizeof(next));
                    vis_end = g_top + cols * vis_rows(&list);
                    if (vis_end > g_nents)
                        vis_end = g_nents;
                    for (i = g_top; i < vis_end; i++) {
                        gfx_rect_t hb;
                        if (entry_hit_bounds(&list, i, &hb) &&
                            gfx_rect_intersect(0, &box, &hb))
                            next[i] = 1;
                    }
                    sel_apply_map(&list, next, -1);
                }
                continue;
            }
            if (ev.type == UI_EV_MOUSE_UP) {
                int was_moved = g_marquee_moved;
                ui_outline_hide();
                ui_capture_release();
                g_marquee = 0;
                g_marquee_moved = 0;
                if (!was_moved && !g_icon_view) {
                    int row_hit = hit_entry(&list, g_marquee_x0, g_marquee_y0);
                    if (row_hit >= 0) {
                        if (ev.mods & (UI_MOD_SHIFT | UI_MOD_CMD))
                            select_toggle(&list, row_hit);
                        else
                            select_entry(&list, row_hit);
                    }
                }
                refresh_menus();
                continue;
            }
        }
        {
            int sbev = ui_w_sidebar_event(&side, &g_sb, &ev);
            if (sbev == UI_SIDEBAR_EV_EJECT) {
                files_eject_selected_vol();
                continue;
            }
            if (sbev && ev.type == UI_EV_MOUSE_DOWN &&
                ev.x < side.x + side.w - SB_W) {
                if (g_drag_idx >= 0) {
                    g_drag_idx = -1;
                    ui_capture_release();
                }
                go_place(g_sb.selected);
                if (g_sb.selected >= 0 && g_sb.selected < g_place_n &&
                    (g_places[g_sb.selected].flags & UI_SB_EJECT)) {
                    g_sb_drag = g_sb.selected;
                    g_sb_drag_x0 = ev.x;
                    g_sb_drag_y0 = ev.y;
                    ui_capture_set(g_win);
                }
                refresh_menus();
                ui_win_invalidate(g_win, 0);
                continue;
            }
            if (sbev) {
                refresh_menus();
                continue;
            }
        }
        if (ui_w_breadcrumb_event(&bc, &g_bc, &ev)) {
            if (g_bc.selected >= 0 && g_bc.selected < g_bc.count)
                go_path(g_bc_paths[g_bc.selected]);
            refresh_menus();
            ui_win_invalidate(g_win, 0);
            continue;
        }
        if (!g_icon_view) {
            gfx_rect_t table_r;
            int tr;

            table_r.x = list_box.x;
            table_r.y = list_box.y;
            table_r.w = (int16_t)(sb.x + sb.w - list_box.x);
            table_r.h = list_box.h;
            if (table_r.w != g_last_table_w)
                rebuild_table(table_r.w);

            if (ev.type == UI_EV_MOUSE_DOWN && ev.win == (uint16_t)g_win &&
                gfx_rect_contains(&br, ev.x, ev.y)) {
                g_up_pressed = 1;
                ui_win_invalidate(g_win, &br);
                continue;
            }
            if (ev.type == UI_EV_MOUSE_UP && ev.win == (uint16_t)g_win && g_up_pressed) {
                g_up_pressed = 0;
                if (gfx_rect_contains(&br, ev.x, ev.y))
                    go_up();
                ui_win_invalidate(g_win, 0);
                continue;
            }

            {
                int32_t old_pos = g_table.sb.pos;
                int16_t old_sel = g_table.selected;

                tr = ui_w_table_event(&table_r, &g_table, &ev);
                if (tr == UI_TABLE_EV_RESIZING)
                    continue;
                if (tr == UI_TABLE_EV_RESIZE) {
                    files_store_table_widths();
                    files_prefs_save();
                    rebuild_table(table_r.w);
                    files_fast_redraw_table(&table_r);
                    continue;
                }
                if (tr == UI_TABLE_EV_HEADER)
                    continue;
                if (tr == UI_TABLE_EV_SORT) {
                    if (g_table.sort_col >= 0 && g_table.sort_col < g_table.cols)
                        g_sort_col = g_tbl_col_ids[g_table.sort_col];
                    g_sort_desc = g_table.sort_desc ? 1 : 0;
                    files_prefs_save();
                    sort_entries();
                    rebuild_table(table_r.w);
                    ui_win_invalidate(g_win, &table_r);
                    continue;
                }
                if (tr == 1 && g_table.selected == old_sel) {
                    if (g_table.sb.pos != old_pos)
                        g_top = (int)g_table.sb.pos;
                    continue;
                }
            }
            if (tr == 1 || tr == 2) {
                if (g_table.selected >= 0 && g_table.selected < g_nents) {
                    if (tr == 1 && (ev.mods & (UI_MOD_SHIFT | UI_MOD_CMD)))
                        select_toggle(&list, g_table.selected);
                    else
                        select_entry(&list, g_table.selected);
                    if (tr == 1 && ev.type == UI_EV_MOUSE_DOWN &&
                        ev.x < table_r.x + table_r.w - SB_W) {
                        g_drag_idx = g_table.selected;
                        g_drag_x0 = ev.x;
                        g_drag_y0 = ev.y;
                        ui_capture_set(g_win);
                    }
                } else {
                    select_entry(&list, -1);
                }
                if (tr == 2)
                    open_sel();
                refresh_menus();
                if (tr == 2)
                    ui_win_invalidate(g_win, 0);
                continue;
            }
            if (ev.type == UI_EV_KEY) {
                if ((ev.mods & UI_MOD_CMD) && (ev.key == 'a' || ev.key == 'A')) {
                    select_all(0);
                    refresh_menus();
                    ui_win_invalidate(g_win, 0);
                } else if (ev.key == UI_KEY_BACK) {
                    go_up();
                    refresh_menus();
                    ui_win_invalidate(g_win, 0);
                }
            }
            continue;
        }
        sync_scroll(&list);
        if (g_icon_view) {
            files_list_geom(&list, &sb);
            if (ui_scroll_view_event(&W->list_view, &ev))
                continue;
        }
        if (ev.type == UI_EV_MOUSE_DOWN && ev.win == (uint16_t)g_win) {
            int hit;
            if (gfx_rect_contains(&br, ev.x, ev.y)) {
                g_up_pressed = 1;
                ui_win_invalidate(g_win, &br);
            } else if (gfx_rect_contains(&list, ev.x, ev.y)) {
                int mod = (ev.mods & (UI_MOD_SHIFT | UI_MOD_CMD)) != 0;
                hit = hit_entry_name(&list, ev.x, ev.y);
                if (hit >= 0) {
                    if (mod)
                        select_toggle(&list, hit);
                    else
                        select_entry(&list, hit);
                    refresh_menus();
                    if (!mod) {
                        g_drag_idx = hit;
                        g_drag_x0 = ev.x;
                        g_drag_y0 = ev.y;
                        ui_capture_set(g_win);
                    }
                } else {
                    g_marquee = 1;
                    g_marquee_moved = 0;
                    g_marquee_x0 = ev.x;
                    g_marquee_y0 = ev.y;
                    if (mod) {
                        memcpy(g_marquee_base, g_sel_map, sizeof(g_marquee_base));
                    } else {
                        memset(g_marquee_base, 0, sizeof(g_marquee_base));
                        select_entry(&list, -1);
                    }
                    ui_capture_set(g_win);
                }
            }
        }
        if (ev.type == UI_EV_MOUSE_UP && ev.win == (uint16_t)g_win) {
            if (g_up_pressed) {
                g_up_pressed = 0;
                if (gfx_rect_contains(&br, ev.x, ev.y))
                    go_up();
                ui_win_invalidate(g_win, 0);
            }
        }
        if (ev.type == UI_EV_DOUBLE_CLICK && ev.win == (uint16_t)g_win) {
            int hit = hit_entry(&list, ev.x, ev.y);
            if (hit >= 0) {
                select_entry(&list, hit);
                open_sel();
            }
            refresh_menus();
            ui_win_invalidate(g_win, 0);
        }
        if (ev.type == UI_EV_KEY) {
            int cols = g_icon_view ? icon_cols(&list) : 1;
            int next_sel = g_sel;
            int nav = 0;
            rows = vis_rows(&list);
            if ((ev.mods & UI_MOD_CMD) && (ev.key == 'a' || ev.key == 'A')) {
                select_all(&list);
                refresh_menus();
                ui_win_invalidate(g_win, 0);
                continue;
            }
            if ((ev.key == UI_KEY_UP || ev.key == UI_KEY_DOWN ||
                 ev.key == UI_KEY_LEFT || ev.key == UI_KEY_RIGHT) &&
                next_sel < 0 && g_nents > 0) {
                next_sel = 0;
                nav = 1;
            } else if (ev.key == UI_KEY_UP && next_sel - cols >= 0) {
                next_sel -= cols;
                nav = 1;
            } else if (ev.key == UI_KEY_DOWN && next_sel + cols < g_nents) {
                next_sel += cols;
                nav = 1;
            } else if (ev.key == UI_KEY_LEFT && g_icon_view && next_sel > 0) {
                next_sel--;
                nav = 1;
            } else if (ev.key == UI_KEY_RIGHT && g_icon_view && next_sel + 1 < g_nents) {
                next_sel++;
                nav = 1;
            } else if (ev.key == UI_KEY_ENTER) {
                open_sel();
            } else if (ev.key == UI_KEY_BACK) {
                go_up();
            }
            if (nav)
                select_entry(&list, next_sel);
            if (g_sel >= 0 && g_sel < g_top)
                g_top = g_icon_view ? (g_sel / cols) * cols : g_sel;
            if (g_sel >= g_top + rows * cols)
                g_top = g_icon_view ? ((g_sel / cols) - rows + 1) * cols
                                    : g_sel - rows + 1;
            if (g_top < 0)
                g_top = 0;
            refresh_menus();
            ui_win_invalidate(g_win, 0);
        }
    }
    crisp_app_panel_clear();
    for (i = 0; i < FILES_MAX_WINS; i++)
        files_close_win(g_fwins[i]);
    ui_shutdown();
    return 0;
}
