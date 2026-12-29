/*
 * /apps/bin/crisp-disk — Disk Utility for the crisp OS
 *
 * Shows, renames, formats, images, ejects, and tests disks through the
 * shared disk API. The system disks are shown read-only.
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_disk.h>
#include <crisp_help.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#define MAX_DISKS 16
#define MAX_FS    4
#define TIMER_POLL 1
#define POLL_MS   2000

enum {
    CMD_CLOSE = 1,
    CMD_FORMAT,
    CMD_MOUNT,
    CMD_EJECT,
    CMD_TEST,
    CMD_MOUNT_IMG,
    CMD_WRITE_IMG,
    CMD_READ_IMG,
    CMD_REFRESH
};

enum { B_FORMAT, B_MOUNT, B_EJECT, B_TEST, B_COUNT };

static const ui_menu_item_t g_menu_items[] = {
    { CMD_FORMAT, 0, "Format...", 0, 0, 0, 0 },
    { CMD_MOUNT, 0, "Mount", 0, 0, 0, 0 },
    { CMD_EJECT, 0, "Eject", 'e', UI_MOD_CMD, 0, 0 },
    { CMD_TEST, 0, "Test", 0, 0, 0, 0 },
    { 0, UI_MI_SEPARATOR, 0, 0, 0, 0, 0 },
    { CMD_MOUNT_IMG, 0, "Mount Image...", 'o', UI_MOD_CMD, 0, 0 },
    { CMD_WRITE_IMG, 0, "Write Image...", 0, 0, 0, 0 },
    { CMD_READ_IMG, 0, "Save Image...", 0, 0, 0, 0 },
    { 0, UI_MI_SEPARATOR, 0, 0, 0, 0, 0 },
    { CMD_REFRESH, 0, "Refresh", 'r', UI_MOD_CMD, 0, 0 },
    { CMD_CLOSE, 0, "Close", 'w', UI_MOD_CMD, 0, 0 }
};
static const ui_menu_t g_menus[] = {
    { "Disk", g_menu_items, 11 }
};

typedef struct {
    disk_info_t info;
    char        fs[DISK_NAME_MAX];
    char        fsname[DISK_NAME_MAX];
    char        label[DISK_LABEL_MAX];
    char        path[DISK_PATH_MAX];
    uint32_t    free_kb;
    uint8_t     mounted;
    uint8_t     has_free;
    uint8_t     can_rename;
    uint8_t     ejectable;
} entry_t;

typedef struct {
    gfx_rect_t side, img, pane, name, rename, btn[B_COUNT], status;
    int        info_y;
} layout_t;

/* Kernel calls share this stack, so large buffers live here. */
static entry_t     g_ent[MAX_DISKS];
static disk_info_t g_raw[MAX_DISKS];
static vol_info_t  g_vols[MAX_DISKS];
static disk_poll_t g_poll;
static ui_sidebar_item_t g_items[MAX_DISKS];
static char        g_item_text[MAX_DISKS][40];
static int8_t      g_item_ent[MAX_DISKS];
static ui_sidebar_t g_side;
static char        g_path[256];
static char        g_msg[160];
static uint8_t     g_wbuf[512], g_rbuf[512];

static int  g_win;
static int  g_n;
static int  g_sel = -1;
static int  g_quit;
static int  g_fh = 12;
static uint32_t g_sig;
static char g_status[80];

static ui_textfield_t g_name_tf;
static char g_name[DISK_LABEL_MAX];
static ui_button_t g_img_btn = { "Mount Image...", 0, 0, 0 };
static ui_button_t g_rename_btn = { "Rename", 0, 0, 0 };
static ui_button_t g_btn[B_COUNT] = {
    { "Format...", 0, 0, 0 },
    { "Mount", 0, 0, 0 },
    { "Eject", 0, 0, 0 },
    { "Test", 0, 0, 0 }
};
static const uint8_t g_btn_cmd[B_COUNT] = { CMD_FORMAT, CMD_MOUNT, CMD_EJECT, CMD_TEST };

static void draw(void);

/* ---- Helpers ---- */

static void copy_str(char *dst, const char *src, int cap)
{
    strncpy(dst, src, (size_t)cap - 1);
    dst[cap - 1] = '\0';
}

static gfx_rect_t rect(int x, int y, int w, int h)
{
    gfx_rect_t r;
    r.x = (int16_t)x;
    r.y = (int16_t)y;
    r.w = (int16_t)(w > 0 ? w : 0);
    r.h = (int16_t)(h > 0 ? h : 0);
    return r;
}

static void text_fit(int x, int y, int w, const char *s)
{
    char buf[96];

    if (!s[0] || w <= 0)
        return;
    if (gfx_measure_text(s) <= w) {
        gfx_draw_text(x, y, s);
        return;
    }
    gfx_truncate_text(s, buf, sizeof(buf), w, "...");
    gfx_draw_text(x, y, buf);
}

static void alert(const char *msg)
{
    ui_alert("Disk Utility", msg);
}

/* Repaint now, before a dialog or busy box covers the window. */
static void redraw_now(void)
{
    ui_win_invalidate(g_win, 0);
    draw();
}

static void set_status(const char *s)
{
    copy_str(g_status, s, sizeof(g_status));
}

static int is_floppy(const entry_t *e)
{
    return !e->info.image && e->info.name[0] == 'f' && e->info.name[1] == 'd';
}

static int is_protected(const entry_t *e)
{
    const char *n = e->info.name;

    if (e->info.flags & DISK_F_PROTECTED)
        return 1;
    /* Also guard by name and path in case the kernel is older. */
    if (!strcmp(n, "root") || !strcmp(n, "hdroot") || !strcmp(n, "boot"))
        return 1;
    if (n[0] == 's' && n[1] == 'd' && n[2] >= '0' && n[2] <= '3' && !n[3])
        return 1;
    return !strcmp(e->path, "/") || !strcmp(e->path, "/apps") ||
           !strcmp(e->path, "/home") || !strcmp(e->path, "/wiki");
}

static int is_writable(const entry_t *e)
{
    return e && e->info.present && !is_protected(e) &&
           !(e->info.flags & DISK_F_LOCKED);
}

static int fs_allowed(const char *fs, uint32_t sectors)
{
    if (!strcmp(fs, "crispfs"))
        return 1;
    if (!strcmp(fs, "fat"))
        return sectors > 0 && sectors <= 2880U;
    if (!strcmp(fs, "hfs"))
        return sectors == 1600U || sectors == 2880U;
    if (!strcmp(fs, "hfs+"))
        return sectors > 2880U;
    return 0;
}

static int name_limit(const char *fs)
{
    if (!strcmp(fs, "fat"))
        return 11;
    if (!strcmp(fs, "hfs") || !strcmp(fs, "hfs+"))
        return 27;
    return 31;
}

static const char *fs_title(const char *fs)
{
    if (!strcmp(fs, "hfs"))
        return "HFS (Mac OS Standard)";
    if (!strcmp(fs, "hfs+"))
        return "HFS+ (Mac OS Extended)";
    if (!strcmp(fs, "fat"))
        return "FAT (MS-DOS)";
    if (!strcmp(fs, "fat12"))
        return "FAT12 (MS-DOS)";
    if (!strcmp(fs, "fat16"))
        return "FAT16 (MS-DOS)";
    if (!strcmp(fs, "fat32"))
        return "FAT32 (MS-DOS)";
    return fs;
}

static void fmt_kb(char *out, int cap, uint32_t kb)
{
    if (kb < 2048U)
        snprintf(out, (size_t)cap, "%lu KB", (unsigned long)kb);
    else if (kb < 2048U * 1024U)
        snprintf(out, (size_t)cap, "%lu.%lu MB", (unsigned long)(kb / 1024U),
                 (unsigned long)((kb % 1024U) * 10U / 1024U));
    else
        snprintf(out, (size_t)cap, "%lu.%lu GB", (unsigned long)(kb >> 20),
                 (unsigned long)(((kb >> 10) & 1023U) * 10U / 1024U));
}

static const char *display_name(const entry_t *e)
{
    const char *n = e->info.name;

    if (e->label[0])
        return e->label;
    if (!strcmp(n, "boot"))
        return "crisp Boot";
    if (!strcmp(n, "hdroot"))
        return "crisp OS";
    if (is_floppy(e)) {
        if (n[2] == '1')
            return e->info.present ? "Floppy Disk 2" : "Floppy Drive 2";
        return e->info.present ? "Floppy Disk" : "Floppy Drive";
    }
    if (e->info.image)
        return "Disk Image";
    return n;
}

/* Trim spaces and check the characters a volume name may hold. */
static int clean_name(char *out, const char *in, const char *fs)
{
    int n, i, max = name_limit(fs);

    while (*in == ' ')
        in++;
    copy_str(out, in, DISK_LABEL_MAX);
    n = (int)strlen(out);
    while (n > 0 && out[n - 1] == ' ')
        out[--n] = '\0';
    if (n > max) {
        out[max] = '\0';
        n = max;
    }
    for (i = 0; i < n; i++) {
        if (out[i] < ' ' || out[i] > '~' || out[i] == '/' || out[i] == ':')
            return 0;
    }
    return n > 0;
}

static void tf_set(ui_textfield_t *tf, char *buf, const char *s, int limit)
{
    memset(tf, 0, sizeof(*tf));
    copy_str(buf, s, limit + 1);
    tf->buf = buf;
    tf->cap = (uint16_t)(limit + 1);
    tf->len = (uint16_t)strlen(buf);
    tf->cursor = tf->sel = tf->len;
    tf->placeholder = "Disk name";
}

static entry_t *selected(void)
{
    return (g_sel >= 0 && g_sel < g_n) ? &g_ent[g_sel] : 0;
}

/* ---- Disk list ---- */

static uint32_t hash(uint32_t h, const void *p, int n)
{
    const uint8_t *b = (const uint8_t *)p;
    while (n-- > 0)
        h = h * 31U + *b++;
    return h;
}

/* Read the disk and volume tables and return a signature of their state. */
static int load_tables(int refresh, int *nvol)
{
    uint32_t h = 5381;
    int n = refresh ? disk_list(g_raw, MAX_DISKS) : disk_list_cached(g_raw, MAX_DISKS);
    int i;

    if (n < 0)
        n = 0;
    *nvol = vol_list(g_vols, MAX_DISKS);
    if (*nvol < 0)
        *nvol = 0;
    for (i = 0; i < n; i++) {
        h = hash(h, g_raw[i].name, (int)strlen(g_raw[i].name) + 1);
        h = hash(h, &g_raw[i].present, 1);
    }
    for (i = 0; i < *nvol; i++) {
        h = hash(h, g_vols[i].dev, (int)strlen(g_vols[i].dev) + 1);
        h = hash(h, g_vols[i].path, (int)strlen(g_vols[i].path) + 1);
        h = hash(h, g_vols[i].label, (int)strlen(g_vols[i].label) + 1);
    }
    g_sig = h;
    return n;
}

static void probe_entry(entry_t *e)
{
    if (is_floppy(e) && disk_poll(e->info.name[2] - '0', &g_poll, DISK_POLL_QUERY) == 0 &&
        (g_poll.state == DISK_MEDIA_BLANK || g_poll.state == DISK_MEDIA_BUSY))
        return;
    if (disk_probe(e->info.name, e->fs, sizeof(e->fs)) != 0)
        e->fs[0] = '\0';
    copy_str(e->fsname, e->fs, sizeof(e->fsname));
}

static void fill_entry(entry_t *e, const disk_info_t *d, int nvol)
{
    struct statfs sf;
    int v;

    memset(e, 0, sizeof(*e));
    e->info = *d;
    if (!d->present)
        return;
    for (v = 0; v < nvol; v++) {
        const vol_info_t *vol = &g_vols[v];
        if (strcmp(vol->dev, d->name) != 0)
            continue;
        e->mounted = 1;
        e->can_rename = vol->can_rename;
        e->ejectable = vol->ejectable;
        copy_str(e->fs, vol->type, sizeof(e->fs));
        copy_str(e->fsname, vol->type, sizeof(e->fsname));
        copy_str(e->label, vol->label, sizeof(e->label));
        copy_str(e->path, vol->path, sizeof(e->path));
        if (statfs(vol->path, &sf) == 0) {
            if (sf.f_fsname[0])
                copy_str(e->fsname, sf.f_fsname, sizeof(e->fsname));
            /* Only crispfs tracks free space. */
            if (!strcmp(e->fs, "crispfs") && sf.f_bsize) {
                e->has_free = 1;
                e->free_kb = sf.f_bsize >= 1024U ? sf.f_bfree * (sf.f_bsize / 1024U)
                                                 : sf.f_bfree / (1024U / sf.f_bsize);
            }
        }
        return;
    }
    probe_entry(e);
}

static void add_group(int group, const char *title)
{
    int i, first = 1;

    for (i = 0; i < g_n; i++) {
        const entry_t *e = &g_ent[i];
        int g = is_protected(e) ? 0 : (e->info.image ? 2 : 1);
        int k = g_side.count;
        if (g != group)
            continue;
        if (first && k < MAX_DISKS - 1) {
            g_items[k].label = title;
            g_items[k].header = 1;
            g_items[k].flags = 0;
            g_item_ent[k] = -1;
            g_side.count = (int16_t)++k;
            first = 0;
        }
        if (k >= MAX_DISKS)
            return;
        copy_str(g_item_text[k], display_name(e), sizeof(g_item_text[k]));
        g_items[k].label = g_item_text[k];
        g_items[k].header = 0;
        g_items[k].flags = 0;
        g_item_ent[k] = (int8_t)i;
        g_side.count = (int16_t)(k + 1);
    }
}

static int find_dev(const char *dev)
{
    int i;
    for (i = 0; i < g_n; i++) {
        if (!strcmp(g_ent[i].info.name, dev))
            return i;
    }
    return -1;
}

static int preferred(void)
{
    int i;
    for (i = 0; i < g_n; i++) {
        if (is_floppy(&g_ent[i]) && g_ent[i].info.present)
            return i;
    }
    for (i = 0; i < g_n; i++) {
        if (g_ent[i].info.present && !is_protected(&g_ent[i]))
            return i;
    }
    return g_n ? 0 : -1;
}

static int name_changed(void)
{
    const entry_t *e = selected();
    return e && e->can_rename && strcmp(g_name, e->label) != 0;
}

static void enable(ui_button_t *b, int cmd, int on)
{
    b->flags = on ? 0 : UI_W_DISABLED;
    b->pressed = 0;
    if (cmd)
        ui_win_menu_set_item_flags(g_win, (uint16_t)cmd, on ? 0 : UI_MI_DISABLED);
}

static void update_controls(void)
{
    const entry_t *e = selected();
    int open = e && e->info.present && !is_protected(e);
    int rw = is_writable(e);
    int i;

    g_side.selected = -1;
    for (i = 0; i < g_side.count; i++) {
        if (g_sel >= 0 && g_item_ent[i] == g_sel)
            g_side.selected = (int16_t)i;
    }
    if (e && e->can_rename && rw) {
        tf_set(&g_name_tf, g_name, e->label, name_limit(e->fs));
    } else {
        tf_set(&g_name_tf, g_name, e ? display_name(e) : "", 31);
        g_name_tf.flags = UI_W_DISABLED;
    }
    enable(&g_rename_btn, 0, 0);
    g_btn[B_MOUNT].label = (e && e->mounted) ? "Unmount" : "Mount";
    enable(&g_btn[B_FORMAT], CMD_FORMAT, rw);
    enable(&g_btn[B_MOUNT], CMD_MOUNT, open && e->fs[0] && (e->mounted ? e->ejectable : 1));
    enable(&g_btn[B_EJECT], CMD_EJECT,
           open && (is_floppy(e) || e->info.image || e->ejectable));
    enable(&g_btn[B_TEST], CMD_TEST, rw && e->fs[0]);
    ui_win_menu_set_item_flags(g_win, CMD_WRITE_IMG, rw ? 0 : UI_MI_DISABLED);
    ui_win_menu_set_item_flags(g_win, CMD_READ_IMG, open ? 0 : UI_MI_DISABLED);
}

static void refresh(const char *want)
{
    char keep[DISK_NAME_MAX];
    int n, nvol, i;

    copy_str(keep, want ? want : (selected() ? selected()->info.name : ""), sizeof(keep));
    n = load_tables(1, &nvol);
    g_n = 0;
    for (i = 0; i < n; i++) {
        if (g_raw[i].flags & DISK_F_CONTAINER)
            continue;
        fill_entry(&g_ent[g_n++], &g_raw[i], nvol);
    }
    g_side.items = g_items;
    g_side.count = 0;
    g_side.sb.pos = 0;
    add_group(0, "System");
    add_group(1, "Disks");
    add_group(2, "Images");
    g_sel = keep[0] ? find_dev(keep) : -1;
    if (g_sel < 0)
        g_sel = preferred();
    update_controls();
}

/* ---- Drawing ---- */

static void layout(const gfx_rect_t *c, layout_t *l)
{
    int side_w = c->w / 3;
    int x, w, y, bw, i;
    int row = g_fh + 4;

    if (side_w > 170)
        side_w = 170;
    l->status = rect(0, c->h - (g_fh + 6), c->w, g_fh + 6);
    l->img = rect(2, l->status.y - 24, side_w - 4, 18);
    l->side = rect(0, 0, side_w, l->img.y - 6);
    x = side_w + 10;
    w = c->w - x - 6;
    l->pane = rect(x, 0, w, l->status.y);
    l->rename = rect(x + w - 62, 11, 62, 18);
    l->name = rect(x + 40, 11, w - 40 - 68, 18);
    l->info_y = 48;
    y = l->info_y + 6 * row + 10;
    bw = (w - 6) / 2;
    for (i = 0; i < B_COUNT; i++)
        l->btn[i] = rect(x + (i & 1) * (bw + 6), y + (i >> 1) * 24, bw, 18);
}

static void info_row(const layout_t *l, int i, const char *key, const char *val)
{
    int y = l->info_y + i * (g_fh + 4);
    gfx_draw_bold(l->pane.x, y, key);
    text_fit(l->pane.x + 72, y, l->pane.w - 72, val);
}

static void draw_pane(const layout_t *l, const entry_t *e)
{
    char buf[64];
    const char *state;
    int i, r = 0;

    if (!e) {
        gfx_draw_text(l->pane.x, 14, "No disks found.");
        return;
    }
    gfx_draw_icon_size(l->pane.x, 4, ui_app_icon("disk"), GFX_ICON_LARGE);
    if (g_name_tf.flags & UI_W_DISABLED) {
        gfx_rect_t clip = rect(l->name.x, 0, l->pane.w - 40, 40);
        if (gfx_push_clip(&clip) == 0) {
            gfx_draw_header(l->name.x, 12, g_name);
            gfx_pop_clip();
        }
    } else {
        ui_w_textfield_draw(&l->name, &g_name_tf);
        ui_w_button_draw(&l->rename, &g_rename_btn);
    }
    gfx_hline(l->pane.x, 41, l->pane.w);

    info_row(l, r++, "Format", !e->info.present ? "-" :
             (e->fs[0] ? fs_title(e->fsname) : "Unformatted"));
    strcpy(buf, "-");
    if (e->info.present)
        fmt_kb(buf, sizeof(buf), e->info.sectors / 2U);
    info_row(l, r++, "Size", buf);
    if (e->has_free) {
        fmt_kb(buf, sizeof(buf), e->free_kb);
        info_row(l, r++, "Available", buf);
    }
    snprintf(buf, sizeof(buf), "%s (%s)",
             e->info.image ? "Disk image" : (is_floppy(e) ? "Floppy" : "Hard disk"),
             e->info.name);
    info_row(l, r++, "Device", buf);
    info_row(l, r++, "Mounted at", e->mounted ? e->path : "Not mounted");
    if (!e->info.present)
        state = "No disk inserted";
    else if (is_protected(e))
        state = "Protected system disk";
    else if (e->info.flags & DISK_F_LOCKED)
        state = "Locked (read-only)";
    else
        state = "Read and write";
    info_row(l, r++, "Access", state);

    gfx_hline(l->pane.x, l->btn[0].y - 7, l->pane.w);
    for (i = 0; i < B_COUNT; i++)
        ui_w_button_draw(&l->btn[i], &g_btn[i]);
}

static void draw(void)
{
    gfx_rect_t c;
    layout_t l;
    ui_statusbar_t st;

    if (ui_win_content(g_win, &c) != 0 || ui_win_begin_draw(g_win) != 0)
        return;
    layout(&c, &l);
    memset(&st, 0, sizeof(st));
    st.text = g_status;
    do {
        ui_w_sidebar_draw(&l.side, &g_side);
        ui_w_button_draw(&l.img, &g_img_btn);
        draw_pane(&l, selected());
        ui_w_statusbar_draw(&l.status, &st);
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
}

/* ---- Format window ---- */

typedef struct {
    ui_textfield_t tf;
    char           name[DISK_LABEL_MAX];
    ui_radio_t     radio[MAX_FS];
    char           fs[MAX_FS][DISK_NAME_MAX];
    int            nfs;
    int16_t        choice;
    ui_button_t    ok, cancel;
    char           warn[64];
} format_t;

typedef struct {
    gfx_rect_t name, radio[MAX_FS], ok, cancel;
    int        fs_y, warn_y;
} fmt_layout_t;

static format_t g_fmt;

static void fmt_layout(const gfx_rect_t *c, fmt_layout_t *l)
{
    int i, y = 8 + g_fh + 4;

    l->name = rect(8, y, c->w - 16, 18);
    l->fs_y = y + 28;
    y = l->fs_y + g_fh + 4;
    for (i = 0; i < g_fmt.nfs; i++, y += 18)
        l->radio[i] = rect(12, y, c->w - 24, 16);
    l->warn_y = y + 8;
    l->ok = rect(c->w - 80, c->h - 26, 72, 18);
    l->cancel = rect(c->w - 160, c->h - 26, 72, 18);
}

static void fmt_draw(int win)
{
    gfx_rect_t c;
    fmt_layout_t l;
    int i;

    if (ui_win_content(win, &c) != 0 || ui_win_begin_draw(win) != 0)
        return;
    fmt_layout(&c, &l);
    do {
        gfx_draw_bold(8, 8, "Name");
        ui_w_textfield_draw(&l.name, &g_fmt.tf);
        gfx_draw_bold(8, l.fs_y, "File system");
        for (i = 0; i < g_fmt.nfs; i++)
            ui_w_radio_draw(&l.radio[i], &g_fmt.radio[i], g_fmt.choice);
        text_fit(8, l.warn_y, c.w - 16, g_fmt.warn);
        ui_w_button_draw(&l.cancel, &g_fmt.cancel);
        ui_w_button_draw(&l.ok, &g_fmt.ok);
    } while (ui_win_more_draw(win));
    ui_win_end_draw();
}

static void fmt_sync(void)
{
    char tmp[DISK_LABEL_MAX];
    int limit = name_limit(g_fmt.fs[g_fmt.choice]);

    g_fmt.tf.cap = (uint16_t)(limit + 1);
    if (g_fmt.tf.len > limit) {
        g_fmt.name[limit] = '\0';
        g_fmt.tf.len = (uint16_t)limit;
        g_fmt.tf.cursor = g_fmt.tf.sel = g_fmt.tf.len;
        g_fmt.tf.scroll_x = 0;
    }
    g_fmt.ok.flags = (uint16_t)(UI_W_DEFAULT |
        (clean_name(tmp, g_fmt.name, g_fmt.fs[g_fmt.choice]) ? 0 : UI_W_DISABLED));
}

/* Returns 1 when the user confirmed. */
static int fmt_dialog(const entry_t *e)
{
    fs_type_info_t types[8];
    ui_win_desc_t d;
    ui_event_t ev;
    int n, i, nvol, win, done = 0, result = 0, fat_busy = 0;

    memset(&g_fmt, 0, sizeof(g_fmt));
    nvol = vol_list(g_vols, MAX_DISKS);
    for (i = 0; i < nvol; i++) {
        if (!strcmp(g_vols[i].type, "fat") && strcmp(g_vols[i].dev, e->info.name) != 0)
            fat_busy = 1;
    }
    n = disk_fstypes(types, 8);
    for (i = 0; i < n && g_fmt.nfs < MAX_FS; i++) {
        int k = g_fmt.nfs;
        if (!types[i].can_format || !fs_allowed(types[i].name, e->info.sectors))
            continue;
        /* The kernel mounts one FAT volume at a time. */
        if (fat_busy && !strcmp(types[i].name, "fat"))
            continue;
        copy_str(g_fmt.fs[k], types[i].name, sizeof(g_fmt.fs[k]));
        g_fmt.radio[k].label = fs_title(g_fmt.fs[k]);
        g_fmt.radio[k].value = (int16_t)k;
        if (!strcmp(g_fmt.fs[k], e->fs))
            g_fmt.choice = (int16_t)k;
        g_fmt.nfs++;
    }
    if (!g_fmt.nfs) {
        alert("No file system is available for this disk.");
        return 0;
    }
    tf_set(&g_fmt.tf, g_fmt.name, e->label[0] ? e->label : "Untitled",
           name_limit(g_fmt.fs[g_fmt.choice]));
    g_fmt.tf.sel = 0;
    g_fmt.tf.flags = UI_W_FOCUSED;
    g_fmt.tf.caret_on = 1;
    g_fmt.ok.label = "Format";
    g_fmt.cancel.label = "Cancel";
    g_fmt.cancel.flags = UI_W_CANCEL;
    snprintf(g_fmt.warn, sizeof(g_fmt.warn), "Everything on %s will be erased.",
             display_name(e));
    fmt_sync();

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.parent = (uint16_t)g_win;
    d.title = "Format Disk";
    ui_win_center(&d, 280, 120 + 3 * g_fh + g_fmt.nfs * 18);
    win = ui_win_create(&d);
    if (win < 0)
        return 0;

    while (!done && ui_wait_event_for(win, &ev) > 0) {
        gfx_rect_t c;
        fmt_layout_t l;
        int rc;

        if (ev.type == UI_EV_REDRAW) {
            draw();
            fmt_draw(win);
            continue;
        }
        if (ev.win != (uint16_t)win || ui_win_content(win, &c) != 0)
            continue;
        fmt_layout(&c, &l);
        if (ev.type == UI_EV_CLOSE || (ev.type == UI_EV_KEY && ev.key == UI_KEY_ESC))
            break;
        if (ev.type == UI_EV_KEY && (ev.key == UI_KEY_UP || ev.key == UI_KEY_DOWN)) {
            int k = g_fmt.choice + (ev.key == UI_KEY_UP ? -1 : 1);
            if (k >= 0 && k < g_fmt.nfs) {
                g_fmt.choice = (int16_t)k;
                fmt_sync();
                ui_win_invalidate(win, 0);
            }
            continue;
        }
        rc = ui_w_textfield_event(&l.name, &g_fmt.tf, &ev);
        if (rc == 2) {
            if (!(g_fmt.ok.flags & UI_W_DISABLED))
                done = result = 1;
            continue;
        }
        if (rc) {
            uint16_t was = g_fmt.ok.flags;
            fmt_sync();
            if (was != g_fmt.ok.flags)
                ui_win_invalidate(win, &l.ok);
            continue;
        }
        for (i = 0; i < g_fmt.nfs; i++) {
            int16_t was = g_fmt.choice;
            if (ui_w_radio_event(&l.radio[i], &g_fmt.radio[i], &g_fmt.choice, &ev) &&
                was != g_fmt.choice) {
                fmt_sync();
                ui_win_invalidate(win, 0);
            }
        }
        if (ui_w_button_event(&l.ok, &g_fmt.ok, &ev) == 2)
            done = result = 1;
        else if (ui_w_button_event(&l.cancel, &g_fmt.cancel, &ev) == 2)
            done = 1;
    }
    ui_win_destroy(win);
    redraw_now();
    return result;
}

/* ---- Actions ---- */

static void finish(int rc, const char *ok, const char *err, const char *dev)
{
    ui_busy_end();
    refresh(dev);
    set_status(rc == 0 ? ok : err);
    redraw_now();
    if (rc != 0)
        alert(err);
}

static void do_rename(void)
{
    entry_t *e = selected();
    char name[DISK_LABEL_MAX];
    char dev[DISK_NAME_MAX];

    if (!name_changed() || !is_writable(e)) {
        update_controls();
        return;
    }
    if (!clean_name(name, g_name, e->fs)) {
        update_controls();
        redraw_now();
        alert("Enter a disk name without / or : characters.");
        return;
    }
    strcpy(dev, e->info.name);
    ui_busy_begin("Renaming disk...", UI_BUSY_CRITICAL);
    finish(disk_rename(dev, name), "Disk renamed.", "Could not rename this disk.", dev);
}

static void do_format(entry_t *e)
{
    char name[DISK_LABEL_MAX];
    char dev[DISK_NAME_MAX];
    char ok[64];
    const char *fs;

    strcpy(dev, e->info.name);
    if (!fmt_dialog(e))
        return;
    fs = g_fmt.fs[g_fmt.choice];
    if (!clean_name(name, g_fmt.name, fs))
        return;
    snprintf(ok, sizeof(ok), "Formatted %s as %s.", name, fs);
    ui_busy_begin("Formatting disk...", UI_BUSY_CRITICAL);
    finish(disk_format(dev, fs, name), ok, "Could not format this disk. It may be in use.", dev);
}

static void do_mount(entry_t *e)
{
    char dev[DISK_NAME_MAX];

    strcpy(dev, e->info.name);
    if (e->mounted) {
        ui_busy_begin("Unmounting disk...", UI_BUSY_CRITICAL);
        finish(umount(e->path), "Disk unmounted.", "Could not unmount this disk. It may be in use.", dev);
    } else {
        ui_busy_begin("Mounting disk...", UI_BUSY_CRITICAL);
        finish(disk_mount(dev), "Disk mounted.", "Could not mount this disk.", dev);
    }
}

static void do_eject(entry_t *e)
{
    char dev[DISK_NAME_MAX];
    int rc;

    strcpy(dev, e->info.name);
    rc = disk_eject_ui((is_floppy(e) || e->info.image) ? dev : e->path);
    refresh(dev);
    set_status(rc == 0 ? "Disk ejected." : "");
}

static int run_test(const char *dev)
{
    struct stat st;
    int i = find_dev(dev), fd, rc = 0;

    if (i < 0)
        return -1;
    if (!g_ent[i].mounted) {
        if (disk_mount(dev) != 0)
            return -1;
        refresh(dev);
        i = find_dev(dev);
        if (i < 0 || !g_ent[i].mounted)
            return -1;
    }
    snprintf(g_path, sizeof(g_path), "%s/disktest.tmp", g_ent[i].path);
    if (stat(g_path, &st) == 0)
        return -1;
    memset(g_wbuf, 0xA5, sizeof(g_wbuf));
    fd = open(g_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    if (write(fd, g_wbuf, sizeof(g_wbuf)) != (int)sizeof(g_wbuf))
        rc = -1;
    close(fd);
    if (rc == 0) {
        fd = open(g_path, O_RDONLY);
        if (fd < 0 || read(fd, g_rbuf, sizeof(g_rbuf)) != (int)sizeof(g_rbuf) ||
            memcmp(g_wbuf, g_rbuf, sizeof(g_wbuf)) != 0)
            rc = -1;
        if (fd >= 0)
            close(fd);
    }
    unlink(g_path);
    return rc;
}

static void do_test(entry_t *e)
{
    char dev[DISK_NAME_MAX];

    strcpy(dev, e->info.name);
    ui_busy_begin("Testing disk...", UI_BUSY_CRITICAL);
    finish(run_test(dev), "Read/write test passed.", "The read/write test failed.", dev);
}

static void do_mount_image(void)
{
    char seen[MAX_DISKS][DISK_NAME_MAX];
    char pick[DISK_NAME_MAX];
    int n = g_n, i, j, rc;

    g_path[0] = '\0';
    rc = ui_open_file(g_path, 128);
    redraw_now();
    if (rc != 0 || !g_path[0])
        return;
    for (i = 0; i < n; i++)
        strcpy(seen[i], g_ent[i].info.name);
    ui_busy_begin("Mounting image...", UI_BUSY_CRITICAL);
    rc = disk_image_attach(g_path, 0);
    pick[0] = '\0';
    if (rc == 0) {
        int now = disk_list_cached(g_raw, MAX_DISKS);
        for (i = 0; i < now; i++) {
            if (!g_raw[i].image)
                continue;
            for (j = 0; j < n && strcmp(seen[j], g_raw[i].name) != 0; j++)
                ;
            if (j == n)
                strcpy(pick, g_raw[i].name);
        }
    }
    finish(rc, "Image mounted.", "Could not mount that image.", pick[0] ? pick : 0);
}

static void do_write_image(entry_t *e)
{
    char dev[DISK_NAME_MAX];
    struct stat st;
    int rc;

    strcpy(dev, e->info.name);
    g_path[0] = '\0';
    rc = ui_open_file(g_path, 128);
    redraw_now();
    if (rc != 0 || !g_path[0])
        return;
    if (stat(g_path, &st) != 0 || (uint32_t)st.st_size / 512U != e->info.sectors) {
        alert("The image must be the same size as the disk.");
        return;
    }
    snprintf(g_msg, sizeof(g_msg), "Erase everything on %s and write this image?",
             display_name(e));
    rc = ui_confirm_ex("Write Image", g_msg, "Write", "Cancel");
    redraw_now();
    if (!rc)
        return;
    ui_busy_begin("Writing image...", UI_BUSY_CRITICAL);
    rc = (e->mounted && umount(e->path) != 0) ? -1 : disk_image_write(g_path, dev);
    if (rc == 0)
        disk_mount(dev);
    finish(rc, "Image written.", "Could not write the image.", dev);
}

static void do_read_image(entry_t *e)
{
    char dev[DISK_NAME_MAX];
    int rc;

    strcpy(dev, e->info.name);
    g_path[0] = '\0';
    rc = ui_save_file(g_path, 128);
    redraw_now();
    if (rc != 0 || !g_path[0])
        return;
    ui_busy_begin("Saving image...", UI_BUSY_CRITICAL);
    finish(disk_image_read(dev, g_path), "Image saved.", "Could not save the image.", dev);
}

static void handle_cmd(int cmd)
{
    entry_t *e = selected();
    int i;

    for (i = 0; i < B_COUNT; i++) {
        if (g_btn_cmd[i] == cmd && (!e || (g_btn[i].flags & UI_W_DISABLED)))
            return;
    }
    switch (cmd) {
    case CMD_CLOSE:     g_quit = 1; break;
    case CMD_FORMAT:    do_format(e); break;
    case CMD_MOUNT:     do_mount(e); break;
    case CMD_EJECT:     do_eject(e); break;
    case CMD_TEST:      do_test(e); break;
    case CMD_MOUNT_IMG: do_mount_image(); break;
    case CMD_WRITE_IMG:
        if (is_writable(e))
            do_write_image(e);
        break;
    case CMD_READ_IMG:
        if (e && e->info.present && !is_protected(e))
            do_read_image(e);
        break;
    case CMD_REFRESH:
        ui_busy_begin("Loading disks...", UI_BUSY_CRITICAL);
        finish(0, "", "", 0);
        break;
    }
    if (!g_quit)
        ui_win_invalidate(g_win, 0);
}

/* ---- Events ---- */

static void select_step(int dir)
{
    int k = g_side.selected + dir;

    while (k >= 0 && k < g_side.count && g_item_ent[k] < 0)
        k += dir;
    if (k < 0 || k >= g_side.count)
        return;
    g_sel = g_item_ent[k];
    set_status("");
    update_controls();
    ui_win_invalidate(g_win, 0);
}

static void handle_event(const ui_event_t *ev)
{
    gfx_rect_t c;
    layout_t l;
    int rc, i;

    switch (ev->type) {
    case UI_EV_CLOSE:
        if (ev->win == (uint16_t)g_win)
            g_quit = 1;
        return;
    case UI_EV_REDRAW:
        draw();
        return;
    case UI_EV_RESIZE:
        ui_win_invalidate(g_win, 0);
        return;
    case UI_EV_TIMER:
        if (ev->key == TIMER_POLL) {
            uint32_t old = g_sig;
            int nvol;
            if (!name_changed()) {
                load_tables(0, &nvol);
                if (g_sig != old) {
                    refresh(0);
                    ui_win_invalidate(g_win, 0);
                }
            }
            ui_timer_set(g_win, TIMER_POLL, POLL_MS);
        }
        return;
    case UI_EV_OPEN: {
        char arg[32];
        if (ui_app_open_arg(arg, (int)sizeof(arg)) > 0 && arg[0]) {
            refresh(arg);
            ui_win_invalidate(g_win, 0);
        }
        return;
    }
    case UI_EV_MENU:
        handle_cmd(ev->key);
        return;
    }
    if (ev->win != (uint16_t)g_win || ui_win_content(g_win, &c) != 0)
        return;
    layout(&c, &l);

    if (g_name_tf.flags & UI_W_FOCUSED) {
        if (ev->type == UI_EV_KEY && ev->key == UI_KEY_ESC) {
            update_controls();
            ui_win_invalidate(g_win, &l.pane);
            return;
        }
        if (ev->type == UI_EV_MOUSE_DOWN && !gfx_rect_contains(&l.name, ev->x, ev->y) &&
            !gfx_rect_contains(&l.rename, ev->x, ev->y)) {
            g_name_tf.flags &= (uint16_t)~UI_W_FOCUSED;
            g_name_tf.sel = g_name_tf.cursor;
            ui_win_invalidate(g_win, &l.name);
        }
    }
    rc = ui_w_textfield_event(&l.name, &g_name_tf, ev);
    if (rc == 2) {
        do_rename();
        ui_win_invalidate(g_win, 0);
        return;
    }
    if (rc) {
        uint16_t want = name_changed() ? 0 : UI_W_DISABLED;
        if (want != g_rename_btn.flags) {
            g_rename_btn.flags = want;
            ui_win_invalidate(g_win, &l.rename);
        }
        return;
    }
    if (ev->type == UI_EV_KEY) {
        if (ev->key == UI_KEY_UP)
            select_step(-1);
        else if (ev->key == UI_KEY_DOWN)
            select_step(1);
        return;
    }
    if (ui_w_sidebar_event(&l.side, &g_side, ev)) {
        int k = g_side.selected;
        if (k >= 0 && k < g_side.count && g_item_ent[k] >= 0 && g_item_ent[k] != g_sel) {
            g_sel = g_item_ent[k];
            set_status("");
            update_controls();
            ui_win_invalidate(g_win, 0);
        }
        return;
    }
    if (ui_w_button_event(&l.rename, &g_rename_btn, ev) == 2) {
        do_rename();
        ui_win_invalidate(g_win, 0);
        return;
    }
    for (i = 0; i < B_COUNT; i++) {
        if (ui_w_button_event(&l.btn[i], &g_btn[i], ev) == 2) {
            handle_cmd(g_btn_cmd[i]);
            return;
        }
    }
    if (ui_w_button_event(&l.img, &g_img_btn, ev) == 2)
        handle_cmd(CMD_MOUNT_IMG);
}

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_event_t ev;
    int h;

    if (crisp_maybe_help(argc, argv, "crisp-disk"))
        return 0;
    if (ui_init() != 0)
        return 1;
    g_fh = gfx_font_height();
    if (g_fh < 8)
        g_fh = 12;
    h = 48 + 7 * (g_fh + 4) + 94;
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_DOCUMENT;
    d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_CLOSE_BTN | UI_WF_MIN_BTN |
              UI_WF_RESIZABLE | UI_WF_MOVABLE | UI_WF_BORDER | UI_WF_SHADOW;
    ui_win_center(&d, 460, h);
    d.min_w = 420;
    d.min_h = (int16_t)h;
    d.title = "Disk Utility";
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_overflow(g_win, UI_OVERFLOW_CLIP);
    ui_win_set_menu(g_win, g_menus, 1, 0);
    ui_file_browser_set_app("crisp-disk");
    update_controls();
    redraw_now();
    ui_busy_begin("Loading disks...", UI_BUSY_CRITICAL);
    refresh(argc >= 2 && argv[1] && argv[1][0] ? argv[1] : 0);
    ui_busy_end();
    redraw_now();
    ui_timer_set(g_win, TIMER_POLL, POLL_MS);

    while (!g_quit && ui_wait_event(&ev) > 0)
        handle_event(&ev);
    ui_shutdown();
    return 0;
}
