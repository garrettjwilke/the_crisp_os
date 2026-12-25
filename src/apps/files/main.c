/*
 * /bin/files — Finder-like file manager for the crisp desktop
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_xdg.h>
#include <crisp_desktop.h>
#include <crisp_help.h>
#include <gen_icons.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#define FILES_MAX 64
#define PATH_MAX_F 120
#define SB_W 14

enum { PL_HOME = 0, PL_ROOT, PL_MNT, PL_TRASH, PL_COUNT };

static const ui_sidebar_item_t g_places[] = {
    { "Home", 0, 0 },
    { "Root", 0, 0 },
    { "Disks", 0, 0 },
    { "Trash", 0, 0 }
};

typedef struct {
    char name[28];
    char label[28];
    uint16_t mode;
    uint32_t size;
} file_ent_t;

static int g_win;
static int g_menus_init;
static ui_metrics_t g_m;
static ui_sidebar_t g_sb;
static file_ent_t g_ents[FILES_MAX];
static int g_nents;
static int g_sel;
static int g_top;
static int g_icon_view = 1;
static char g_cwd[PATH_MAX_F];
static char g_clip[PATH_MAX_F];
static int g_clip_cut;
static char g_status[48];
static int g_up_pressed;
static ui_scrollbar_t g_list_sb;
static ui_breadcrumb_t g_bc;
static const char *g_bc_parts[UI_CRUMB_MAX];
static char g_bc_store[UI_CRUMB_MAX][28];
static char g_bc_paths[UI_CRUMB_MAX][PATH_MAX_F];

static void sync_sidebar(void);
static void load_dir(void);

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
    CMD_VIEW_ICONS,
    CMD_VIEW_LIST
};

static const ui_menu_item_t g_file_items[] = {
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
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_TRASH, 0, "Move to Trash", 0, 0, 0, 0 },
    { CMD_PUTBACK, 0, "Put Back", 0, 0, 0, 0 },
    { CMD_EMPTY, 0, "Empty Trash", 0, 0, 0, 0 }
};

static ui_menu_item_t g_view_items[] = {
    { CMD_VIEW_ICONS, UI_MI_CHECKED, "as Icons", 0, 0, 0, 0 },
    { CMD_VIEW_LIST,  0, "as List",  0, 0, 0, 0 }
};

static ui_menu_t g_menus[] = {
    { "File", g_file_items, 5 },
    { "Edit", g_edit_items, 7 },
    { "View", g_view_items, 2 }
};

static ui_menu_item_t g_ctx_items[] = {
    { CMD_OPEN, 0, "Open", 0, 0, 0, 0 },
    { CMD_RENAME, 0, "Rename", 0, 0, 0, 0 },
    { CMD_TRASH, 0, "Move to Trash", 0, 0, 0, 0 },
    { CMD_PUTBACK, 0, "Put Back", 0, 0, 0, 0 }
};

static void trash_dir(char *out, size_t cap)
{
    char data[96];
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
    char home[96], local[96], data[96], t[PATH_MAX_F], f[PATH_MAX_F], inf[PATH_MAX_F];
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

static void set_status(const char *s)
{
    strncpy(g_status, s, sizeof(g_status) - 1);
    g_status[sizeof(g_status) - 1] = '\0';
}

static void fit_icon_label(char *out, size_t cap, const char *name, int max_w);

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
    g_top = 0;
    d = opendir(g_cwd);
    if (!d) {
        set_status("Cannot open folder");
        return;
    }
    while ((ent = readdir(d)) != NULL && g_nents < FILES_MAX) {
        if (ent->d_name[0] == '.')
            continue;
        strncpy(g_ents[g_nents].name, ent->d_name, sizeof(g_ents[0].name) - 1);
        g_ents[g_nents].name[sizeof(g_ents[0].name) - 1] = '\0';
        fit_icon_label(g_ents[g_nents].label, sizeof(g_ents[0].label),
                       g_ents[g_nents].name, 74);
        g_ents[g_nents].mode = ent->d_mode;
        g_ents[g_nents].size = ent->d_size;
        g_nents++;
    }
    closedir(d);
    sync_sidebar();
    fill_breadcrumb();
    set_status(g_cwd);
}

static void go_place(int idx)
{
    char home[96];
    g_sb.selected = (int16_t)idx;
    if (idx == PL_HOME) {
        crisp_xdg_home(home, sizeof(home));
        strncpy(g_cwd, home, sizeof(g_cwd) - 1);
    } else if (idx == PL_ROOT) {
        strcpy(g_cwd, "/");
    } else if (idx == PL_MNT) {
        strcpy(g_cwd, "/mnt");
    } else {
        ensure_trash();
        trash_files_dir(g_cwd, sizeof(g_cwd));
    }
    g_cwd[sizeof(g_cwd) - 1] = '\0';
    load_dir();
}

static void sync_sidebar(void)
{
    char home[96], trash[PATH_MAX_F];

    crisp_xdg_home(home, sizeof(home));
    trash_files_dir(trash, sizeof(trash));
    if (!strcmp(g_cwd, home))
        g_sb.selected = PL_HOME;
    else if (!strcmp(g_cwd, "/"))
        g_sb.selected = PL_ROOT;
    else if (!strcmp(g_cwd, "/mnt"))
        g_sb.selected = PL_MNT;
    else if (!strcmp(g_cwd, trash))
        g_sb.selected = PL_TRASH;
    else
        g_sb.selected = -1;
}

static void go_path(const char *path)
{
    struct stat st;

    if (!path || path[0] != '/')
        return;
    if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
        set_status("Cannot open folder");
        return;
    }
    strncpy(g_cwd, path, sizeof(g_cwd) - 1);
    g_cwd[sizeof(g_cwd) - 1] = '\0';
    sync_sidebar();
    load_dir();
}

static void apply_open_arg(const char *arg)
{
    if (!arg || !arg[0])
        return;
    if (!strcmp(arg, "--trash"))
        go_place(PL_TRASH);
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
    const char *dot;
    if (is_dir_mode(e->mode))
        return &g_icon_folder;
    dot = strrchr(e->name, '.');
    if (dot && (!strcmp(dot, ".txt") || !strcmp(dot, ".md") || !strcmp(dot, ".log")))
        return &g_icon_file_txt;
    return &g_icon_file_bin;
}

static void layout(const gfx_rect_t *c, gfx_rect_t *tb, gfx_rect_t *bc,
                   gfx_rect_t *side, gfx_rect_t *list, gfx_rect_t *sb, gfx_rect_t *st)
{
    gfx_rect_t rem = *c;
    *tb = gfx_rect_split_top(&rem, 20, 2);
    *bc = gfx_rect_split_top(&rem, 14, 2);
    *st = gfx_rect_split_bottom(&rem, 14, 2);
    *side = rem;
    side->w = 72;
    *list = rem;
    list->x = (int16_t)(rem.x + 76);
    list->w = (int16_t)(rem.w - 76 - SB_W);
    *sb = *list;
    sb->x = (int16_t)(list->x + list->w);
    sb->w = SB_W;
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
    size_t n;
    char tmp[32];

    if (!out || cap == 0)
        return;
    out[0] = '\0';
    if (!name)
        return;
    strncpy(out, name, cap - 1);
    out[cap - 1] = '\0';
    if (gfx_measure_text(out) <= max_w)
        return;
    n = strlen(out);
    while (n > 1) {
        n--;
        memcpy(tmp, out, n);
        tmp[n] = '\0';
        if (n + 2 < sizeof(tmp)) {
            tmp[n] = '.';
            tmp[n + 1] = '.';
            tmp[n + 2] = '\0';
        }
        if (gfx_measure_text(tmp) <= max_w) {
            strncpy(out, tmp, cap - 1);
            out[cap - 1] = '\0';
            return;
        }
    }
}

static void up_btn_rect(const gfx_rect_t *tb, gfx_rect_t *br)
{
    br->x = (int16_t)(tb->x + 2);
    br->y = tb->y;
    br->w = 22;
    br->h = 18;
}

static void refresh_menus(void)
{
    int trash = in_trash();
    g_view_items[0].flags = g_icon_view ? UI_MI_CHECKED : 0;
    g_view_items[1].flags = g_icon_view ? 0 : UI_MI_CHECKED;
    g_edit_items[4].flags = trash ? UI_MI_DISABLED : 0;
    g_edit_items[5].flags = trash ? 0 : UI_MI_DISABLED;
    g_edit_items[6].flags = trash ? 0 : UI_MI_DISABLED;
    g_ctx_items[2].flags = trash ? UI_MI_DISABLED : 0;
    g_ctx_items[3].flags = trash ? 0 : UI_MI_DISABLED;
    if (g_win > 0) {
        if (!g_menus_init) {
            ui_win_set_menu(g_win, g_menus, 3, 0);
            ui_win_set_context_menu(g_win, g_ctx_items, 4);
            g_menus_init = 1;
        } else {
            ui_win_menu_set_item_flags(g_win, CMD_VIEW_ICONS, g_view_items[0].flags);
            ui_win_menu_set_item_flags(g_win, CMD_VIEW_LIST, g_view_items[1].flags);
            ui_win_set_context_menu(g_win, g_ctx_items, 4);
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
    g_list_sb.pos = g_icon_view ? (g_top / cols) : g_top;
    if (g_list_sb.pos < 0)
        g_list_sb.pos = 0;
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

static void select_entry(const gfx_rect_t *list, int new_sel)
{
    int old = g_sel;
    gfx_rect_t r;
    if (old == new_sel)
        return;
    g_sel = new_sel;
    if (old >= 0 && entry_rect(list, old, &r))
        ui_win_invalidate(g_win, &r);
    if (new_sel >= 0 && entry_rect(list, new_sel, &r))
        ui_win_invalidate(g_win, &r);
}

static void draw(void)
{
    gfx_rect_t c, tb, bc, side, list, sb, st, br;
    int i, y, rows;

    if (ui_win_begin_draw(g_win) != 0)
        return;
    if (ui_win_content(g_win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        layout(&c, &tb, &bc, &side, &list, &sb, &st);
        {
            gfx_rect_t fill = c;
            gfx_fill_rect(&fill, GFX_PAT_WHITE);
        }
        up_btn_rect(&tb, &br);
        ui_draw_button(&br, "", g_up_pressed ? UI_BUTTON_PRESSED : 0);
        gfx_draw_icon_size(br.x + 3, br.y + 1, &g_icon_up, GFX_ICON_SMALL);
        ui_w_breadcrumb_draw(&bc, &g_bc);
        ui_w_sidebar_draw(&side, &g_sb);
        {
            gfx_rect_t fill = list;
            gfx_fill_rect(&fill, GFX_PAT_WHITE);
        }
        if (g_icon_view) {
            int cols = icon_cols(&list);
            int vis = cols * vis_rows(&list);
            for (i = 0; i < vis && g_top + i < g_nents; i++) {
                int ri = g_top + i;
                int col = i % cols;
                int row = i / cols;
                int cx = list.x + col * ICON_CELL_W + ICON_CELL_W / 2;
                y = list.y + row * ICON_CELL_H;
                gfx_draw_icon_size(cx - 16, y + 2, icon_for(&g_ents[ri]), GFX_ICON_LARGE);
                if (ri == g_sel) {
                    gfx_rect_t ir = { (int16_t)(cx - 16), (int16_t)(y + 2), 32, 32 };
                    gfx_invert_rect(&ir);
                }
                gfx_draw_icon_label(cx, y + 36, g_ents[ri].label, ri == g_sel);
            }
        } else {
            rows = vis_rows(&list);
            for (i = 0; i < rows && g_top + i < g_nents; i++) {
                int ri = g_top + i;
                y = list.y + i * 18;
                if (ri == g_sel) {
                    gfx_rect_t hi = { list.x, (int16_t)y, list.w, 17 };
                    gfx_fill_rect(&hi, GFX_PAT_BLACK);
                    gfx_draw_icon_size(list.x + 2, y, icon_for(&g_ents[ri]), GFX_ICON_SMALL);
                    gfx_draw_text_ex(list.x + 22, y + 2, g_ents[ri].name, -1,
                                     UI_FONT_BODY, GFX_TEXT_INVERT);
                } else {
                    gfx_draw_icon_size(list.x + 2, y, icon_for(&g_ents[ri]), GFX_ICON_SMALL);
                    gfx_draw_text(list.x + 22, y + 2, g_ents[ri].name);
                }
            }
        }
        sync_scroll(&list);
        ui_draw_scrollbar(&sb, &g_list_sb);
        gfx_draw_text(st.x, st.y, g_status);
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

    if (g_sel < 0 || g_sel >= g_nents)
        return;
    join_path(path, sizeof(path), g_cwd, g_ents[g_sel].name);
    if (stat(path, &st) != 0) {
        set_status("Cannot open");
        return;
    }
    if (S_ISDIR(st.st_mode) || is_dir_mode(g_ents[g_sel].mode)) {
        strncpy(g_cwd, path, sizeof(g_cwd) - 1);
        g_cwd[sizeof(g_cwd) - 1] = '\0';
        load_dir();
    } else if (crisp_open_file(path) != 0) {
        set_status("Cannot open file");
    }
}

static void copy_sel(int cut)
{
    if (g_sel < 0 || g_sel >= g_nents)
        return;
    join_path(g_clip, sizeof(g_clip), g_cwd, g_ents[g_sel].name);
    g_clip_cut = cut;
    ui_clip_set(UI_CLIP_URI, g_clip, (uint16_t)strlen(g_clip));
    set_status(cut ? "Cut" : "Copied");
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
        if (ent->d_name[0] == '.')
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

static void paste_clip(void)
{
    char dst[PATH_MAX_F];
    const char *nm;
    if (!g_clip[0]) {
        int n = ui_clip_get(UI_CLIP_URI, g_clip, sizeof(g_clip) - 1);
        if (n > 0)
            g_clip[n] = '\0';
    }
    if (!g_clip[0])
        return;
    nm = strrchr(g_clip, '/');
    nm = nm ? nm + 1 : g_clip;
    join_path(dst, sizeof(dst), g_cwd, nm);
    if (g_clip_cut) {
        if (rename(g_clip, dst) != 0)
            set_status("Paste failed");
        else
            set_status("Moved");
        g_clip[0] = '\0';
        g_clip_cut = 0;
    } else if (copy_tree(g_clip, dst) != 0) {
        set_status("Paste failed");
    } else {
        set_status("Pasted");
    }
    load_dir();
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
    if (g_sel < 0 || g_sel >= g_nents || in_trash())
        return;
    ensure_trash();
    join_path(src, sizeof(src), g_cwd, g_ents[g_sel].name);
    trash_files_dir(files, sizeof(files));
    join_path(dst, sizeof(dst), files, g_ents[g_sel].name);
    if (rename(src, dst) != 0)
        set_status("Trash failed");
    else {
        write_origin(g_ents[g_sel].name, src);
        set_status("Moved to Trash");
    }
    load_dir();
}

static void put_back(void)
{
    char src[PATH_MAX_F], dst[PATH_MAX_F], inf[PATH_MAX_F], ipath[PATH_MAX_F];
    if (g_sel < 0 || g_sel >= g_nents || !in_trash())
        return;
    join_path(src, sizeof(src), g_cwd, g_ents[g_sel].name);
    if (read_origin(g_ents[g_sel].name, dst, sizeof(dst)) != 0) {
        set_status("No original path");
        return;
    }
    if (rename(src, dst) != 0)
        set_status("Put Back failed");
    else {
        trash_info_dir(inf, sizeof(inf));
        join_path(ipath, sizeof(ipath), inf, g_ents[g_sel].name);
        unlink(ipath);
        set_status("Put Back");
    }
    load_dir();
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
            if (ent->d_name[0] == '.')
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
            if (ent->d_name[0] == '.')
                continue;
            join_path(path, sizeof(path), inf, ent->d_name);
            unlink(path);
        }
        closedir(d);
    }
    set_status("Trash emptied");
    load_dir();
}

static void rename_sel(void)
{
    char name[28];
    char src[PATH_MAX_F], dst[PATH_MAX_F];

    if (g_sel < 0 || g_sel >= g_nents)
        return;
    strncpy(name, g_ents[g_sel].name, sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    if (ui_prompt("Rename", "New name:", name, (int)sizeof(name)) != 0)
        return;
    if (!name[0] || strchr(name, '/')) {
        set_status("Invalid name");
        return;
    }
    join_path(src, sizeof(src), g_cwd, g_ents[g_sel].name);
    join_path(dst, sizeof(dst), g_cwd, name);
    if (rename(src, dst) != 0)
        set_status("Rename failed");
    else
        set_status("Renamed");
    load_dir();
}

enum {
    POPT_LIST_VIEW = 1,
    POPT_EMPTY_TRASH = 2
};

static void publish_panel_opts(void)
{
    crisp_app_panel_opt_t opts[2];

    memset(opts, 0, sizeof(opts));
    opts[0].id = POPT_LIST_VIEW;
    opts[0].kind = CRISP_POPT_TOGGLE;
    opts[0].value = g_icon_view ? 0 : 1;
    strcpy(opts[0].label, "List view");

    opts[1].id = POPT_EMPTY_TRASH;
    opts[1].kind = CRISP_POPT_ACTION;
    opts[1].value = 0;
    strcpy(opts[1].label, "Empty Trash");

    crisp_app_panel_publish("Files", opts, 2);
}

static void handle_menu(uint16_t id)
{
    if (id == CMD_OPEN)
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
    else if (id == CMD_VIEW_ICONS) {
        g_icon_view = 1;
        g_top = 0;
        refresh_menus();
        publish_panel_opts();
    } else if (id == CMD_VIEW_LIST) {
        g_icon_view = 0;
        g_top = 0;
        refresh_menus();
        publish_panel_opts();
    }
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
        if (col < 0 || col >= cols)
            return -1;
        idx = g_top + row * cols + col;
        return (idx >= 0 && idx < g_nents) ? idx : -1;
    }
    idx = g_top + (y - list->y) / 18;
    return (idx >= 0 && idx < g_nents) ? idx : -1;
}

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa, c, tb, bc, side, list, sb, st;
    int rows;

    if (crisp_maybe_help(argc, argv, "files"))
        return 0;
    if (ui_init() != 0)
        return 1;
    ui_get_metrics(&g_m);
    ui_get_work_area(&wa);
    memset(&g_sb, 0, sizeof(g_sb));
    g_sb.items = g_places;
    g_sb.count = PL_COUNT;
    memset(&g_list_sb, 0, sizeof(g_list_sb));
    memset(&g_bc, 0, sizeof(g_bc));
    ensure_trash();
    if (argc > 1 && argv[1]) {
        apply_open_arg(argv[1]);
        if (!g_cwd[0])
            go_place(PL_HOME);
    } else
        go_place(PL_HOME);

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_DOCUMENT;
    d.x = (int16_t)(wa.x + 24);
    d.y = (int16_t)(wa.y + 20);
    d.w = 360;
    d.h = 240;
    d.min_w = 260;
    d.min_h = 160;
    d.title = "Files";
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_icon(g_win, crisp_app_icon("files"));
    ui_win_set_overflow(g_win, UI_OVERFLOW_CLIP);
    refresh_menus();
    ui_win_menu_show(g_win, 1);
    publish_panel_opts();

    for (;;) {
        uint16_t pid_opt;
        uint8_t pval;
        int got = ui_wait_event_timeout(&ev, 200);

        while (crisp_app_panel_poll(&pid_opt, &pval)) {
            if (pid_opt == POPT_LIST_VIEW) {
                g_icon_view = pval ? 0 : 1;
                g_top = 0;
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
        if (ev.type == UI_EV_CLOSE)
            break;
        if (ev.type == UI_EV_MENU || ev.type == UI_EV_CONTEXT) {
            if (ev.key == CMD_CLOSE)
                break;
            handle_menu(ev.key);
            refresh_menus();
            ui_win_invalidate(g_win, 0);
            continue;
        }
        if (ev.type == UI_EV_OPEN) {
            char arg[96];
            ui_app_open_arg(arg, (int)sizeof(arg));
            apply_open_arg(arg);
            refresh_menus();
            ui_win_invalidate(g_win, 0);
            continue;
        }
        if (ev.type == UI_EV_REDRAW || ev.type == UI_EV_RESIZE) {
            refresh_menus();
            draw();
            continue;
        }
        if (ui_win_content(g_win, &c) != 0)
            continue;
        layout(&c, &tb, &bc, &side, &list, &sb, &st);
        if (ui_w_sidebar_event(&side, &g_sb, &ev)) {
            go_place(g_sb.selected);
            refresh_menus();
            ui_win_invalidate(g_win, 0);
            continue;
        }
        if (ui_w_breadcrumb_event(&bc, &g_bc, &ev)) {
            if (g_bc.selected >= 0 && g_bc.selected < g_bc.count)
                go_path(g_bc_paths[g_bc.selected]);
            refresh_menus();
            ui_win_invalidate(g_win, 0);
            continue;
        }
        sync_scroll(&list);
        if (ui_scrollbar_event(&sb, &g_list_sb, &ev)) {
            int cols = g_icon_view ? icon_cols(&list) : 1;
            g_top = g_icon_view ? g_list_sb.pos * cols : g_list_sb.pos;
            ui_win_invalidate(g_win, 0);
            continue;
        }
        if (ev.type == UI_EV_MOUSE_DOWN && ev.win == (uint16_t)g_win) {
            gfx_rect_t br;
            int hit;
            up_btn_rect(&tb, &br);
            if (gfx_rect_contains(&br, ev.x, ev.y)) {
                g_up_pressed = 1;
                ui_win_invalidate(g_win, &br);
            } else {
                hit = hit_entry(&list, ev.x, ev.y);
                if (hit >= 0)
                    select_entry(&list, hit);
                else if (ev.x >= list.x && ev.y >= list.y)
                    select_entry(&list, -1);
            }
        }
        if (ev.type == UI_EV_MOUSE_UP && ev.win == (uint16_t)g_win) {
            gfx_rect_t br;
            up_btn_rect(&tb, &br);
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
                g_sel = hit;
                open_sel();
            }
            refresh_menus();
            ui_win_invalidate(g_win, 0);
        }
        if (ev.type == UI_EV_KEY) {
            int cols = g_icon_view ? icon_cols(&list) : 1;
            rows = vis_rows(&list);
            if ((ev.key == UI_KEY_UP || ev.key == UI_KEY_DOWN ||
                 ev.key == UI_KEY_LEFT || ev.key == UI_KEY_RIGHT) &&
                g_sel < 0 && g_nents > 0)
                g_sel = 0;
            else if (ev.key == UI_KEY_UP && g_sel - cols >= 0)
                g_sel -= cols;
            else if (ev.key == UI_KEY_DOWN && g_sel + cols < g_nents)
                g_sel += cols;
            else if (ev.key == UI_KEY_LEFT && g_icon_view && g_sel > 0)
                g_sel--;
            else if (ev.key == UI_KEY_RIGHT && g_icon_view && g_sel + 1 < g_nents)
                g_sel++;
            else if (ev.key == UI_KEY_ENTER)
                open_sel();
            else if (ev.key == UI_KEY_BACK)
                go_up();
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
    ui_win_destroy(g_win);
    ui_shutdown();
    return 0;
}
