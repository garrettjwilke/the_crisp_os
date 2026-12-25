/* desktop dock: NugDesk-style strip, hover label, and pin editing */
#include "desktop.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define DOCK_PAD 4
#define DOCK_GAP 2
#define DOCK_PICK_ROWS 8
#define DOCK_PICK_MAX CRISP_APP_MAX

static dock_ent_t g_ents[CRISP_DOCK_MAX + 8];
static int g_nents;
static char g_pins[CRISP_DOCK_MAX][CRISP_APP_PATH];
static int g_npins;
static int g_pins_loaded;
static char g_edit_pins[CRISP_DOCK_MAX][CRISP_APP_PATH];
static int g_nedit;
static int g_edit;
static int g_sel = -1;
static int g_add_at = -1;
static crisp_app_ent_t g_pick[DOCK_PICK_MAX];
static int g_pick_n;
static int g_pick_top;
static int g_hot = -1;
static int g_held = -1;
static int g_drag = -1;
static int g_drag_over = -1;
static int g_dock_w;
static int g_dock_h;
static int g_dock_x;
static int g_cw;
static int g_ch;
static int g_font_h;
static int g_last_cursor = -1;
static uint8_t g_pin_avail[CRISP_DOCK_MAX];
static int g_run_sig;
static int g_dock_hidden;
static int g_dock_hide_ticks;

static int font_h(void)
{
    if (g_font_h <= 0) {
        int h = gfx_font_height();
        g_font_h = h > 0 ? h : 8;
    }
    return g_font_h;
}

static int label_h(void)
{
    return font_h() + 6;
}

static int icon_row_h(void)
{
    return g_prefs.dock_icon + 8;
}

static int cell_span(void)
{
    return g_prefs.dock_icon + 4;
}

static int slot_count(void)
{
    if (g_edit)
        return CRISP_DOCK_MAX;
    return g_nents > 0 ? g_nents : 1;
}

static int btn_w(const char *s)
{
    return gfx_measure_text(s) + 10;
}

static int icons_width(void)
{
    int n = slot_count();
    int cell = cell_span();
    return DOCK_PAD * 2 + n * cell + (n - 1) * DOCK_GAP;
}

static int label_width(void)
{
    int w = icons_width();
    int i;
    int btns = g_edit ? btn_w("Cancel") + 4 + btn_w("Save") : btn_w("Edit") + 10;
    int n = g_edit ? g_nedit : g_nents;

    for (i = 0; i < n; i++) {
        int tw = gfx_measure_text(g_ents[i].name) + 12 + btns;
        if (tw > w)
            w = tw;
    }
    if (!g_edit && w < btn_w("Edit") + 8)
        w = btn_w("Edit") + 8;
    if (g_edit) {
        int need = btn_w("Move Left") + btn_w("Move Right") + btn_w("Remove") + 28;
        if (need > w)
            w = need;
        if (w < icons_width())
            w = icons_width();
    }
    if (w > g_fb.width - 4)
        w = g_fb.width - 4;
    if (w < 24)
        w = 24;
    return w;
}

static int pick_rows(void)
{
    int r = g_pick_n > 0 ? g_pick_n : 1;
    return r > DOCK_PICK_ROWS ? DOCK_PICK_ROWS : r;
}

static int add_h(void)
{
    if (!g_edit || g_add_at < 0)
        return 0;
    return font_h() + 4 + pick_rows() * 18 + 4;
}

static int ctrl_h(void)
{
    if (!g_edit || g_add_at >= 0)
        return 0;
    return font_h() + 6;
}

int dock_height(void)
{
    return add_h() + ctrl_h() + label_h() + icon_row_h();
}

int dock_width(void)
{
    return label_width();
}

static const char *base_name(const char *path)
{
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

static int find_ent_name(const char *name)
{
    int i;
    for (i = 0; i < g_nents; i++) {
        if (strcmp(g_ents[i].name, name) == 0)
            return i;
    }
    return -1;
}

static int pin_has_name(char pins[][CRISP_APP_PATH], int n, const char *name)
{
    int i;
    for (i = 0; i < n; i++) {
        if (strcmp(base_name(pins[i]), name) == 0)
            return 1;
    }
    return 0;
}

static void add_ent(const char *path, int pinned, int avail_cached)
{
    dock_ent_t *e;
    const char *nm;

    if (g_nents >= (int)(sizeof(g_ents) / sizeof(g_ents[0])))
        return;
    nm = base_name(path);
    if (find_ent_name(nm) >= 0)
        return;
    e = &g_ents[g_nents++];
    memset(e, 0, sizeof(*e));
    strncpy(e->path, path, sizeof(e->path) - 1);
    strncpy(e->name, nm, sizeof(e->name) - 1);
    e->pinned = pinned ? 1 : 0;
    if (avail_cached >= 0) {
        e->avail = (uint8_t)avail_cached;
    } else {
        struct stat st;
        e->avail = (stat(path, &st) == 0) ? 1 : 0;
    }
}

static void refresh_pin_avail(void)
{
    int i;
    struct stat st;
    for (i = 0; i < g_npins && i < CRISP_DOCK_MAX; i++)
        g_pin_avail[i] = (stat(g_pins[i], &st) == 0) ? 1 : 0;
}

static void load_pins_once(void)
{
    if (g_pins_loaded)
        return;
    g_npins = crisp_dock_load(g_pins, CRISP_DOCK_MAX);
    if (g_npins <= 0) {
        strncpy(g_pins[0], "/bin/terminal", CRISP_APP_PATH - 1);
        strncpy(g_pins[1], "/bin/files", CRISP_APP_PATH - 1);
        strncpy(g_pins[2], "/bin/editor", CRISP_APP_PATH - 1);
        strncpy(g_pins[3], "/bin/settings", CRISP_APP_PATH - 1);
        g_npins = 4;
        crisp_dock_save(g_pins, g_npins);
    }
    refresh_pin_avail();
    g_pins_loaded = 1;
}

static int session_sig(const ui_win_info_t *wins, int n)
{
    int i, s = n;
    for (i = 0; i < n; i++)
        s = s * 33 + wins[i].pid + wins[i].minimized * 3 + wins[i].focused * 5;
    return s;
}

static void dock_sync(void)
{
    ui_win_info_t wins[16];
    int n, i, j;
    char (*pins)[CRISP_APP_PATH] = g_edit ? g_edit_pins : g_pins;
    int np = g_edit ? g_nedit : g_npins;

    load_pins_once();
    g_nents = 0;
    for (i = 0; i < np; i++)
        add_ent(pins[i], 1, g_edit ? -1 : (int)g_pin_avail[i]);

    n = ui_session_list(wins, 16);
    if (n < 0)
        n = 0;
    g_run_sig = session_sig(wins, n);
    for (i = 0; i < n; i++) {
        int slot;
        char path[CRISP_APP_PATH];
        if (!wins[i].app[0])
            continue;
        slot = find_ent_name(wins[i].app);
        if (slot < 0) {
            if (g_edit)
                continue;
            snprintf(path, sizeof(path), "/bin/%s", wins[i].app);
            add_ent(path, 0, 1);
            slot = find_ent_name(wins[i].app);
        }
        if (slot < 0)
            continue;
        g_ents[slot].running = 1;
        g_ents[slot].pid = wins[i].pid;
        if (wins[i].minimized)
            g_ents[slot].minimized = 1;
        if (wins[i].focused)
            g_ents[slot].focused = 1;
        g_ents[slot].avail = 1;
    }
    for (i = 0; i < g_nents; i++) {
        int any_open = 0;
        if (!g_ents[i].running)
            continue;
        for (j = 0; j < n; j++) {
            if (wins[j].pid == g_ents[i].pid && !wins[j].minimized)
                any_open = 1;
        }
        if (any_open)
            g_ents[i].minimized = 0;
    }
    if (g_hot >= g_nents)
        g_hot = -1;
    if (g_held >= g_nents)
        g_held = -1;
}

void dock_rebuild(void)
{
    int old_w = g_dock_w;
    int old_h = g_dock_h;
    int old_x = g_dock_x;

    dock_sync();
    if (g_dock > 0) {
        dock_place();
        if (g_dock_w != old_w || g_dock_h != old_h || g_dock_x != old_x)
            ui_win_invalidate(g_dock, 0);
    }
}

void dock_refresh_running(void)
{
    ui_win_info_t wins[16];
    int n = ui_session_list(wins, 16);
    int sig;

    if (n < 0)
        n = 0;
    sig = session_sig(wins, n);
    if (sig != g_run_sig)
        dock_rebuild();
}

void dock_place(void)
{
    ui_win_desc_t d;
    int h = dock_height() + 2;
    int w = dock_width() + 2;
    int x = (g_fb.width - w) / 2;
    int y = g_fb.height - h;

    if (x < 0)
        x = 0;
    g_dock_w = w;
    g_dock_h = h;
    g_dock_x = x;
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_PANEL;
    d.x = (int16_t)x;
    d.y = (int16_t)y;
    d.w = (int16_t)w;
    d.h = (int16_t)h;
    d.min_w = 24;
    d.min_h = 18;
    if (g_dock > 0) {
        ui_win_desc_t cur;
        gfx_rect_t geom;

        geom.x = d.x;
        geom.y = d.y;
        geom.w = d.w;
        geom.h = d.h;
        if (ui_win_get(g_dock, &cur) != 0 ||
            cur.x != d.x || cur.y != d.y || cur.w != d.w || cur.h != d.h)
            ui_win_set_geom(g_dock, &geom);
    } else {
        g_dock = ui_win_create(&d);
    }
    g_cw = w - 2;
    g_ch = h - 2;
}

void dock_create(void)
{
    g_font_h = 0;
    g_dock_hidden = 0;
    g_dock_hide_ticks = 0;
    load_pins_once();
    dock_rebuild();
    dock_place();
    dock_apply_prefs();
}

void dock_apply_prefs(void)
{
    if (g_dock <= 0)
        return;
    if (!g_prefs.dock_autohide || g_edit) {
        if (g_dock_hidden) {
            ui_win_minimize(g_dock, 0);
            g_dock_hidden = 0;
        }
        g_dock_hide_ticks = 0;
    }
}

void dock_poll_autohide(void)
{
    mouse_state_t ms;

    if (g_dock <= 0 || !g_prefs.dock_autohide || g_edit)
        return;
    if (mouse_get(&ms) != 0)
        return;
    if (g_dock_hidden) {
        if (ms.buttons == 0 && ms.y >= (int)g_fb.height - 3 &&
            ms.x >= g_dock_x - 8 && ms.x < g_dock_x + g_dock_w + 8) {
            ui_win_minimize(g_dock, 0);
            g_dock_hidden = 0;
            g_dock_hide_ticks = 0;
            ui_win_invalidate(g_dock, 0);
        }
        return;
    }
    if (ms.x >= g_dock_x && ms.x < g_dock_x + g_dock_w &&
        ms.y >= (int)g_fb.height - g_dock_h) {
        g_dock_hide_ticks = 0;
        return;
    }
    g_dock_hide_ticks++;
    if (g_dock_hide_ticks >= 3) {
        ui_win_minimize(g_dock, 1);
        g_dock_hidden = 1;
        g_dock_hide_ticks = 0;
    }
}

static void content_size(int *cw, int *ch)
{
    if (g_cw > 0 && g_ch > 0) {
        *cw = g_cw;
        *ch = g_ch;
        return;
    }
    *cw = dock_width();
    *ch = dock_height();
}

static void icon_row_rect(gfx_rect_t *r)
{
    int cw, ch;
    content_size(&cw, &ch);
    r->x = 0;
    r->y = (int16_t)(ch - icon_row_h());
    r->w = (int16_t)cw;
    r->h = (int16_t)icon_row_h();
}

static void label_rect(gfx_rect_t *r)
{
    gfx_rect_t icons;
    icon_row_rect(&icons);
    r->x = 0;
    r->y = (int16_t)(icons.y - label_h());
    r->w = icons.w;
    r->h = (int16_t)label_h();
}

static void ctrl_rect(gfx_rect_t *r)
{
    gfx_rect_t lab;
    label_rect(&lab);
    if (!ctrl_h()) {
        r->x = r->y = r->w = r->h = 0;
        return;
    }
    r->x = 0;
    r->y = (int16_t)(lab.y - ctrl_h());
    r->w = lab.w;
    r->h = (int16_t)ctrl_h();
}

static void add_rect(gfx_rect_t *r)
{
    gfx_rect_t lab, ctrl;
    int top;
    label_rect(&lab);
    ctrl_rect(&ctrl);
    if (!add_h()) {
        r->x = r->y = r->w = r->h = 0;
        return;
    }
    top = ctrl.h ? ctrl.y : lab.y;
    r->x = 0;
    r->y = (int16_t)(top - add_h());
    r->w = lab.w;
    r->h = (int16_t)add_h();
}

static void edit_btn_rect(gfx_rect_t *r)
{
    gfx_rect_t lab;
    const char *s = g_edit ? "Save" : "Edit";
    int w = btn_w(s);
    label_rect(&lab);
    r->x = (int16_t)(lab.x + lab.w - 3 - w);
    r->y = (int16_t)(lab.y + 2);
    r->w = (int16_t)w;
    r->h = (int16_t)(lab.h - 4);
}

static void cancel_btn_rect(gfx_rect_t *r)
{
    gfx_rect_t e;
    int w = btn_w("Cancel");
    edit_btn_rect(&e);
    r->x = (int16_t)(e.x - 4 - w);
    r->y = e.y;
    r->w = (int16_t)w;
    r->h = e.h;
}

static const char *ctrl_label(int i)
{
    return i == 0 ? "Move Left" : i == 1 ? "Move Right" : "Remove";
}

static int ctrl_btn_rect(int which, gfx_rect_t *out)
{
    gfx_rect_t c;
    int w[3], i, total = 0, x;

    ctrl_rect(&c);
    if (c.w <= 0 || c.h <= 0)
        return 0;
    for (i = 0; i < 3; i++) {
        w[i] = btn_w(ctrl_label(i));
        total += w[i] + (i ? 8 : 0);
    }
    x = c.x + (c.w - total) / 2;
    if (x < c.x + 3)
        x = c.x + 3;
    for (i = 0; i < 3; i++) {
        if (i == which) {
            out->x = (int16_t)x;
            out->y = (int16_t)(c.y + 2);
            out->w = (int16_t)w[i];
            out->h = (int16_t)(c.h - 4);
            return 1;
        }
        x += w[i] + 8;
    }
    return 0;
}

static void cell_rect(int i, gfx_rect_t *r)
{
    gfx_rect_t row;
    int icon = g_prefs.dock_icon;
    int cell = cell_span();
    int strip = icons_width();
    int cw, ch;
    int x0;

    content_size(&cw, &ch);
    icon_row_rect(&row);
    x0 = (cw - strip) / 2;
    if (x0 < 0)
        x0 = 0;
    r->x = (int16_t)(x0 + DOCK_PAD + i * (cell + DOCK_GAP) + (cell - icon) / 2);
    r->y = (int16_t)(row.y + (row.h - icon) / 2);
    r->w = (int16_t)icon;
    r->h = (int16_t)icon;
}

static void slot_rect(int i, gfx_rect_t *r)
{
    gfx_rect_t cell;
    cell_rect(i, &cell);
    r->x = (int16_t)(cell.x - 2);
    r->y = (int16_t)(cell.y - 2);
    r->w = (int16_t)(cell.w + 4);
    r->h = (int16_t)(cell.h + 4);
}

static void add_row_rect(int i, gfx_rect_t *r)
{
    gfx_rect_t a;
    int rh = 18;
    add_rect(&a);
    r->x = (int16_t)(a.x + 4);
    r->y = (int16_t)(a.y + font_h() + 4 + 2 + i * rh);
    r->w = (int16_t)(a.w - 8);
    if (g_pick_n > pick_rows())
        r->w = (int16_t)(r->w - 12);
    r->h = (int16_t)rh;
}

static void draw_plus(int cx, int cy)
{
    gfx_hline(cx - 5, cy, 11);
    gfx_vline(cx, cy - 5, 11);
}

static void invalidate_dock(void)
{
    if (g_dock > 0)
        ui_win_invalidate(g_dock, 0);
}

static void invalidate_label_text(void)
{
    gfx_rect_t lab, btn, lr;
    if (g_dock <= 0)
        return;
    label_rect(&lab);
    edit_btn_rect(&btn);
    lr.x = (int16_t)(lab.x + 1);
    lr.y = (int16_t)(lab.y + 1);
    lr.w = (int16_t)(btn.x - lab.x - 2);
    lr.h = (int16_t)(lab.h - 2);
    if (lr.w > 0 && lr.h > 0)
        ui_win_invalidate(g_dock, &lr);
}

static void set_hot(int h)
{
    int old = g_hot;
    if (h == old)
        return;
    g_hot = h;
    if (g_dock <= 0)
        return;
    if (!g_edit) {
        gfx_rect_t r;
        if (old >= 0 && old < g_nents && old != g_held) {
            slot_rect(old, &r);
            ui_win_xor_rect(g_dock, &r);
        }
        if (h >= 0 && h < g_nents && h != g_held) {
            slot_rect(h, &r);
            ui_win_xor_rect(g_dock, &r);
        }
        invalidate_label_text();
        return;
    }
    invalidate_dock();
}

void dock_clear_hot(void)
{
    if (g_edit)
        return;
    if (g_hot < 0 && g_held < 0)
        return;
    set_hot(-1);
}

void dock_draw(void)
{
    gfx_rect_t c, lab, icons, cell, btn, row;
    int i, n, hi, cw, ch;
    int icon = g_prefs.dock_icon;
    int fh = font_h();

    if (g_dock <= 0)
        return;
    if (ui_win_begin_draw(g_dock) != 0)
        return;
    if (ui_win_content(g_dock, &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }
    cw = c.w;
    ch = c.h;
    g_cw = cw;
    g_ch = ch;
    do {
        gfx_rect_t fill = { 0, 0, (int16_t)cw, (int16_t)ch };
        gfx_fill_rect(&fill, GFX_PAT_WHITE);

        if (add_h()) {
            gfx_rect_t a;
            int rows, top;
            add_rect(&a);
            gfx_fill_rect(&a, GFX_PAT_WHITE);
            gfx_frame_rect(&a);
            gfx_draw_text(a.x + 6, a.y + 2, "Add app");
            gfx_hline(a.x + 2, a.y + fh + 4, a.w - 4);
            rows = pick_rows();
            top = g_pick_top;
            if (top > g_pick_n - rows)
                top = g_pick_n - rows;
            if (top < 0)
                top = 0;
            g_pick_top = top;
            if (g_pick_n <= 0) {
                gfx_draw_text(a.x + 8, a.y + fh + 7, "No apps to add");
            } else {
                for (i = 0; i < rows && top + i < g_pick_n; i++) {
                    add_row_rect(i, &row);
                    gfx_draw_icon_size(row.x + 2, row.y, crisp_app_icon(g_pick[top + i].name),
                                       GFX_ICON_SMALL);
                    gfx_draw_text(row.x + 20, row.y + 1, g_pick[top + i].name);
                }
            }
            if (g_pick_n > rows) {
                gfx_draw_text(a.x + a.w - 12, a.y + fh + 6, "+");
                gfx_draw_text(a.x + a.w - 12, a.y + a.h - fh - 2, "-");
            }
        }

        if (ctrl_h()) {
            gfx_rect_t cr;
            ctrl_rect(&cr);
            gfx_fill_rect(&cr, GFX_PAT_WHITE);
            gfx_frame_rect(&cr);
            for (i = 0; i < 3; i++) {
                if (ctrl_btn_rect(i, &btn))
                    ui_draw_button(&btn, ctrl_label(i), 0);
            }
        }

        label_rect(&lab);
        gfx_fill_rect(&lab, GFX_PAT_WHITE);
        gfx_frame_rect(&lab);
        edit_btn_rect(&btn);
        ui_draw_button(&btn, g_edit ? "Save" : "Edit", 0);
        if (g_edit) {
            gfx_rect_t cb;
            cancel_btn_rect(&cb);
            ui_draw_button(&cb, "Cancel", 0);
        }
        hi = g_edit ? g_sel : (g_held >= 0 ? g_held : g_hot);
        if (hi >= 0 && hi < g_nents) {
            int tx1 = btn.x - 4;
            int lw = tx1 - (lab.x + 4);
            int tw = gfx_measure_text(g_ents[hi].name);
            int tx;
            if (g_edit) {
                gfx_rect_t cb;
                cancel_btn_rect(&cb);
                tx1 = cb.x - 4;
                lw = tx1 - (lab.x + 4);
            }
            if (lw < 8)
                lw = 8;
            tx = lab.x + 4 + (lw - tw) / 2;
            if (tx < lab.x + 4)
                tx = lab.x + 4;
            gfx_draw_text(tx, lab.y + 3, g_ents[hi].name);
        }

        icon_row_rect(&icons);
        gfx_fill_rect(&icons, GFX_PAT_WHITE);
        gfx_frame_rect(&icons);
        n = slot_count();
        for (i = 0; i < n; i++) {
            int filled = g_edit ? i < g_nedit : i < g_nents;
            slot_rect(i, &row);
            cell_rect(i, &cell);
            if (!filled) {
                draw_plus(cell.x + cell.w / 2, cell.y + cell.h / 2);
                continue;
            }
            if (i >= g_nents)
                continue;
            {
                int sel = g_edit ? (i == g_sel || i == g_drag_over) : (i == g_hot || i == g_held);
                gfx_draw_icon_size(cell.x, cell.y, crisp_app_icon(g_ents[i].name), icon);
                if (!g_ents[i].avail) {
                    gfx_rect_t dim = cell;
                    gfx_fill_rect(&dim, GFX_PAT_GRAY);
                }
                if (sel)
                    gfx_invert_rect(&row);
                if (g_edit && i == g_drag_over && g_drag >= 0 && i != g_drag)
                    gfx_frame_rect(&row);
                if (!g_edit && g_ents[i].running) {
                    int mx = cell.x + cell.w / 2;
                    if (g_ents[i].minimized) {
                        gfx_rect_t mk = { (int16_t)(mx - 2), (int16_t)(cell.y + cell.h + 1), 4, 3 };
                        gfx_frame_rect(&mk);
                    } else {
                        gfx_hline(mx - 4, cell.y + cell.h + 1, 8);
                    }
                    if (g_ents[i].focused)
                        gfx_hline(mx - 6, cell.y + cell.h + 3, 12);
                }
            }
        }
    } while (ui_win_more_draw(g_dock));
    ui_win_end_draw();
}

static int hit_slot(int x, int y)
{
    gfx_rect_t row;
    int i, n = slot_count();
    for (i = 0; i < n; i++) {
        slot_rect(i, &row);
        if (gfx_rect_contains(&row, x, y))
            return i;
    }
    return -1;
}

static void pick_build(void)
{
    crisp_app_ent_t apps[CRISP_APP_MAX];
    int n = crisp_app_scan(apps, CRISP_APP_MAX);
    int i;

    g_pick_n = 0;
    if (n < 0)
        n = 0;
    for (i = 0; i < n && g_pick_n < DOCK_PICK_MAX; i++) {
        if (!apps[i].name[0] || strcmp(apps[i].name, "desktop") == 0)
            continue;
        if (pin_has_name(g_edit_pins, g_nedit, apps[i].name))
            continue;
        g_pick[g_pick_n++] = apps[i];
    }
}

static void edit_refresh(void)
{
    dock_rebuild();
    invalidate_dock();
    if (g_desk > 0)
        ui_win_invalidate(g_desk, 0);
}

static void edit_enter(void)
{
    int i;
    for (i = 0; i < g_npins && i < CRISP_DOCK_MAX; i++)
        strncpy(g_edit_pins[i], g_pins[i], CRISP_APP_PATH - 1);
    g_nedit = g_npins;
    g_edit = 1;
    g_sel = g_nedit > 0 ? 0 : -1;
    g_add_at = -1;
    g_pick_n = 0;
    g_pick_top = 0;
    g_hot = -1;
    g_held = -1;
    g_drag = -1;
    g_drag_over = -1;
    edit_refresh();
}

static void edit_exit(int save)
{
    if (save) {
        int i;
        g_npins = g_nedit;
        for (i = 0; i < g_npins; i++)
            strncpy(g_pins[i], g_edit_pins[i], CRISP_APP_PATH - 1);
        refresh_pin_avail();
        crisp_dock_save(g_pins, g_npins);
    }
    g_edit = 0;
    g_sel = -1;
    g_add_at = -1;
    g_pick_n = 0;
    g_pick_top = 0;
    g_hot = -1;
    g_held = -1;
    g_drag = -1;
    g_drag_over = -1;
    ui_capture_release();
    edit_refresh();
}

static void edit_move_to(int from, int to)
{
    char t[CRISP_APP_PATH];

    if (from < 0 || to < 0 || from >= g_nedit || to >= g_nedit || from == to)
        return;
    memcpy(t, g_edit_pins[from], CRISP_APP_PATH);
    if (from < to) {
        memmove(g_edit_pins[from], g_edit_pins[from + 1],
                (size_t)(to - from) * CRISP_APP_PATH);
    } else {
        memmove(g_edit_pins[to + 1], g_edit_pins[to],
                (size_t)(from - to) * CRISP_APP_PATH);
    }
    memcpy(g_edit_pins[to], t, CRISP_APP_PATH);
    g_sel = to;
}

static void edit_click(int x, int y)
{
    gfx_rect_t r, a;
    int i;

    if (g_add_at >= 0) {
        int rows = pick_rows();
        add_rect(&a);
        if (!gfx_rect_contains(&a, x, y)) {
            g_add_at = -1;
            g_pick_n = 0;
            edit_refresh();
            return;
        }
        if (g_pick_n > rows) {
            if (x >= a.x + a.w - 14) {
                if (y < a.y + a.h / 2) {
                    if (g_pick_top > 0)
                        g_pick_top--;
                } else if (g_pick_top < g_pick_n - rows) {
                    g_pick_top++;
                }
                invalidate_dock();
                return;
            }
        }
        for (i = 0; i < rows; i++) {
            add_row_rect(i, &r);
            if (!gfx_rect_contains(&r, x, y))
                continue;
            i += g_pick_top;
            if (i < g_pick_n && g_nedit < CRISP_DOCK_MAX) {
                strncpy(g_edit_pins[g_nedit], g_pick[i].path, CRISP_APP_PATH - 1);
                g_edit_pins[g_nedit][CRISP_APP_PATH - 1] = '\0';
                g_sel = g_nedit;
                g_nedit++;
            }
            g_add_at = -1;
            g_pick_n = 0;
            edit_refresh();
            return;
        }
        return;
    }

    edit_btn_rect(&r);
    if (gfx_rect_contains(&r, x, y)) {
        edit_exit(1);
        return;
    }
    cancel_btn_rect(&r);
    if (gfx_rect_contains(&r, x, y)) {
        edit_exit(0);
        return;
    }
    if (g_sel >= 0) {
        for (i = 0; i < 3; i++) {
            if (ctrl_btn_rect(i, &r) && gfx_rect_contains(&r, x, y))
                break;
        }
        if (i < 3) {
            char t[CRISP_APP_PATH];
            if (i == 0 && g_sel > 0) {
                memcpy(t, g_edit_pins[g_sel], CRISP_APP_PATH);
                memcpy(g_edit_pins[g_sel], g_edit_pins[g_sel - 1], CRISP_APP_PATH);
                memcpy(g_edit_pins[g_sel - 1], t, CRISP_APP_PATH);
                g_sel--;
                edit_refresh();
            } else if (i == 1 && g_sel + 1 < g_nedit) {
                memcpy(t, g_edit_pins[g_sel], CRISP_APP_PATH);
                memcpy(g_edit_pins[g_sel], g_edit_pins[g_sel + 1], CRISP_APP_PATH);
                memcpy(g_edit_pins[g_sel + 1], t, CRISP_APP_PATH);
                g_sel++;
                edit_refresh();
            } else if (i == 2) {
                if (g_sel + 1 < g_nedit)
                    memmove(g_edit_pins[g_sel], g_edit_pins[g_sel + 1],
                            (size_t)(g_nedit - g_sel - 1) * CRISP_APP_PATH);
                g_nedit--;
                g_sel = -1;
                edit_refresh();
            }
            return;
        }
    }
    i = hit_slot(x, y);
    if (i < 0)
        return;
    if (i < g_nedit) {
        g_sel = i;
        g_drag = i;
        g_drag_over = i;
        ui_capture_set(g_dock);
        invalidate_dock();
        return;
    }
    if (g_nedit < CRISP_DOCK_MAX) {
        pick_build();
        g_pick_top = 0;
        g_add_at = g_nedit;
        g_sel = -1;
        edit_refresh();
    }
}

void dock_event(const ui_event_t *ev)
{
    gfx_rect_t btn;
    int hit;

    if (!ev || ev->win != (uint16_t)g_dock)
        return;

    if (g_edit) {
        if (ev->type == UI_EV_MOUSE_MOVE) {
            if (g_drag >= 0) {
                int over = hit_slot(ev->x, ev->y);
                if (over != g_drag_over) {
                    g_drag_over = over;
                    invalidate_dock();
                }
                ui_set_cursor(UI_CURSOR_HAND);
            } else {
                ui_set_cursor(UI_CURSOR_ARROW);
            }
            return;
        }
        if (ev->type == UI_EV_MOUSE_DOWN) {
            edit_click(ev->x, ev->y);
            return;
        }
        if (ev->type == UI_EV_MOUSE_UP) {
            if (g_drag >= 0) {
                int over = hit_slot(ev->x, ev->y);
                if (over >= 0 && over < g_nedit && over != g_drag)
                    edit_move_to(g_drag, over);
                else if (over >= g_nedit && g_nedit > 0)
                    edit_move_to(g_drag, g_nedit - 1);
                g_drag = -1;
                g_drag_over = -1;
                ui_capture_release();
                edit_refresh();
            }
            return;
        }
        return;
    }

    hit = hit_slot(ev->x, ev->y);
    if (hit >= g_nents)
        hit = -1;

    if (ev->type == UI_EV_MOUSE_MOVE) {
        int cur = hit >= 0 ? UI_CURSOR_HAND : UI_CURSOR_ARROW;
        set_hot(hit);
        if (cur != g_last_cursor) {
            g_last_cursor = cur;
            ui_set_cursor(cur);
        }
        return;
    }
    if (ev->type == UI_EV_MOUSE_DOWN) {
        edit_btn_rect(&btn);
        if (gfx_rect_contains(&btn, ev->x, ev->y)) {
            edit_enter();
            return;
        }
        if (hit >= 0) {
            g_held = hit;
            g_hot = hit;
            invalidate_dock();
        }
        return;
    }
    if (ev->type == UI_EV_MOUSE_UP) {
        int i = g_held;
        g_held = -1;
        if (i >= 0 && hit == i) {
            if (g_ents[i].running && g_ents[i].pid)
                ui_app_focus(g_ents[i].pid);
            else if (g_ents[i].avail)
                desk_launch_path(g_ents[i].path, g_ents[i].name);
            dock_rebuild();
        }
        set_hot(hit);
        invalidate_dock();
    }
}
