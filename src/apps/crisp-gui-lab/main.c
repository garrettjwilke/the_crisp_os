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
#include <stdio.h>
#include <string.h>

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
    WT_SYS_MODAL,
    WT_COUNT
};

#define LAUNCHER_COUNT 9

#define TIMER_TOAST_HIDE   1
#define TIMER_TOOLTIP_HIDE 2

enum {
    CMD_NEW = 1,
    CMD_OPEN,
    CMD_SAVE,
    CMD_CLOSE,
    CMD_CUT,
    CMD_COPY,
    CMD_PASTE,
    CMD_ABOUT,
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
    "Sys Modal"
};

static int g_main;
static int g_wins[WT_COUNT];
static ui_metrics_t g_m;
static ui_scrollbar_t g_doc_sb;
static int g_pressed_btn = -1;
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
    { CMD_CLOSE, 0, "Quit",  'q', UI_MOD_CMD, 0, 0 },
};

static const ui_menu_t g_lab_menus[] = {
    { "Lab", g_lab_items, 2 },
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
    int top_y = g_m.font_h + g_m.pad + 1 + g_m.pad;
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
        int sep_top = g_m.font_h + g_m.pad;
        int status_y = c.h - g_m.font_h;
        int sep_bot = status_y - g_m.pad;

        gfx_draw_text(0, 0, "Window type testbed (click to open/raise):");
        gfx_separator(0, sep_top, c.w, GFX_SEP_GRAY);

        for (i = 0; i < LAUNCHER_COUNT; i++) {
            gfx_rect_t br;
            uint32_t fl = (g_pressed_btn == i) ? UI_BUTTON_PRESSED : 0;
            if (g_wins[i] > 0)
                fl |= UI_BUTTON_DEFAULT;
            launcher_btn_rect(&c, i, &br);
            ui_draw_button(&br, g_labels[i], fl);
        }

        gfx_separator(0, sep_bot, c.w, GFX_SEP_H);
        gfx_draw_text(0, status_y, g_status);
    } while (ui_win_more_draw(g_main));
    ui_win_end_draw();
}

static void draw_doc_window(void)
{
    gfx_rect_t c;
    gfx_rect_t view, sb_r;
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
    g_doc_sb.content = 40;
    g_doc_sb.viewport = (view.h - 6) / line_h;
    if (g_doc_sb.viewport < 1) g_doc_sb.viewport = 1;
    if (g_doc_sb.pos > g_doc_sb.content - g_doc_sb.viewport) {
        g_doc_sb.pos = g_doc_sb.content - g_doc_sb.viewport;
        if (g_doc_sb.pos < 0) g_doc_sb.pos = 0;
    }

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

static void draw_settings_window(void)
{
    gfx_rect_t c;
    gfx_rect_t box;
    gfx_rect_t sw;
    gfx_rect_t sb, sysb;
    int i;
    static const uint32_t pats[4] = {
        GFX_PAT_WHITE, GFX_PAT_LTGRAY, GFX_PAT_GRAY, GFX_PAT_DKGRAY
    };

    if (g_wins[WT_SETTINGS] <= 0)
        return;
    if (ui_win_begin_draw(g_wins[WT_SETTINGS]) != 0)
        return;
    if (ui_win_content(g_wins[WT_SETTINGS], &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    do {
        gfx_draw_text(0, 0, "Fixed Settings: no menu arrow");
        gfx_separator(0, 18, c.w, GFX_SEP_DOUBLE | GFX_SEP_GRAY);

        box.x = 0;
        box.y = 26;
        box.w = c.w;
        box.h = 44;
        gfx_box(&box, GFX_BOX_INSET, GFX_PAT_LTGRAY);
        gfx_draw_text(8, 34, "Close + Minimize only.");
        gfx_draw_text(8, 50, "No resize grip.");

        gfx_draw_text(0, 78, "Fill patterns:");
        for (i = 0; i < 4; i++) {
            sw.x = (int16_t)(i * 34);
            sw.y = 96;
            sw.w = 28;
            sw.h = 16;
            gfx_box(&sw, GFX_BOX_FILL, pats[i]);
        }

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
        gfx_draw_text(0, 0, "Toast notification");
        gfx_draw_text(0, 16, "Close-only, auto-hides (4s)");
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

static void draw_all(void)
{
    int ids[16];
    int n = ui_win_order(ids, 16);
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
        else if (ids[i] == g_wins[WT_SYS_MODAL])  draw_sys_modal_window();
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
        memset(&g_doc_sb, 0, sizeof(g_doc_sb));
        g_doc_sb.content = 40;
        g_doc_sb.viewport = 6;
        g_doc_sb.step = 1;
        break;
    case WT_SETTINGS:
        d.type = UI_WIN_SETTINGS;
        d.x = 180; d.y = 60; d.w = 240; d.h = 192;
        d.title = "Settings (Fixed)";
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
        d.w = 224; d.h = 56;
        d.x = (int16_t)(wa.w - d.w - 10);
        d.y = (int16_t)(wa.h - d.h - 10);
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
    case WT_SYS_MODAL:
        d.type = UI_WIN_SYS_MODAL;
        d.w = 260; d.h = 132;
        d.x = (int16_t)((wa.w - d.w) / 2);
        d.y = (int16_t)((wa.h - d.h) / 2);
        d.title = "System Confirmation";
        break;
    default:
        return;
    }

    g_wins[wt] = ui_win_create(&d);
    if (g_wins[wt] > 0) {
        if (wt == WT_TOAST)
            ui_timer_set(g_wins[wt], TIMER_TOAST_HIDE, 4000);
        else if (wt == WT_TOOLTIP)
            ui_timer_set(g_wins[wt], TIMER_TOOLTIP_HIDE, 3000);
        else if (wt == WT_DOC) {
            ui_win_set_menu(g_wins[wt], g_doc_menus, 2, 0);
            ui_win_set_context_menu(g_wins[wt], g_ctx_items, 3);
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

    (void)argc;
    (void)argv;

    if (ui_init() != 0)
        return 1;
    ui_get_metrics(&g_m);

    memset(&desc, 0, sizeof(desc));
    desc.type = UI_WIN_SETTINGS;
    desc.x = 12;
    desc.y = 12;
    desc.w = 316;
    desc.h = 200;
    desc.title = "crisp-gui-lab";
    g_main = ui_win_create(&desc);
    if (g_main < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_menu(g_main, g_lab_menus, 1, UI_MENU_FIXED);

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
            if (ev.key == TIMER_TOAST_HIDE && g_wins[WT_TOAST] > 0)
                close_win_id(g_wins[WT_TOAST]);
            else if (ev.key == TIMER_TOOLTIP_HIDE && g_wins[WT_TOOLTIP] > 0)
                close_win_id(g_wins[WT_TOOLTIP]);
            continue;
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
            (ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_MOVE ||
             ev.type == UI_EV_MOUSE_UP) &&
            ui_win_content(g_wins[WT_DOC], &c) == 0) {
            gfx_rect_t view, sb_r;
            gfx_rect_t hdr;
            doc_layout(&c, &view, &sb_r);
            if (ui_scrollbar_event(&sb_r, &g_doc_sb, &ev)) {
                hdr.x = 0; hdr.y = 0; hdr.w = c.w; hdr.h = (int16_t)g_m.font_h;
                ui_win_invalidate(g_wins[WT_DOC], &hdr);
                ui_win_invalidate(g_wins[WT_DOC], &view);
                ui_win_invalidate(g_wins[WT_DOC], &sb_r);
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
