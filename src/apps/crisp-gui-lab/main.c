/*
 * /bin/crisp-gui-lab — shared-API window & graphics testbed
 *
 * Tests Phase 1/2/3 of the crisp API:
 * - Content-local (0,0) coordinates, clip stack, gfx_scroll_rect
 * - Dirty-rect invalidation, mouse capture, timers, work area
 * - Every window type: Document, Settings, Modal, Palette, Popup,
 *   Tooltip, Toast, Overlay, Fullscreen
 * - In-app menus, title-bar hide/show arrow, accelerators, context menus
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_xdg.h>
#include <crisp_config.h>
#include <gen_icons.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

enum {
    WT_DOC = 0,
    WT_SETTINGS,
    WT_MODAL,
    WT_PALETTE,
    WT_POPUP,
    WT_TOOLTIP,
    WT_TOAST,
    WT_OVERLAY,
    WT_FULLSCREEN,
    WT_FONTS,
    WT_RICHTEXT,
    WT_CONTROLS,
    WT_SYS_MODAL,
    WT_DESKTOP,
    WT_PANEL,
    WT_BLIT,
    WT_DIALOGS,
    WT_CLIP,
    WT_CURSORS,
    WT_SOUND,
    WT_ICONS,
    WT_DRAG_ICONS,
    WT_PATTERNS,
    WT_COUNT
};

#define LAUNCHER_COUNT WT_COUNT

#define TIMER_TOAST_HIDE   1
#define TIMER_TOOLTIP_HIDE 2
#define TIMER_CARET_BLINK  3

enum {
    CMD_NEW = 1,
    CMD_OPEN,
    CMD_SAVE,
    CMD_CLOSE,
    CMD_CUT,
    CMD_COPY,
    CMD_PASTE,
    CMD_ABOUT,
    CMD_SPAWN,
    CMD_CTX_INFO,
    CMD_CTX_CLEAR,
    CMD_RECENT_NOTES,
    CMD_RECENT_TODO,
    CMD_RECENT_README
};

static const char *g_labels[WT_COUNT] = {
    "Document",
    "Settings",
    "Modal",
    "Palette",
    "Popup",
    "Tooltip",
    "Toast",
    "Overlay",
    "Fullscreen",
    "Fonts",
    "Rich Text",
    "Controls",
    "Sys Modal",
    "Desktop",
    "Panel",
    "BitBlt",
    "Dialogs",
    "Clipboard",
    "Cursors",
    "Sound",
    "Icons",
    "Drag Icons",
    "Patterns"
};

static int g_main;
static int g_wins[WT_COUNT];
static ui_metrics_t g_m;
static ui_scrollbar_t g_doc_sb;
static ui_scroll_view_t g_doc_view;
static ui_scrollbar_t g_font_sb;
static ui_scroll_view_t g_font_view;
static ui_scroll_view_t g_rt_view;
static void draw_doc_window(void);
static void draw_fonts_window(void);
static void draw_richtext_window(void);
static int g_font_sel;
static uint32_t g_font_style;
static ui_scrollbar_t g_rt_sb;
static rt_doc_t g_rt_doc;
static rt_line_t g_rt_lines[256];
static int g_rt_selecting;
static int g_rt_ready;
static ui_focus_t g_ctrl_focus;
static char g_ctrl_text[64] = "the crisp OS";
static ui_textfield_t g_ctrl_tf;
static ui_checkbox_t g_ctrl_cb1 = { "Enable sound", 1, 0, 0 };
static ui_checkbox_t g_ctrl_cb2 = { "Auto-save docs", 0, 0, 0 };
static ui_checkbox_t g_ctrl_cb3 = { "Disabled option", 1, 0, UI_W_DISABLED };
static int16_t g_ctrl_radio_val = 0;
static ui_radio_t g_ctrl_rb[3] = {
    { "Light theme", 0, 0, 0, 0 },
    { "Dark theme",  1, 0, 0, 0 },
    { "Auto theme",  2, 0, 0, 0 }
};
static const char *const g_ctrl_dd_items[] = {
    "Geneva 9", "Chicago 12", "Monaco 9", "Terminus 6x12"
};
static ui_dropdown_t g_ctrl_dd = { g_ctrl_dd_items, 4, 0, 0, 0, 0 };
static const char *const g_ctrl_list_items[] = {
    "10% - Bootloader",
    "20% - Kernel MM",
    "30% - Scheduler",
    "40% - VFS & SCSI",
    "50% - Networking",
    "60% - Graphics ASM",
    "70% - Window Mgr",
    "80% - Fonts & RT",
    "90% - Core Widgets",
    "100% - Desktop!"
};
static ui_list_t g_ctrl_list;
static ui_progress_t g_ctrl_pb;
static char g_ctrl_pb_lbl[16];
static int g_ctrl_ready;
static int g_pressed_btn = -1;
static int g_prefs_ready;
static const ui_sidebar_item_t g_pref_items[] = {
    { "General", 1, 0 },
    { "Display", 0, 0 },
    { "Sound", 0, 0 },
    { "Network", 0, 0 }
};
static ui_sidebar_t g_pref_sb;
static const char *const g_pref_tabs[] = { "Main", "More", "About" };
static ui_tabs_t g_pref_tabs_w;
static ui_split_t g_pref_split;
static ui_pages_t g_pref_pages;
static const char *const g_pref_tb[] = { "Apply", "Reset" };
static ui_toolbar_t g_pref_toolbar;
static ui_statusbar_t g_pref_status;
static const char *const g_pref_crumb[] = { "Lab", "Settings" };
static ui_breadcrumb_t g_pref_bc;
static ui_disclose_t g_pref_disc = { "Advanced", 1, 0, 0 };
static ui_checkbox_t g_pref_cb = { "Show hidden files", 0, 0, 0 };
static char g_pref_tv_buf[128] = "Settings mock rich text.\nDrag the split pane.";
static ui_textview_t g_pref_tv;
static const char *const g_pref_headers[] = { "Name", "Value" };
static const char *const g_pref_cells[] = {
    "theme", "light",
    "sound", "on",
    "home", "/home"
};
static ui_table_t g_pref_table;
static ui_button_t g_dlg_alert = { "Alert", 0, 0, 0 };
static ui_button_t g_dlg_confirm = { "Confirm", 0, 0, 0 };
static ui_button_t g_dlg_open = { "Open", 0, 0, 0 };
static ui_button_t g_dlg_save = { "Save", 0, 0, 0 };
static ui_button_t g_dlg_prog = { "Progress", 0, 0, 0 };
static ui_button_t g_dlg_prompt = { "Prompt", 0, 0, 0 };
static ui_button_t g_dlg_choice = { "Choice", 0, 0, 0 };
static int g_choice_sel = 1;
static const char *const g_choice_items[] = {
    "Slow", "Normal", "Fast", "Faster"
};
static ui_button_t g_dlg_busy   = { "Critical Wait (3s)", 0, 0, 0 };
static ui_term_t g_lab_term;
static int g_lab_term_ready;
static char g_clip_msg[64] = "Copy text, then paste";
static char g_dnd_row[24] = "notes.txt";
static int g_dnd_armed;
static char g_drop_msg[80] = "Drop text/plain or URI here";
static int g_cursor_sel;
static ui_button_t g_snd_beep = { "Beep", 0, 0, 0 };
static ui_button_t g_snd_pcm = { "PCM", 0, 0, 0 };

typedef struct {
    int16_t               x;
    int16_t               y;
    const char           *label;
    const char           *mime;
    const char           *payload;
    const gfx_icon_set_t *icon;
} drag_icon_item_t;

static drag_icon_item_t g_drag_items[3] = {
    { 16,  12, "notes.txt", "text/plain",
      "Hello from notes.txt! Dropped via Crisp MIME DnD.", NULL },
    { 92,  12, "docs",      "inode/directory",
      "/home/docs", NULL },
    { 164, 12, "app",       "application/x-crisp-app",
      "/bin/crisp-gui-lab", NULL }
};
static int g_drag_idx = -1;
static int16_t g_drag_off_x;
static int16_t g_drag_off_y;
static int16_t g_drag_cur_x;
static int16_t g_drag_cur_y;

static const uint16_t g_pat_choices[] = {
    GFX_PAT_WHITE, GFX_PAT_LTGRAY, GFX_PAT_GRAY, GFX_PAT_HSTRIPE,
    GFX_PAT_DIAG, GFX_PAT_DOTS, GFX_PAT_WAVE, GFX_PAT_BRICK, GFX_PAT_TILE32
};
static const char *const g_pat_labels[] = {
    "White", "LtGray 8x8", "Gray 8x8", "HStripe 8x8",
    "Diag 8x8", "Dots 8x8", "Wave 16x16", "Brick 16x16", "Tile 32x32"
};
#define PAT_CHOICE_N 9
static int g_pat_bg_idx = 0;
static int g_pat_box_idx = 1;
static int g_pat_act_ti_idx = 0;
static int g_pat_inact_ti_idx = 1;
static int g_modal_pressed = -1;    /* 0 = OK, 1 = Cancel */
static int g_sysmodal_pressed = -1; /* 0 = OK, 1 = Cancel */
static int g_btn_side = UI_TITLE_BTNS_LEFT;
static int g_side_pressed;
static int g_sys_btn_pressed;
static char g_status[48] = "Ready (Q or Esc to quit)";
static char g_menu_msg[40] = "Menu: (none)";
static void set_status(const char *msg);

static const ui_menu_item_t g_recent_more[] = {
    { CMD_RECENT_README, 0, "ReadMe", 0, 0, 0, 0 },
};

static const ui_menu_item_t g_recent_items[] = {
    { CMD_RECENT_NOTES, 0, "Notes", '1', UI_MOD_CMD, 0, 0 },
    { CMD_RECENT_TODO,  0, "Todo",  '2', UI_MOD_CMD, 0, 0 },
    { 0, UI_MI_SUBMENU, "More", 0, 0, g_recent_more, 1 },
};

static const ui_menu_item_t g_file_items[] = {
    { CMD_NEW,   0, "New",   'n', UI_MOD_CMD, 0, 0 },
    { CMD_OPEN,  0, "Open",  'o', UI_MOD_CMD, 0, 0 },
    { 0, UI_MI_SUBMENU, "Open Recent", 0, 0, g_recent_items, 3 },
    { CMD_SAVE,  0, "Save",  's', UI_MOD_CMD, 0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_CLOSE, 0, "Close", 'w', UI_MOD_CMD, 0, 0 },
};

static const ui_menu_item_t g_edit_items[] = {
    { CMD_CUT,   0, "Cut",   'x', UI_MOD_CMD, 0, 0 },
    { CMD_COPY,  0, "Copy",  'c', UI_MOD_CMD, 0, 0 },
    { CMD_PASTE, 0, "Paste", 'v', UI_MOD_CMD, 0, 0 },
};

static const ui_menu_t g_doc_menus[] = {
    { "File", g_file_items, 6 },
    { "Edit", g_edit_items, 3 },
};

static const ui_menu_item_t g_lab_items[] = {
    { CMD_ABOUT, 0, "About", 0, 0, 0, 0 },
    { CMD_SPAWN, 0, "Spawn Client", 0, 0, 0, 0 },
    { CMD_CLOSE, 0, "Quit",  'q', UI_MOD_CMD, 0, 0 },
};

static const ui_menu_t g_lab_menus[] = {
    { "Lab", g_lab_items, 3 },
};

static const uint8_t g_icon_bits[32] = {
    0x07, 0xE0, 0x1F, 0xF8, 0x3F, 0xFC, 0x7F, 0xFE,
    0x7F, 0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0xFE, 0x7F, 0xFE,
    0x3F, 0xFC, 0x1F, 0xF8, 0x07, 0xE0, 0x00, 0x00
};
static const uint8_t g_icon_mask[32] = {
    0x07, 0xE0, 0x1F, 0xF8, 0x3F, 0xFC, 0x7F, 0xFE,
    0x7F, 0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0xFE, 0x7F, 0xFE,
    0x3F, 0xFC, 0x1F, 0xF8, 0x07, 0xE0, 0x00, 0x00
};

static const ui_menu_item_t g_ctx_more[] = {
    { CMD_CTX_INFO,  0, "Inspect", 0, 0, 0, 0 },
    { CMD_CTX_CLEAR, 0, "Clear",   0, 0, 0, 0 },
};

static const ui_menu_item_t g_ctx_items[] = {
    { CMD_COPY, 0, "Copy", 0, 0, 0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { 0, UI_MI_SUBMENU, "More", 0, 0, g_ctx_more, 2 },
};

static const char *menu_cmd_name(uint16_t id)
{
    switch (id) {
    case CMD_NEW:       return "New";
    case CMD_OPEN:      return "Open";
    case CMD_SAVE:      return "Save";
    case CMD_CLOSE:     return "Close";
    case CMD_CUT:       return "Cut";
    case CMD_COPY:      return "Copy";
    case CMD_PASTE:     return "Paste";
    case CMD_ABOUT:     return "About";
    case CMD_CTX_INFO:  return "Inspect";
    case CMD_CTX_CLEAR: return "Clear";
    case CMD_RECENT_NOTES:  return "Notes";
    case CMD_RECENT_TODO:   return "Todo";
    case CMD_RECENT_README: return "ReadMe";
    default:            return "?";
    }
}

static void note_menu_cmd(uint16_t id)
{
    snprintf(g_menu_msg, sizeof(g_menu_msg), "Menu: %s", menu_cmd_name(id));
    set_status(g_menu_msg);
    if (g_wins[WT_DOC] > 0)
        ui_win_invalidate(g_wins[WT_DOC], 0);
}

static void set_status(const char *msg)
{
    gfx_rect_t c;
    gfx_rect_t sr;
    int i = 0;
    while (msg[i] && i < (int)sizeof(g_status) - 1) {
        g_status[i] = msg[i];
        i++;
    }
    g_status[i] = '\0';
    if (g_main > 0 && ui_win_content(g_main, &c) == 0) {
        sr.x = 0;
        sr.y = (int16_t)(c.h - g_m.font_h);
        sr.w = c.w;
        sr.h = (int16_t)g_m.font_h;
        ui_win_invalidate(g_main, &sr);
    }
}

static void launcher_btn_rect(const gfx_rect_t *c, int idx, gfx_rect_t *out)
{
    int cols = 3;
    int gap = g_m.pad;
    int bw = (c->w - (cols - 1) * gap) / cols;
    int col = idx % cols;
    int row = idx / cols;
    int top_y = g_m.header_font_h + g_m.pad + 1 + g_m.pad;
    out->x = (int16_t)(col * (bw + gap));
    out->y = (int16_t)(top_y + row * (g_m.button_h + gap));
    out->w = (int16_t)bw;
    out->h = (int16_t)g_m.button_h;
}

static void doc_layout(const gfx_rect_t *c, gfx_rect_t *view, gfx_rect_t *sb_rect)
{
    gfx_rect_t rem = *c;
    gfx_rect_split_top(&rem, g_m.font_h + g_m.pad + 1, g_m.pad);
    *sb_rect = gfx_rect_split_right(&rem, g_m.scrollbar_w, 0);
    *view = rem;
    /* Overlap 1px border between view frame and scrollbar */
    if (view->w > 0)
        view->w = (int16_t)(view->w + 1);
}

static void modal_btn_rects(const gfx_rect_t *c, gfx_rect_t *ok, gfx_rect_t *cancel)
{
    int by = c->h - 22;
    if (by < 30) by = 30;
    cancel->w = 68;
    cancel->h = 20;
    cancel->x = (int16_t)(c->w - 144);
    cancel->y = (int16_t)by;
    ok->w = 68;
    ok->h = 20;
    ok->x = (int16_t)(c->w - 68);
    ok->y = (int16_t)by;
}

static void draw_main_window(void)
{
    gfx_rect_t c;
    int i;

    if (ui_win_begin_draw(g_main) != 0)
        return;
    if (ui_win_content(g_main, &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    do {
        gfx_rect_t rem = c;
        gfx_rect_t hdr_r = gfx_rect_split_top(&rem, g_m.header_font_h + g_m.pad, 1 + g_m.pad);
        gfx_rect_t status_r = gfx_rect_split_bottom(&rem, g_m.font_h, g_m.pad + 1);
        int sep_top = hdr_r.y + g_m.header_font_h + g_m.pad;
        int sep_bot = status_r.y - g_m.pad;

        gfx_draw_header(0, 0, "Window type testbed");
        gfx_separator(0, sep_top, c.w, GFX_SEP_GRAY);

        if (gfx_push_clip(&rem) == 0) {
            for (i = 0; i < LAUNCHER_COUNT; i++) {
                gfx_rect_t br;
                uint32_t fl = (g_pressed_btn == i) ? UI_BUTTON_PRESSED : 0;
                if (g_wins[i] > 0)
                    fl |= UI_BUTTON_DEFAULT;
                launcher_btn_rect(&c, i, &br);
                ui_draw_button(&br, g_labels[i], fl);
            }
            gfx_pop_clip();
        }

        gfx_separator(0, sep_bot, c.w, GFX_SEP_H);
        gfx_draw_text(0, status_r.y, g_status);
    } while (ui_win_more_draw(g_main));
    ui_win_end_draw();
}

static void doc_scroll_geometry(const gfx_rect_t *c, gfx_rect_t *inner,
                                gfx_rect_t *sb_r)
{
    gfx_rect_t view;
    int line_h = g_m.font_h + 2;
    doc_layout(c, &view, sb_r);
    *inner = gfx_rect_inset(&view, 4, 3);
    g_doc_sb.content = 40;
    g_doc_sb.viewport = inner->h / line_h;
    if (g_doc_sb.viewport < 1) g_doc_sb.viewport = 1;
    if (g_doc_sb.pos > g_doc_sb.content - g_doc_sb.viewport) {
        g_doc_sb.pos = g_doc_sb.content - g_doc_sb.viewport;
        if (g_doc_sb.pos < 0) g_doc_sb.pos = 0;
    }
    ui_scroll_view_set_geometry(&g_doc_view, inner, sb_r);
    ui_scroll_view_set_unit(&g_doc_view, line_h);
}

static void doc_paint_content(void *ctx, const gfx_rect_t *clip, int32_t pos)
{
    gfx_rect_t inner = g_doc_view.view_r;
    int line_h = g_m.font_h + 2;
    int line, y;
    (void)ctx;
    gfx_push_clip(clip);
    gfx_fill_rect(clip, GFX_PAT_WHITE);
    y = inner.y;
    for (line = (int)pos; line < 40 && y < inner.y + inner.h;
         line++, y += line_h) {
        char row[44];
        snprintf(row, sizeof(row), "Line %02d: shared scrollbar & clip", line + 1);
        gfx_draw_text(inner.x, y, row);
    }
    gfx_pop_clip();
}

static void doc_paint_chrome(void *ctx, int preview)
{
    (void)ctx;
    (void)preview;
    if (g_doc_view.sb_r.w > 0)
        ui_draw_scrollbar(&g_doc_view.sb_r, &g_doc_sb);
}

static void doc_redraw(void *ctx)
{
    (void)ctx;
    draw_doc_window();
}

static void draw_doc_window(void)
{
    gfx_rect_t c;
    gfx_rect_t view, inner, sb_r;
    char info[48];
    int line;
    int y;
    int line_h = g_m.font_h + 2;

    if (g_wins[WT_DOC] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_DOC]) != 0)
        return;
    if (ui_win_content(g_wins[WT_DOC], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    doc_layout(&c, &view, &sb_r);
    doc_scroll_geometry(&c, &inner, &sb_r);
    ui_scroll_view_cancel(&g_doc_view);
    ui_scroll_view_sync(&g_doc_view, g_doc_sb.pos);

    snprintf(info, sizeof(info), "%s  %dx%d",
             g_menu_msg, c.w, c.h);

    do {
        gfx_draw_text(0, 0, info);
        gfx_separator(0, g_m.font_h + g_m.pad, c.w, GFX_SEP_GRAY);

        if (view.w > 8 && view.h > 18) {
            gfx_rect_t inner;
            gfx_box(&view, GFX_BOX_FRAME, GFX_PAT_WHITE);
            inner = gfx_rect_inset(&view, 4, 3);
            if (gfx_push_clip(&inner) == 0) {
                y = inner.y;
                for (line = (int)g_doc_sb.pos;
                     line < (int)g_doc_sb.content && y < inner.y + inner.h;
                     line++, y += line_h) {
                    char row[44];
                    snprintf(row, sizeof(row), "Line %02d: shared scrollbar & clip", line + 1);
                    gfx_draw_text(inner.x, y, row);
                }
                gfx_pop_clip();
            }
            ui_draw_scrollbar(&sb_r, &g_doc_sb);
        }
    } while (ui_win_more_draw(g_wins[WT_DOC]));
    ui_win_end_draw();
}

static void settings_btn_rects(const gfx_rect_t *c, gfx_rect_t *side_b, gfx_rect_t *sys_b)
{
    int by = c->h - g_m.button_h;
    side_b->x = 0;
    side_b->y = (int16_t)by;
    side_b->w = 122;
    side_b->h = (int16_t)g_m.button_h;

    sys_b->x = (int16_t)(side_b->w + g_m.pad);
    sys_b->y = (int16_t)by;
    sys_b->w = (int16_t)(c->w - sys_b->x);
    sys_b->h = (int16_t)g_m.button_h;
}

static void prefs_init(void)
{
    if (g_prefs_ready)
        return;
    memset(&g_pref_sb, 0, sizeof(g_pref_sb));
    g_pref_sb.items = g_pref_items;
    g_pref_sb.count = 4;
    g_pref_sb.selected = 1;
    memset(&g_pref_tabs_w, 0, sizeof(g_pref_tabs_w));
    g_pref_tabs_w.labels = g_pref_tabs;
    g_pref_tabs_w.count = 3;
    g_pref_tabs_w.flags = UI_W_CLOSABLE;
    memset(&g_pref_split, 0, sizeof(g_pref_split));
    g_pref_split.pos = 88;
    g_pref_split.min_a = 64;
    g_pref_split.min_b = 80;
    g_pref_pages.count = 3;
    g_pref_pages.selected = 0;
    g_pref_toolbar.labels = g_pref_tb;
    g_pref_toolbar.count = 2;
    g_pref_toolbar.pressed = -1;
    g_pref_status.text = "Settings mock";
    g_pref_bc.parts = g_pref_crumb;
    g_pref_bc.count = 2;
    memset(&g_pref_tv, 0, sizeof(g_pref_tv));
    g_pref_tv.buf = g_pref_tv_buf;
    g_pref_tv.cap = sizeof(g_pref_tv_buf);
    g_pref_tv.len = (uint16_t)strlen(g_pref_tv_buf);
    g_pref_tv.cursor = g_pref_tv.len;
    g_pref_tv.sel = g_pref_tv.cursor;
    g_pref_tv.caret_on = 1;
    g_pref_tv.flags = UI_W_FOCUSED;
    memset(&g_pref_table, 0, sizeof(g_pref_table));
    g_pref_table.cells = g_pref_cells;
    g_pref_table.headers = g_pref_headers;
    g_pref_table.rows = 3;
    g_pref_table.cols = 2;
    g_pref_table.row_h = 14;
    g_prefs_ready = 1;
}

static void prefs_layout(const gfx_rect_t *c, gfx_rect_t *tb, gfx_rect_t *bc,
                         gfx_rect_t *side, gfx_rect_t *split, gfx_rect_t *tabs,
                         gfx_rect_t *page, gfx_rect_t *st)
{
    gfx_rect_t rem = *c;
    *tb = gfx_rect_split_top(&rem, 20, 2);
    *bc = gfx_rect_split_top(&rem, 14, 2);
    *st = gfx_rect_split_bottom(&rem, 14, 2);
    gfx_rect_split_bottom(&rem, g_m.button_h + 2, 0);
    *side = rem;
    side->w = g_pref_split.pos;
    *split = rem;
    split->x = (int16_t)(rem.x + g_pref_split.pos);
    split->w = 6;
    rem.x = (int16_t)(split->x + 6);
    rem.w = (int16_t)(c->w - rem.x);
    *tabs = gfx_rect_split_top(&rem, 18, 2);
    *page = rem;
}

static void draw_settings_window(void)
{
    gfx_rect_t c, tb, bc, side, split, tabs, page, st, sb, sysb;

    if (g_wins[WT_SETTINGS] <= 0)
        return;
    prefs_init();
    if (ui_win_begin_draw(g_wins[WT_SETTINGS]) != 0)
        return;
    if (ui_win_content(g_wins[WT_SETTINGS], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    do {
        prefs_layout(&c, &tb, &bc, &side, &split, &tabs, &page, &st);
        ui_w_toolbar_draw(&tb, &g_pref_toolbar);
        ui_w_breadcrumb_draw(&bc, &g_pref_bc);
        ui_w_sidebar_draw(&side, &g_pref_sb);
        ui_w_split_draw(&split, &g_pref_split);
        ui_w_tabs_draw(&tabs, &g_pref_tabs_w);
        if (g_pref_pages.selected == 0) {
            gfx_rect_t row = page;
            gfx_rect_t cb = gfx_rect_split_top(&row, 16, 2);
            gfx_rect_t ds = gfx_rect_split_top(&row, 16, 2);
            ui_w_checkbox_draw(&cb, &g_pref_cb);
            ui_w_disclose_draw(&ds, &g_pref_disc);
            if (g_pref_disc.open)
                gfx_draw_text(page.x + 8, ds.y + 18, "Disclosure body");
        } else if (g_pref_pages.selected == 1) {
            ui_w_textview_draw(&page, &g_pref_tv);
        } else {
            ui_w_table_draw(&page, &g_pref_table);
        }
        ui_w_statusbar_draw(&st, &g_pref_status);
        settings_btn_rects(&c, &sb, &sysb);
        ui_draw_button(&sb,
                       g_btn_side == UI_TITLE_BTNS_LEFT ? "Btns: Left" : "Btns: Right",
                       g_side_pressed ? UI_BUTTON_PRESSED : 0);
        ui_draw_button(&sysb, "Sys Modal",
                       g_sys_btn_pressed ? UI_BUTTON_PRESSED : 0);
    } while (ui_win_more_draw(g_wins[WT_SETTINGS]));
    ui_win_end_draw();
}

static void draw_modal_window(void)
{
    gfx_rect_t c;
    gfx_rect_t ok, cancel;

    if (g_wins[WT_MODAL] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_MODAL]) != 0)
        return;
    if (ui_win_content(g_wins[WT_MODAL], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    do {
        gfx_draw_text(0, 0, "App critical modal: dims &");
        gfx_draw_text(0, 16, "blocks crisp-gui-lab only.");
        gfx_draw_text(0, 32, "Other windows still work!");
        gfx_separator(0, c.h - 28, c.w, GFX_SEP_GRAY);

        modal_btn_rects(&c, &ok, &cancel);
        ui_draw_button(&cancel, "Cancel",
                       g_modal_pressed == 1 ? UI_BUTTON_PRESSED : 0);
        ui_draw_button(&ok, "OK",
                       UI_BUTTON_DEFAULT | (g_modal_pressed == 0 ? UI_BUTTON_PRESSED : 0));
    } while (ui_win_more_draw(g_wins[WT_MODAL]));
    ui_win_end_draw();
}

static void draw_sys_modal_window(void)
{
    gfx_rect_t c;
    gfx_rect_t ok, cancel;

    if (g_wins[WT_SYS_MODAL] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_SYS_MODAL]) != 0)
        return;
    if (ui_win_content(g_wins[WT_SYS_MODAL], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    do {
        gfx_draw_text(0, 0, "System-wide critical modal:");
        gfx_draw_text(0, 16, "Dims & blocks entire OS");
        gfx_draw_text(0, 32, "(shutdown, reboot, updates).");
        gfx_separator(0, c.h - 28, c.w, GFX_SEP_GRAY);

        modal_btn_rects(&c, &ok, &cancel);
        ui_draw_button(&cancel, "Cancel",
                       g_sysmodal_pressed == 1 ? UI_BUTTON_PRESSED : 0);
        ui_draw_button(&ok, "OK",
                       UI_BUTTON_DEFAULT | (g_sysmodal_pressed == 0 ? UI_BUTTON_PRESSED : 0));
    } while (ui_win_more_draw(g_wins[WT_SYS_MODAL]));
    ui_win_end_draw();
}

static void draw_palette_window(void)
{
    gfx_rect_t c;
    gfx_rect_t r;

    if (g_wins[WT_PALETTE] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_PALETTE]) != 0)
        return;
    if (ui_win_content(g_wins[WT_PALETTE], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    do {
        gfx_draw_text(0, 0, "Non-activating");
        gfx_draw_text(0, 16, "tool palette");
        r.x = 0; r.y = 36; r.w = 24; r.h = 18;
        gfx_box(&r, GFX_BOX_FRAME, GFX_PAT_WHITE);
        r.x = 28;
        gfx_box(&r, GFX_BOX_FILL, GFX_PAT_GRAY);
        r.x = 56;
        gfx_box(&r, GFX_BOX_DOUBLE, GFX_PAT_WHITE);
    } while (ui_win_more_draw(g_wins[WT_PALETTE]));
    ui_win_end_draw();
}

static void draw_popup_window(void)
{
    gfx_rect_t c;

    if (g_wins[WT_POPUP] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_POPUP]) != 0)
        return;
    if (ui_win_content(g_wins[WT_POPUP], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    do {
        gfx_draw_text(0, 0, "Popup Menu Item 1");
        gfx_separator(0, 18, c.w, GFX_SEP_GRAY);
        gfx_draw_text(0, 22, "Popup Menu Item 2");
        gfx_separator(0, 40, c.w, GFX_SEP_GRAY);
        gfx_draw_text(0, 44, "Click outside / Esc");
    } while (ui_win_more_draw(g_wins[WT_POPUP]));
    ui_win_end_draw();
}

static void draw_tooltip_window(void)
{
    gfx_rect_t c;

    if (g_wins[WT_TOOLTIP] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_TOOLTIP]) != 0)
        return;
    if (ui_win_content(g_wins[WT_TOOLTIP], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    do {
        gfx_draw_text(4, 2, "Tooltip: click-through (3s)");
    } while (ui_win_more_draw(g_wins[WT_TOOLTIP]));
    ui_win_end_draw();
}

static void draw_toast_window(void)
{
    gfx_rect_t c;

    if (g_wins[WT_TOAST] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_TOAST]) != 0)
        return;
    if (ui_win_content(g_wins[WT_TOAST], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    do {
        gfx_draw_text(5, 2, "Toast notification");
        gfx_draw_text(5, 14, "Close-only, auto-hides (4s)");
    } while (ui_win_more_draw(g_wins[WT_TOAST]));
    ui_win_end_draw();
}

static void draw_overlay_window(void)
{
    gfx_rect_t c;
    gfx_rect_t box;

    if (g_wins[WT_OVERLAY] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_OVERLAY]) != 0)
        return;
    if (ui_win_content(g_wins[WT_OVERLAY], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    do {
        gfx_draw_text(0, 0, "Quick Launcher Overlay");
        gfx_separator(0, 18, c.w, GFX_SEP_DOUBLE);
        box.x = 0; box.y = 26; box.w = c.w; box.h = 22;
        gfx_box(&box, GFX_BOX_FRAME, GFX_PAT_WHITE);
        gfx_draw_text(6, 29, "> type command...");
        gfx_draw_text(0, 56, "Press Esc or click outside.");
    } while (ui_win_more_draw(g_wins[WT_OVERLAY]));
    ui_win_end_draw();
}

static void draw_fullscreen_window(void)
{
    gfx_rect_t c;
    gfx_rect_t box;
    char msg[48];

    if (g_wins[WT_FULLSCREEN] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_FULLSCREEN]) != 0)
        return;
    if (ui_win_content(g_wins[WT_FULLSCREEN], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    snprintf(msg, sizeof(msg), "Fullscreen %dx%d", c.w, c.h);

    do {
        gfx_fill_rect(&c, GFX_PAT_LTGRAY);
        box.w = 260;
        box.h = 90;
        box.x = (int16_t)((c.w - box.w) / 2);
        box.y = (int16_t)((c.h - box.h) / 2);
        gfx_box(&box, GFX_BOX_DOUBLE, GFX_PAT_WHITE);
        gfx_draw_text(box.x + 16, box.y + 18, msg);
        gfx_draw_text(box.x + 16, box.y + 42, "Click anywhere or press Esc");
        gfx_draw_text(box.x + 16, box.y + 58, "to exit fullscreen.");
    } while (ui_win_more_draw(g_wins[WT_FULLSCREEN]));
    ui_win_end_draw();
}

static void font_layout(const gfx_rect_t *c, gfx_rect_t *list_r, gfx_rect_t *sb_r,
                        gfx_rect_t *spec_r, gfx_rect_t style_btns[6])
{
    gfx_rect_t rem = *c;
    gfx_rect_t left;
    gfx_rect_t right;
    gfx_rect_t sbar;
    int i;
    int bw;

    left = gfx_rect_split_left(&rem, 134, g_m.pad);
    *sb_r = gfx_rect_split_right(&left, g_m.scrollbar_w, 0);
    *list_r = left;
    if (list_r->w > 0)
        list_r->w = (int16_t)(list_r->w + 1);

    right = rem;
    sbar = gfx_rect_split_top(&right, 18, 4);
    bw = (sbar.w - 5 * 3) / 6;
    if (bw < 18) bw = 18;
    for (i = 0; i < 6; i++) {
        style_btns[i].x = (int16_t)(sbar.x + i * (bw + 3));
        style_btns[i].y = sbar.y;
        style_btns[i].w = (int16_t)bw;
        style_btns[i].h = sbar.h;
    }
    *spec_r = right;
}

static void font_scroll_geometry(const gfx_rect_t *c, gfx_rect_t *inner,
                                 gfx_rect_t *sb_r)
{
    gfx_rect_t list_r, spec_r, sbtns[6];
    int nfonts = gfx_font_count();
    int row_h = 14;
    font_layout(c, &list_r, sb_r, &spec_r, sbtns);
    *inner = gfx_rect_inset(&list_r, 2, 2);
    g_font_sb.content = nfonts;
    g_font_sb.viewport = inner->h / row_h;
    if (g_font_sb.viewport < 1) g_font_sb.viewport = 1;
    if (g_font_sb.pos > g_font_sb.content - g_font_sb.viewport) {
        g_font_sb.pos = g_font_sb.content - g_font_sb.viewport;
        if (g_font_sb.pos < 0) g_font_sb.pos = 0;
    }
    ui_scroll_view_set_geometry(&g_font_view, inner, sb_r);
    ui_scroll_view_set_unit(&g_font_view, row_h);
}

static void font_paint_content(void *ctx, const gfx_rect_t *clip, int32_t pos)
{
    gfx_rect_t inner = g_font_view.view_r;
    gfx_font_info_t fi;
    int nfonts = gfx_font_count();
    int row_h = 14;
    int i, y;
    (void)ctx;
    gfx_push_clip(clip);
    gfx_fill_rect(clip, GFX_PAT_WHITE);
    y = inner.y;
    for (i = (int)pos; i < nfonts && y < inner.y + inner.h; i++, y += row_h) {
        if (gfx_font_info(i, &fi) == 0) {
            gfx_rect_t rr = { inner.x, (int16_t)y, inner.w, (int16_t)row_h };
            uint32_t st = (i == g_font_sel) ? GFX_TEXT_INVERT : GFX_TEXT_NORMAL;
            if (i == g_font_sel)
                gfx_fill_rect(&rr, GFX_PAT_BLACK);
            gfx_draw_text_ex(inner.x + 3, y + 1, fi.name, -1,
                             GFX_FONT_GENEVA_9, st);
        }
    }
    gfx_pop_clip();
}

static void font_paint_chrome(void *ctx, int preview)
{
    (void)ctx;
    (void)preview;
    if (g_font_view.sb_r.w > 0)
        ui_draw_scrollbar(&g_font_view.sb_r, &g_font_sb);
}

static void font_redraw(void *ctx)
{
    (void)ctx;
    draw_fonts_window();
}

static void draw_fonts_window(void)
{
    gfx_rect_t c, list_r, sb_r, spec_r, sbtns[6];
    gfx_rect_t inner;
    gfx_font_info_t fi;
    int nfonts;
    int row_h = 14;
    int i, y;
    static const char *slabels[6] = { "B", "I", "U", "S", "Dim", "Inv" };
    static const uint32_t sflags[6] = {
        GFX_TEXT_BOLD, GFX_TEXT_ITALIC, GFX_TEXT_UNDERLINE,
        GFX_TEXT_STRIKE, GFX_TEXT_DIM, GFX_TEXT_INVERT
    };

    if (g_wins[WT_FONTS] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_FONTS]) != 0)
        return;
    if (ui_win_content(g_wins[WT_FONTS], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    nfonts = gfx_font_count();
    if (g_font_sel >= nfonts)
        g_font_sel = 0;
    font_layout(&c, &list_r, &sb_r, &spec_r, sbtns);
    {
        gfx_rect_t scroll_inner;
        font_scroll_geometry(&c, &scroll_inner, &sb_r);
    }
    ui_scroll_view_cancel(&g_font_view);
    ui_scroll_view_sync(&g_font_view, g_font_sb.pos);

    do {
        /* Left font list */
        gfx_box(&list_r, GFX_BOX_FRAME, GFX_PAT_WHITE);
        inner = gfx_rect_inset(&list_r, 2, 2);
        if (gfx_push_clip(&inner) == 0) {
            y = inner.y;
            for (i = (int)g_font_sb.pos;
                 i < nfonts && y < inner.y + inner.h;
                 i++, y += row_h) {
                if (gfx_font_info(i, &fi) == 0) {
                    gfx_rect_t rr = { inner.x, (int16_t)y, inner.w, (int16_t)row_h };
                    uint32_t st = (i == g_font_sel) ? GFX_TEXT_INVERT : GFX_TEXT_NORMAL;
                    if (i == g_font_sel)
                        gfx_fill_rect(&rr, GFX_PAT_BLACK);
                    gfx_draw_text_ex(inner.x + 3, y + 1, fi.name, -1,
                                     GFX_FONT_GENEVA_9, st);
                }
            }
            gfx_pop_clip();
        }
        ui_draw_scrollbar(&sb_r, &g_font_sb);

        /* Right style toggle buttons */
        for (i = 0; i < 6; i++) {
            uint32_t fl = (g_font_style & sflags[i]) ? UI_BUTTON_PRESSED : 0;
            ui_draw_button(&sbtns[i], slabels[i], fl);
        }

        /* Specimen box */
        gfx_box(&spec_r, GFX_BOX_FRAME, GFX_PAT_WHITE);
        inner = gfx_rect_inset(&spec_r, 6, 4);
        if (gfx_font_info(g_font_sel, &fi) == 0 && gfx_push_clip(&inner) == 0) {
            char meta[64];
            const char *src = (fi.flags & GFX_FONT_F_ROM) ? "ROM" :
                              ((fi.flags & GFX_FONT_F_DISK) ? "Disk" : "Kernel");
            int line_step = (int)fi.height + (int)fi.leading + 2;
            int sy = inner.y;

            snprintf(meta, sizeof(meta), "#%d %s (%dx%d, %s, %s)",
                     (int)fi.id, fi.name, (int)fi.max_width, (int)fi.height,
                     (fi.flags & GFX_FONT_F_MONO) ? "Mono" : "Prop", src);
            gfx_draw_text_ex(inner.x, sy, meta, -1, GFX_FONT_GENEVA_9, GFX_TEXT_NORMAL);
            sy += 14;
            gfx_separator(inner.x, sy, inner.w, GFX_SEP_GRAY);
            sy += 6;

            {
                uint32_t st = g_font_style | GFX_TEXT_OPAQUE;
                gfx_draw_text_ex(inner.x, sy, "The quick brown fox", -1, g_font_sel, st);
                sy += line_step;
                gfx_draw_text_ex(inner.x, sy, "jumps over the lazy dog.", -1, g_font_sel, st);
                sy += line_step;
                gfx_draw_text_ex(inner.x, sy, "ABCDEFGHIJKLM NOPQRSTUVWXYZ", -1, g_font_sel, st);
                sy += line_step;
                gfx_draw_text_ex(inner.x, sy, "abcdefghijklm nopqrstuvwxyz", -1, g_font_sel, st);
                sy += line_step;
                gfx_draw_text_ex(inner.x, sy, "0123456789 !@#$%^&*()[]{}", -1, g_font_sel, st);
            }
            gfx_pop_clip();
        }
    } while (ui_win_more_draw(g_wins[WT_FONTS]));
    ui_win_end_draw();
}

static const rt_span_t g_rt_spans[] = {
    /* 0: H1 */
    { "the crisp OS Rich Text Engine", 29, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    /* 1..7: Intro para with mixed fonts & styles */
    { "Phase 4 unlocks all 4 Mac ROM fonts (", 37, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    { "Chicago 12", 10, GFX_FONT_CHICAGO_12, GFX_TEXT_NORMAL, 0, 0 },
    { ", ", 2, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    { "Geneva 9/12", 11, GFX_FONT_GENEVA_12, GFX_TEXT_ITALIC, 0, 0 },
    { ", ", 2, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    { "Monaco 9", 8, GFX_FONT_MONACO_9, GFX_TEXT_NORMAL, 0, 0 },
    { ") plus 21 on-demand CC0 & open-source fonts in /etc/fonts/.", 59, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    /* 8: H2 */
    { "Inline Styles & Links", 21, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    /* 9..17: Mixed styles */
    { "Supports ", 9, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    { "bold", 4, 0xFF, GFX_TEXT_BOLD, 0, 0 },
    { ", ", 2, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    { "italic", 6, 0xFF, GFX_TEXT_ITALIC, 0, 0 },
    { ", ", 2, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    { "underline", 9, 0xFF, GFX_TEXT_UNDERLINE, 0, 0 },
    { ", ", 2, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    { "strikethrough", 13, 0xFF, GFX_TEXT_STRIKE, 0, 0 },
    { ", ", 2, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    /* 18..22 */
    { "dithered dim text", 17, 0xFF, GFX_TEXT_DIM, 0, 0 },
    { ", ", 2, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    { " BADGE ", 7, GFX_FONT_GENEVA_9, GFX_TEXT_NORMAL, 0, RT_SPAN_BADGE },
    { ", and clickable links like ", 27, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    { "Open Font Browser", 17, 0xFF, GFX_TEXT_NORMAL, 1, 0 },
    /* 23: Quote */
    { "Drag across any text to select it, or resize this window to watch the cached line-wrap engine reflow instantly on a 68000.", 122, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    /* 24: H2 */
    { "Fast 68k ASM Code Block", 23, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    /* 25: Code */
    { "int n = gfx_font_count();\ngfx_set_font(gfx_font_find(\"Spleen 8x16\"));\nrt_scroll(&doc, &view, old_y, new_y);", 107, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    /* 26: H2 */
    { "Highlights", 10, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    /* 27..29: List items */
    { "Zero per-span heap allocations (safe in 4 MB RAM).", 50, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    { "64 KB LRU disk-font cache with pinned ROM built-ins.", 52, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    { "Strip-only ASM scrolling via gfx_scroll_rect() + clip.", 54, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    /* 30..31: Footer link */
    { "Ready for crisp-help, Markdown docs, and readers. ", 50, 0xFF, GFX_TEXT_NORMAL, 0, 0 },
    { "Clear Selection", 15, 0xFF, GFX_TEXT_NORMAL, 2, 0 },
};

static const rt_block_t g_rt_blocks[] = {
    { RT_BLK_H1,    0,  0,  1,  4, 0 },
    { RT_BLK_PARA,  0,  1,  7,  4, 0 },
    { RT_BLK_HR,    0,  0,  0,  4, 0 },
    { RT_BLK_H2,    0,  8,  1,  4, 0 },
    { RT_BLK_PARA,  0,  9, 14,  2, 0 },
    { RT_BLK_QUOTE, 0, 23,  1,  6, 0 },
    { RT_BLK_H2,    0, 24,  1,  6, 0 },
    { RT_BLK_CODE,  0, 25,  1,  3, 0 },
    { RT_BLK_H2,    0, 26,  1,  6, 0 },
    { RT_BLK_LIST,  0, 27,  1,  2, 0 },
    { RT_BLK_LIST,  0, 28,  1,  2, 0 },
    { RT_BLK_LIST,  0, 29,  1,  2, 0 },
    { RT_BLK_HR,    0,  0,  0,  6, 0 },
    { RT_BLK_PARA,  0, 30,  2,  4, 0 },
};

static void rt_init_doc(void)
{
    if (g_rt_ready)
        return;
    memset(&g_rt_doc, 0, sizeof(g_rt_doc));
    g_rt_doc.blocks = g_rt_blocks;
    g_rt_doc.block_count = (uint16_t)(sizeof(g_rt_blocks) / sizeof(g_rt_blocks[0]));
    g_rt_doc.spans = g_rt_spans;
    g_rt_doc.span_count = (uint16_t)(sizeof(g_rt_spans) / sizeof(g_rt_spans[0]));
    g_rt_doc.lines = g_rt_lines;
    g_rt_doc.line_cap = (uint16_t)(sizeof(g_rt_lines) / sizeof(g_rt_lines[0]));
    g_rt_doc.sel_start = -1;
    g_rt_doc.sel_end = -1;
    g_rt_doc.caret = -1;
    g_rt_ready = 1;
}

static void rt_win_layout(const gfx_rect_t *c, gfx_rect_t *box_r,
                          gfx_rect_t *view_r, gfx_rect_t *sb_r)
{
    gfx_rect_t rem = *c;
    *sb_r = gfx_rect_split_right(&rem, g_m.scrollbar_w, 0);
    *box_r = rem;
    if (box_r->w > 0)
        box_r->w = (int16_t)(box_r->w + 1);
    *view_r = gfx_rect_inset(box_r, 6, 4);
}

static void rt_scroll_geometry(const gfx_rect_t *c, gfx_rect_t *view_r,
                               gfx_rect_t *sb_r)
{
    gfx_rect_t box_r;
    rt_win_layout(c, &box_r, view_r, sb_r);
    if (view_r->w > 16)
        rt_layout(&g_rt_doc, view_r->w);
    g_rt_sb.content = g_rt_doc.total_h;
    g_rt_sb.viewport = view_r->h > 1 ? view_r->h : 1;
    g_rt_sb.step = 16;
    if (g_rt_sb.pos > g_rt_sb.content - g_rt_sb.viewport) {
        g_rt_sb.pos = g_rt_sb.content - g_rt_sb.viewport;
        if (g_rt_sb.pos < 0) g_rt_sb.pos = 0;
    }
    ui_scroll_view_set_geometry(&g_rt_view, view_r, sb_r);
    ui_scroll_view_set_unit(&g_rt_view, 1);
}

static void rt_paint_content(void *ctx, const gfx_rect_t *clip, int32_t pos)
{
    gfx_rect_t view = g_rt_view.view_r;
    gfx_rect_t dc;
    (void)ctx;
    gfx_push_clip(clip);
    gfx_fill_rect(clip, GFX_PAT_WHITE);
    if (gfx_rect_intersect(&dc, clip, &view))
        rt_draw(&g_rt_doc, &dc, pos + (int32_t)(dc.y - view.y));
    gfx_pop_clip();
}

static void rt_paint_chrome(void *ctx, int preview)
{
    (void)ctx;
    (void)preview;
    if (g_rt_view.sb_r.w > 0)
        ui_draw_scrollbar(&g_rt_view.sb_r, &g_rt_sb);
}

static void rt_redraw(void *ctx)
{
    (void)ctx;
    draw_richtext_window();
}

static void draw_richtext_window(void)
{
    gfx_rect_t c, box_r, view_r, sb_r;

    if (g_wins[WT_RICHTEXT] <= 0)
        return;
    rt_init_doc();
    if (ui_win_begin_draw(g_wins[WT_RICHTEXT]) != 0)
        return;
    if (ui_win_content(g_wins[WT_RICHTEXT], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    rt_win_layout(&c, &box_r, &view_r, &sb_r);
    rt_scroll_geometry(&c, &view_r, &sb_r);
    ui_scroll_view_cancel(&g_rt_view);
    ui_scroll_view_sync(&g_rt_view, g_rt_sb.pos);

    do {
        gfx_box(&box_r, GFX_BOX_FRAME, GFX_PAT_WHITE);
        if (view_r.w > 8 && view_r.h > 8)
            rt_draw(&g_rt_doc, &view_r, g_rt_sb.pos);
        ui_draw_scrollbar(&sb_r, &g_rt_sb);
    } while (ui_win_more_draw(g_wins[WT_RICHTEXT]));
    ui_win_end_draw();
}

static void ctrl_init(void)
{
    if (g_ctrl_ready)
        return;
    g_ctrl_focus.focused = 0;
    g_ctrl_focus.count = 8; /* 0:tf, 1:dd, 2..3:cb1..2, 4..6:rb0..2, 7:list */

    memset(&g_ctrl_tf, 0, sizeof(g_ctrl_tf));
    g_ctrl_tf.buf = g_ctrl_text;
    g_ctrl_tf.cap = sizeof(g_ctrl_text);
    g_ctrl_tf.len = (uint16_t)strlen(g_ctrl_text);
    g_ctrl_tf.cursor = g_ctrl_tf.len;
    g_ctrl_tf.sel = g_ctrl_tf.cursor;
    g_ctrl_tf.placeholder = "Type text here...";
    g_ctrl_tf.caret_on = 1;

    memset(&g_ctrl_list, 0, sizeof(g_ctrl_list));
    g_ctrl_list.items = g_ctrl_list_items;
    g_ctrl_list.count = 10;
    g_ctrl_list.selected = 8;
    g_ctrl_list.row_h = 14;
    g_ctrl_list.sb.step = 1;

    g_ctrl_pb.max = 100;
    g_ctrl_pb.value = 90;
    snprintf(g_ctrl_pb_lbl, sizeof(g_ctrl_pb_lbl), "90%%");
    g_ctrl_pb.label = g_ctrl_pb_lbl;
    g_ctrl_ready = 1;
}

static void ctrl_sync_focus(void)
{
    int f = g_ctrl_focus.focused;
    g_ctrl_tf.flags   = (f == 0) ? UI_W_FOCUSED : 0;
    g_ctrl_dd.flags   = (f == 1) ? UI_W_FOCUSED : 0;
    g_ctrl_cb1.flags  = (f == 2) ? UI_W_FOCUSED : 0;
    g_ctrl_cb2.flags  = (f == 3) ? UI_W_FOCUSED : 0;
    g_ctrl_rb[0].flags = (f == 4) ? UI_W_FOCUSED : 0;
    g_ctrl_rb[1].flags = (f == 5) ? UI_W_FOCUSED : 0;
    g_ctrl_rb[2].flags = (f == 6) ? UI_W_FOCUSED : 0;
    g_ctrl_list.flags = (f == 7) ? UI_W_FOCUSED : 0;
}

typedef struct {
    gfx_rect_t tf;
    gfx_rect_t dd;
    gfx_rect_t cb1, cb2, cb3;
    gfx_rect_t rb[3];
    gfx_rect_t list;
    gfx_rect_t pb;
} ctrl_rects_t;

static void ctrl_layout(const gfx_rect_t *c, ctrl_rects_t *out)
{
    gfx_rect_t rem = *c;
    gfx_rect_t left, right;
    int i;

    gfx_rect_split_top(&rem, g_m.header_font_h + 6, 4);
    left = gfx_rect_split_left(&rem, 176, 12);
    right = rem;

    /* Left column */
    gfx_rect_split_top(&left, 13, 2); /* "Name:" label */
    out->tf = gfx_rect_split_top(&left, 18, 6);
    gfx_rect_split_top(&left, 13, 2); /* "Font:" label */
    out->dd = gfx_rect_split_top(&left, 18, 8);
    out->cb1 = gfx_rect_split_top(&left, 15, 3);
    out->cb2 = gfx_rect_split_top(&left, 15, 3);
    out->cb3 = gfx_rect_split_top(&left, 15, 8);
    for (i = 0; i < 3; i++)
        out->rb[i] = gfx_rect_split_top(&left, 15, 3);

    /* Right column */
    gfx_rect_split_top(&right, 13, 2); /* "Milestones:" label */
    out->pb = gfx_rect_split_bottom(&right, 18, 8);
    out->list = right;
}

static void draw_controls_window(void)
{
    gfx_rect_t c;
    ctrl_rects_t cr;
    int i;

    if (g_wins[WT_CONTROLS] <= 0)
        return;
    ctrl_init();
    ctrl_sync_focus();
    if (ui_win_begin_draw(g_wins[WT_CONTROLS]) != 0)
        return;
    if (ui_win_content(g_wins[WT_CONTROLS], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    ctrl_layout(&c, &cr);
    g_ctrl_pb.value = (g_ctrl_list.selected + 1) * 10;
    snprintf(g_ctrl_pb_lbl, sizeof(g_ctrl_pb_lbl), "%ld%%", (long)g_ctrl_pb.value);

    do {
        gfx_draw_header(0, 0, "Core Widgets (Tab to focus)");
        gfx_separator(0, g_m.header_font_h + 3, c.w, GFX_SEP_GRAY);

        gfx_draw_text(cr.tf.x, cr.tf.y - 14, "Input:");
        ui_w_textfield_draw(&cr.tf, &g_ctrl_tf);

        gfx_draw_text(cr.dd.x, cr.dd.y - 14, "Dropdown:");
        ui_w_dropdown_draw(&cr.dd, &g_ctrl_dd);

        ui_w_checkbox_draw(&cr.cb1, &g_ctrl_cb1);
        ui_w_checkbox_draw(&cr.cb2, &g_ctrl_cb2);
        ui_w_checkbox_draw(&cr.cb3, &g_ctrl_cb3);

        for (i = 0; i < 3; i++)
            ui_w_radio_draw(&cr.rb[i], &g_ctrl_rb[i], g_ctrl_radio_val);

        gfx_draw_text(cr.list.x, cr.list.y - 14, "Scrollable List:");
        ui_w_list_draw(&cr.list, &g_ctrl_list);
        ui_w_progress_draw(&cr.pb, &g_ctrl_pb);

        /* Draw open dropdown popup on top of sibling widgets */
        ui_w_dropdown_draw_popup(&cr.dd, &g_ctrl_dd);
    } while (ui_win_more_draw(g_wins[WT_CONTROLS]));
    ui_win_end_draw();
}

static void draw_icon_at(int x, int y)
{
    gfx_icon_t icon;
    icon.w = 16;
    icon.h = 16;
    icon.stride = 2;
    icon.reserved = 0;
    icon.bits = g_icon_bits;
    icon.mask = g_icon_mask;
    gfx_draw_icon(x, y, &icon);
}

static void draw_desktop_window(void)
{
    gfx_rect_t c;
    if (g_wins[WT_DESKTOP] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_DESKTOP]) != 0)
        return;
    if (ui_win_content(g_wins[WT_DESKTOP], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }
    do {
        {
            gfx_rect_t fill = { 0, 0, c.w, c.h };
            gfx_fill_rect(&fill, GFX_PAT_LTGRAY);
        }
        draw_icon_at(16, 16);
        gfx_draw_text(12, 36, "Trash");
        draw_icon_at(16, 64);
        gfx_draw_text(8, 84, "Disk");
    } while (ui_win_more_draw(g_wins[WT_DESKTOP]));
    ui_win_end_draw();
}

static void draw_panel_window(void)
{
    gfx_rect_t c;
    if (g_wins[WT_PANEL] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_PANEL]) != 0)
        return;
    if (ui_win_content(g_wins[WT_PANEL], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }
    do {
        {
            gfx_rect_t fill = { 0, 0, c.w, c.h };
            gfx_fill_rect(&fill, GFX_PAT_WHITE);
        }
        gfx_hline(0, 0, c.w);
        draw_icon_at(8, 6);
        gfx_draw_text(28, 8, "Dock / Panel");
    } while (ui_win_more_draw(g_wins[WT_PANEL]));
    ui_win_end_draw();
}

static void draw_blit_window(void)
{
    gfx_rect_t c;
    gfx_bitblt_req_t req;
    if (g_wins[WT_BLIT] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_BLIT]) != 0)
        return;
    if (ui_win_content(g_wins[WT_BLIT], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }
    do {
        gfx_draw_text(0, 0, "COPY / OR / XOR icons");
        draw_icon_at(8, 20);
        req.src = g_icon_bits;
        req.src_stride = 2;
        req.sx = 0;
        req.sy = 0;
        req.dx = 32;
        req.dy = 20;
        req.w = 16;
        req.h = 16;
        req.mode = GFX_BLIT_OR;
        gfx_bitblt(&req);
        req.dx = 56;
        req.mode = GFX_BLIT_XOR;
        gfx_bitblt(&req);
    } while (ui_win_more_draw(g_wins[WT_BLIT]));
    ui_win_end_draw();
}

static void draw_dialogs_window(void)
{
    gfx_rect_t c, r;
    if (g_wins[WT_DIALOGS] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_DIALOGS]) != 0)
        return;
    if (ui_win_content(g_wins[WT_DIALOGS], &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        r.x = 8; r.y = 8; r.w = 90; r.h = 18;
        ui_w_button_draw(&r, &g_dlg_alert);
        r.y = 30; ui_w_button_draw(&r, &g_dlg_confirm);
        r.y = 52; ui_w_button_draw(&r, &g_dlg_open);
        r.y = 74; ui_w_button_draw(&r, &g_dlg_save);
        r.y = 96; ui_w_button_draw(&r, &g_dlg_prog);
        r.y = 118; ui_w_button_draw(&r, &g_dlg_prompt);
        r.y = 140; ui_w_button_draw(&r, &g_dlg_choice);
        {
            gfx_rect_t br = { 108, 96, 136, 18 };
            ui_w_button_draw(&br, &g_dlg_busy);
        }
        gfx_draw_text(110, 10, "Enter=OK Esc=Cancel");
        {
            gfx_rect_t tr;
            if (!g_lab_term_ready) {
                ui_w_term_reset(&g_lab_term, 16, 4);
                ui_w_term_feed(&g_lab_term, "lab$ ls\nbin etc\n", 16);
                g_lab_term_ready = 1;
            }
            tr.x = 108; tr.y = 28; tr.w = 136; tr.h = 60;
            g_lab_term.full_dirty = 1;
            ui_w_term_draw(&tr, &g_lab_term);
        }
    } while (ui_win_more_draw(g_wins[WT_DIALOGS]));
    ui_win_end_draw();
}

static void draw_clip_window(void)
{
    gfx_rect_t c, row, drop;
    if (g_wins[WT_CLIP] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_CLIP]) != 0)
        return;
    if (ui_win_content(g_wins[WT_CLIP], &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        gfx_draw_text(4, 4, g_clip_msg);
        row.x = 4; row.y = 24; row.w = 100; row.h = 16;
        gfx_box(&row, GFX_BOX_FRAME, GFX_PAT_WHITE);
        gfx_draw_text(8, 26, g_dnd_row);
        drop.x = 4; drop.y = 52; drop.w = (int16_t)(c.w - 8); drop.h = 36;
        gfx_box(&drop, GFX_BOX_INSET, GFX_PAT_LTGRAY);
        gfx_draw_text(8, 62, g_drop_msg);
        gfx_draw_text(4, 96, "Drag the row onto Drop");
    } while (ui_win_more_draw(g_wins[WT_CLIP]));
    ui_win_end_draw();
}

static void draw_cursors_window(void)
{
    static const char *names[] = {
        "Arrow", "I-beam", "Hand", "Wait", "Resize H", "Resize V", "Resize D", "No Drop", "Resize D2"
    };
    gfx_rect_t c;
    int i;
    if (g_wins[WT_CURSORS] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_CURSORS]) != 0)
        return;
    if (ui_win_content(g_wins[WT_CURSORS], &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        for (i = 0; i < UI_CURSOR_COUNT; i++) {
            gfx_rect_t r;
            r.x = 8; r.y = (int16_t)(6 + i * 18); r.w = 100; r.h = 16;
            ui_draw_button(&r, names[i], (g_cursor_sel == i) ? UI_BUTTON_PRESSED : 0);
        }
        if (c.w >= 180)
            gfx_draw_text(118, 10, "Hover a shape");
    } while (ui_win_more_draw(g_wins[WT_CURSORS]));
    ui_win_end_draw();
}

static void draw_sound_window(void)
{
    gfx_rect_t c, r;
    if (g_wins[WT_SOUND] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_SOUND]) != 0)
        return;
    if (ui_win_content(g_wins[WT_SOUND], &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        r.x = 8; r.y = 12; r.w = 70; r.h = 18;
        ui_w_button_draw(&r, &g_snd_beep);
        r.x = 86;
        ui_w_button_draw(&r, &g_snd_pcm);
        gfx_draw_text(8, 42, "Also writes /dev/dsp");
    } while (ui_win_more_draw(g_wins[WT_SOUND]));
    ui_win_end_draw();
}

static void draw_icons_window(void)
{
    gfx_rect_t c;
    int i;
    if (g_wins[WT_ICONS] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_ICONS]) != 0)
        return;
    if (ui_win_content(g_wins[WT_ICONS], &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        static const char *const names[] = {
            "app", "apps", "browser", "desktop", "disk", "editor",
            "epubReader", "file_bin", "file_txt", "files", "folder",
            "crisp-gui-lab", "monitor", "settings", "terminal",
            "trash", "up", "wiki"
        };
        int n = (int)(sizeof(names) / sizeof(names[0]));
        gfx_draw_header(4, 2, "PNG Icons (32x32 & 16x16)");
        for (i = 0; i < n; i++) {
            const gfx_icon_set_t *ic = ui_app_icon(names[i]);
            int col = i % 3;
            int row = i / 3;
            int x = 10 + col * 86;
            int y = 24 + row * 64;
            gfx_draw_icon_size(x, y, ic, GFX_ICON_LARGE);
            gfx_draw_icon_size(x + 38, y + 8, ic, GFX_ICON_SMALL);
            gfx_draw_text(x, y + 36, names[i]);
        }
    } while (ui_win_more_draw(g_wins[WT_ICONS]));
    ui_win_end_draw();
}

static void draw_drag_icons_window(void)
{
    gfx_rect_t c;
    int i;
    if (g_wins[WT_DRAG_ICONS] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_DRAG_ICONS]) != 0)
        return;
    if (ui_win_content(g_wins[WT_DRAG_ICONS], &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        for (i = 0; i < 3; i++) {
            int ix = g_drag_items[i].x;
            int iy = g_drag_items[i].y;
            gfx_draw_icon_size(ix, iy, g_drag_items[i].icon, GFX_ICON_LARGE);
            if (g_drag_idx == i) {
                gfx_rect_t hi;
                hi.x = (int16_t)(ix - 2);
                hi.y = (int16_t)(iy + 34);
                hi.w = (int16_t)(gfx_measure_text(g_drag_items[i].label) + 4);
                hi.h = (int16_t)(g_m.font_h + 2);
                gfx_fill_rect(&hi, GFX_PAT_BLACK);
                gfx_draw_text_ex(ix, iy + 35, g_drag_items[i].label, -1,
                                 UI_FONT_BODY, GFX_TEXT_INVERT);
            } else {
                gfx_draw_text(ix, iy + 35, g_drag_items[i].label);
            }
        }
        gfx_draw_text(6, (int)(c.h - g_m.font_h - 4),
                      "Drag inside or drop notes.txt on Clipboard");
    } while (ui_win_more_draw(g_wins[WT_DRAG_ICONS]));
    ui_win_end_draw();
}

static void draw_patterns_window(void)
{
    gfx_rect_t c, box, b;
    char line[48];
    if (g_wins[WT_PATTERNS] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_PATTERNS]) != 0)
        return;
    if (ui_win_content(g_wins[WT_PATTERNS], &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        b.x = 6; b.y = 6; b.w = 112; b.h = 18;
        ui_draw_button(&b, g_pat_labels[g_pat_bg_idx], 0);
        b.x = 126; b.w = 112;
        ui_draw_button(&b, g_pat_labels[g_pat_box_idx], 0);
        b.x = 6; b.y = 28; b.w = 112;
        ui_draw_button(&b, g_pat_labels[g_pat_act_ti_idx], 0);
        b.x = 126; b.w = 112;
        ui_draw_button(&b, g_pat_labels[g_pat_inact_ti_idx], 0);

        box.x = 6; box.y = 54; box.w = (int16_t)(c.w - 12); box.h = (int16_t)(c.h - 60);
        if (box.w > 20 && box.h > 24) {
            gfx_rect_t pill;
            gfx_box(&box, GFX_BOX_FILL, g_pat_choices[g_pat_box_idx]);
            pill.x = (int16_t)(box.x + 8);
            pill.y = (int16_t)(box.y + 8);
            pill.w = (int16_t)(box.w - 16);
            pill.h = 46;
            if (pill.h > box.h - 12) pill.h = (int16_t)(box.h - 12);
            gfx_box(&pill, GFX_BOX_FILL, GFX_PAT_WHITE);
            snprintf(line, sizeof(line), "BG: %s | Box: %s",
                     g_pat_labels[g_pat_bg_idx], g_pat_labels[g_pat_box_idx]);
            gfx_draw_text(pill.x + 6, pill.y + 6, line);
            snprintf(line, sizeof(line), "Title: %s / %s",
                     g_pat_labels[g_pat_act_ti_idx], g_pat_labels[g_pat_inact_ti_idx]);
            gfx_draw_text(pill.x + 6, pill.y + 22, line);
        }
    } while (ui_win_more_draw(g_wins[WT_PATTERNS]));
    ui_win_end_draw();
}

static void draw_all(void)
{
    int ids[24];
    int n = ui_win_order(ids, 24);
    int i;

    for (i = 0; i < n; i++) {
        if (ids[i] == g_main)                  draw_main_window();
        else if (ids[i] == g_wins[WT_DOC])     draw_doc_window();
        else if (ids[i] == g_wins[WT_SETTINGS]) draw_settings_window();
        else if (ids[i] == g_wins[WT_MODAL])   draw_modal_window();
        else if (ids[i] == g_wins[WT_PALETTE]) draw_palette_window();
        else if (ids[i] == g_wins[WT_POPUP])   draw_popup_window();
        else if (ids[i] == g_wins[WT_TOOLTIP]) draw_tooltip_window();
        else if (ids[i] == g_wins[WT_TOAST])   draw_toast_window();
        else if (ids[i] == g_wins[WT_OVERLAY])    draw_overlay_window();
        else if (ids[i] == g_wins[WT_FULLSCREEN]) draw_fullscreen_window();
        else if (ids[i] == g_wins[WT_FONTS])      draw_fonts_window();
        else if (ids[i] == g_wins[WT_RICHTEXT])   draw_richtext_window();
        else if (ids[i] == g_wins[WT_CONTROLS])   draw_controls_window();
        else if (ids[i] == g_wins[WT_SYS_MODAL])  draw_sys_modal_window();
        else if (ids[i] == g_wins[WT_DESKTOP])    draw_desktop_window();
        else if (ids[i] == g_wins[WT_PANEL])      draw_panel_window();
        else if (ids[i] == g_wins[WT_BLIT])       draw_blit_window();
        else if (ids[i] == g_wins[WT_DIALOGS])    draw_dialogs_window();
        else if (ids[i] == g_wins[WT_CLIP])       draw_clip_window();
        else if (ids[i] == g_wins[WT_CURSORS])    draw_cursors_window();
        else if (ids[i] == g_wins[WT_SOUND])      draw_sound_window();
        else if (ids[i] == g_wins[WT_ICONS])      draw_icons_window();
        else if (ids[i] == g_wins[WT_DRAG_ICONS]) draw_drag_icons_window();
        else if (ids[i] == g_wins[WT_PATTERNS])   draw_patterns_window();
    }
}

static void open_test_window(int wt)
{
    ui_win_desc_t d;
    gfx_rect_t wa;

    if (g_wins[wt] > 0) {
        ui_win_minimize(g_wins[wt], 0);
        ui_win_raise(g_wins[wt]);
        set_status("Raised existing window");
        return;
    }

    memset(&d, 0, sizeof(d));
    ui_get_work_area(&wa);

    switch (wt) {
    case WT_DOC:
        d.type = UI_WIN_DOCUMENT;
        d.x = 220; d.y = 24; d.w = 260; d.h = 190;
        d.min_w = 190; d.min_h = 120;
        d.title = "Document (Resizable)";
        ui_win_geom_restore(&d, "gui-lab-doc");
        d.flags |= UI_WF_FULLSCREEN_BTN;
        memset(&g_doc_sb, 0, sizeof(g_doc_sb));
        g_doc_sb.content = 40;
        g_doc_sb.viewport = 6;
        g_doc_sb.step = 1;
        break;
    case WT_SETTINGS:
        d.type = UI_WIN_SETTINGS;
        d.x = 40; d.y = 20; d.w = 360; d.h = 250;
        d.title = "Settings Mock";
        prefs_init();
        break;
    case WT_MODAL:
        d.type = UI_WIN_MODAL;
        d.parent = (uint16_t)g_main;
        d.w = 240; d.h = 128;
        d.x = (int16_t)((wa.w - d.w) / 2);
        d.y = (int16_t)((wa.h - d.h) / 2);
        d.title = "Confirm Action";
        break;
    case WT_PALETTE:
        d.type = UI_WIN_PALETTE;
        d.x = (int16_t)(wa.w - 134); d.y = 16; d.w = 122; d.h = 96;
        d.title = "Tools";
        break;
    case WT_POPUP:
        d.type = UI_WIN_POPUP;
        d.x = 120; d.y = 140; d.w = 176; d.h = 84;
        break;
    case WT_TOOLTIP:
        d.type = UI_WIN_TOOLTIP;
        d.x = 40; d.y = 220; d.w = 200; d.h = 22;
        break;
    case WT_TOAST:
        d.type = UI_WIN_TOAST;
        d.w = 156; d.h = 30;
        d.x = (int16_t)(wa.x + wa.w - d.w - 10);
        d.y = (int16_t)(wa.y + 10);
        break;
    case WT_OVERLAY:
        d.type = UI_WIN_OVERLAY;
        d.w = 250; d.h = 104;
        d.x = (int16_t)((wa.w - d.w) / 2);
        d.y = (int16_t)((wa.h - d.h) / 3);
        break;
    case WT_FULLSCREEN:
        d.type = UI_WIN_FULLSCREEN;
        break;
    case WT_FONTS:
        d.type = UI_WIN_DOCUMENT;
        d.x = 30; d.y = 32; d.w = 436; d.h = 248;
        d.min_w = 320; d.min_h = 170;
        d.title = "Font Browser";
        memset(&g_font_sb, 0, sizeof(g_font_sb));
        g_font_sb.step = 1;
        break;
    case WT_RICHTEXT:
        d.type = UI_WIN_DOCUMENT;
        d.x = 76; d.y = 26; d.w = 372; d.h = 262;
        d.min_w = 210; d.min_h = 140;
        d.title = "Rich Text Viewer";
        rt_init_doc();
        memset(&g_rt_sb, 0, sizeof(g_rt_sb));
        g_rt_sb.step = 16;
        break;
    case WT_CONTROLS:
        d.type = UI_WIN_DOCUMENT;
        d.x = 44; d.y = 28; d.w = 408; d.h = 258;
        d.min_w = 340; d.min_h = 240;
        d.title = "Core Widgets";
        ctrl_init();
        break;
    case WT_SYS_MODAL:
        d.type = UI_WIN_SYS_MODAL;
        d.w = 260; d.h = 132;
        d.x = (int16_t)((wa.w - d.w) / 2);
        d.y = (int16_t)((wa.h - d.h) / 2);
        d.title = "System Confirmation";
        break;
    case WT_DESKTOP:
        d.type = UI_WIN_DESKTOP;
        break;
    case WT_PANEL:
        d.type = UI_WIN_PANEL;
        d.x = 0;
        d.y = (int16_t)(wa.y + wa.h - 28);
        d.w = wa.w;
        d.h = 28;
        break;
    case WT_BLIT:
        d.type = UI_WIN_DOCUMENT;
        d.x = 160; d.y = 80; d.w = 200; d.h = 80;
        d.title = "BitBlt / Icons";
        break;
    case WT_DIALOGS:
        d.type = UI_WIN_DOCUMENT;
        d.x = 80; d.y = 40; d.w = 260; d.h = 196;
        d.title = "Dialogs";
        break;
    case WT_CLIP:
        d.type = UI_WIN_DOCUMENT;
        d.x = 100; d.y = 50; d.w = 240; d.h = 140;
        d.title = "Clipboard / DnD";
        break;
    case WT_CURSORS:
        d.type = UI_WIN_DOCUMENT;
        d.x = 120; d.y = 20; d.w = 220; d.h = 184;
        d.title = "Cursor Shapes";
        break;
    case WT_SOUND:
        d.type = UI_WIN_DOCUMENT;
        d.x = 140; d.y = 70; d.w = 200; d.h = 80;
        d.title = "Sound";
        break;
    case WT_ICONS:
        d.type = UI_WIN_DOCUMENT;
        d.x = 40; d.y = 30; d.w = 290; d.h = 185;
        d.title = "PNG Icons (32 & 16)";
        break;
    case WT_DRAG_ICONS:
        d.type = UI_WIN_DOCUMENT;
        d.x = 20; d.y = 40; d.w = 250; d.h = 140;
        d.title = "Drag Icons";
        break;
    case WT_PATTERNS:
        d.type = UI_WIN_DOCUMENT;
        d.x = 130; d.y = 35; d.w = 264; d.h = 165;
        d.title = "Patterns & Chrome";
        break;
    default:
        return;
    }

    g_wins[wt] = ui_win_create(&d);
    if (g_wins[wt] > 0) {
        gfx_rect_t z = { 0, 0, 0, 0 };
        if (wt == WT_DOC)
            ui_scroll_view_init(&g_doc_view, g_wins[wt], 0x7E30, &g_doc_sb,
                                &z, &z, doc_paint_content, doc_paint_chrome,
                                doc_redraw, 0);
        else if (wt == WT_FONTS)
            ui_scroll_view_init(&g_font_view, g_wins[wt], 0x7E31, &g_font_sb,
                                &z, &z, font_paint_content, font_paint_chrome,
                                font_redraw, 0);
        else if (wt == WT_RICHTEXT)
            ui_scroll_view_init(&g_rt_view, g_wins[wt], 0x7E32, &g_rt_sb,
                                &z, &z, rt_paint_content, rt_paint_chrome,
                                rt_redraw, 0);
        if (wt == WT_TOAST)
            ui_timer_set(g_wins[wt], TIMER_TOAST_HIDE, 4000);
        else if (wt == WT_TOOLTIP)
            ui_timer_set(g_wins[wt], TIMER_TOOLTIP_HIDE, 3000);
        else if (wt == WT_CONTROLS)
            ui_timer_set(g_wins[wt], TIMER_CARET_BLINK, 500);
        else if (wt == WT_DOC) {
            ui_win_geom_watch(g_wins[wt], "gui-lab-doc");
            ui_win_geom_apply(g_wins[wt], "gui-lab-doc");
            ui_win_set_menu(g_wins[wt], g_doc_menus, 2, 0);
            ui_win_set_context_menu(g_wins[wt], g_ctx_items, 3);
        } else if (wt == WT_CLIP) {
            /* Opt in to drag-and-drop for text/plain and text/uri-list only */
            ui_win_set_drop_enabled(g_wins[wt], 1);
            ui_win_accept_drop_mime(g_wins[wt], "text/plain");
            ui_win_accept_drop_mime(g_wins[wt], "text/uri-list");
        } else if (wt == WT_PATTERNS) {
            ui_title_pats_t tp;
            ui_win_set_bg_pat(g_wins[wt], g_pat_choices[g_pat_bg_idx], 0);
            tp.active_pat = (int16_t)g_pat_choices[g_pat_act_ti_idx];
            tp.inactive_pat = (int16_t)g_pat_choices[g_pat_inact_ti_idx];
            tp.active_custom = 0;
            tp.inactive_custom = 0;
            ui_win_set_title_pat(g_wins[wt], &tp);
        }
        set_status(g_labels[wt]);
    }
}

static void close_win_id(int win)
{
    int i;
    for (i = 0; i < WT_COUNT; i++) {
        if (g_wins[i] == win) {
            ui_win_destroy(win);
            g_wins[i] = 0;
            set_status("Closed test window");
            return;
        }
    }
}

int main(int argc, char **argv)
{
    ui_win_desc_t desc;
    ui_event_t ev;
    gfx_rect_t c;
    int i;

    if (ui_init() != 0)
        return 1;
    ui_get_metrics(&g_m);

    /* Lab > Spawn Client starts a second process with --client. */
    {
        int want_client = 0;
        for (i = 1; i < argc; i++) {
            if (strcmp(argv[i], "--client") == 0)
                want_client = 1;
        }
        if (want_client) {
            ui_win_desc_t cd;
            int client;
            memset(&cd, 0, sizeof(cd));
            cd.type = UI_WIN_DOCUMENT;
            cd.x = 180;
            cd.y = 70;
            cd.w = 220;
            cd.h = 90;
            cd.title = "GUI Client";
            client = ui_win_create(&cd);
            if (client < 0) {
                ui_shutdown();
                return 1;
            }
            ui_win_set_drop_enabled(client, 1);
            ui_win_accept_drop_mime(client, "text/plain");
            ui_win_accept_drop_mime(client, "text/uri-list");
            for (;;) {
                if (ui_wait_event(&ev) <= 0)
                    continue;
                if (ev.type == UI_EV_CLOSE)
                    break;
                if (ev.type == UI_EV_DROP) {
                    char buf[48];
                    uint16_t mime = 0;
                    int n = ui_dnd_get(buf, sizeof(buf) - 1, &mime);
                    if (n > 0) {
                        buf[n] = '\0';
                        ui_clip_set(UI_CLIP_URI, buf, (uint16_t)n);
                    }
                    ui_win_invalidate(client, 0);
                }
                if (ev.type == UI_EV_KEY && (ev.mods & UI_MOD_CMD) &&
                    (ev.key == 'v' || ev.key == 'V')) {
                    ui_win_invalidate(client, 0);
                }
                if (ev.type == UI_EV_REDRAW && ui_win_begin_draw(client) == 0) {
                    gfx_rect_t cc;
                    if (ui_win_content(client, &cc) == 0) {
                        do {
                            char line[32];
                            char clip[40];
                            int n;
                            snprintf(line, sizeof(line), "Client PID %d", (int)getpid());
                            gfx_draw_text(0, 0, line);
                            gfx_draw_text(0, 16, "Cmd-V paste / drop here");
                            n = ui_clip_get(UI_CLIP_TEXT, clip, sizeof(clip) - 1);
                            if (n <= 0)
                                n = ui_clip_get(UI_CLIP_URI, clip, sizeof(clip) - 1);
                            if (n > 0) {
                                clip[n] = '\0';
                                gfx_draw_text(0, 32, clip);
                            }
                        } while (ui_win_more_draw(client));
                    }
                    ui_win_end_draw();
                }
            }
            ui_win_destroy(client);
            ui_shutdown();
            return 0;
        }
    }

    memset(&desc, 0, sizeof(desc));
    desc.type = UI_WIN_SETTINGS;
    desc.x = 12;
    desc.y = 12;
    desc.w = 316;
    desc.h = 310;
    desc.title = "crisp-gui-lab";
    g_main = ui_win_create(&desc);
    if (g_main < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_menu(g_main, g_lab_menus, 1, UI_MENU_FIXED);
    ui_win_set_icon(g_main, ui_app_icon("crisp-gui-lab"));
    g_drag_items[0].icon = ui_app_icon("file_txt");
    g_drag_items[1].icon = ui_app_icon("folder");
    g_drag_items[2].icon = ui_app_icon("app");
    ui_hotkey_register(' ', UI_MOD_CMD);

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--fonts") == 0)
            open_test_window(WT_FONTS);
        else if (strcmp(argv[i], "--richtext") == 0)
            open_test_window(WT_RICHTEXT);
        else if (strcmp(argv[i], "--controls") == 0)
            open_test_window(WT_CONTROLS);
        else if (strcmp(argv[i], "--cursors") == 0)
            open_test_window(WT_CURSORS);
        else if (strcmp(argv[i], "--dialogs") == 0)
            open_test_window(WT_DIALOGS);
    }

    for (;;) {
        if (ui_wait_event(&ev) <= 0)
            continue;

        if (ev.type == UI_EV_CLOSE) {
            if (ev.win == (uint16_t)g_main)
                break;
            close_win_id((int)ev.win);
            continue;
        }

        if (ev.type == UI_EV_TIMER) {
            if (ev.key == TIMER_TOAST_HIDE && g_wins[WT_TOAST] > 0) {
                close_win_id(g_wins[WT_TOAST]);
                continue;
            }
            if (ev.key == TIMER_TOOLTIP_HIDE && g_wins[WT_TOOLTIP] > 0) {
                close_win_id(g_wins[WT_TOOLTIP]);
                continue;
            }
            if (ev.key == TIMER_CARET_BLINK && g_wins[WT_CONTROLS] > 0) {
                ui_timer_set(g_wins[WT_CONTROLS], TIMER_CARET_BLINK, 500);
                if (g_ctrl_focus.focused == 0 && ui_win_content(g_wins[WT_CONTROLS], &c) == 0) {
                    ctrl_rects_t cr;
                    g_ctrl_tf.caret_on = g_ctrl_tf.caret_on ? 0 : 1;
                    ctrl_layout(&c, &cr);
                    ui_win_invalidate(g_wins[WT_CONTROLS], &cr.tf);
                }
                continue;
            }
            /* Scroll-controller timers fall through to the window handlers. */
        }

        if (ev.type == UI_EV_MINIMIZE) {
            set_status(ev.key ? "Minimized (click btn to restore)" : "Restored");
            continue;
        }
        if (ev.type == UI_EV_SHADE) {
            set_status(ev.key ? "Window shaded" : "Window unshaded");
            continue;
        }
        if (ev.type == UI_EV_RESIZE) {
            set_status("Window resized");
            continue;
        }

        if (ev.type == UI_EV_MENU) {
            note_menu_cmd(ev.key);
            if (ev.key == CMD_CLOSE) {
                if (ev.win == (uint16_t)g_main)
                    break;
                close_win_id((int)ev.win);
            } else if (ev.key == CMD_SPAWN) {
                char *cargv[3];
                cargv[0] = "crisp-gui-lab";
                cargv[1] = "--client";
                cargv[2] = 0;
                if (crisp_spawn("/bin/crisp-gui-lab", 2, cargv, 0) >= 0)
                    set_status("Spawned GUI client");
                else
                    set_status("Spawn client failed");
            } else if (ev.key == CMD_COPY) {
                if (g_wins[WT_RICHTEXT] > 0)
                    rt_copy_selection(&g_rt_doc);
                else if (g_ctrl_tf.len)
                    ui_clip_set(UI_CLIP_TEXT, g_ctrl_tf.buf, g_ctrl_tf.len);
                set_status("Copied to clipboard");
            } else if (ev.key == CMD_CUT) {
                if (g_ctrl_tf.len) {
                    ui_clip_set(UI_CLIP_TEXT, g_ctrl_tf.buf, g_ctrl_tf.len);
                    g_ctrl_tf.buf[0] = '\0';
                    g_ctrl_tf.len = 0;
                    g_ctrl_tf.cursor = 0;
                    g_ctrl_tf.sel = 0;
                }
                set_status("Cut to clipboard");
            } else if (ev.key == CMD_PASTE) {
                char tmp[64];
                int n = ui_clip_get(UI_CLIP_TEXT, tmp, sizeof(tmp) - 1);
                if (n > 0) {
                    tmp[n] = '\0';
                    strncpy(g_ctrl_text, tmp, sizeof(g_ctrl_text) - 1);
                    g_ctrl_text[sizeof(g_ctrl_text) - 1] = '\0';
                    g_ctrl_tf.len = (uint16_t)strlen(g_ctrl_text);
                    g_ctrl_tf.cursor = g_ctrl_tf.len;
                    g_ctrl_tf.sel = g_ctrl_tf.cursor;
                    snprintf(g_clip_msg, sizeof(g_clip_msg), "Pasted: %s", tmp);
                }
                set_status("Pasted clipboard");
            } else if (ev.key == CMD_OPEN) {
                static const ui_file_type_t text_types[] = {
                    { "Text", "text/plain", ".txt" }
                };
                char path[512];
                ui_file_browser_set_app("crisp-gui-lab");
                path[0] = '\0';
                if (ui_open_file_types(path, sizeof(path), text_types, 1) == 0)
                    set_status(path);
            } else if (ev.key == CMD_SAVE) {
                static const ui_file_type_t text_types[] = {
                    { "Text", "text/plain", ".txt" }
                };
                char path[512];
                ui_file_browser_set_app("crisp-gui-lab");
                strncpy(path, "untitled.txt", sizeof(path) - 1);
                path[sizeof(path) - 1] = '\0';
                if (ui_save_file_types(path, sizeof(path), text_types, 1) == 0)
                    set_status(path);
            }
            continue;
        }

        if (ev.type == UI_EV_CONTEXT) {
            set_status("Context click (no menu)");
            continue;
        }

        if (ev.type == UI_EV_DOUBLE_CLICK) {
            set_status("Double-click");
            continue;
        }

        if (ev.type == UI_EV_HOTKEY) {
            set_status("Hotkey Cmd-Space");
            continue;
        }

        if (ev.win == (uint16_t)g_wins[WT_SETTINGS] &&
            ui_win_content(g_wins[WT_SETTINGS], &c) == 0) {
            gfx_rect_t tb, bc, side, split, tabs, page, st;
            prefs_init();
            prefs_layout(&c, &tb, &bc, &side, &split, &tabs, &page, &st);
            if (ui_w_split_event(&split, &g_pref_split, &ev) ||
                ui_w_sidebar_event(&side, &g_pref_sb, &ev) ||
                ui_w_tabs_event(&tabs, &g_pref_tabs_w, &ev) ||
                ui_w_toolbar_event(&tb, &g_pref_toolbar, &ev) ||
                ui_w_breadcrumb_event(&bc, &g_pref_bc, &ev)) {
                if (g_pref_sb.selected > 0)
                    ui_w_pages_set(&g_pref_pages, g_pref_sb.selected - 1);
                if (g_pref_tabs_w.selected >= 0)
                    ui_w_pages_set(&g_pref_pages, g_pref_tabs_w.selected);
                ui_win_invalidate(g_wins[WT_SETTINGS], 0);
                continue;
            }
            if (g_pref_pages.selected == 0) {
                gfx_rect_t row = page;
                gfx_rect_t cb = gfx_rect_split_top(&row, 16, 2);
                gfx_rect_t ds = gfx_rect_split_top(&row, 16, 2);
                if (ui_w_checkbox_event(&cb, &g_pref_cb, &ev) ||
                    ui_w_disclose_event(&ds, &g_pref_disc, &ev)) {
                    ui_win_invalidate(g_wins[WT_SETTINGS], &page);
                    continue;
                }
            } else if (g_pref_pages.selected == 1) {
                if (ui_w_textview_event(&page, &g_pref_tv, &ev))
                    continue;
            } else if (ui_w_table_event(&page, &g_pref_table, &ev)) {
                continue;
            }
        }

        if (ev.win == (uint16_t)g_wins[WT_DIALOGS] &&
            (ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_UP)) {
            gfx_rect_t r;
            r.x = 8; r.w = 90; r.h = 18;
            r.y = 8;
            if (ui_w_button_event(&r, &g_dlg_alert, &ev) == 2)
                ui_alert("Alert", "This is a system alert.");
            r.y = 30;
            if (ui_w_button_event(&r, &g_dlg_confirm, &ev) == 2)
                set_status(ui_confirm("Confirm", "Proceed?") ? "Confirmed" : "Cancelled");
            r.y = 52;
            if (ui_w_button_event(&r, &g_dlg_open, &ev) == 2) {
                static const ui_file_type_t text_types[] = {
                    { "Text", "text/plain", ".txt" }
                };
                char path[512];
                ui_file_browser_set_app("crisp-gui-lab");
                path[0] = '\0';
                if (ui_open_file_types(path, sizeof(path), text_types, 1) == 0)
                    set_status(path);
            }
            r.y = 74;
            if (ui_w_button_event(&r, &g_dlg_save, &ev) == 2) {
                static const ui_file_type_t text_types[] = {
                    { "Text", "text/plain", ".txt" }
                };
                char path[512];
                ui_file_browser_set_app("crisp-gui-lab");
                strncpy(path, "untitled.txt", sizeof(path) - 1);
                path[sizeof(path) - 1] = '\0';
                if (ui_save_file_types(path, sizeof(path), text_types, 1) == 0)
                    set_status(path);
            }
            r.y = 96;
            if (ui_w_button_event(&r, &g_dlg_prog, &ev) == 2) {
                int pw = ui_progress_dialog("Working");
                int v;
                for (v = 0; v <= 10; v++)
                    ui_progress_set(pw, v, 10);
                ui_progress_close(pw);
                set_status("Progress done");
            }
            r.y = 118;
            if (ui_w_button_event(&r, &g_dlg_prompt, &ev) == 2) {
                char name[24];
                strncpy(name, "untitled", sizeof(name) - 1);
                name[sizeof(name) - 1] = '\0';
                if (ui_prompt("Prompt", "Name:", name, (int)sizeof(name)) == 0)
                    set_status(name);
                else
                    set_status("Prompt cancelled");
            }
            r.y = 140;
            if (ui_w_button_event(&r, &g_dlg_choice, &ev) == 2) {
                int pick = ui_choice_picker("Mouse speed", g_choice_items, 4,
                                            g_choice_sel, 0);
                if (pick >= 0 && pick < 4) {
                    char msg[40];
                    g_choice_sel = pick;
                    snprintf(msg, sizeof(msg), "Choice: %s", g_choice_items[pick]);
                    set_status(msg);
                } else {
                    set_status("Choice cancelled");
                }
            }
            {
                gfx_rect_t br = { 108, 96, 136, 18 };
                if (ui_w_button_event(&br, &g_dlg_busy, &ev) == 2) {
                    ui_busy_begin("Processing heavy task...", UI_BUSY_CRITICAL);
                    usleep(1500000);
                    ui_busy_update("Almost done...");
                    usleep(1500000);
                    ui_busy_end();
                    set_status("Critical wait done");
                }
            }
            ui_win_invalidate(g_wins[WT_DIALOGS], 0);
            continue;
        }

        if (ev.win == (uint16_t)g_wins[WT_CLIP]) {
            if (ev.type == UI_EV_MOUSE_DOWN && ev.x >= 4 && ev.x < 104 &&
                ev.y >= 24 && ev.y < 40) {
                g_dnd_armed = 1;
                ui_dnd_begin(UI_CLIP_URI, g_dnd_row, (uint16_t)strlen(g_dnd_row));
                set_status("Dragging file row");
            }
            if (ev.type == UI_EV_DROP) {
                char buf[64];
                char mime[UI_MIME_MAX_LEN];
                int n = ui_dnd_get_ex(buf, sizeof(buf) - 1, mime, sizeof(mime));
                if (n > 0) {
                    buf[n] = '\0';
                    snprintf(g_drop_msg, sizeof(g_drop_msg), "%s", buf);
                    ui_clip_set(UI_CLIP_TEXT, buf, (uint16_t)n);
                    snprintf(g_clip_msg, sizeof(g_clip_msg), "Pasted [%s]", mime);
                    set_status("Dropped & pasted text");
                }
                ui_win_invalidate(g_wins[WT_CLIP], 0);
            }
            if (ev.type == UI_EV_KEY && (ev.mods & UI_MOD_CMD) &&
                (ev.key == 'c' || ev.key == 'C')) {
                ui_clip_set(UI_CLIP_TEXT, g_dnd_row, (uint16_t)strlen(g_dnd_row));
                snprintf(g_clip_msg, sizeof(g_clip_msg), "Copied %s", g_dnd_row);
                ui_win_invalidate(g_wins[WT_CLIP], 0);
            }
            if (ev.type == UI_EV_KEY && (ev.mods & UI_MOD_CMD) &&
                (ev.key == 'v' || ev.key == 'V')) {
                char tmp[40];
                int n = ui_clip_get(UI_CLIP_TEXT, tmp, sizeof(tmp) - 1);
                if (n > 0) {
                    tmp[n] = '\0';
                    snprintf(g_clip_msg, sizeof(g_clip_msg), "Paste: %s", tmp);
                    ui_win_invalidate(g_wins[WT_CLIP], 0);
                }
            }
        }

        if (ev.win == (uint16_t)g_wins[WT_CURSORS] &&
            (ev.type == UI_EV_MOUSE_MOVE || ev.type == UI_EV_MOUSE_DOWN)) {
            int i;
            int hit = -1;
            for (i = 0; i < UI_CURSOR_COUNT; i++) {
                if (ev.x >= 8 && ev.x < 108 && ev.y >= 6 + i * 18 && ev.y < 22 + i * 18) {
                    hit = i;
                    break;
                }
            }
            if (hit >= 0) {
                ui_set_cursor(hit);
                if (g_cursor_sel != hit) {
                    gfx_rect_t old_r, new_r;
                    old_r.x = 8; old_r.y = (int16_t)(6 + g_cursor_sel * 18);
                    old_r.w = 100; old_r.h = 16;
                    new_r.x = 8; new_r.y = (int16_t)(6 + hit * 18);
                    new_r.w = 100; new_r.h = 16;
                    g_cursor_sel = hit;
                    ui_win_invalidate(g_wins[WT_CURSORS], &old_r);
                    ui_win_invalidate(g_wins[WT_CURSORS], &new_r);
                }
            }
        }

        if (ev.win == (uint16_t)g_wins[WT_SOUND] &&
            (ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_UP)) {
            gfx_rect_t r;
            r.x = 8; r.y = 12; r.w = 70; r.h = 18;
            if (ui_w_button_event(&r, &g_snd_beep, &ev) == 2)
                crisp_beep();
            r.x = 86;
            if (ui_w_button_event(&r, &g_snd_pcm, &ev) == 2) {
                uint8_t pcm[64];
                int fd, i;
                for (i = 0; i < 64; i++)
                    pcm[i] = (i & 4) ? 0xC0 : 0x40;
                crisp_snd_play(pcm, 64);
                fd = open("/dev/dsp", O_WRONLY);
                if (fd >= 0) {
                    write(fd, pcm, 64);
                    close(fd);
                }
            }
            ui_win_invalidate(g_wins[WT_SOUND], 0);
            continue;
        }

        if (ev.win == (uint16_t)g_wins[WT_DRAG_ICONS] &&
            ui_win_content(g_wins[WT_DRAG_ICONS], &c) == 0) {
            if (ev.type == UI_EV_MOUSE_DOWN) {
                int j;
                g_drag_idx = -1;
                for (j = 2; j >= 0; j--) {
                    if (ev.x >= g_drag_items[j].x && ev.x < g_drag_items[j].x + 36 &&
                        ev.y >= g_drag_items[j].y && ev.y < g_drag_items[j].y + 46) {
                        gfx_rect_t ol;
                        g_drag_idx = j;
                        g_drag_off_x = (int16_t)(ev.x - g_drag_items[j].x);
                        g_drag_off_y = (int16_t)(ev.y - g_drag_items[j].y);
                        g_drag_cur_x = g_drag_items[j].x;
                        g_drag_cur_y = g_drag_items[j].y;
                        ui_capture_set(g_wins[WT_DRAG_ICONS]);
                        ol.x = g_drag_cur_x; ol.y = g_drag_cur_y;
                        ol.w = 32; ol.h = 32;
                        ui_outline_show(g_wins[WT_DRAG_ICONS], &ol);
                        break;
                    }
                }
                continue;
            }
            if (ev.type == UI_EV_MOUSE_MOVE && g_drag_idx >= 0 && (ev.buttons & 1)) {
                if (ev.x < 0 || ev.y < 0 || ev.x >= c.w || ev.y >= c.h) {
                    /* Left the window: hand off to kernel MIME drag-and-drop */
                    drag_icon_item_t *it = &g_drag_items[g_drag_idx];
                    ui_outline_hide();
                    ui_capture_release();
                    ui_dnd_begin_ex(it->mime, it->payload, (uint16_t)strlen(it->payload));
                    set_status("Dragging icon (MIME)");
                    g_drag_idx = -1;
                } else {
                    gfx_rect_t ol;
                    int nx = ev.x - g_drag_off_x;
                    int ny = ev.y - g_drag_off_y;
                    if (nx < 2) nx = 2;
                    if (ny < 2) ny = 2;
                    if (nx > c.w - 36) nx = c.w - 36;
                    if (ny > c.h - 48) ny = c.h - 48;
                    if (nx != g_drag_cur_x || ny != g_drag_cur_y) {
                        g_drag_cur_x = (int16_t)nx;
                        g_drag_cur_y = (int16_t)ny;
                        ol.x = g_drag_cur_x; ol.y = g_drag_cur_y;
                        ol.w = 32; ol.h = 32;
                        ui_outline_show(g_wins[WT_DRAG_ICONS], &ol);
                    }
                }
                continue;
            }
            if (ev.type == UI_EV_MOUSE_UP && g_drag_idx >= 0) {
                ui_outline_hide();
                ui_capture_release();
                g_drag_items[g_drag_idx].x = g_drag_cur_x;
                g_drag_items[g_drag_idx].y = g_drag_cur_y;
                g_drag_idx = -1;
                ui_win_invalidate(g_wins[WT_DRAG_ICONS], 0);
                continue;
            }
        }

        if (ev.win == (uint16_t)g_wins[WT_PATTERNS] && ev.type == UI_EV_MOUSE_UP) {
            ui_title_pats_t tp;
            int pick = -1;
            if (ev.x >= 6 && ev.x < 118 && ev.y >= 6 && ev.y < 24) {
                pick = ui_choice_picker("Window background", g_pat_labels,
                                        PAT_CHOICE_N, g_pat_bg_idx, 0);
                if (pick >= 0 && pick < PAT_CHOICE_N) {
                    g_pat_bg_idx = pick;
                    ui_win_set_bg_pat(g_wins[WT_PATTERNS], g_pat_choices[g_pat_bg_idx], 0);
                }
                ui_win_raise(g_wins[WT_PATTERNS]);
                ui_win_invalidate(g_wins[WT_PATTERNS], 0);
            } else if (ev.x >= 126 && ev.x < 238 && ev.y >= 6 && ev.y < 24) {
                pick = ui_choice_picker("Box pattern", g_pat_labels,
                                        PAT_CHOICE_N, g_pat_box_idx, 0);
                if (pick >= 0 && pick < PAT_CHOICE_N)
                    g_pat_box_idx = pick;
                ui_win_raise(g_wins[WT_PATTERNS]);
                ui_win_invalidate(g_wins[WT_PATTERNS], 0);
            } else if (ev.x >= 6 && ev.x < 118 && ev.y >= 28 && ev.y < 46) {
                pick = ui_choice_picker("Active title", g_pat_labels,
                                        PAT_CHOICE_N, g_pat_act_ti_idx, 0);
                if (pick >= 0 && pick < PAT_CHOICE_N)
                    g_pat_act_ti_idx = pick;
                tp.active_pat = (int16_t)g_pat_choices[g_pat_act_ti_idx];
                tp.inactive_pat = (int16_t)g_pat_choices[g_pat_inact_ti_idx];
                tp.active_custom = 0;
                tp.inactive_custom = 0;
                ui_win_set_title_pat(g_wins[WT_PATTERNS], &tp);
                ui_win_raise(g_wins[WT_PATTERNS]);
                ui_win_invalidate(g_wins[WT_PATTERNS], 0);
            } else if (ev.x >= 126 && ev.x < 238 && ev.y >= 28 && ev.y < 46) {
                pick = ui_choice_picker("Inactive title", g_pat_labels,
                                        PAT_CHOICE_N, g_pat_inact_ti_idx, 0);
                if (pick >= 0 && pick < PAT_CHOICE_N)
                    g_pat_inact_ti_idx = pick;
                tp.active_pat = (int16_t)g_pat_choices[g_pat_act_ti_idx];
                tp.inactive_pat = (int16_t)g_pat_choices[g_pat_inact_ti_idx];
                tp.active_custom = 0;
                tp.inactive_custom = 0;
                ui_win_set_title_pat(g_wins[WT_PATTERNS], &tp);
                ui_win_raise(g_wins[WT_PATTERNS]);
                ui_win_invalidate(g_wins[WT_PATTERNS], 0);
            }
            continue;
        }

        if (ev.win == (uint16_t)g_wins[WT_CONTROLS] &&
            (ev.type == UI_EV_KEY || ev.type == UI_EV_MOUSE_DOWN ||
             ev.type == UI_EV_MOUSE_MOVE || ev.type == UI_EV_MOUSE_UP ||
             ev.type == UI_EV_DOUBLE_CLICK) &&
            ui_win_content(g_wins[WT_CONTROLS], &c) == 0) {
            ctrl_rects_t cr;
            int handled = 0;

            ctrl_layout(&c, &cr);
            ctrl_sync_focus();

            /* Open dropdown gets first dibs on events */
            if (g_ctrl_dd.open) {
                if (ui_w_dropdown_event(&cr.dd, &g_ctrl_dd, &ev)) {
                    ui_win_invalidate(g_wins[WT_CONTROLS], 0);
                    continue;
                }
            }

            if (ev.type == UI_EV_KEY && ui_focus_handle_key(&g_ctrl_focus, &ev)) {
                g_ctrl_tf.caret_on = 1;
                ctrl_sync_focus();
                ui_win_invalidate(g_wins[WT_CONTROLS], 0);
                continue;
            }

            /* Click focuses the clicked control */
            if (ev.type == UI_EV_MOUSE_DOWN) {
                int new_f = g_ctrl_focus.focused;
                if (gfx_rect_contains(&cr.tf, ev.x, ev.y)) new_f = 0;
                else if (gfx_rect_contains(&cr.dd, ev.x, ev.y)) new_f = 1;
                else if (gfx_rect_contains(&cr.cb1, ev.x, ev.y)) new_f = 2;
                else if (gfx_rect_contains(&cr.cb2, ev.x, ev.y)) new_f = 3;
                else if (gfx_rect_contains(&cr.rb[0], ev.x, ev.y)) new_f = 4;
                else if (gfx_rect_contains(&cr.rb[1], ev.x, ev.y)) new_f = 5;
                else if (gfx_rect_contains(&cr.rb[2], ev.x, ev.y)) new_f = 6;
                else if (gfx_rect_contains(&cr.list, ev.x, ev.y)) new_f = 7;
                if (new_f != g_ctrl_focus.focused) {
                    g_ctrl_focus.focused = (int16_t)new_f;
                    ctrl_sync_focus();
                    ui_win_invalidate(g_wins[WT_CONTROLS], 0);
                }
            }

            if (ui_w_textfield_event(&cr.tf, &g_ctrl_tf, &ev)) {
                handled = 1;
            } else if (ui_w_dropdown_event(&cr.dd, &g_ctrl_dd, &ev)) {
                ui_win_invalidate(g_wins[WT_CONTROLS], 0);
                handled = 1;
            } else if (ui_w_checkbox_event(&cr.cb1, &g_ctrl_cb1, &ev)) {
                handled = 1;
            } else if (ui_w_checkbox_event(&cr.cb2, &g_ctrl_cb2, &ev)) {
                handled = 1;
            } else if (ui_w_list_event(&cr.list, &g_ctrl_list, &ev)) {
                ui_win_invalidate(g_wins[WT_CONTROLS], &cr.pb);
                handled = 1;
            } else {
                for (i = 0; i < 3; i++) {
                    if (ui_w_radio_event(&cr.rb[i], &g_ctrl_rb[i], &g_ctrl_radio_val, &ev)) {
                        ui_win_invalidate(g_wins[WT_CONTROLS], 0);
                        handled = 1;
                        break;
                    }
                }
            }
            if (handled)
                continue;
            /* Don't let 'q' quit the app while typing in the focused text field */
            if (ev.type == UI_EV_KEY && g_ctrl_focus.focused == 0 && ev.key != UI_KEY_ESC)
                continue;
        }

        if (ev.type == UI_EV_KEY) {
            if (g_wins[WT_SYS_MODAL] > 0) {
                if (ev.key == UI_KEY_ENTER) {
                    close_win_id(g_wins[WT_SYS_MODAL]);
                    set_status("Sys Modal: OK");
                } else if (ev.key == UI_KEY_ESC) {
                    close_win_id(g_wins[WT_SYS_MODAL]);
                    set_status("Sys Modal: Cancelled");
                }
                continue;
            }
            if (g_wins[WT_FULLSCREEN] > 0 && ev.key == UI_KEY_ESC) {
                close_win_id(g_wins[WT_FULLSCREEN]);
                continue;
            }
            if (g_wins[WT_MODAL] > 0 && ev.win == (uint16_t)g_wins[WT_MODAL]) {
                if (ev.key == UI_KEY_ENTER) {
                    close_win_id(g_wins[WT_MODAL]);
                    set_status("Modal: OK (Enter)");
                } else if (ev.key == UI_KEY_ESC) {
                    close_win_id(g_wins[WT_MODAL]);
                    set_status("Modal: Cancelled (Esc)");
                }
                continue;
            }
            if (ev.key == UI_KEY_ESC || ev.key == 'q' || ev.key == 'Q')
                break;
            continue;
        }

        if (ev.win == (uint16_t)g_wins[WT_DOC] &&
            ui_win_content(g_wins[WT_DOC], &c) == 0) {
            gfx_rect_t inner, sb_r;
            doc_scroll_geometry(&c, &inner, &sb_r);
            if (ui_scroll_view_event(&g_doc_view, &ev))
                continue;
        }

        if (ev.win == (uint16_t)g_wins[WT_FONTS] &&
            ui_win_content(g_wins[WT_FONTS], &c) == 0) {
            gfx_rect_t list_r, sb_r, spec_r, sbtns[6], inner;
            font_layout(&c, &list_r, &sb_r, &spec_r, sbtns);
            font_scroll_geometry(&c, &inner, &sb_r);
            if (ui_scroll_view_event(&g_font_view, &ev))
                continue;
            if (ev.type == UI_EV_MOUSE_DOWN) {
                static const uint32_t sflags[6] = {
                    GFX_TEXT_BOLD, GFX_TEXT_ITALIC, GFX_TEXT_UNDERLINE,
                    GFX_TEXT_STRIKE, GFX_TEXT_DIM, GFX_TEXT_INVERT
                };
                if (gfx_rect_contains(&list_r, ev.x, ev.y)) {
                    int row = (ev.y - list_r.y - 2) / 14;
                    int idx = (int)ui_scroll_view_pos(&g_font_view) + row;
                    if (idx >= 0 && idx < gfx_font_count() && idx != g_font_sel) {
                        g_font_sel = idx;
                        ui_win_invalidate(g_wins[WT_FONTS], &list_r);
                        ui_win_invalidate(g_wins[WT_FONTS], &spec_r);
                    }
                    continue;
                }
                for (i = 0; i < 6; i++) {
                    if (gfx_rect_contains(&sbtns[i], ev.x, ev.y)) {
                        g_font_style ^= sflags[i];
                        ui_win_invalidate(g_wins[WT_FONTS], &sbtns[i]);
                        ui_win_invalidate(g_wins[WT_FONTS], &spec_r);
                        break;
                    }
                }
                if (i < 6)
                    continue;
            }
        }

        if (ev.win == (uint16_t)g_wins[WT_RICHTEXT] && ev.type == UI_EV_KEY) {
            if (ev.key == '/' ) {
                rt_search(&g_rt_doc, "the");
                ui_win_invalidate(g_wins[WT_RICHTEXT], 0);
                continue;
            }
            if (rt_handle_key(&g_rt_doc, ev.key, ev.mods)) {
                gfx_rect_t box_r, view_r, sb_r;
                if (ui_win_content(g_wins[WT_RICHTEXT], &c) == 0) {
                    rt_win_layout(&c, &box_r, &view_r, &sb_r);
                    if (ui_win_begin_scroll(g_wins[WT_RICHTEXT]) == 0) {
                        rt_draw(&g_rt_doc, &view_r, ui_scroll_view_pos(&g_rt_view));
                        ui_win_end_draw();
                    } else {
                        ui_win_invalidate(g_wins[WT_RICHTEXT], &view_r);
                    }
                    (void)box_r;
                    (void)sb_r;
                }
                continue;
            }
        }

        if (ev.win == (uint16_t)g_wins[WT_RICHTEXT] &&
            ui_win_content(g_wins[WT_RICHTEXT], &c) == 0) {
            gfx_rect_t box_r, view_r, sb_r;
            int32_t rt_pos;
            rt_win_layout(&c, &box_r, &view_r, &sb_r);
            rt_scroll_geometry(&c, &view_r, &sb_r);
            if (ui_scroll_view_event(&g_rt_view, &ev))
                continue;
            rt_pos = ui_scroll_view_pos(&g_rt_view);
            if (ev.type == UI_EV_MOUSE_DOWN && gfx_rect_contains(&view_r, ev.x, ev.y)) {
                rt_hit_t hit;
                if (rt_hit_test(&g_rt_doc, &view_r, rt_pos, ev.x, ev.y, &hit) == 0) {
                    if (hit.link_id == 1) {
                        open_test_window(WT_FONTS);
                        set_status("Link: opened Font Browser");
                    } else if (hit.link_id == 2) {
                        if (ui_win_begin_scroll(g_wins[WT_RICHTEXT]) == 0) {
                            rt_select_update(&g_rt_doc, &view_r, rt_pos, -1, -1);
                            ui_win_end_draw();
                        } else {
                            g_rt_doc.sel_start = -1;
                            g_rt_doc.sel_end = -1;
                            ui_win_invalidate(g_wins[WT_RICHTEXT], &view_r);
                        }
                        set_status("Link: cleared selection");
                    } else {
                        if (ui_win_begin_scroll(g_wins[WT_RICHTEXT]) == 0) {
                            rt_select_update(&g_rt_doc, &view_r, rt_pos,
                                             hit.char_index, hit.char_index);
                            ui_win_end_draw();
                        } else {
                            g_rt_doc.sel_start = hit.char_index;
                            g_rt_doc.sel_end = hit.char_index;
                            ui_win_invalidate(g_wins[WT_RICHTEXT], &view_r);
                        }
                        g_rt_selecting = 1;
                    }
                }
                continue;
            }
            if (ev.type == UI_EV_MOUSE_MOVE && !g_rt_selecting) {
                rt_hit_t hit;
                uint16_t old = g_rt_doc.hover_link;
                if (rt_hit_test(&g_rt_doc, &view_r, rt_pos, ev.x, ev.y, &hit) == 0)
                    g_rt_doc.hover_link = hit.link_id;
                else
                    g_rt_doc.hover_link = 0;
                ui_set_cursor(g_rt_doc.hover_link ? UI_CURSOR_HAND : UI_CURSOR_IBEAM);
                if (old != g_rt_doc.hover_link)
                    ui_win_invalidate(g_wins[WT_RICHTEXT], &view_r);
            }
            if (ev.type == UI_EV_MOUSE_MOVE && g_rt_selecting) {
                rt_hit_t hit;
                ui_set_cursor(g_rt_doc.hover_link ? UI_CURSOR_HAND : UI_CURSOR_IBEAM);
                if (rt_hit_test(&g_rt_doc, &view_r, rt_pos, ev.x, ev.y, &hit) == 0 &&
                    hit.char_index != g_rt_doc.sel_end) {
                    if (ui_win_begin_scroll(g_wins[WT_RICHTEXT]) == 0) {
                        rt_select_update(&g_rt_doc, &view_r, rt_pos,
                                         g_rt_doc.sel_start, hit.char_index);
                        ui_win_end_draw();
                    } else {
                        g_rt_doc.sel_end = hit.char_index;
                        ui_win_invalidate(g_wins[WT_RICHTEXT], &view_r);
                    }
                }
                continue;
            }
            if (ev.type == UI_EV_MOUSE_UP && g_rt_selecting) {
                g_rt_selecting = 0;
                continue;
            }
        }

        if (ev.type == UI_EV_MOUSE_DOWN) {
            if (ev.win == (uint16_t)g_wins[WT_FULLSCREEN]) {
                close_win_id(g_wins[WT_FULLSCREEN]);
                continue;
            }
            if (ev.win == (uint16_t)g_main && ui_win_content(g_main, &c) == 0) {
                g_pressed_btn = -1;
                for (i = 0; i < LAUNCHER_COUNT; i++) {
                    gfx_rect_t br;
                    launcher_btn_rect(&c, i, &br);
                    if (gfx_rect_contains(&br, ev.x, ev.y)) {
                        g_pressed_btn = i;
                        ui_win_invalidate(g_main, &br);
                        break;
                    }
                }
            } else if (ev.win == (uint16_t)g_wins[WT_MODAL] &&
                       ui_win_content(g_wins[WT_MODAL], &c) == 0) {
                gfx_rect_t ok, cancel;
                modal_btn_rects(&c, &ok, &cancel);
                if (gfx_rect_contains(&ok, ev.x, ev.y)) {
                    g_modal_pressed = 0;
                    ui_win_invalidate(g_wins[WT_MODAL], &ok);
                } else if (gfx_rect_contains(&cancel, ev.x, ev.y)) {
                    g_modal_pressed = 1;
                    ui_win_invalidate(g_wins[WT_MODAL], &cancel);
                }
            } else if (ev.win == (uint16_t)g_wins[WT_SYS_MODAL] &&
                       ui_win_content(g_wins[WT_SYS_MODAL], &c) == 0) {
                gfx_rect_t ok, cancel;
                modal_btn_rects(&c, &ok, &cancel);
                if (gfx_rect_contains(&ok, ev.x, ev.y)) {
                    g_sysmodal_pressed = 0;
                    ui_win_invalidate(g_wins[WT_SYS_MODAL], &ok);
                } else if (gfx_rect_contains(&cancel, ev.x, ev.y)) {
                    g_sysmodal_pressed = 1;
                    ui_win_invalidate(g_wins[WT_SYS_MODAL], &cancel);
                }
            } else if (ev.win == (uint16_t)g_wins[WT_SETTINGS] &&
                       ui_win_content(g_wins[WT_SETTINGS], &c) == 0) {
                gfx_rect_t sb, sysb;
                settings_btn_rects(&c, &sb, &sysb);
                if (gfx_rect_contains(&sb, ev.x, ev.y)) {
                    g_side_pressed = 1;
                    ui_win_invalidate(g_wins[WT_SETTINGS], &sb);
                } else if (gfx_rect_contains(&sysb, ev.x, ev.y)) {
                    g_sys_btn_pressed = 1;
                    ui_win_invalidate(g_wins[WT_SETTINGS], &sysb);
                }
            }
            continue;
        }

        if (ev.type == UI_EV_MOUSE_UP) {
            if (g_side_pressed && g_wins[WT_SETTINGS] > 0) {
                gfx_rect_t sb, sysb;
                g_side_pressed = 0;
                if (ui_win_content(g_wins[WT_SETTINGS], &c) == 0) {
                    settings_btn_rects(&c, &sb, &sysb);
                    if (ev.win == (uint16_t)g_wins[WT_SETTINGS] &&
                        gfx_rect_contains(&sb, ev.x, ev.y)) {
                        g_btn_side = (g_btn_side == UI_TITLE_BTNS_LEFT)
                                     ? UI_TITLE_BTNS_RIGHT : UI_TITLE_BTNS_LEFT;
                        ui_set_title_btn_side(g_btn_side);
                    }
                    ui_win_invalidate(g_wins[WT_SETTINGS], &sb);
                }
            }
            if (g_sys_btn_pressed && g_wins[WT_SETTINGS] > 0) {
                gfx_rect_t sb, sysb;
                g_sys_btn_pressed = 0;
                if (ui_win_content(g_wins[WT_SETTINGS], &c) == 0) {
                    settings_btn_rects(&c, &sb, &sysb);
                    ui_win_invalidate(g_wins[WT_SETTINGS], &sysb);
                    if (ev.win == (uint16_t)g_wins[WT_SETTINGS] &&
                        gfx_rect_contains(&sysb, ev.x, ev.y))
                        open_test_window(WT_SYS_MODAL);
                }
            }
            if (g_sysmodal_pressed >= 0 && g_wins[WT_SYS_MODAL] > 0) {
                int sp = g_sysmodal_pressed;
                gfx_rect_t ok, cancel;
                g_sysmodal_pressed = -1;
                if (ui_win_content(g_wins[WT_SYS_MODAL], &c) == 0) {
                    modal_btn_rects(&c, &ok, &cancel);
                    if (sp == 0 && ev.win == (uint16_t)g_wins[WT_SYS_MODAL] &&
                        gfx_rect_contains(&ok, ev.x, ev.y)) {
                        close_win_id(g_wins[WT_SYS_MODAL]);
                        set_status("Sys Modal: OK");
                    } else if (sp == 1 && ev.win == (uint16_t)g_wins[WT_SYS_MODAL] &&
                               gfx_rect_contains(&cancel, ev.x, ev.y)) {
                        close_win_id(g_wins[WT_SYS_MODAL]);
                        set_status("Sys Modal: Cancel");
                    } else {
                        ui_win_invalidate(g_wins[WT_SYS_MODAL], 0);
                    }
                }
            }
            if (g_pressed_btn >= 0) {
                int idx = g_pressed_btn;
                gfx_rect_t br;
                g_pressed_btn = -1;
                if (ui_win_content(g_main, &c) == 0) {
                    launcher_btn_rect(&c, idx, &br);
                    ui_win_invalidate(g_main, &br);
                    if (ev.win == (uint16_t)g_main && gfx_rect_contains(&br, ev.x, ev.y))
                        open_test_window(idx);
                }
            }
            if (g_modal_pressed >= 0 && g_wins[WT_MODAL] > 0) {
                int mp = g_modal_pressed;
                gfx_rect_t ok, cancel;
                g_modal_pressed = -1;
                if (ui_win_content(g_wins[WT_MODAL], &c) == 0) {
                    modal_btn_rects(&c, &ok, &cancel);
                    if (mp == 0 && ev.win == (uint16_t)g_wins[WT_MODAL] &&
                        gfx_rect_contains(&ok, ev.x, ev.y)) {
                        close_win_id(g_wins[WT_MODAL]);
                        set_status("Modal: OK clicked");
                    } else if (mp == 1 && ev.win == (uint16_t)g_wins[WT_MODAL] &&
                               gfx_rect_contains(&cancel, ev.x, ev.y)) {
                        close_win_id(g_wins[WT_MODAL]);
                        set_status("Modal: Cancel clicked");
                    } else {
                        ui_win_invalidate(g_wins[WT_MODAL], 0);
                    }
                }
            }
            continue;
        }

        if (ev.type == UI_EV_REDRAW)
            draw_all();
    }

    for (i = 0; i < WT_COUNT; i++) {
        if (g_wins[i] > 0)
            ui_win_destroy(g_wins[i]);
    }
    ui_win_destroy(g_main);
    ui_shutdown();
    return 0;
}
