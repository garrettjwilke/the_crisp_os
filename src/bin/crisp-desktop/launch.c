/* Cmd-Space overlay launcher: in-memory substring search, 16x16 icons */
#include "desktop.h"
#include <crisp_desktop.h>
#include <stdlib.h>
#include <string.h>

#define ROW_Y0     30
#define ROW_H      18
#define LIST_Y     26
#define CONTENT_H  (ROW_Y0 + LAUNCH_ROWS * ROW_H + 2)
#define RUN_MAX    16
#define KEY_POOL   (CRISP_APP_MAX * (CRISP_APP_NAME + CRISP_APP_TITLE + 56))

/* Row contents recorded in g_shown[]. */
#define ROW_EMPTY  0
#define ROW_NONE   1
#define ROW_APP    2
#define ROW_RUN    (ROW_APP + CRISP_APP_MAX)
#define ROW_SEL    0x80

typedef struct {
    const char           *title;
    const gfx_icon_set_t *icon;
    uint32_t              mask;   /* characters present in the search key */
    uint16_t              key;    /* offset of NUL-separated fields in g_keys */
    uint16_t              uses;
} launch_idx_t;

static const crisp_app_ent_t *g_apps;
static launch_idx_t g_idx[CRISP_APP_MAX];
static char *g_keys;
static uint8_t g_order[CRISP_APP_MAX];
static uint8_t g_src[CRISP_APP_MAX]; /* visible index -> catalog index */
static int g_napps;
static uint32_t g_cat_gen;
static uint32_t g_uses_gen;
static char g_query[LAUNCH_QMAX + 1];
static char g_lquery[LAUNCH_QMAX + 1];
static uint32_t g_qmask;
static int g_qlen;
static uint8_t g_res[CRISP_APP_MAX];
static int g_nres;
static int g_sel;
static int g_top;
static ui_win_info_t g_run[RUN_MAX];
static const gfx_icon_set_t *g_run_icon[RUN_MAX];
static int g_nrun;
static char g_tf_buf[LAUNCH_QMAX + 1];
static ui_textfield_t g_tf;
static gfx_rect_t g_tf_r;
static int16_t g_cw, g_ch;
static uint8_t g_shown[LAUNCH_ROWS];
static uint8_t g_pend_list;
static uint8_t g_pend_field;
static uint8_t g_tall_font;

int launch_is_open(void)
{
    return g_launch > 0;
}

/* Extra search words for apps; display names live in the app catalog. */
static const struct {
    const char *bin;
    const char *words;
} g_keywords[] = {
    { "crisp-disk",        "format erase floppy" },
    { "crisp-wordle",      "game word puzzle guess" },
    { "crisp-minesweeper", "game puzzle mine flag" },
    { "crisp-picross",     "game puzzle nonogram chisel" },
    { "crisp-book",        "read epub ebook" },
    { "crisp-browser",     "web internet page" },
    { "crisp-files",       "file manager folder" },
    { "crisp-text-edit",   "text editor" },
    { "crisp-settings",    "preferences control panel" },
    { "crisp-terminal",    "shell console" },
    { "crisp-wiki",        "encyclopedia article" },
    { "crisp-share",       "file transfer http" },
    { "crisp-ota",         "update upgrade ota flash firmware" },
    { "crisp-monitor",     "system status cpu ram" },
};

static const char *keywords_find(const char *name)
{
    unsigned i;
    for (i = 0; i < sizeof(g_keywords) / sizeof(g_keywords[0]); i++) {
        if (strcmp(g_keywords[i].bin, name) == 0)
            return g_keywords[i].words;
    }
    return NULL;
}

static inline char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static inline uint32_t char_bit(char c)
{
    return 1UL << (c & 31);
}

static int key_add(int pos, const char *s, uint32_t *mask, int cap)
{
    if (!s || !*s)
        return pos;
    while (*s && pos + 1 < cap) {
        char c = lower(*s++);
        *mask |= char_bit(c);
        g_keys[pos++] = c;
    }
    if (pos < cap)
        g_keys[pos++] = '\0';
    return pos;
}

static void index_build(void)
{
    int total, i, pos = 0;

    if (!g_keys) {
        g_keys = (char *)malloc(KEY_POOL);
        if (!g_keys) {
            g_napps = 0;
            return;
        }
    }
    g_apps = crisp_app_catalog(&total);
    g_cat_gen = crisp_app_catalog_built();
    g_napps = 0;
    for (i = 0; i < total && g_napps < CRISP_APP_MAX; i++) {
        const crisp_app_ent_t *app = &g_apps[i];
        launch_idx_t *e;
        const char *name = app->name;
        const char *words;
        int vi;

        if (!name[0] || crisp_app_is_hidden(name))
            continue;
        vi = g_napps++;
        g_src[vi] = (uint8_t)i;
        e = &g_idx[vi];
        e->title = app->title[0] ? app->title : name;
        e->icon = crisp_app_icon(name);
        e->mask = 0;
        e->key = (uint16_t)pos;
        pos = key_add(pos, name, &e->mask, KEY_POOL);
        pos = key_add(pos, e->title, &e->mask, KEY_POOL);
        words = keywords_find(name);
        if (words)
            pos = key_add(pos, words, &e->mask, KEY_POOL);
        if (pos < KEY_POOL)
            g_keys[pos++] = '\0';
    }
}

/* Most used first; ties keep catalog order. */
static void index_sort(void)
{
    char names[CRISP_LAUNCH_MAX][CRISP_APP_NAME];
    uint16_t counts[CRISP_LAUNCH_MAX];
    int n = crisp_launch_uses_load(names, counts, CRISP_LAUNCH_MAX);
    int i, j;

    g_uses_gen = crisp_launch_uses_gen();
    for (i = 0; i < g_napps; i++) {
        uint16_t u = 0;
        for (j = 0; j < n; j++) {
            if (strcmp(names[j], g_apps[g_src[i]].name) == 0) {
                u = counts[j];
                break;
            }
        }
        g_idx[i].uses = u;
        for (j = i; j > 0 && g_idx[g_order[j - 1]].uses < u; j--)
            g_order[j] = g_order[j - 1];
        g_order[j] = (uint8_t)i;
    }
}

void launch_prepare(void)
{
    int rebuilt = 0;

    if (g_launch > 0)
        return;
    if (g_cat_gen != crisp_app_catalog_gen() || !g_keys) {
        index_build();
        rebuilt = 1;
    }
    if (rebuilt || g_uses_gen != crisp_launch_uses_gen())
        index_sort();
}

static int field_has(const char *s)
{
    char first = g_lquery[0];

    for (; *s; s++) {
        if (*s == first) {
            const char *a = s + 1;
            const char *b = g_lquery + 1;
            while (*b && *a == *b) {
                a++;
                b++;
            }
            if (!*b)
                return 1;
        }
    }
    return 0;
}

static int app_matches(int i)
{
    const launch_idx_t *e = &g_idx[i];
    const char *s;

    if ((e->mask & g_qmask) != g_qmask)
        return 0;
    for (s = g_keys + e->key; *s; ) {
        if (field_has(s))
            return 1;
        while (*s)
            s++;
        s++;
    }
    return 0;
}

static void launch_filter(int narrow)
{
    const uint8_t *src = narrow ? g_res : g_order;
    int n = narrow ? g_nres : g_napps;
    int i;

    g_nres = 0;
    g_sel = 0;
    g_top = 0;
    g_pend_list = 1;
    if (!g_qlen) {
        g_nrun = ui_session_list(g_run, RUN_MAX);
        if (g_nrun < 0)
            g_nrun = 0;
        {
            int w = 0;
            for (i = 0; i < g_nrun; i++) {
                if (g_run[i].app[0] && crisp_app_is_hidden(g_run[i].app))
                    continue;
                if (w != i)
                    g_run[w] = g_run[i];
                w++;
            }
            g_nrun = w;
        }
        g_nres = g_nrun;
        memset(g_run_icon, 0, sizeof(g_run_icon));
        /* Running rows may have changed underneath the same slot. */
        for (i = 0; i < LAUNCH_ROWS; i++) {
            if ((g_shown[i] & ~ROW_SEL) >= ROW_RUN)
                g_shown[i] = 0xFF;
        }
        return;
    }
    for (i = 0; i < n; i++) {
        uint8_t a = src[i];
        if (app_matches(a))
            g_res[g_nres++] = a;
    }
}

static void launch_sync_query(void)
{
    int i, narrow;

    if (strcmp(g_query, g_tf_buf) == 0)
        return;
    narrow = g_qlen > 0;
    g_qmask = 0;
    for (i = 0; i < LAUNCH_QMAX && g_tf_buf[i]; i++) {
        char c = lower(g_tf_buf[i]);
        if (i < g_qlen && g_lquery[i] != c)
            narrow = 0;
        g_query[i] = g_tf_buf[i];
        g_lquery[i] = c;
        g_qmask |= char_bit(c);
    }
    if (i < g_qlen)
        narrow = 0;
    g_query[i] = '\0';
    g_lquery[i] = '\0';
    g_qlen = i;
    launch_filter(narrow);
}

/* Another caller rebuilt the shared catalog while the launcher was open. */
static void index_check(void)
{
    if (g_cat_gen == crisp_app_catalog_built())
        return;
    index_build();
    index_sort();
    memset(g_shown, 0xFF, sizeof(g_shown));
    launch_filter(0);
}

void launch_close(void)
{
    if (g_launch > 0) {
        ui_win_destroy(g_launch);
        g_launch = 0;
        g_pend_list = 0;
        g_pend_field = 0;
        if (g_keys) {
            free(g_keys);
            g_keys = NULL;
            g_cat_gen = 0;
            g_napps = 0;
        }
    }
}

void launch_toggle(void)
{
    ui_win_desc_t d;
    gfx_rect_t wa, c;
    int w = 280;
    /* Overlay windows have a double border (2 px extra) on each side. */
    int h = CONTENT_H + 2 * ((int)g_m.border + 2 + (int)g_m.content_margin);

    if (g_launch > 0) {
        launch_close();
        return;
    }
    launch_prepare();
    memset(&g_tf, 0, sizeof(g_tf));
    g_tf_buf[0] = '\0';
    g_tf.buf = g_tf_buf;
    g_tf.cap = sizeof(g_tf_buf);
    g_tf.flags = UI_W_FOCUSED;
    g_tf.caret_on = 1;
    g_query[0] = '\0';
    g_lquery[0] = '\0';
    g_qlen = 0;
    g_qmask = 0;
    memset(g_shown, 0xFF, sizeof(g_shown));
    launch_filter(0);

    ui_get_work_area(&wa);
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_OVERLAY;
    d.w = (int16_t)w;
    d.h = (int16_t)h;
    d.x = (int16_t)(wa.x + (wa.w - w) / 2);
    d.y = (int16_t)(wa.y + 16);
    g_launch = ui_win_create(&d);
    if (g_launch <= 0)
        return;
    ui_win_set_overflow(g_launch, UI_OVERFLOW_CLIP);
    if (ui_win_content(g_launch, &c) != 0) {
        launch_close();
        return;
    }
    if (c.h < CONTENT_H) {
        ui_win_resize(g_launch, w, h + (CONTENT_H - c.h));
        ui_win_content(g_launch, &c);
    }
    g_cw = c.w;
    g_ch = c.h;
    g_tf_r.x = 6;
    g_tf_r.y = 6;
    g_tf_r.w = (int16_t)(c.w - 12);
    g_tf_r.h = 16;
    g_tall_font = gfx_font_height() > ROW_H - 2;
    ui_timer_set(g_launch, DESK_TIMER_CARET, 500);
    launch_draw();
}

static const char *run_label(int i)
{
    return g_run[i].app[0] ? g_run[i].app : g_run[i].title;
}

static uint8_t row_state(int i)
{
    int ri = g_top + i;
    int id;

    if (g_qlen && !g_nres)
        return i == 0 ? ROW_NONE : ROW_EMPTY;
    if (ri >= g_nres)
        return ROW_EMPTY;
    id = g_qlen ? ROW_APP + g_res[ri] : ROW_RUN + ri;
    return (uint8_t)(ri == g_sel ? (id | ROW_SEL) : id);
}

static void draw_field(void)
{
    ui_w_textfield_draw(&g_tf_r, &g_tf);
}

static void draw_row(int i)
{
    uint8_t st = row_state(i);
    int id = st & ~ROW_SEL;
    int y = ROW_Y0 + i * ROW_H;
    const char *title;
    char disp[CRISP_APP_TITLE];
    const gfx_icon_set_t *icon;

    g_shown[i] = st;
    if (id == ROW_EMPTY)
        return;
    if (id == ROW_NONE) {
        gfx_draw_text(10, 32, "No matching apps");
        return;
    }
    if (id >= ROW_RUN) {
        int r = id - ROW_RUN;
        const char *lab = run_label(r);
        if (!g_run_icon[r])
            g_run_icon[r] = crisp_app_icon(lab);
        icon = g_run_icon[r];
        crisp_app_display_name(lab, disp, sizeof(disp));
        title = disp;
    } else {
        icon = g_idx[id - ROW_APP].icon;
        title = g_idx[id - ROW_APP].title;
    }
    if (st & ROW_SEL) {
        gfx_rect_t hi = { 4, (int16_t)y, (int16_t)(g_cw - 8), 17 };
        gfx_fill_rect(&hi, GFX_PAT_BLACK);
        gfx_draw_icon_size(8, y, icon, GFX_ICON_SMALL);
        gfx_draw_text_ex(28, y + 2, title, -1, UI_FONT_BODY, GFX_TEXT_INVERT);
    } else {
        gfx_draw_icon_size(8, y, icon, GFX_ICON_SMALL);
        gfx_draw_text(28, y + 2, title);
    }
}

void launch_draw(void)
{
    gfx_rect_t fill = { 0, 0, g_cw, g_ch };
    int i;

    if (g_launch <= 0)
        return;
    index_check();
    if (ui_win_begin_draw(g_launch) != 0)
        return;
    do {
        gfx_fill_rect(&fill, GFX_PAT_WHITE);
        draw_field();
        gfx_hline(4, LIST_Y, g_cw - 8);
        for (i = 0; i < LAUNCH_ROWS; i++)
            draw_row(i);
    } while (ui_win_more_draw(g_launch));
    ui_win_end_draw();
    g_pend_list = 0;
    g_pend_field = 0;
}

int launch_pending(void)
{
    return g_launch > 0 && (g_pend_list || g_pend_field);
}

/* Repaint only the rows (and caret) that changed since the last paint. */
void launch_flush(void)
{
    gfx_rect_t r;
    uint8_t dirty = 0;
    int field = g_pend_field;
    int first = -1, last = -1;
    int i, y0, y1;

    if (!launch_pending())
        return;
    index_check();
    if (g_pend_list) {
        for (i = 0; i < LAUNCH_ROWS; i++) {
            if (row_state(i) != g_shown[i]) {
                dirty |= (uint8_t)(1 << i);
                if (first < 0)
                    first = i;
                last = i;
            }
        }
    }
    g_pend_list = 0;
    g_pend_field = 0;
    if (!dirty && !field)
        return;
    if (dirty && g_tall_font) {
        /* Oversized fonts spill into the next row. */
        dirty = 0x7F;
        first = 0;
        last = LAUNCH_ROWS - 1;
    }

    if (ui_win_begin_scroll(g_launch) != 0) {
        y0 = field ? g_tf_r.y : ROW_Y0 + first * ROW_H;
        y1 = dirty ? ROW_Y0 + (last + 1) * ROW_H : g_tf_r.y + g_tf_r.h;
        if (g_tall_font && dirty)
            y1 = g_ch;
        r.x = 0;
        r.y = (int16_t)y0;
        r.w = g_cw;
        r.h = (int16_t)(y1 - y0);
        ui_win_invalidate(g_launch, &r);
        return;
    }
    if (field)
        draw_field();
    r.x = 0;
    r.w = g_cw;
    r.h = ROW_H;
    for (i = 0; i < LAUNCH_ROWS; i++) {
        if (!(dirty & (1 << i)))
            continue;
        r.y = (int16_t)(ROW_Y0 + i * ROW_H);
        if (g_tall_font && i == LAUNCH_ROWS - 1)
            r.h = (int16_t)(g_ch - r.y);
        gfx_fill_rect(&r, GFX_PAT_WHITE);
        if (!g_tall_font)
            draw_row(i);
    }
    if (g_tall_font && dirty) {
        for (i = 0; i < LAUNCH_ROWS; i++)
            draw_row(i);
    }
    ui_win_end_draw();
}

static void launch_activate(void)
{
    if (g_sel < 0 || g_sel >= g_nres)
        return;
    if (!g_qlen) {
        uint16_t pid = (g_sel < g_nrun) ? g_run[g_sel].pid : 0;
        launch_close();
        if (pid)
            ui_app_focus(pid);
    } else {
        char path[CRISP_APP_PATH];
        char name[CRISP_APP_NAME];
        const crisp_app_ent_t *a = &g_apps[g_src[g_res[g_sel]]];
        strncpy(path, a->path, sizeof(path) - 1);
        path[sizeof(path) - 1] = '\0';
        strncpy(name, a->name, sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';
        launch_close();
        desk_redraw_now();
        desk_launch_path(path, name);
        launch_prepare();
    }
    dock_rebuild();
    if (g_dock > 0)
        ui_win_invalidate(g_dock, 0);
}

static void launch_move(int dir)
{
    if (!g_nres)
        return;
    g_sel += dir;
    if (g_sel < 0)
        g_sel = g_nres - 1;
    else if (g_sel >= g_nres)
        g_sel = 0;
    if (g_sel >= g_top + LAUNCH_ROWS)
        g_top = g_sel - LAUNCH_ROWS + 1;
    if (g_sel < g_top)
        g_top = g_sel;
    g_pend_list = 1;
}

void launch_event(const ui_event_t *ev)
{
    int i, y;

    if (!ev || g_launch <= 0)
        return;
    if (ev->type == UI_EV_CLOSE ||
        (ev->type == UI_EV_KEY && ev->key == UI_KEY_ESC)) {
        launch_close();
        return;
    }
    if (ev->win != (uint16_t)g_launch && ev->type != UI_EV_HOTKEY) {
        if (ev->type == UI_EV_MOUSE_UP)
            launch_close();
        return;
    }

    switch (ev->type) {
    case UI_EV_TIMER:
        if (ev->key == DESK_TIMER_CARET) {
            g_tf.caret_on = !g_tf.caret_on;
            g_pend_field = 1;
            ui_timer_set(g_launch, DESK_TIMER_CARET, 500);
        }
        return;
    case UI_EV_KEY:
        index_check();
        if (ev->key == UI_KEY_UP) {
            launch_move(-1);
            return;
        }
        if (ev->key == UI_KEY_DOWN || ev->key == UI_KEY_TAB) {
            launch_move(1);
            return;
        }
        if (ev->key == UI_KEY_ENTER || ev->key == '\r' || ev->key == '\n') {
            launch_activate();
            return;
        }
        break;
    case UI_EV_MOUSE_DOWN:
    case UI_EV_MOUSE_UP:
    case UI_EV_MOUSE_MOVE:
        break;
    default:
        return;
    }

    if (ui_w_textfield_event(&g_tf_r, &g_tf, ev)) {
        /* The widget has already repainted the field. */
        g_pend_field = 0;
        launch_sync_query();
        return;
    }
    if (ev->type == UI_EV_MOUSE_UP) {
        index_check();
        for (i = 0; i < LAUNCH_ROWS && g_top + i < g_nres; i++) {
            y = ROW_Y0 + i * ROW_H;
            if (ev->y >= y && ev->y < y + 17) {
                g_sel = g_top + i;
                launch_activate();
                return;
            }
        }
    }
}
