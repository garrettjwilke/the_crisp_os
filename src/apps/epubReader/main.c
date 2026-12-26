/*
 * /bin/epubReader — Rich Text EPUB reader for the crisp desktop
 *
 * Uses the kernel Rich Text engine (rt_layout/rt_draw/rt_scroll) with 68k ASM
 * strip scrolling, a dedicated scrollbar, system-critical busy waits for book
 * conversion/loading, shared ui_settings_run() + ui_font_picker(), and True
 * Fullscreen / Screen Fill modes.
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <crisp_help.h>
#include <crisp_xdg.h>
#include <crisp_config.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#include "bookio.h"
#include "epub.h"
#include "epubtrim.h"

#define LIB_MAX       32
#define BM_MAX        16
#define NOTE_MAX      16
#define PATH_CAP      512
#define RT_BLK_CAP    1024
#define RT_SPAN_CAP   2048
#define RT_LINE_CAP   4096
#define RT_PAGE_CAP   1024
#define SCROLL_TIMER_ID 0x7F01

enum {
    CMD_OPEN = 1,
    CMD_LIBRARY,
    CMD_SETTINGS,
    CMD_CLOSE,
    CMD_COPY,
    CMD_HIGHLIGHT,
    CMD_TOC,
    CMD_BOOKMARK,
    CMD_FULL
};

enum { VIEW_LIB = 0, VIEW_READ };

static const ui_menu_item_t g_file_items[] = {
    { CMD_OPEN,     0, "Open...",    'o', UI_MOD_CMD, 0, 0 },
    { CMD_LIBRARY,  0, "Library",    'l', UI_MOD_CMD, 0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_CLOSE,    0, "Close",      'w', UI_MOD_CMD, 0, 0 }
};

static const ui_menu_item_t g_edit_items[] = {
    { CMD_COPY,      0, "Copy",      'c', UI_MOD_CMD, 0, 0 },
    { CMD_HIGHLIGHT, 0, "Highlight", 'h', UI_MOD_CMD, 0, 0 }
};

static const ui_menu_item_t g_view_items[] = {
    { CMD_TOC,      0, "Contents",   't', UI_MOD_CMD,  0, 0 },
    { CMD_BOOKMARK, 0, "Bookmark",   'b', UI_MOD_CMD,  0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_FULL,     0, "Fullscreen", 'f', UI_MOD_CTRL, 0, 0 }
};

static const ui_menu_t g_menus[] = {
    { "File", g_file_items, 4 },
    { "Edit", g_edit_items, 2 },
    { "View", g_view_items, 4 }
};

typedef struct {
    char     path[PATH_CAP];
    char     title[80];
    int      chapter;
    uint32_t offset;
} lib_ent_t;

typedef struct {
    int      chapter;
    uint32_t offset;
} mark_t;

typedef struct {
    int      chapter;
    uint32_t start;
    uint32_t end;
} note_t;

static int          g_win;
static ui_metrics_t g_m;
static int          g_view = VIEW_LIB;

/* User preferences (persisted in ~/.config/epubReader/prefs) */
static char g_body_font_name[CRISP_FONT_NAME_MAX];
static char g_head_font_name[CRISP_FONT_NAME_MAX];
static int  g_body_font = UI_FONT_BODY;
static int  g_head_font = UI_FONT_HEADER;
static int  g_margins = 1;       /* 0=Narrow, 1=Normal, 2=Wide */
static int  g_spacing = 1;       /* 0=Compact, 1=Normal, 2=Relaxed */
static int  g_scroll_speed = 3;  /* index into {1,2,4,6,8} -> default 6 lines */
static int  g_dark = 0;          /* 0=Light, 1=Dark */

static const int g_scroll_speed_vals[5] = { 1, 2, 4, 6, 8 };

static int scroll_speed_lines(void)
{
    if (g_scroll_speed < 0 || g_scroll_speed >= 5)
        return 6;
    return g_scroll_speed_vals[g_scroll_speed];
}
static int  g_show_status = 1;   /* 1=show bottom status bar */
static int  g_max_mode = 1;      /* 0=Screen Fill (Maximize), 1=True Fullscreen */
static int  g_open_max = 0;      /* 1=enter maximize/fullscreen on book open */

static int  g_is_max;            /* currently maximized or fullscreen */
static int  g_is_true_fs;        /* currently in true fullscreen */

/* Library & TOC */
static lib_ent_t    g_lib[LIB_MAX];
static int          g_nlib;
static int          g_lib_sel;
static ui_list_t    g_list;
static const char  *g_list_items[LIB_MAX];
static char         g_list_labels[LIB_MAX][80];

static ui_sidebar_t      g_toc;
static ui_sidebar_item_t g_toc_items[EPUB_MAX_CHAPTERS + 1];
static int               g_toc_ch_map[EPUB_MAX_CHAPTERS + 1];

/* Open book + Rich Text state */
static struct book_io      g_io;
static struct epub_book    g_book;
static struct epub_chapter g_ch;
static int                 g_book_open;
static char                g_path[PATH_CAP];
static int                 g_chapter;
static mark_t              g_bm[BM_MAX];
static int                 g_nbm;
static note_t              g_notes[NOTE_MAX];
static int                 g_nnotes;

static rt_block_t *g_rt_blks;
static rt_span_t  *g_rt_spans;
static rt_line_t  *g_rt_lines;
static rt_doc_t    g_doc;
static int         g_doc_built;
static uint16_t    g_pages[RT_PAGE_CAP];
static int         g_npages;
static int16_t     g_pages_w;
static int16_t     g_pages_h;
static int32_t     g_scroll_y;
static int32_t     g_anchor_char;
static ui_scrollbar_t g_sb;
static ui_scroll_defer_t g_sb_defer;
static int         g_selecting;
static int32_t     g_sel_anchor;
static char        g_busy[96];

static void draw(void);

static int resolve_font_id(const char *name, int fallback)
{
    int id;
    if (!name || !name[0])
        return fallback;
    id = gfx_font_find(name);
    return id >= 0 ? id : fallback;
}

static void sync_fonts(void)
{
    g_body_font = resolve_font_id(g_body_font_name, UI_FONT_BODY);
    g_head_font = resolve_font_id(g_head_font_name, UI_FONT_HEADER);
}

static void cfg_dir(char *out, size_t cap)
{
    crisp_xdg_config(out, cap);
    if (strlen(out) + 12 < cap)
        strcat(out, "/epubReader");
}

static void cfg_file(char *out, size_t cap, const char *name)
{
    cfg_dir(out, cap);
    if (strlen(out) + 1 + strlen(name) < cap) {
        strcat(out, "/");
        strcat(out, name);
    }
}

static void ensure_cfg(void)
{
    char dir[PATH_CAP];
    cfg_dir(dir, sizeof(dir));
    crisp_config_mkdirs(dir);
    mkdir(dir, 0755);
}

static void save_prefs(void)
{
    char path[PATH_CAP];
    char body[320];

    ensure_cfg();
    cfg_file(path, sizeof(path), "prefs");
    snprintf(body, sizeof(body),
             "body_font=%s\n"
             "head_font=%s\n"
             "margins=%d\n"
             "spacing=%d\n"
             "scroll_lines=%d\n"
             "dark=%d\n"
             "status=%d\n"
             "max_mode=%d\n"
             "open_max=%d\n",
             g_body_font_name, g_head_font_name,
             g_margins, g_spacing, scroll_speed_lines(),
             g_dark, g_show_status, g_max_mode, g_open_max);
    crisp_config_write(path, body);
}

static void load_prefs(void)
{
    char path[PATH_CAP];
    char val[32];

    cfg_file(path, sizeof(path), "prefs");
    if (crisp_config_get(path, "body_font", g_body_font_name, sizeof(g_body_font_name)) != 0)
        g_body_font_name[0] = '\0';
    if (crisp_config_get(path, "head_font", g_head_font_name, sizeof(g_head_font_name)) != 0)
        g_head_font_name[0] = '\0';
    if (crisp_config_get(path, "margins", val, sizeof(val)) == 0 && val[0]) {
        g_margins = atoi(val);
        if (g_margins < 0 || g_margins > 2) g_margins = 1;
    }
    if (crisp_config_get(path, "spacing", val, sizeof(val)) == 0 && val[0]) {
        g_spacing = atoi(val);
        if (g_spacing < 0 || g_spacing > 2) g_spacing = 1;
    }
    if (crisp_config_get(path, "scroll_lines", val, sizeof(val)) == 0 && val[0]) {
        int lines = atoi(val);
        int i;
        for (i = 0; i < 5; i++) {
            if (g_scroll_speed_vals[i] == lines) {
                g_scroll_speed = i;
                break;
            }
        }
    }
    if (crisp_config_get(path, "dark", val, sizeof(val)) == 0 && val[0])
        g_dark = atoi(val) ? 1 : 0;
    if (crisp_config_get(path, "status", val, sizeof(val)) == 0 && val[0])
        g_show_status = atoi(val) ? 1 : 0;
    if (crisp_config_get(path, "max_mode", val, sizeof(val)) == 0 && val[0])
        g_max_mode = atoi(val) ? 1 : 0;
    if (crisp_config_get(path, "open_max", val, sizeof(val)) == 0 && val[0])
        g_open_max = atoi(val) ? 1 : 0;
    sync_fonts();
}

static void busy_begin(const char *msg)
{
    const char *m = (msg && msg[0]) ? msg : "Opening book...";
    int already = (g_busy[0] != '\0');
    strncpy(g_busy, m, sizeof(g_busy) - 1);
    g_busy[sizeof(g_busy) - 1] = '\0';
    if (already)
        ui_busy_update(g_busy);
    else
        ui_busy_begin(g_busy, UI_BUSY_CRITICAL);
}

static void busy_end(void)
{
    if (g_busy[0]) {
        g_busy[0] = '\0';
        ui_busy_end();
    }
}

static int book_is_converted(const char *path)
{
    return path && path[0] && epub_file_needs_optimize(path) == 0;
}

static void refresh_library_list(void)
{
    g_list.items = g_list_items;
    g_list.count = (int16_t)g_nlib;
    if (g_list.selected >= g_nlib)
        g_list.selected = g_nlib > 0 ? g_nlib - 1 : 0;
    g_list.row_h = 16;
    g_list.sb.step = 1;
    g_list.sb.viewport = 10;
    g_list.sb.content = g_nlib;
}

static void lib_add_ex(const char *path, int already_ok)
{
    int i;
    if (g_nlib >= LIB_MAX)
        return;
    if (!already_ok && !book_is_converted(path))
        return;
    for (i = 0; i < g_nlib; i++) {
        if (strcmp(g_lib[i].path, path) == 0)
            return;
    }
    strncpy(g_lib[g_nlib].path, path, PATH_CAP - 1);
    g_lib[g_nlib].path[PATH_CAP - 1] = '\0';
    {
        const char *slash = strrchr(path, '/');
        strncpy(g_lib[g_nlib].title, slash ? slash + 1 : path, 79);
        g_lib[g_nlib].title[79] = '\0';
    }
    g_lib[g_nlib].chapter = 0;
    g_lib[g_nlib].offset = 0;
    g_list_items[g_nlib] = g_list_labels[g_nlib];
    strncpy(g_list_labels[g_nlib], g_lib[g_nlib].title, 79);
    g_nlib++;
    refresh_library_list();
}

static void load_library_file(void)
{
    char path[PATH_CAP];
    FILE *fp;
    char line[PATH_CAP + 32];

    cfg_file(path, sizeof(path), "library");
    fp = fopen(path, "r");
    if (!fp)
        return;
    while (fgets(line, sizeof(line), fp)) {
        char *tab = strchr(line, '\t');
        int i;
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = '\0';
        if (tab)
            *tab = '\0';
        if (line[0] != '/')
            continue;
        lib_add_ex(line, 0);
        for (i = 0; i < g_nlib; i++) {
            if (strcmp(g_lib[i].path, line) != 0)
                continue;
            if (tab) {
                g_lib[i].chapter = atoi(tab + 1);
                {
                    char *tab2 = strchr(tab + 1, '\t');
                    if (tab2)
                        g_lib[i].offset = (uint32_t)atoi(tab2 + 1);
                }
            }
            break;
        }
    }
    fclose(fp);
}

static void save_library_file(void)
{
    char path[PATH_CAP];
    FILE *fp;
    int i;

    ensure_cfg();
    cfg_file(path, sizeof(path), "library");
    fp = fopen(path, "w");
    if (!fp)
        return;
    for (i = 0; i < g_nlib; i++) {
        fprintf(fp, "%s\t%d\t%u\n", g_lib[i].path, g_lib[i].chapter,
                (unsigned)g_lib[i].offset);
    }
    fclose(fp);
}

static void scan_library(void)
{
    g_nlib = 0;
    load_library_file();
    g_list.selected = 0;
    refresh_library_list();
}

static void load_notes(void)
{
    char path[PATH_CAP];
    FILE *fp;
    char line[256];
    int in_book = 0;

    g_nbm = 0;
    g_nnotes = 0;
    cfg_file(path, sizeof(path), "notes");
    fp = fopen(path, "r");
    if (!fp)
        return;
    while (fgets(line, sizeof(line), fp)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = '\0';
        if (strncmp(line, "book=", 5) == 0) {
            in_book = strcmp(line + 5, g_path) == 0;
            continue;
        }
        if (!in_book)
            continue;
        if (strncmp(line, "bm=", 3) == 0 && g_nbm < BM_MAX) {
            g_bm[g_nbm].chapter = atoi(line + 3);
            {
                char *tab = strchr(line + 3, '\t');
                g_bm[g_nbm].offset = tab ? (uint32_t)atoi(tab + 1) : 0;
            }
            g_nbm++;
        } else if (strncmp(line, "note=", 5) == 0 && g_nnotes < NOTE_MAX) {
            char *p = line + 5;
            g_notes[g_nnotes].chapter = atoi(p);
            p = strchr(p, '\t');
            g_notes[g_nnotes].start = p ? (uint32_t)atoi(p + 1) : 0;
            p = p ? strchr(p + 1, '\t') : 0;
            g_notes[g_nnotes].end = p ? (uint32_t)atoi(p + 1) : g_notes[g_nnotes].start;
            g_nnotes++;
        }
    }
    fclose(fp);
}

static void save_notes(void)
{
    char path[PATH_CAP];
    char tmp[PATH_CAP];
    FILE *in, *out;
    char line[256];
    int skip = 0;
    int i;

    ensure_cfg();
    cfg_file(path, sizeof(path), "notes");
    cfg_file(tmp, sizeof(tmp), "notes.tmp");
    in = fopen(path, "r");
    out = fopen(tmp, "w");
    if (!out) {
        if (in)
            fclose(in);
        return;
    }
    if (in) {
        while (fgets(line, sizeof(line), in)) {
            if (strncmp(line, "book=", 5) == 0) {
                char cur[PATH_CAP];
                size_t n;
                strncpy(cur, line + 5, sizeof(cur) - 1);
                cur[sizeof(cur) - 1] = '\0';
                n = strlen(cur);
                while (n && (cur[n - 1] == '\n' || cur[n - 1] == '\r'))
                    cur[--n] = '\0';
                skip = strcmp(cur, g_path) == 0;
            }
            if (!skip)
                fputs(line, out);
        }
        fclose(in);
    }
    fprintf(out, "book=%s\n", g_path);
    for (i = 0; i < g_nbm; i++)
        fprintf(out, "bm=%d\t%u\n", g_bm[i].chapter, (unsigned)g_bm[i].offset);
    for (i = 0; i < g_nnotes; i++)
        fprintf(out, "note=%d\t%u\t%u\n", g_notes[i].chapter,
                (unsigned)g_notes[i].start, (unsigned)g_notes[i].end);
    fclose(out);
    unlink(path);
    rename(tmp, path);
}

/* ---- Rich Text Document Builder (epub_chapter -> rt_doc_t) ---- */

static void reader_layout(const gfx_rect_t *c, gfx_rect_t *toc_r,
                          gfx_rect_t *view, gfx_rect_t *sb_r, gfx_rect_t *status_r)
{
    gfx_rect_t rem = *c;
    int pad_x = g_margins == 0 ? 4 : (g_margins == 2 ? 22 : 10);
    int toc_w = ui_w_sidebar_width(&g_toc, 128);

    if (g_show_status && rem.h > 36)
        *status_r = gfx_rect_split_bottom(&rem, 16, 0);
    else {
        status_r->x = status_r->y = status_r->w = status_r->h = 0;
    }

    if (toc_w > 0 && rem.w > toc_w + 48) {
        *toc_r = gfx_rect_split_left(&rem, toc_w, 0);
    } else {
        toc_r->x = toc_r->y = toc_r->w = toc_r->h = 0;
    }

    if (rem.w > 48) {
        *sb_r = gfx_rect_split_right(&rem, (int)g_m.scrollbar_w, 0);
    } else {
        sb_r->x = sb_r->y = sb_r->w = sb_r->h = 0;
    }

    view->x = (int16_t)(rem.x + pad_x);
    view->y = (int16_t)(rem.y + 4);
    view->w = (int16_t)(rem.w - pad_x * 2);
    view->h = (int16_t)(rem.h - 6);
    if (view->w < 24) view->w = 24;
    if (view->h < 16) view->h = 16;
}

static void build_rt_doc(void)
{
    uint16_t nb = 0;
    uint16_t ns = 0;
    uint32_t i = 0;
    uint16_t para_gap = (uint16_t)(g_spacing == 0 ? 4 : (g_spacing == 2 ? 12 : 7));

    memset(&g_doc, 0, sizeof(g_doc));
    g_doc.blocks = g_rt_blks;
    g_doc.spans = g_rt_spans;
    g_doc.lines = g_rt_lines;
    g_doc.line_cap = RT_LINE_CAP;
    g_doc.sel_start = -1;
    g_doc.sel_end = -1;
    g_doc_built = 0;

    if (!g_book_open || !g_rt_blks || !g_rt_spans || !g_rt_lines)
        return;

    /* Prepend chapter heading banner if the chapter text doesn't already start with one */
    if (g_chapter >= 0 && g_chapter < g_book.nchapters &&
        g_book.chapters[g_chapter].label[0] &&
        !(g_ch.len > 0 && g_ch.style && (g_ch.style[0] & STY_HEADING))) {
        rt_block_t *blk = &g_rt_blks[nb++];
        rt_span_t *sp = &g_rt_spans[ns++];
        memset(blk, 0, sizeof(*blk));
        memset(sp, 0, sizeof(*sp));
        blk->kind = RT_BLK_H1;
        blk->first_span = (uint16_t)(ns - 1);
        blk->span_count = 1;
        blk->margin_top = 4;
        sp->text = g_book.chapters[g_chapter].label;
        sp->len = (uint16_t)strlen(sp->text);
        sp->font_id = (uint8_t)g_head_font;
        sp->style = (uint8_t)GFX_TEXT_BOLD;
    }

    while (i < g_ch.len && nb < RT_BLK_CAP && ns < RT_SPAN_CAP) {
        char c = g_ch.text[i];

        if (c == CH_PARA || c == CH_BR) {
            i++;
            continue;
        }
        if (c == CH_HR) {
            rt_block_t *blk = &g_rt_blks[nb++];
            memset(blk, 0, sizeof(*blk));
            blk->kind = RT_BLK_HR;
            blk->first_span = ns;
            blk->span_count = 0;
            blk->margin_top = 8;
            i++;
            continue;
        }

        /* Collect one paragraph/heading/quote block until CH_PARA, CH_BR, or CH_HR */
        {
            uint32_t blk_start = i;
            uint32_t blk_end = i;
            unsigned char s0 = g_ch.style ? g_ch.style[blk_start] : 0;
            uint8_t kind = RT_BLK_PARA;
            uint16_t first_sp = ns;
            uint32_t p;

            while (blk_end < g_ch.len &&
                   g_ch.text[blk_end] != CH_PARA &&
                   g_ch.text[blk_end] != CH_BR &&
                   g_ch.text[blk_end] != CH_HR) {
                blk_end++;
            }

            if (s0 & STY_HEADING)
                kind = RT_BLK_H2;
            else if (s0 & STY_QUOTE)
                kind = RT_BLK_QUOTE;

            p = blk_start;
            while (p < blk_end && ns < RT_SPAN_CAP) {
                unsigned char st = g_ch.style ? (unsigned char)(g_ch.style[p] & (STY_BOLD | STY_ITALIC | STY_HEADING)) : 0;
                uint32_t run_end = p + 1;
                rt_span_t *sp;
                uint32_t run_len;

                while (run_end < blk_end && (run_end - p) < 4096U) {
                    unsigned char st2 = g_ch.style ? (unsigned char)(g_ch.style[run_end] & (STY_BOLD | STY_ITALIC | STY_HEADING)) : 0;
                    if (st2 != st)
                        break;
                    run_end++;
                }

                run_len = run_end - p;
                sp = &g_rt_spans[ns++];
                memset(sp, 0, sizeof(*sp));
                sp->text = g_ch.text + p;
                sp->len = (uint16_t)run_len;
                if (kind == RT_BLK_H2 || (st & STY_HEADING)) {
                    sp->font_id = (uint8_t)g_head_font;
                    sp->style = (uint8_t)GFX_TEXT_BOLD;
                } else {
                    sp->font_id = (uint8_t)g_body_font;
                    if (st & STY_BOLD)
                        sp->style |= (uint8_t)GFX_TEXT_BOLD;
                    if ((st & STY_ITALIC) || kind == RT_BLK_QUOTE)
                        sp->style |= (uint8_t)GFX_TEXT_ITALIC;
                }
                p = run_end;
            }

            if (ns > first_sp) {
                rt_block_t *blk = &g_rt_blks[nb++];
                memset(blk, 0, sizeof(*blk));
                blk->kind = kind;
                blk->first_span = first_sp;
                blk->span_count = (uint16_t)(ns - first_sp);
                if (nb == 1)
                    blk->margin_top = 4;
                else if (kind == RT_BLK_H2)
                    blk->margin_top = (uint16_t)(para_gap + 6);
                else if (blk_start > 0 && g_ch.text[blk_start - 1] == CH_BR)
                    blk->margin_top = 2;
                else
                    blk->margin_top = para_gap;
            }
            i = blk_end;
        }
    }

    g_doc.block_count = nb;
    g_doc.span_count = ns;
    g_doc_built = 1;
}

static int body_line_h(void)
{
    gfx_font_info_t fi;
    int lh;

    if (gfx_font_info(g_body_font, &fi) == 0) {
        lh = (int)fi.height + (int)fi.leading;
        if (lh >= 10)
            return lh;
    }
    if (g_doc.line_count > 1 && g_doc.lines[1].h >= 10)
        return (int)g_doc.lines[1].h;
    return 12;
}

/* Snap non-maximized window height to the closest whole body-line grid */
static void snap_window_to_line_grid(void)
{
    gfx_rect_t c, wa;
    ui_win_desc_t wd;
    int lh, status_h, view_h, rows, want_view_h, delta_h, new_h, max_h;

    if (g_is_max || g_is_true_fs || !g_book_open || g_view != VIEW_READ)
        return;
    if (ui_win_content(g_win, &c) != 0 || ui_win_get(g_win, &wd) != 0)
        return;
    if (ui_get_work_area(&wa) != 0)
        return;

    lh = body_line_h();
    status_h = (g_show_status && c.h > 36) ? 16 : 0;
    view_h = (int)c.h - status_h - 6;
    if (view_h < lh)
        return;

    rows = (view_h + lh / 2) / lh;
    if (rows < 2)
        rows = 2;
    want_view_h = rows * lh;
    delta_h = want_view_h - view_h;
    if (delta_h == 0)
        return;

    new_h = (int)wd.h + delta_h;
    max_h = (int)(wa.y + wa.h - wd.y);
    if (new_h > max_h) {
        rows = view_h / lh;
        if (rows < 2)
            rows = 2;
        new_h = (int)wd.h + (rows * lh - view_h);
    }
    if (wd.min_h > 0 && new_h < (int)wd.min_h)
        new_h = (int)wd.min_h;
    if (new_h != (int)wd.h)
        ui_win_resize(g_win, wd.w, new_h);
}

static int32_t line_scroll_y(int idx)
{
    if (idx <= 0 || g_doc.line_count == 0)
        return 0;
    if (idx >= (int)g_doc.line_count)
        idx = (int)g_doc.line_count - 1;
    return g_doc.lines[idx].y;
}

static void rebuild_pages(int32_t view_h)
{
    int s = 0;

    g_npages = 0;
    g_pages_w = (int16_t)g_doc.layout_w;
    g_pages_h = (int16_t)view_h;
    if (g_doc.line_count == 0 || view_h <= 0)
        return;

    while (s < (int)g_doc.line_count && g_npages < RT_PAGE_CAP) {
        int32_t y0 = line_scroll_y(s);
        int32_t view_bot = y0 + view_h;
        int e = s;

        g_pages[g_npages++] = (uint16_t)s;
        while (e < (int)g_doc.line_count &&
               (g_doc.lines[e].y + (int32_t)g_doc.lines[e].h) <= view_bot) {
            e++;
        }
        if (e <= s)
            e = s + 1;
        s = e;
    }
}

static int page_for_line(int line_idx)
{
    int lo, hi;

    if (g_npages <= 1 || line_idx <= 0)
        return 0;
    lo = 0;
    hi = g_npages - 1;
    while (lo < hi) {
        int mid = lo + ((hi - lo + 1) >> 1);
        if ((int)g_pages[mid] <= line_idx)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

static int find_max_top_line(int32_t view_h)
{
    if (g_doc.line_count <= 1 || g_doc.total_h <= view_h)
        return 0;
    if (g_npages > 0)
        return (int)g_pages[g_npages - 1];
    return (int)g_doc.line_count - 1;
}

/* Clip viewport height to the bottom of the last complete line that fits in view->h */
static gfx_rect_t page_clip_view(const gfx_rect_t *view, int32_t scroll_y)
{
    gfx_rect_t clip = *view;
    int first, lo, hi, i;
    int32_t view_bot = scroll_y + (int32_t)view->h;
    int32_t fit_bot = scroll_y;

    if (g_doc.line_count == 0)
        return clip;

    lo = 0;
    hi = (int)g_doc.line_count - 1;
    while (lo < hi) {
        int mid = lo + ((hi - lo) >> 1);
        if (g_doc.lines[mid].y < scroll_y)
            lo = mid + 1;
        else
            hi = mid;
    }
    first = lo;

    for (i = first; i < (int)g_doc.line_count; i++) {
        int32_t bot = g_doc.lines[i].y + (int32_t)g_doc.lines[i].h;
        if (bot > view_bot) {
            if (i == first)
                fit_bot = view_bot;
            break;
        }
        fit_bot = bot;
    }

    if (fit_bot > scroll_y && (fit_bot - scroll_y) < (int32_t)clip.h)
        clip.h = (int16_t)(fit_bot - scroll_y);
    return clip;
}

static int current_top_line(void)
{
    int lo, hi;

    if (g_doc.line_count == 0 || g_scroll_y <= 0)
        return 0;

    lo = 0;
    hi = (int)g_doc.line_count - 1;
    while (lo < hi) {
        int mid = lo + ((hi - lo) >> 1);
        if (g_doc.lines[mid].y < g_scroll_y)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static int line_index_for_char(int32_t ch)
{
    int lo, hi;

    if (g_doc.line_count == 0 || ch <= 0)
        return 0;

    /* Last line whose char_start <= ch */
    lo = 0;
    hi = (int)g_doc.line_count - 1;
    while (lo < hi) {
        int mid = lo + ((hi - lo + 1) >> 1);
        if (g_doc.lines[mid].char_start <= ch)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

static int line_index_for_y(int32_t y, int32_t view_h)
{
    int max_top = find_max_top_line(view_h);
    int lo, hi;

    if (max_top <= 0 || y <= 0)
        return 0;
    if (y >= line_scroll_y(max_top))
        return max_top;

    /* First line with line_scroll_y(mid) >= y */
    lo = 0;
    hi = max_top;
    while (lo < hi) {
        int mid = lo + ((hi - lo) >> 1);
        if (line_scroll_y(mid) < y)
            lo = mid + 1;
        else
            hi = mid;
    }
    /* Pick whichever of lo-1 and lo is closer to y */
    if (lo > 0) {
        int32_t d_prev = y - line_scroll_y(lo - 1);
        int32_t d_cur  = line_scroll_y(lo) - y;
        if (d_prev <= d_cur)
            return lo - 1;
    }
    return lo;
}

static void sync_layout(const gfx_rect_t *view)
{
    int need_layout;
    int max_top;
    int idx;
    int32_t max_y;

    if (!g_doc_built)
        build_rt_doc();

    need_layout = (g_doc.layout_w != (uint16_t)view->w ||
                   (g_doc.line_count == 0 && g_doc.block_count > 0));
    if (need_layout)
        rt_layout(&g_doc, view->w);

    if (need_layout || g_pages_w != (int16_t)g_doc.layout_w || g_pages_h != view->h)
        rebuild_pages(view->h);

    max_top = find_max_top_line(view->h);
    if (need_layout) {
        /* Re-anchor to the same top-line text position across reflows */
        idx = line_index_for_char(g_anchor_char);
        if (idx > max_top)
            idx = max_top;
        g_scroll_y = line_scroll_y(idx);
    } else {
        /* Snap & clamp without shifting away from the current top line */
        idx = current_top_line();
        if (idx > max_top)
            idx = max_top;
        g_scroll_y = line_scroll_y(idx);
    }

    max_y = line_scroll_y(max_top);
    if (!g_sb_defer.pending)
        g_sb.pos = g_scroll_y;
    g_sb.viewport = view->h;
    g_sb.content = max_y > 0 ? (max_y + view->h) : view->h;
    {
        int32_t lh = 14;
        if (g_doc.line_count > 1 && g_doc.lines[1].h > 0)
            lh = (int32_t)g_doc.lines[1].h;
        else if (g_doc.line_count > 0 && g_doc.lines[0].h > 0)
            lh = (int32_t)g_doc.lines[0].h;
        g_sb.step = lh * (int32_t)scroll_speed_lines();
    }
}

static void close_book(void)
{
    if (!g_book_open)
        return;
    ui_scroll_defer_cancel(&g_sb_defer);
    save_notes();
    {
        int i;
        for (i = 0; i < g_nlib; i++) {
            if (strcmp(g_lib[i].path, g_path) == 0) {
                g_lib[i].chapter = g_chapter;
                g_lib[i].offset = (uint32_t)(g_anchor_char > 0 ? g_anchor_char : 0);
            }
        }
        save_library_file();
    }
    epub_chapter_free(&g_ch);
    epub_close(&g_book);
    bookio_close(&g_io);
    g_book_open = 0;
    g_doc_built = 0;
    g_scroll_y = 0;
    g_anchor_char = 0;
    g_view = VIEW_LIB;
}

static int load_chapter(int idx)
{
    int started = 0;

    if (idx < 0 || idx >= g_book.nchapters)
        return -1;
    if (!g_busy[0]) {
        busy_begin("Loading chapter...");
        started = 1;
    }
    if (epub_load_chapter(&g_book, idx, &g_ch) != 0) {
        if (started)
            busy_end();
        return -1;
    }
    ui_scroll_defer_cancel(&g_sb_defer);
    g_chapter = idx;
    g_scroll_y = 0;
    g_anchor_char = 0;
    g_doc_built = 0;
    build_rt_doc();
    {
        gfx_rect_t c, toc_r, view, sb_r, status_r;
        if (ui_win_content(g_win, &c) == 0) {
            reader_layout(&c, &toc_r, &view, &sb_r, &status_r);
            sync_layout(&view);
        }
    }
    /* Sync TOC sidebar selection to current chapter */
    {
        int ti;
        for (ti = 0; ti < (int)g_toc.count; ti++) {
            if (!g_toc_items[ti].header && g_toc_ch_map[ti] == g_chapter) {
                g_toc.selected = (int16_t)ti;
                break;
            }
        }
    }
    if (started)
        busy_end();
    return 0;
}

/* ---- Book Conversion (System-Critical Wait) ---- */

static int trim_progress(int ch_done, int ch_total, int part, void *ctx)
{
    char stage[96];

    (void)ctx;
    if (part == EPUB_TRIM_STAGE_OPF)
        snprintf(stage, sizeof(stage), "Writing package file...");
    else if (part == EPUB_TRIM_STAGE_NCX)
        snprintf(stage, sizeof(stage), "Writing table of contents...");
    else if (part == EPUB_TRIM_STAGE_ZIP)
        snprintf(stage, sizeof(stage), "Finishing converted book...");
    else if (part <= 0)
        snprintf(stage, sizeof(stage), "Finished chapter %d of %d", ch_done, ch_total);
    else if (part > 1)
        snprintf(stage, sizeof(stage), "Converting chapter %d of %d (part %d)",
                 ch_done, ch_total, part);
    else
        snprintf(stage, sizeof(stage), "Converting chapter %d of %d", ch_done, ch_total);

    if (strcmp(stage, g_busy) != 0)
        busy_begin(stage);
    return 0;
}

static int convert_book(const char *path)
{
    char out[PATH_CAP];
    char bak[PATH_CAP];
    int rc;

    busy_begin("Reading book...");

    bookio_init(&g_io);
    epub_init(&g_book);
    if (bookio_open_file(&g_io, path) != 0) {
        busy_end();
        ui_alert("epubReader", "Could not open EPUB.");
        bookio_close(&g_io);
        return -1;
    }
    {
        sys_meminfo_t mi;
        uint32_t budget = 512u * 1024u;
        if (meminfo(&mi) == 0 && mi.free_bytes > 384u * 1024u)
            budget = mi.free_bytes - 256u * 1024u;
        if (!bookio_cache_all(&g_io, budget))
            bookio_set_cache(&g_io, budget > 512u * 1024u ? 262144u : 131072u);
    }
    if (epub_open(&g_book, &g_io) != 0) {
        busy_end();
        ui_alert("epubReader", "Could not open EPUB.");
        bookio_close(&g_io);
        return -1;
    }

    snprintf(out, sizeof(out), "%s.opt.epub", path);
    busy_begin("Converting chapters...");
    rc = epub_trim_to_file(&g_book, out, trim_progress, 0);
    epub_close(&g_book);
    bookio_close(&g_io);
    if (rc != 0) {
        unlink(out);
        busy_end();
        ui_alert("epubReader", epub_trim_strerror(rc));
        return -1;
    }

    busy_begin("Checking converted book...");
    if (epub_file_needs_optimize(out) != 0) {
        unlink(out);
        busy_end();
        ui_alert("epubReader", "Converted book still cannot be opened.");
        return -1;
    }

    busy_begin("Replacing original book...");
    snprintf(bak, sizeof(bak), "%s.bak", path);
    unlink(bak);
    if (rename(path, bak) != 0) {
        unlink(out);
        busy_end();
        ui_alert("epubReader", "Could not replace book.");
        return -1;
    }
    if (rename(out, path) != 0) {
        rename(bak, path);
        unlink(out);
        busy_end();
        ui_alert("epubReader", "Could not replace book.");
        return -1;
    }
    unlink(bak);
    busy_end();
    return 0;
}

static void set_max_state(int on)
{
    on = on ? 1 : 0;
    if (on == g_is_max)
        return;
    if (on) {
        if (g_max_mode == 1) {
            ui_win_fullscreen(g_win, 1);
            g_is_true_fs = 1;
        } else {
            ui_win_maximize(g_win, 1);
            g_is_true_fs = 0;
        }
        g_is_max = 1;
    } else {
        if (g_is_true_fs) {
            ui_win_fullscreen(g_win, 0);
            g_is_true_fs = 0;
        } else {
            ui_win_maximize(g_win, 0);
        }
        g_is_max = 0;
    }
}

static int open_book(const char *path)
{
    int start_ch = 0;
    uint32_t start_y = 0;
    int i;
    int need;

    close_book();
    strncpy(g_path, path, PATH_CAP - 1);
    g_path[PATH_CAP - 1] = '\0';
    busy_begin("Checking book...");

    need = epub_file_needs_optimize(path);
    if (need < 0) {
        busy_end();
        ui_alert("epubReader", "Could not open EPUB.");
        return -1;
    }
    if (need > 0) {
        busy_end();
        if (!ui_confirm("epubReader", "This book must be converted before it can be opened. Convert it now?"))
            return -1;
        if (convert_book(path) != 0)
            return -1;
        need = epub_file_needs_optimize(path);
        if (need != 0) {
            ui_alert("epubReader", "Converted book still cannot be opened.");
            return -1;
        }
    }

    busy_begin("Reading book...");
    bookio_init(&g_io);
    epub_init(&g_book);
    epub_chapter_init(&g_ch);
    if (bookio_open_file(&g_io, path) != 0 || epub_open(&g_book, &g_io) != 0) {
        busy_end();
        ui_alert("epubReader", "Could not open EPUB.");
        bookio_close(&g_io);
        return -1;
    }
    g_book_open = 1;
    lib_add_ex(path, 1);
    save_library_file();
    for (i = 0; i < g_nlib; i++) {
        if (strcmp(g_lib[i].path, path) == 0) {
            start_ch = g_lib[i].chapter;
            start_y = g_lib[i].offset;
            strncpy(g_lib[i].title, g_book.title[0] ? g_book.title : g_lib[i].title, 79);
            strncpy(g_list_labels[i], g_lib[i].title, 79);
        }
    }
    load_notes();
    /* Build collapsible TOC sidebar (starts visible so TOC is immediately accessible) */
    {
        int ti, n = 0;
        memset(&g_toc, 0, sizeof(g_toc));
        g_toc_items[n].label = "Contents";
        g_toc_items[n].header = 1;
        g_toc_ch_map[n] = -1;
        n++;
        for (ti = 0; ti < g_book.nchapters && n < EPUB_MAX_CHAPTERS; ti++) {
            if (!g_book.chapters[ti].in_toc)
                continue;
            g_toc_items[n].label = g_book.chapters[ti].label;
            g_toc_items[n].header = 0;
            g_toc_ch_map[n] = ti;
            n++;
        }
        g_toc.items = g_toc_items;
        g_toc.count = (int16_t)n;
        g_toc.selected = n > 1 ? 1 : 0;
        g_toc.width = 128;
        g_toc.flags = UI_W_COLLAPSIBLE;
    }
    busy_begin("Loading chapter...");
    if (load_chapter(start_ch) != 0 && load_chapter(0) != 0) {
        busy_end();
        ui_alert("epubReader", "Could not load chapter.");
        close_book();
        return -1;
    }
    g_anchor_char = (int32_t)start_y;
    g_doc.layout_w = 0;
    g_view = VIEW_READ;
    ui_win_set_title(g_win, g_book.title[0] ? g_book.title : "epubReader");
    busy_end();
    if (g_open_max && !g_is_max)
        set_max_state(1);
    else
        snap_window_to_line_grid();
    ui_win_invalidate(g_win, 0);
    draw();
    return 0;
}

/* ---- Drawing & 68k ASM Strip Scrolling ---- */

static void draw_status_bar(const gfx_rect_t *sr)
{
    char left[72];
    char right[32];
    int rw;

    if (sr->w <= 0 || sr->h <= 0)
        return;
    gfx_fill_rect(sr, GFX_PAT_WHITE);
    gfx_hline(sr->x, sr->y, sr->w);
    if (g_book_open && g_chapter >= 0 && g_chapter < g_book.nchapters) {
        int32_t cur_y = g_sb_defer.pending ? g_sb.pos : g_scroll_y;
        int cur_line = line_index_for_y(cur_y, g_sb.viewport > 0 ? g_sb.viewport : 100);
        int pg = page_for_line(cur_line) + 1;
        int np = g_npages > 0 ? g_npages : 1;
        snprintf(left, sizeof(left), "%s", g_book.chapters[g_chapter].label);
        snprintf(right, sizeof(right), "Ch %d/%d  Pg %d/%d",
                 g_chapter + 1, g_book.nchapters, pg, np);
        rw = gfx_measure_text(right);
        gfx_draw_text(sr->x + 6, sr->y + 3, left);
        if (sr->w > rw + 16)
            gfx_draw_text(sr->x + sr->w - rw - 6, sr->y + 3, right);
    }
}

static void draw(void)
{
    gfx_rect_t c, toc_r, view, sb_r, status_r;

    if (ui_win_begin_draw(g_win) != 0)
        return;
    if (ui_win_content(g_win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    if (g_book_open && g_view == VIEW_READ) {
        reader_layout(&c, &toc_r, &view, &sb_r, &status_r);
        ui_scroll_defer_cancel(&g_sb_defer);
        sync_layout(&view);
        ui_scroll_defer_sync(&g_sb_defer, g_scroll_y);
    }
    do {
        gfx_fill_rect(&c, GFX_PAT_WHITE);
        if (g_view == VIEW_LIB) {
            if (g_nlib <= 0) {
                gfx_draw_text(c.x + 12, c.y + 16, "No books in library yet.");
                gfx_draw_text(c.x + 12, c.y + 34, "Use File -> Open... (Cmd-O) to open an EPUB.");
            } else {
                ui_w_list_draw(&c, &g_list);
            }
        } else if (g_book_open) {
            gfx_rect_t clip_v = page_clip_view(&view, g_scroll_y);
            if (toc_r.w > 0)
                ui_w_sidebar_draw(&toc_r, &g_toc);
            rt_draw(&g_doc, &clip_v, g_scroll_y);
            if (sb_r.w > 0)
                ui_draw_scrollbar(&sb_r, &g_sb);
            draw_status_bar(&status_r);
            if (g_dark)
                gfx_invert_rect(&view);
        }
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
}

/* Fast 68k ASM strip-scroll for the TOC sidebar without redrawing the book pane */
static void scroll_toc_fast(const gfx_rect_t *toc_r, int32_t old_pos)
{
    int top_y = toc_r->y + 17; /* SB_HDR_H (16) + 1 */
    gfx_rect_t inner, sbr, strip;
    int rh = 16;
    int delta = (int)(g_toc.sb.pos - old_pos);
    int adelta = delta < 0 ? -delta : delta;
    int dy = adelta * rh;

    if (ui_win_begin_scroll(g_win) != 0) {
        draw();
        return;
    }

    sbr.x = (int16_t)(toc_r->x + toc_r->w - g_m.scrollbar_w);
    sbr.y = (int16_t)top_y;
    sbr.w = (int16_t)g_m.scrollbar_w;
    sbr.h = (int16_t)(toc_r->y + toc_r->h - top_y);

    inner.x = (int16_t)(toc_r->x + 2);
    inner.y = (int16_t)(top_y + 2);
    inner.w = (int16_t)(toc_r->w - g_m.scrollbar_w - 2);
    inner.h = (int16_t)(toc_r->y + toc_r->h - top_y - 4);

    if (delta != 0 && inner.w > 0 && inner.h > 0 && dy < inner.h) {
        int fh = g_m.font_h > 0 ? g_m.font_h : 10;
        int first_row, last_row, r;

        gfx_scroll_rect(&inner, 0, -delta * rh);

        strip.x = inner.x;
        strip.w = inner.w;
        if (delta > 0) {
            strip.y = (int16_t)(inner.y + inner.h - dy);
            strip.h = (int16_t)dy;
            first_row = (inner.h - dy) / rh;
            last_row = (inner.h - 1) / rh;
        } else {
            strip.y = inner.y;
            strip.h = (int16_t)dy;
            first_row = 0;
            last_row = (dy - 1) / rh;
        }

        if (gfx_push_clip(&strip) == 0) {
            gfx_fill_rect(&strip, GFX_PAT_WHITE);
            for (r = first_row; r <= last_row; r++) {
                int idx = (int)g_toc.sb.pos + r;
                int y = inner.y + r * rh;
                if (idx < 0 || idx >= (int)g_toc.count)
                    continue;
                {
                    const ui_sidebar_item_t *it = &g_toc.items[idx];
                    int sel = (!it->header && idx == (int)g_toc.selected);
                    gfx_rect_t rr;
                    if (sel) {
                        rr.x = inner.x;
                        rr.y = (int16_t)y;
                        rr.w = inner.w;
                        rr.h = (int16_t)rh;
                        gfx_fill_rect(&rr, GFX_PAT_BLACK);
                    }
                    if (it->label) {
                        uint32_t st = sel ? GFX_TEXT_INVERT :
                                      (it->header ? GFX_TEXT_BOLD : GFX_TEXT_NORMAL);
                        gfx_draw_text_ex(inner.x + (it->header ? 3 : 8),
                                         y + (rh - fh) / 2,
                                         it->label, -1, UI_FONT_BODY, st);
                    }
                }
            }
            gfx_pop_clip();
        }
        if (sbr.h > 16)
            ui_draw_scrollbar(&sbr, &g_toc.sb);
    } else if (delta != 0) {
        ui_w_sidebar_draw(toc_r, &g_toc);
    } else if (sbr.h > 16) {
        ui_draw_scrollbar(&sbr, &g_toc.sb);
    }

    ui_win_end_draw();
}

/* Lightweight scrollbar + status-bar-only update during rapid deferred scrolling */
static void draw_scroll_preview(const gfx_rect_t *sb_r, const gfx_rect_t *status_r)
{
    if (ui_win_begin_scroll(g_win) != 0)
        return;
    if (sb_r->w > 0)
        ui_draw_scrollbar(sb_r, &g_sb);
    draw_status_bar(status_r);
    ui_win_end_draw();
}

static void scroll_to_line_view(int idx, const gfx_rect_t *view,
                                const gfx_rect_t *sb_r, const gfx_rect_t *status_r)
{
    int max_top = find_max_top_line(view->h);
    int32_t old_y = g_scroll_y;
    int32_t new_y;

    if (idx < 0)
        idx = 0;
    if (idx > max_top)
        idx = max_top;

    new_y = line_scroll_y(idx);
    g_anchor_char = (g_doc.line_count > 0) ? g_doc.lines[idx].char_start : 0;
    g_sb.pos = new_y;
    ui_scroll_defer_sync(&g_sb_defer, new_y);
    if (new_y == old_y) {
        draw_scroll_preview(sb_r, status_r);
        return;
    }

    g_scroll_y = new_y;

    /* Fast 68k ASM strip-only scroll when in light mode; clean redraw in dark mode */
    if (!g_dark && ui_win_begin_scroll(g_win) == 0) {
        gfx_rect_t old_clip = page_clip_view(view, old_y);
        gfx_rect_t new_clip = page_clip_view(view, new_y);
        int32_t dy = new_y - old_y;

        if (dy > 0 && dy < (int32_t)old_clip.h) {
            gfx_rect_t strip;
            int32_t kept = (int32_t)old_clip.h - dy;
            gfx_scroll_rect(&old_clip, 0, (int)(-dy));
            strip.x = view->x;
            strip.w = view->w;
            strip.y = (int16_t)(view->y + kept);
            strip.h = (int16_t)(new_clip.h - kept);
            if (strip.h > 0 && gfx_push_clip(&strip) == 0) {
                gfx_fill_rect(&strip, GFX_PAT_WHITE);
                rt_draw(&g_doc, &new_clip, new_y);
                gfx_pop_clip();
            }
        } else if (dy < 0 && (-dy) < (int32_t)new_clip.h) {
            gfx_rect_t strip;
            gfx_scroll_rect(&new_clip, 0, (int)(-dy));
            strip.x = view->x;
            strip.w = view->w;
            strip.y = view->y;
            strip.h = (int16_t)(-dy);
            if (gfx_push_clip(&strip) == 0) {
                gfx_fill_rect(&strip, GFX_PAT_WHITE);
                rt_draw(&g_doc, &new_clip, new_y);
                gfx_pop_clip();
            }
        } else {
            gfx_fill_rect(view, GFX_PAT_WHITE);
            rt_draw(&g_doc, &new_clip, new_y);
        }

        if (new_clip.h < view->h) {
            gfx_rect_t bot;
            bot.x = view->x;
            bot.y = (int16_t)(view->y + new_clip.h);
            bot.w = view->w;
            bot.h = (int16_t)(view->h - new_clip.h);
            gfx_fill_rect(&bot, GFX_PAT_WHITE);
        }

        if (sb_r->w > 0)
            ui_draw_scrollbar(sb_r, &g_sb);
        draw_status_bar(status_r);
        ui_win_end_draw();
    } else {
        draw();
    }
}

static void scroll_to(int32_t new_y, int force_step)
{
    gfx_rect_t c, toc_r, view, sb_r, status_r;
    int32_t old_y = g_scroll_y;
    int cur_idx, max_top, idx;

    if (!g_book_open || g_view != VIEW_READ)
        return;
    if (ui_win_content(g_win, &c) != 0)
        return;
    reader_layout(&c, &toc_r, &view, &sb_r, &status_r);
    sync_layout(&view);

    cur_idx = current_top_line();
    max_top = find_max_top_line(view.h);
    idx = line_index_for_y(new_y, view.h);
    if (force_step) {
        if (new_y > old_y && idx == cur_idx && cur_idx < max_top)
            idx = cur_idx + 1;
        else if (new_y < old_y && idx == cur_idx && cur_idx > 0)
            idx = cur_idx - 1;
    }
    scroll_to_line_view(idx, &view, &sb_r, &status_r);
}

static void step_lines(int delta_lines, int allow_chapter_turn)
{
    gfx_rect_t c, toc_r, view, sb_r, status_r;
    int cur_idx, max_top, target;

    if (!g_book_open || g_view != VIEW_READ)
        return;
    if (ui_win_content(g_win, &c) != 0)
        return;
    reader_layout(&c, &toc_r, &view, &sb_r, &status_r);
    sync_layout(&view);

    cur_idx = g_sb_defer.pending ? line_index_for_y(g_sb.pos, view.h) : current_top_line();
    max_top = find_max_top_line(view.h);

    if (delta_lines > 0) {
        if (cur_idx < max_top) {
            target = cur_idx + delta_lines;
            if (target > max_top) target = max_top;
            if (ui_scroll_defer_notify(&g_sb_defer, &g_sb, line_scroll_y(target)) == UI_SCROLL_DEFER)
                draw_scroll_preview(&sb_r, &status_r);
            else
                scroll_to_line_view(target, &view, &sb_r, &status_r);
        } else if (allow_chapter_turn && g_chapter + 1 < g_book.nchapters) {
            load_chapter(g_chapter + 1);
            draw();
        }
    } else if (delta_lines < 0) {
        if (cur_idx > 0) {
            target = cur_idx + delta_lines;
            if (target < 0) target = 0;
            if (ui_scroll_defer_notify(&g_sb_defer, &g_sb, line_scroll_y(target)) == UI_SCROLL_DEFER)
                draw_scroll_preview(&sb_r, &status_r);
            else
                scroll_to_line_view(target, &view, &sb_r, &status_r);
        } else if (allow_chapter_turn && g_chapter > 0) {
            if (load_chapter(g_chapter - 1) == 0) {
                reader_layout(&c, &toc_r, &view, &sb_r, &status_r);
                sync_layout(&view);
                max_top = find_max_top_line(view.h);
                g_scroll_y = line_scroll_y(max_top);
                g_anchor_char = (g_doc.line_count > 0) ? g_doc.lines[max_top].char_start : 0;
                g_sb.pos = g_scroll_y;
            }
            draw();
        }
    }
}

static void step_page(int dir, int allow_chapter_turn)
{
    gfx_rect_t c, toc_r, view, sb_r, status_r;
    int cur_idx, max_top, p, target;

    if (!g_book_open || g_view != VIEW_READ)
        return;
    if (ui_win_content(g_win, &c) != 0)
        return;
    reader_layout(&c, &toc_r, &view, &sb_r, &status_r);
    sync_layout(&view);

    cur_idx = g_sb_defer.pending ? line_index_for_y(g_sb.pos, view.h) : current_top_line();
    max_top = find_max_top_line(view.h);
    p = page_for_line(cur_idx);

    if (dir > 0) {
        if (p + 1 < g_npages) {
            target = (int)g_pages[p + 1];
            if (target > max_top)
                target = max_top;
            if (ui_scroll_defer_notify(&g_sb_defer, &g_sb, line_scroll_y(target)) == UI_SCROLL_DEFER)
                draw_scroll_preview(&sb_r, &status_r);
            else
                scroll_to_line_view(target, &view, &sb_r, &status_r);
        } else if (allow_chapter_turn && g_chapter + 1 < g_book.nchapters) {
            load_chapter(g_chapter + 1);
            draw();
        }
    } else if (dir < 0) {
        if (cur_idx > (int)g_pages[p]) {
            target = (int)g_pages[p];
            if (ui_scroll_defer_notify(&g_sb_defer, &g_sb, line_scroll_y(target)) == UI_SCROLL_DEFER)
                draw_scroll_preview(&sb_r, &status_r);
            else
                scroll_to_line_view(target, &view, &sb_r, &status_r);
        } else if (p > 0) {
            target = (int)g_pages[p - 1];
            if (ui_scroll_defer_notify(&g_sb_defer, &g_sb, line_scroll_y(target)) == UI_SCROLL_DEFER)
                draw_scroll_preview(&sb_r, &status_r);
            else
                scroll_to_line_view(target, &view, &sb_r, &status_r);
        } else if (allow_chapter_turn && g_chapter > 0) {
            if (load_chapter(g_chapter - 1) == 0) {
                reader_layout(&c, &toc_r, &view, &sb_r, &status_r);
                sync_layout(&view);
                max_top = find_max_top_line(view.h);
                g_scroll_y = line_scroll_y(max_top);
                g_anchor_char = (g_doc.line_count > 0) ? g_doc.lines[max_top].char_start : 0;
                g_sb.pos = g_scroll_y;
            }
            draw();
        }
    }
}

/* ---- Shared Multi-Page Settings Window ---- */

static void on_settings_changed(void *ctx)
{
    int want_fs;
    (void)ctx;

    sync_fonts();
    save_prefs();

    /* If currently maximized/fullscreen and user switched maximize mode, transition live */
    if (g_is_max) {
        want_fs = (g_max_mode == 1);
        if (want_fs != g_is_true_fs) {
            set_max_state(0);
            set_max_state(1);
        }
    }

    if (g_book_open) {
        g_doc_built = 0;
        g_doc.layout_w = 0;
        build_rt_doc();
    }
    ui_win_invalidate(g_win, 0);
    draw();
}

static void on_settings_redraw(void *ctx)
{
    (void)ctx;
    draw();
}

static void open_settings(void)
{
    static const char *const margin_opts[] = { "Narrow", "Normal", "Wide" };
    static const char *const space_opts[]  = { "Compact", "Normal", "Relaxed" };
    static const char *const speed_opts[]  = { "1 line", "2 lines", "4 lines", "6 lines", "8 lines" };
    static const char *const max_opts[]    = { "Screen Fill (maximize with title bar)", "True Fullscreen (borderless, hover top for menu)" };

    const ui_setting_item_t typo_items[] = {
        { UI_SET_HEADER, 0, 0, "Fonts", 0, 0, 0, 0, 0 },
        { UI_SET_FONT,   0, 0, "Body Font:", 0, 0, g_body_font_name, (int)sizeof(g_body_font_name), UI_FONT_BODY },
        { UI_SET_FONT,   0, 0, "Heading Font:", 0, 0, g_head_font_name, (int)sizeof(g_head_font_name), UI_FONT_HEADER },
        { UI_SET_HEADER, 0, 0, "Layout", 0, 0, 0, 0, 0 },
        { UI_SET_RADIO,  3, 0, "Page margins:", &g_margins, margin_opts, 0, 0, 0 },
        { UI_SET_RADIO,  3, 0, "Paragraph spacing:", &g_spacing, space_opts, 0, 0, 0 }
    };

    const ui_setting_item_t read_items[] = {
        { UI_SET_HEADER, 0, 0, "Scrolling", 0, 0, 0, 0, 0 },
        { UI_SET_RADIO,  5, 0, "Scroll speed (Up/Down & arrows):", &g_scroll_speed, speed_opts, 0, 0, 0 },
        { UI_SET_HEADER, 0, 0, "Appearance", 0, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Dark mode (inverted reading page)", &g_dark, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Show chapter status bar", &g_show_status, 0, 0, 0, 0 }
    };

    const ui_setting_item_t win_items[] = {
        { UI_SET_HEADER, 0, 0, "Maximize Mode (Ctrl-F / F11)", 0, 0, 0, 0, 0 },
        { UI_SET_RADIO,  2, 0, 0, &g_max_mode, max_opts, 0, 0, 0 },
        { UI_SET_HEADER, 0, 0, "Startup", 0, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Open books maximized / fullscreen", &g_open_max, 0, 0, 0, 0 }
    };

    const ui_setting_page_t pages[] = {
        { "Typography", typo_items, (int)(sizeof(typo_items) / sizeof(typo_items[0])) },
        { "Reading",    read_items, (int)(sizeof(read_items) / sizeof(read_items[0])) },
        { "Window",     win_items,  (int)(sizeof(win_items) / sizeof(win_items[0])) }
    };

    ui_settings_desc_t desc;
    memset(&desc, 0, sizeof(desc));
    desc.title = "epubReader Settings";
    desc.parent_win = g_win;
    desc.pages = pages;
    desc.npages = 3;
    desc.on_change = on_settings_changed;
    desc.redraw_parent = on_settings_redraw;

    ui_settings_run(&desc);
    ui_win_invalidate(g_win, 0);
    draw();
}

/* ---- Bookmarks, Copy, Menu ---- */

static void do_bookmark(void)
{
    if (!g_book_open || g_nbm >= BM_MAX)
        return;
    g_bm[g_nbm].chapter = g_chapter;
    g_bm[g_nbm].offset = (uint32_t)(g_anchor_char > 0 ? g_anchor_char : 0);
    g_nbm++;
    save_notes();
}

static void do_highlight(void)
{
    if (!g_book_open || g_nnotes >= NOTE_MAX)
        return;
    if (g_doc.sel_start < 0 || g_doc.sel_end <= g_doc.sel_start)
        return;
    g_notes[g_nnotes].chapter = g_chapter;
    g_notes[g_nnotes].start = (uint32_t)g_doc.sel_start;
    g_notes[g_nnotes].end = (uint32_t)g_doc.sel_end;
    g_nnotes++;
    save_notes();
}

static void handle_menu(uint16_t id)
{
    char path[PATH_CAP];

    switch (id) {
    case CMD_OPEN:
        path[0] = '\0';
        if (ui_open_file(path, sizeof(path)) == 0)
            open_book(path);
        break;
    case CMD_LIBRARY:
        if (g_is_true_fs)
            set_max_state(0);
        close_book();
        scan_library();
        ui_win_set_title(g_win, "epubReader");
        break;
    case CMD_SETTINGS:
        open_settings();
        break;
    case CMD_TOC:
        if (g_book_open) {
            g_toc.flags ^= UI_W_COLLAPSED;
            g_doc.layout_w = 0;
        }
        break;
    case CMD_BOOKMARK:
        do_bookmark();
        break;
    case CMD_HIGHLIGHT:
        do_highlight();
        break;
    case CMD_COPY:
        if (g_book_open && g_view == VIEW_READ)
            rt_copy_selection(&g_doc);
        break;
    case CMD_FULL:
        set_max_state(!g_is_max);
        break;
    default:
        break;
    }
}

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa, c, toc_r, view, sb_r, status_r;
    char open_arg[PATH_CAP];

    if (crisp_maybe_help(argc, argv, "epubReader"))
        return 0;
    if (ui_init() != 0)
        return 1;

    g_rt_blks  = (rt_block_t *)malloc(RT_BLK_CAP * sizeof(rt_block_t));
    g_rt_spans = (rt_span_t *)malloc(RT_SPAN_CAP * sizeof(rt_span_t));
    g_rt_lines = (rt_line_t *)malloc(RT_LINE_CAP * sizeof(rt_line_t));
    if (!g_rt_blks || !g_rt_spans || !g_rt_lines) {
        ui_shutdown();
        return 1;
    }

    ui_get_metrics(&g_m);
    ui_get_work_area(&wa);
    load_prefs();

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_DOCUMENT;
    d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_CLOSE_BTN |
              UI_WF_MIN_BTN | UI_WF_MAX_BTN | UI_WF_SETTINGS_BTN |
              UI_WF_RESIZABLE | UI_WF_MOVABLE | UI_WF_BORDER |
              UI_WF_SHADOW | UI_WF_NO_MARGIN;
    d.x = (int16_t)(wa.x + 24);
    d.y = (int16_t)(wa.y + 16);
    d.w = 400;
    d.h = 264;
    d.min_w = 220;
    d.min_h = 140;
    d.title = "epubReader";
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_icon(g_win, crisp_app_icon("epubReader"));
    ui_win_set_overflow(g_win, UI_OVERFLOW_CLIP);
    ui_win_set_menu(g_win, g_menus, 3, 0);
    ui_win_menu_show(g_win, 1);
    ui_scroll_defer_init(&g_sb_defer, g_win, SCROLL_TIMER_ID, &g_sb);

    scan_library();
    draw();

    if (argc > 1 && argv[1] && argv[1][0])
        open_book(argv[1]);
    else if (ui_app_open_arg(open_arg, (int)sizeof(open_arg)) > 0 && open_arg[0])
        open_book(open_arg);

    draw();
    for (;;) {
        if (ui_wait_event(&ev) <= 0)
            continue;
    handle_ev:
        if (ev.type == UI_EV_CLOSE)
            break;
        if (ev.type == UI_EV_SETTINGS) {
            open_settings();
            draw();
            continue;
        }
        if (ev.type == UI_EV_MENU) {
            if (ev.key == CMD_CLOSE)
                break;
            handle_menu(ev.key);
            draw();
            continue;
        }
        if (ev.type == UI_EV_OPEN) {
            if (ui_app_open_arg(open_arg, (int)sizeof(open_arg)) > 0)
                open_book(open_arg);
            draw();
            continue;
        }
        if (ev.type == UI_EV_REDRAW || ev.type == UI_EV_RESIZE) {
            int was_resize = (ev.type == UI_EV_RESIZE);
            /* Coalesce back-to-back RESIZE + REDRAW so a resize never draws twice */
            ui_event_t next;
            while (ui_poll_event(&next) > 0) {
                if (next.type == UI_EV_RESIZE)
                    was_resize = 1;
                else if (next.type != UI_EV_REDRAW) {
                    if (was_resize)
                        snap_window_to_line_grid();
                    draw();
                    ev = next;
                    goto handle_ev;
                }
            }
            if (was_resize)
                snap_window_to_line_grid();
            draw();
            continue;
        }
        if (ev.type == UI_EV_KEY) {
            if ((ev.mods & UI_MOD_CMD) && ev.key == ',') {
                open_settings();
                draw();
                continue;
            }
            /* Ctrl-F or F11 toggles Maximize / True Fullscreen; Esc NEVER exits fullscreen */
            if (ev.key == UI_KEY_F11 ||
                ((ev.mods & UI_MOD_CTRL) && (ev.key == 'f' || ev.key == 'F'))) {
                set_max_state(!g_is_max);
                draw();
                continue;
            }
        }
        if (ui_win_content(g_win, &c) != 0)
            continue;

        if (g_view == VIEW_LIB) {
            if (ui_w_list_event(&c, &g_list, &ev)) {
                g_lib_sel = g_list.selected;
                if (ev.type == UI_EV_DOUBLE_CLICK && g_lib_sel >= 0 && g_lib_sel < g_nlib)
                    open_book(g_lib[g_lib_sel].path);
                draw();
            } else if (ev.type == UI_EV_KEY && ev.key == UI_KEY_ENTER &&
                       g_list.selected >= 0 && g_list.selected < g_nlib) {
                open_book(g_lib[g_list.selected].path);
                draw();
            }
            continue;
        }

        /* VIEW_READ */
        if (ev.type == UI_EV_MOUSE_MOVE && !g_selecting &&
            g_sb.drag_part == 0 && g_toc.sb.drag_part == 0)
            continue;

        reader_layout(&c, &toc_r, &view, &sb_r, &status_r);
        sync_layout(&view);

        if (toc_r.w > 0) {
            int old_sel = g_toc.selected;
            int32_t old_pos = g_toc.sb.pos;
            int sres = ui_w_sidebar_event(&toc_r, &g_toc, &ev);
            if (sres == UI_SIDEBAR_EV_TOGGLE) {
                draw();
                continue;
            }
            if (sres == 1) {
                if (g_toc.selected != old_sel && g_toc.selected >= 0 &&
                    g_toc.selected < g_toc.count && g_toc_ch_map[g_toc.selected] >= 0) {
                    load_chapter(g_toc_ch_map[g_toc.selected]);
                    draw();
                } else {
                    scroll_toc_fast(&toc_r, old_pos);
                }
                continue;
            }
        }

        {
            int sres = ui_scroll_defer_event(&g_sb_defer, &sb_r, &g_sb, &ev);
            if (sres == UI_SCROLL_DEFER) {
                draw_scroll_preview(&sb_r, &status_r);
                continue;
            }
            if (sres == UI_SCROLL_RENDER) {
                scroll_to(g_sb.pos, 1);
                continue;
            }
            if (sres == UI_SCROLL_COMMIT) {
                scroll_to(g_sb.pos, 0);
                continue;
            }
        }

        if (ev.type == UI_EV_KEY) {
            if (ev.key == UI_KEY_RIGHT || ev.key == ' ' || ev.key == UI_KEY_PGDN)
                step_page(1, 1);
            else if (ev.key == UI_KEY_LEFT || ev.key == UI_KEY_PGUP)
                step_page(-1, 1);
            else if (ev.key == UI_KEY_DOWN)
                step_lines(scroll_speed_lines(), 1);
            else if (ev.key == UI_KEY_UP)
                step_lines(-scroll_speed_lines(), 1);
            else if (ev.key == UI_KEY_HOME)
                scroll_to(0, 0);
            else if (ev.key == UI_KEY_END)
                scroll_to(g_doc.total_h, 0);
            else if (ev.key == 't' || ev.key == 'T') {
                handle_menu(CMD_TOC);
                draw();
            } else if (ev.key == 'b' || ev.key == 'B') {
                do_bookmark();
            } else if (ev.key == UI_KEY_ESC && !g_is_true_fs) {
                handle_menu(CMD_LIBRARY);
                draw();
            }
            continue;
        }

        if (ev.type == UI_EV_MOUSE_DOWN && gfx_rect_contains(&view, ev.x, ev.y)) {
            rt_hit_t hit;
            if (rt_hit_test(&g_doc, &view, g_scroll_y, ev.x, ev.y, &hit) == 0) {
                g_selecting = 1;
                g_sel_anchor = hit.char_index;
                if (ui_win_begin_scroll(g_win) == 0) {
                    rt_select_update(&g_doc, &view, g_scroll_y, hit.char_index, hit.char_index);
                    ui_win_end_draw();
                }
            }
        } else if (ev.type == UI_EV_MOUSE_MOVE && g_selecting) {
            rt_hit_t hit;
            if (rt_hit_test(&g_doc, &view, g_scroll_y, ev.x, ev.y, &hit) == 0) {
                int32_t a = g_sel_anchor < hit.char_index ? g_sel_anchor : hit.char_index;
                int32_t b = g_sel_anchor > hit.char_index ? g_sel_anchor : hit.char_index;
                if (ui_win_begin_scroll(g_win) == 0) {
                    rt_select_update(&g_doc, &view, g_scroll_y, a, b);
                    ui_win_end_draw();
                }
            }
        } else if (ev.type == UI_EV_MOUSE_UP && g_selecting) {
            g_selecting = 0;
        }
    }

    if (g_is_true_fs)
        ui_win_fullscreen(g_win, 0);
    close_book();
    save_prefs();
    ui_win_destroy(g_win);
    ui_shutdown();
    return 0;
}
