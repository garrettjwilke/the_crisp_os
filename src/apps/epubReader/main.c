/*
 * /bin/epubReader — EPUB reader for the crisp desktop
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
#include "layout.h"

#define LIB_MAX 32
#define BM_MAX 16
#define NOTE_MAX 16
#define PATH_CAP 512

enum {
    CMD_OPEN = 1,
    CMD_LIBRARY,
    CMD_TOC,
    CMD_BOOKMARK,
    CMD_HIGHLIGHT,
    CMD_COPY,
    CMD_FONT,
    CMD_DARK,
    CMD_FULL,
    CMD_CLOSE,
    CMD_PAGE,
    CMD_SCROLL
};

enum { VIEW_LIB = 0, VIEW_READ, VIEW_TOC };

static const ui_menu_item_t g_file_items[] = {
    { CMD_OPEN, 0, "Open", 'o', UI_MOD_CMD, 0, 0 },
    { CMD_LIBRARY, 0, "Library", 'l', UI_MOD_CMD, 0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_CLOSE, 0, "Close", 'w', UI_MOD_CMD, 0, 0 }
};
static const ui_menu_item_t g_edit_items[] = {
    { CMD_COPY, 0, "Copy", 'c', UI_MOD_CMD, 0, 0 },
    { CMD_HIGHLIGHT, 0, "Highlight", 'h', UI_MOD_CMD, 0, 0 }
};
static ui_menu_item_t g_view_items[] = {
    { CMD_TOC, 0, "Contents", 't', UI_MOD_CMD, 0, 0 },
    { CMD_BOOKMARK, 0, "Bookmark", 'b', UI_MOD_CMD, 0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_PAGE, 0, "Page Mode", 0, 0, 0, 0 },
    { CMD_SCROLL, UI_MI_CHECKED, "Scroll Mode", 0, 0, 0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_FONT, 0, "Font", 'f', UI_MOD_CMD, 0, 0 },
    { CMD_DARK, 0, "Dark Mode", 'd', UI_MOD_CMD, 0, 0 },
    { CMD_FULL, 0, "Fullscreen", 0, 0, 0, 0 }
};
static const ui_menu_t g_menus[] = {
    { "File", g_file_items, 4 },
    { "Edit", g_edit_items, 2 },
    { "View", g_view_items, 9 }
};

typedef struct {
    char path[PATH_CAP];
    char title[80];
    int chapter;
    uint32_t offset;
} lib_ent_t;

typedef struct {
    int chapter;
    uint32_t offset;
} mark_t;

typedef struct {
    int chapter;
    uint32_t start;
    uint32_t end;
} note_t;

static int g_win;
static int g_view = VIEW_LIB;
static int g_font = GFX_FONT_MONACO_9;
static int g_dark;
static int g_full;
static lib_ent_t g_lib[LIB_MAX];
static int g_nlib;
static int g_lib_sel;
static ui_list_t g_list;
static const char *g_list_items[LIB_MAX];
static char g_list_labels[LIB_MAX][80];

static struct book_io g_io;
static struct epub_book g_book;
static struct epub_chapter g_ch;
static struct chapter_layout g_lay;
static int g_book_open;
static char g_path[PATH_CAP];
static int g_chapter;
static int g_top_line;
static int g_sel_a = -1;
static int g_sel_b = -1;
static int g_drag;
static mark_t g_bm[BM_MAX];
static int g_nbm;
static note_t g_notes[NOTE_MAX];
static int g_nnotes;
static int g_toc_sel;
static ui_list_t g_toc;
static const char *g_toc_items[EPUB_MAX_CHAPTERS];
static char g_status[80];
static ui_sys_progress_t g_sys_prog;
static int g_sys_prog_on;
static int g_char_w = 6;
static int g_line_h = 12;
static int g_scroll_mode = 1;
static int g_wrap_w;
static int g_wrap_font;
static int g_content_h;
static int g_glyph_font = -1;
static uint8_t g_glyph_w[256];
static uint8_t g_glyph_wb[256];
static char g_busy[48];
static uint8_t g_glyph_have[256];
static uint8_t g_glyph_haveb[256];

static int read_top_line(void);
static void draw(void);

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
    g_list.row_h = 14;
    g_list.sb.step = 1;
    g_list.sb.viewport = 8;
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

static void write_uint(FILE *fp, uint32_t v)
{
    char buf[12];
    int n = 0;
    if (v == 0) {
        fputc('0', fp);
        return;
    }
    while (v && n < 11) {
        buf[n++] = (char)('0' + (v % 10U));
        v /= 10U;
    }
    while (n--)
        fputc(buf[n], fp);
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
        fputs(g_lib[i].path, fp);
        fputc('\t', fp);
        write_uint(fp, (uint32_t)g_lib[i].chapter);
        fputc('\t', fp);
        write_uint(fp, g_lib[i].offset);
        fputc('\n', fp);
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

static void save_prefs(void)
{
    char path[PATH_CAP];
    FILE *fp;
    ensure_cfg();
    cfg_file(path, sizeof(path), "prefs");
    fp = fopen(path, "w");
    if (!fp)
        return;
    fputs("font=", fp);
    write_uint(fp, (uint32_t)g_font);
    fputs("\ndark=", fp);
    write_uint(fp, (uint32_t)g_dark);
    fputs("\nscroll=", fp);
    write_uint(fp, (uint32_t)g_scroll_mode);
    fputc('\n', fp);
    fclose(fp);
}

static void load_prefs(void)
{
    char path[PATH_CAP];
    FILE *fp;
    char line[64];
    cfg_file(path, sizeof(path), "prefs");
    fp = fopen(path, "r");
    if (!fp)
        return;
    while (fgets(line, sizeof(line), fp)) {
        if (strncmp(line, "font=", 5) == 0)
            g_font = atoi(line + 5);
        else if (strncmp(line, "dark=", 5) == 0)
            g_dark = atoi(line + 5);
        else if (strncmp(line, "scroll=", 7) == 0)
            g_scroll_mode = atoi(line + 7) ? 1 : 0;
    }
    fclose(fp);
}

static void notes_path(char *out, size_t cap)
{
    cfg_file(out, cap, "notes");
}

static void load_notes(void)
{
    char path[PATH_CAP];
    FILE *fp;
    char line[256];
    int in_book = 0;
    g_nbm = 0;
    g_nnotes = 0;
    notes_path(path, sizeof(path));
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
    FILE *in, *out;
    char tmp[PATH_CAP];
    char line[256];
    int skip = 0;
    int i;
    ensure_cfg();
    notes_path(path, sizeof(path));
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
                strncpy(cur, line + 5, sizeof(cur) - 1);
                cur[sizeof(cur) - 1] = '\0';
                {
                    size_t n = strlen(cur);
                    while (n && (cur[n - 1] == '\n' || cur[n - 1] == '\r'))
                        cur[--n] = '\0';
                }
                skip = strcmp(cur, g_path) == 0;
            }
            if (!skip)
                fputs(line, out);
        }
        fclose(in);
    }
    fputs("book=", out);
    fputs(g_path, out);
    fputc('\n', out);
    fputs("font=", out);
    write_uint(out, (uint32_t)g_font);
    fputs("\ndark=", out);
    write_uint(out, (uint32_t)g_dark);
    fputc('\n', out);
    for (i = 0; i < g_nbm; i++) {
        fputs("bm=", out);
        write_uint(out, (uint32_t)g_bm[i].chapter);
        fputc('\t', out);
        write_uint(out, g_bm[i].offset);
        fputc('\n', out);
    }
    for (i = 0; i < g_nnotes; i++) {
        fputs("note=", out);
        write_uint(out, (uint32_t)g_notes[i].chapter);
        fputc('\t', out);
        write_uint(out, g_notes[i].start);
        fputc('\t', out);
        write_uint(out, g_notes[i].end);
        fputc('\n', out);
    }
    fclose(out);
    unlink(path);
    rename(tmp, path);
}

static void close_book(void)
{
    if (!g_book_open)
        return;
    save_notes();
    {
        int i;
        for (i = 0; i < g_nlib; i++) {
            if (strcmp(g_lib[i].path, g_path) == 0) {
                g_lib[i].chapter = g_chapter;
                g_lib[i].offset = layout_offset_for_line(&g_lay, read_top_line());
            }
        }
        save_library_file();
    }
    layout_free(&g_lay);
    epub_chapter_free(&g_ch);
    epub_close(&g_book);
    bookio_close(&g_io);
    g_book_open = 0;
    g_view = VIEW_LIB;
    g_wrap_w = 0;
    g_content_h = 0;
    ui_win_set_overflow(g_win, UI_OVERFLOW_CLIP);
    ui_win_set_content_size(g_win, 0, 0);
    ui_win_set_scroll(g_win, 0, 0);
}

static void glyph_cache_reset(void)
{
    memset(g_glyph_have, 0, sizeof(g_glyph_have));
    memset(g_glyph_haveb, 0, sizeof(g_glyph_haveb));
    g_glyph_font = g_font;
}

static int glyph_width(unsigned char ch, int bold)
{
    char s[2];
    int w;

    if (g_glyph_font != g_font)
        glyph_cache_reset();
    if (bold) {
        if (!g_glyph_haveb[ch]) {
            s[0] = (char)ch;
            s[1] = '\0';
            w = gfx_measure_text_ex(s, 1, g_font, GFX_TEXT_BOLD);
            if (w < 1)
                w = g_char_w;
            if (w > 255)
                w = 255;
            g_glyph_wb[ch] = (uint8_t)w;
            g_glyph_haveb[ch] = 1;
        }
        return g_glyph_wb[ch] ? g_glyph_wb[ch] : g_char_w;
    }
    if (!g_glyph_have[ch]) {
        s[0] = (char)ch;
        s[1] = '\0';
        w = gfx_measure_text_ex(s, 1, g_font, 0);
        if (w < 1)
            w = g_char_w;
        if (w > 255)
            w = 255;
        g_glyph_w[ch] = (uint8_t)w;
        g_glyph_have[ch] = 1;
    }
    return g_glyph_w[ch] ? g_glyph_w[ch] : g_char_w;
}

static int measure_glyph(void *ctx, const char *text, uint32_t off, uint8_t flags)
{
    (void)ctx;
    return glyph_width((unsigned char)text[off], (flags & LINE_HEADING) ? 1 : 0);
}

static void busy_begin(const char *msg)
{
    strncpy(g_busy, msg ? msg : "Opening book...", sizeof(g_busy) - 1);
    g_busy[sizeof(g_busy) - 1] = '\0';
    ui_set_cursor(UI_CURSOR_WAIT);
    ui_win_set_title(g_win, g_busy);
    ui_win_invalidate(g_win, 0);
    draw();
}

static void busy_end(void)
{
    g_busy[0] = '\0';
    ui_set_cursor(UI_CURSOR_ARROW);
}

static void sync_view_menu(void)
{
    g_view_items[3].flags = g_scroll_mode ? 0 : UI_MI_CHECKED;
    g_view_items[4].flags = g_scroll_mode ? UI_MI_CHECKED : 0;
}

static void apply_reader_overflow(void)
{
    if (g_book_open && g_view == VIEW_READ && g_scroll_mode)
        ui_win_set_overflow(g_win, UI_OVERFLOW_SCROLL);
    else {
        ui_win_set_overflow(g_win, UI_OVERFLOW_CLIP);
        ui_win_set_content_size(g_win, 0, 0);
        ui_win_set_scroll(g_win, 0, 0);
        g_content_h = 0;
    }
}

static int wrap_chapter(void)
{
    gfx_rect_t c;
    int max_px;
    uint32_t keep = 0;
    int had = g_lay.nlines > 0;

    if (ui_win_content(g_win, &c) != 0)
        return -1;
    max_px = c.w - 8;
    if (g_scroll_mode) {
        ui_win_desc_t wd;
        /* First layout can happen before the WM subtracts the bar. Keep
         * glyphs out of the 14px strip that becomes the vertical scrollbar. */
        if (ui_win_get(g_win, &wd) == 0 && c.w >= wd.w - 6)
            max_px -= 14;
    }
    if (max_px < 24)
        max_px = 24;
    if (g_wrap_w == max_px && g_wrap_font == g_font && g_lay.nlines > 0)
        return 0;
    gfx_set_font(g_font);
    g_line_h = gfx_font_height();
    if (g_line_h < 8)
        g_line_h = 12;
    g_char_w = gfx_measure_text_ex("M", 1, g_font, 0);
    if (g_char_w < 4)
        g_char_w = 6;
    if (had)
        keep = layout_offset_for_line(&g_lay, read_top_line());
    if (layout_wrap_px(&g_lay, &g_ch, max_px, measure_glyph, 0) != 0)
        return -1;
    g_wrap_w = max_px;
    g_wrap_font = g_font;
    if (had)
        g_top_line = layout_line_for_offset(&g_lay, keep);
    if (g_top_line < 0)
        g_top_line = 0;
    if (g_lay.nlines > 0 && g_top_line >= g_lay.nlines)
        g_top_line = g_lay.nlines - 1;
    return 0;
}

static void sync_content_size(void)
{
    int h;
    if (!(g_book_open && g_view == VIEW_READ && g_scroll_mode))
        return;
    h = 20 + g_lay.nlines * g_line_h;
    if (h < 1)
        h = 1;
    if (h > 32000)
        h = 32000;
    if (h == g_content_h)
        return;
    g_content_h = h;
    /* Width 1 keeps vertical overflow; a reader never pans sideways. */
    ui_win_set_content_size(g_win, 1, h);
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
    g_chapter = idx;
    g_wrap_w = 0;
    g_content_h = 0;
    if (wrap_chapter() != 0) {
        if (started)
            busy_end();
        return -1;
    }
    g_top_line = 0;
    g_sel_a = g_sel_b = -1;
    apply_reader_overflow();
    ui_win_set_scroll(g_win, 0, 0);
    sync_content_size();
    if (started) {
        busy_end();
        ui_win_invalidate(g_win, 0);
        draw();
    }
    return 0;
}

static int trim_progress(int ch_done, int ch_total, int part, void *ctx)
{
    char stage[96];
    int32_t done;
    int32_t total = ch_total > 0 ? ch_total : 1;

    (void)ctx;
    if (!g_sys_prog_on)
        return 0;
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

    if (part < 0 || part == 0)
        done = ch_done;
    else
        done = ch_done > 0 ? ch_done - 1 : 0;
    if (done != g_sys_prog.value || total != g_sys_prog.max ||
        strcmp(stage, g_sys_prog.stage) != 0)
        ui_sys_progress_set(&g_sys_prog, stage, done, total);
    return ui_sys_progress_poll(&g_sys_prog);
}

static void convert_progress_end(void)
{
    if (g_sys_prog_on) {
        ui_sys_progress_end(&g_sys_prog);
        g_sys_prog_on = 0;
    }
}

static int convert_book(const char *path)
{
    char out[PATH_CAP];
    char bak[PATH_CAP];
    int rc;

    if (ui_sys_progress_begin(&g_sys_prog, "Converting",
                              "This may take several minutes.") != 0) {
        ui_alert("epubReader", "Could not start conversion.");
        return -1;
    }
    g_sys_prog_on = 1;
    ui_sys_progress_set(&g_sys_prog, "Reading book...", 0, 1);

    bookio_init(&g_io);
    epub_init(&g_book);
    if (bookio_open_file(&g_io, path) != 0) {
        convert_progress_end();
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
        convert_progress_end();
        ui_alert("epubReader", "Could not open EPUB.");
        bookio_close(&g_io);
        return -1;
    }
    if (ui_sys_progress_poll(&g_sys_prog)) {
        epub_close(&g_book);
        bookio_close(&g_io);
        convert_progress_end();
        ui_alert("epubReader", "Conversion cancelled.");
        return -1;
    }

    snprintf(out, sizeof(out), "%s.opt.epub", path);
    ui_sys_progress_set(&g_sys_prog, "Converting chapters...", 0,
                        g_book.nchapters > 0 ? g_book.nchapters : 1);
    rc = epub_trim_to_file(&g_book, out, trim_progress, 0);
    epub_close(&g_book);
    bookio_close(&g_io);
    if (rc != 0) {
        unlink(out);
        convert_progress_end();
        if (rc == -12)
            ui_alert("epubReader", "Conversion cancelled.");
        else
            ui_alert("epubReader", epub_trim_strerror(rc));
        return -1;
    }

    ui_sys_progress_set(&g_sys_prog, "Checking converted book...",
                        g_sys_prog.max, g_sys_prog.max);
    if (epub_file_needs_optimize(out) != 0) {
        unlink(out);
        convert_progress_end();
        ui_alert("epubReader", "Converted book still cannot be opened.");
        return -1;
    }

    ui_sys_progress_set(&g_sys_prog, "Replacing original book...",
                        g_sys_prog.max, g_sys_prog.max);
    snprintf(bak, sizeof(bak), "%s.bak", path);
    unlink(bak);
    if (rename(path, bak) != 0) {
        unlink(out);
        convert_progress_end();
        ui_alert("epubReader", "Could not replace book.");
        return -1;
    }
    if (rename(out, path) != 0) {
        rename(bak, path);
        unlink(out);
        convert_progress_end();
        ui_alert("epubReader", "Could not replace book.");
        return -1;
    }
    unlink(bak);
    convert_progress_end();
    return 0;
}

static int open_book(const char *path)
{
    int start_ch = 0;
    uint32_t start_off = 0;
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
    layout_init(&g_lay);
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
            start_off = g_lib[i].offset;
            strncpy(g_lib[i].title, g_book.title[0] ? g_book.title : g_lib[i].title, 79);
            strncpy(g_list_labels[i], g_lib[i].title, 79);
        }
    }
    load_notes();
    busy_begin("Loading chapter...");
    if (load_chapter(start_ch) != 0 && load_chapter(0) != 0) {
        busy_end();
        ui_alert("epubReader", "Could not load chapter.");
        close_book();
        return -1;
    }
    g_top_line = layout_line_for_offset(&g_lay, start_off);
    g_view = VIEW_READ;
    apply_reader_overflow();
    if (g_scroll_mode)
        ui_win_set_scroll(g_win, 0, g_top_line * g_line_h);
    ui_win_set_title(g_win, g_book.title[0] ? g_book.title : "epubReader");
    busy_end();
    ui_win_invalidate(g_win, 0);
    draw();
    return 0;
}

static int vis_lines(const gfx_rect_t *c)
{
    int n = (c->h - 20) / g_line_h;
    return n < 1 ? 1 : n;
}

static int read_top_line(void)
{
    int sy = 0;
    if (g_scroll_mode) {
        ui_win_get_scroll(g_win, 0, &sy);
        if (g_line_h > 0)
            return sy / g_line_h;
    }
    return g_top_line;
}

static int text_px(uint32_t off, uint32_t n, uint32_t style)
{
    if (n == 0 || !g_ch.text)
        return 0;
    return gfx_measure_text_ex(g_ch.text + off, (int)n, g_font, style);
}

static uint32_t sel_lo(void)
{
    if (g_sel_a < 0 || g_sel_b < 0)
        return 0;
    return (uint32_t)(g_sel_a < g_sel_b ? g_sel_a : g_sel_b);
}

static uint32_t sel_hi(void)
{
    if (g_sel_a < 0 || g_sel_b < 0)
        return 0;
    return (uint32_t)(g_sel_a > g_sel_b ? g_sel_a : g_sel_b);
}

static int hit_offset(const gfx_rect_t *c, int x, int y)
{
    int row = (y - (c->y + 4)) / g_line_h;
    int line = read_top_line() + row;
    int rel = x - (c->x + 4);
    uint32_t i;
    uint32_t style = 0;
    struct wrap_line *ln;

    if (g_scroll_mode)
        line = (y - 4) / g_line_h;
    if (line < 0)
        line = 0;
    if (g_lay.nlines <= 0)
        return 0;
    if (line >= g_lay.nlines)
        line = g_lay.nlines - 1;
    ln = &g_lay.lines[line];
    if (ln->flags & LINE_HEADING)
        style |= GFX_TEXT_BOLD;
    if (rel <= 0)
        return (int)ln->off;
    for (i = 0; i < ln->len; i++) {
        int w = text_px(ln->off, i + 1, style);
        if (rel < w)
            return (int)(ln->off + i);
    }
    return (int)(ln->off + ln->len);
}

static void page_delta(int dir)
{
    gfx_rect_t c;
    int vis;
    int sy = 0;
    int max_sy;
    if (ui_win_content(g_win, &c) != 0)
        return;
    vis = vis_lines(&c);
    if (g_scroll_mode) {
        ui_win_get_scroll(g_win, 0, &sy);
        max_sy = g_content_h - c.h;
        if (max_sy < 0)
            max_sy = 0;
        if (dir > 0) {
            if (sy + 1 < max_sy)
                ui_win_set_scroll(g_win, 0, sy + vis * g_line_h);
            else if (g_chapter + 1 < g_book.nchapters)
                load_chapter(g_chapter + 1);
        } else {
            if (sy > 0)
                ui_win_set_scroll(g_win, 0, sy - vis * g_line_h);
            else if (g_chapter > 0) {
                load_chapter(g_chapter - 1);
                ui_win_set_scroll(g_win, 0, 32000);
            }
        }
        g_top_line = read_top_line();
        return;
    }
    if (dir > 0) {
        if (g_top_line + vis < g_lay.nlines)
            g_top_line += vis;
        else if (g_chapter + 1 < g_book.nchapters)
            load_chapter(g_chapter + 1);
    } else {
        if (g_top_line > 0) {
            g_top_line -= vis;
            if (g_top_line < 0)
                g_top_line = 0;
        } else if (g_chapter > 0) {
            load_chapter(g_chapter - 1);
            g_top_line = g_lay.nlines > vis ? g_lay.nlines - vis : 0;
        }
    }
}

static void line_delta(int dir)
{
    gfx_rect_t c;
    int sy = 0;
    if (!g_scroll_mode) {
        page_delta(dir);
        return;
    }
    if (ui_win_content(g_win, &c) != 0)
        return;
    ui_win_get_scroll(g_win, 0, &sy);
    if (dir > 0) {
        if (sy + c.h < g_content_h)
            ui_win_set_scroll(g_win, 0, sy + g_line_h);
        else if (g_chapter + 1 < g_book.nchapters)
            load_chapter(g_chapter + 1);
    } else {
        if (sy > 0)
            ui_win_set_scroll(g_win, 0, sy - g_line_h);
        else if (g_chapter > 0) {
            load_chapter(g_chapter - 1);
            ui_win_set_scroll(g_win, 0, 32000);
        }
    }
    g_top_line = read_top_line();
}

static void do_copy(void)
{
    uint32_t a = sel_lo(), b = sel_hi();
    if (b <= a || !g_ch.text)
        return;
    if (b - a > UI_CLIP_TEXT_MAX)
        b = a + UI_CLIP_TEXT_MAX;
    ui_clip_set(UI_CLIP_TEXT, g_ch.text + a, (uint16_t)(b - a));
}

static void do_highlight(void)
{
    uint32_t a = sel_lo(), b = sel_hi();
    if (b <= a || g_nnotes >= NOTE_MAX)
        return;
    g_notes[g_nnotes].chapter = g_chapter;
    g_notes[g_nnotes].start = a;
    g_notes[g_nnotes].end = b;
    g_nnotes++;
    save_notes();
}

static void do_bookmark(void)
{
    if (g_nbm >= BM_MAX)
        return;
    g_bm[g_nbm].chapter = g_chapter;
    g_bm[g_nbm].offset = layout_offset_for_line(&g_lay, read_top_line());
    g_nbm++;
    save_notes();
}

static void cycle_font(void)
{
    static const int fonts[] = {
        GFX_FONT_MONACO_9, GFX_FONT_GENEVA_9, GFX_FONT_GENEVA_12, GFX_FONT_TERMINUS_14
    };
    int i;
    for (i = 0; i < 4; i++) {
        if (fonts[i] == g_font) {
            g_font = fonts[(i + 1) % 4];
            break;
        }
    }
    if (i == 4)
        g_font = fonts[0];
    save_prefs();
    g_wrap_w = 0;
    if (g_book_open)
        wrap_chapter();
}

static void fill_toc(void)
{
    int i, n = 0;
    for (i = 0; i < g_book.nchapters && n < EPUB_MAX_CHAPTERS; i++) {
        if (!g_book.chapters[i].in_toc)
            continue;
        g_toc_items[n++] = g_book.chapters[i].label;
    }
    g_toc.items = g_toc_items;
    g_toc.count = (int16_t)n;
    g_toc.selected = 0;
    g_toc.row_h = 14;
    g_toc.sb.step = 1;
    g_toc.sb.viewport = 8;
    g_toc.sb.content = n;
}

static int toc_chapter_index(int vis)
{
    int i, n = 0;
    for (i = 0; i < g_book.nchapters; i++) {
        if (!g_book.chapters[i].in_toc)
            continue;
        if (n == vis)
            return i;
        n++;
    }
    return 0;
}

static void draw_reader_line(const gfx_rect_t *c, int line, int y)
{
    struct wrap_line *ln = &g_lay.lines[line];
    uint32_t style = 0;
    char buf[256];
    uint16_t len = ln->len;
    int x = c->x + 4;

    if (ln->flags & LINE_HR) {
        gfx_hline(c->x + 4, y + g_line_h / 2, c->w - 8);
        return;
    }
    if (len > sizeof(buf) - 1)
        len = (uint16_t)(sizeof(buf) - 1);
    if (len > 0 && g_ch.text) {
        memcpy(buf, g_ch.text + ln->off, len);
        buf[len] = '\0';
        if (ln->flags & LINE_HEADING)
            style |= GFX_TEXT_BOLD;
        if (ln->flags & LINE_QUOTE)
            x += 8;
        gfx_draw_text_ex(x, y, buf, (int)len, g_font, style);
    }
    if (g_sel_a >= 0 && g_sel_b >= 0 && len > 0) {
        uint32_t a = sel_lo(), b = sel_hi();
        uint32_t ls = ln->off, le = ln->off + ln->len;
        if (b > ls && a < le) {
            gfx_rect_t hi;
            uint32_t hs = a > ls ? a : ls;
            uint32_t he = b < le ? b : le;
            hi.x = (int16_t)(x + text_px(ls, hs - ls, style));
            hi.y = (int16_t)y;
            hi.w = (int16_t)text_px(hs, he - hs, style);
            hi.h = (int16_t)g_line_h;
            gfx_invert_rect(&hi);
        }
    }
}

static void draw(void)
{
    gfx_rect_t c;
    if (g_book_open && g_view == VIEW_READ && !g_busy[0]) {
        wrap_chapter();
        sync_content_size();
    }
    if (ui_win_begin_draw(g_win) != 0)
        return;
    if (ui_win_content(g_win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    if (g_book_open && g_view == VIEW_READ && !g_busy[0]) {
        wrap_chapter();
        sync_content_size();
    }
    do {
        gfx_fill_rect(&c, GFX_PAT_WHITE);
        if (g_busy[0]) {
            gfx_draw_text(c.x + 8, c.y + 8, g_busy);
        } else if (g_view == VIEW_LIB) {
            ui_w_list_draw(&c, &g_list);
        } else if (g_view == VIEW_TOC) {
            ui_w_list_draw(&c, &g_toc);
        } else if (g_book_open) {
            int vis = vis_lines(&c);
            int i;
            int first = g_top_line;
            int last = g_top_line + vis;
            int sy = 0;
            gfx_set_font(g_font);
            if (g_scroll_mode) {
                ui_win_get_scroll(g_win, 0, &sy);
                first = g_line_h > 0 ? sy / g_line_h : 0;
                last = first + vis + 2;
            }
            if (first < 0)
                first = 0;
            if (last > g_lay.nlines)
                last = g_lay.nlines;
            for (i = first; i < last; i++) {
                int y = c.y + 4 + (g_scroll_mode ? i : (i - g_top_line)) * g_line_h;
                draw_reader_line(&c, i, y);
            }
            snprintf(g_status, sizeof(g_status), "%s  %d/%d",
                     g_book.chapters[g_chapter].label,
                     g_chapter + 1, g_book.nchapters);
            if (g_scroll_mode) {
                ui_win_get_scroll(g_win, 0, &sy);
                gfx_draw_text(c.x + 4, sy + c.h - 12, g_status);
            } else {
                gfx_draw_text(c.x + 4, c.y + c.h - 12, g_status);
            }
        }
        if (g_dark)
            gfx_invert_rect(&c);
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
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
        close_book();
        scan_library();
        ui_win_set_title(g_win, "epubReader");
        break;
    case CMD_PAGE:
        g_scroll_mode = 0;
        sync_view_menu();
        save_prefs();
        apply_reader_overflow();
        g_wrap_w = 0;
        if (g_book_open)
            wrap_chapter();
        break;
    case CMD_SCROLL:
        g_scroll_mode = 1;
        sync_view_menu();
        save_prefs();
        apply_reader_overflow();
        g_wrap_w = 0;
        if (g_book_open) {
            wrap_chapter();
            sync_content_size();
            ui_win_set_scroll(g_win, 0, g_top_line * g_line_h);
        }
        break;
    case CMD_TOC:
        if (g_book_open) {
            fill_toc();
            g_view = VIEW_TOC;
            apply_reader_overflow();
        }
        break;
    case CMD_BOOKMARK:
        do_bookmark();
        break;
    case CMD_HIGHLIGHT:
        do_highlight();
        break;
    case CMD_COPY:
        do_copy();
        break;
    case CMD_FONT:
        cycle_font();
        break;
    case CMD_DARK:
        g_dark = !g_dark;
        save_prefs();
        break;
    case CMD_FULL:
        g_full = !g_full;
        ui_win_maximize(g_win, g_full);
        g_wrap_w = 0;
        if (g_book_open)
            wrap_chapter();
        break;
    default:
        break;
    }
}

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa, c;
    char open_arg[PATH_CAP];

    if (crisp_maybe_help(argc, argv, "epubReader"))
        return 0;
    if (ui_init() != 0)
        return 1;
    ui_get_work_area(&wa);
    load_prefs();
    sync_view_menu();

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_DOCUMENT;
    d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_CLOSE_BTN |
              UI_WF_MIN_BTN | UI_WF_MAX_BTN | UI_WF_RESIZABLE |
              UI_WF_MOVABLE | UI_WF_BORDER | UI_WF_SHADOW | UI_WF_NO_MARGIN;
    d.x = (int16_t)(wa.x + 24);
    d.y = (int16_t)(wa.y + 16);
    d.w = 380;
    d.h = 250;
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
    draw();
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
        if (ev.type == UI_EV_CLOSE)
            break;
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
            draw();
            continue;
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
        if (g_view == VIEW_TOC) {
            if (ui_w_list_event(&c, &g_toc, &ev)) {
                g_toc_sel = g_toc.selected;
                if ((ev.type == UI_EV_DOUBLE_CLICK ||
                     (ev.type == UI_EV_KEY && ev.key == UI_KEY_ENTER)) &&
                    g_toc_sel >= 0) {
                    load_chapter(toc_chapter_index(g_toc_sel));
                    g_view = VIEW_READ;
                    apply_reader_overflow();
                }
                draw();
            } else if (ev.type == UI_EV_KEY && ev.key == UI_KEY_ESC) {
                g_view = VIEW_READ;
                apply_reader_overflow();
                draw();
            }
            continue;
        }
        if (ev.type == UI_EV_KEY) {
            if (ev.key == UI_KEY_RIGHT || ev.key == ' ' || ev.key == UI_KEY_PGDN)
                page_delta(1);
            else if (ev.key == UI_KEY_LEFT || ev.key == UI_KEY_PGUP)
                page_delta(-1);
            else if (ev.key == UI_KEY_DOWN)
                line_delta(1);
            else if (ev.key == UI_KEY_UP)
                line_delta(-1);
            else if (ev.key == 't' || ev.key == 'T')
                handle_menu(CMD_TOC);
            else if (ev.key == 'b' || ev.key == 'B')
                do_bookmark();
            else if (ev.key == 'h' || ev.key == 'H')
                do_highlight();
            else if (ev.key == 'c' || ev.key == 'C')
                do_copy();
            else if (ev.key == 'f' || ev.key == 'F')
                cycle_font();
            else if (ev.key == 'd' || ev.key == 'D') {
                g_dark = !g_dark;
                save_prefs();
            } else if (ev.key == UI_KEY_ESC)
                handle_menu(CMD_LIBRARY);
            draw();
            continue;
        }
        if (ev.type == UI_EV_MOUSE_DOWN) {
            g_sel_a = g_sel_b = hit_offset(&c, ev.x, ev.y);
            g_drag = 1;
            draw();
        } else if (ev.type == UI_EV_MOUSE_MOVE && g_drag) {
            g_sel_b = hit_offset(&c, ev.x, ev.y);
            draw();
        } else if (ev.type == UI_EV_MOUSE_UP) {
            g_drag = 0;
        }
    }
    close_book();
    save_prefs();
    ui_win_destroy(g_win);
    ui_shutdown();
    return 0;
}
