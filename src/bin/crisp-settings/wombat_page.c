/*
 * Dedicated Settings page for an attached open-wombat ADB-USB adapter.
 *
 * The kernel exposes detection and settings through the open-wombat ADB
 * extension (handler 0x77). Refresh re-probes the adapter and reloads the
 * kernel snapshot so a late attach or a failed transfer can recover in place.
 * It has two tabs: General (mouse/wheel settings) and Controllers (named
 * game controller keyboard-mapping profiles stored on the adapter).
 */
#include "wombat_page.h"
#include <stdio.h>
#include <string.h>

static crisp_open_wombat_t g_ow;
static int g_present;
static int g_last_err;
static char g_msg[72];
static int g_tab;            /* 0 = General, 1 = Controllers */

static crisp_gamepad_info_t g_gp;
static crisp_gamepad_profile_t g_prof;
static int g_cur_prof;
static int g_is_new;
static int g_unsaved;

static ui_list_t g_list;
static char g_list_text[CRISP_GP_MAX_PROFILES][40];
static const char *g_list_ptrs[CRISP_GP_MAX_PROFILES];
static char g_name_cache[CRISP_GP_MAX_PROFILES][CRISP_GP_NAME_LEN];
static uint8_t g_name_valid[CRISP_GP_MAX_PROFILES];

static const uint8_t g_scales[] = { 1, 2, 4, 8, 16 };
#define SCALE_COUNT 5
#define GP_COLS 2
#define GP_ROWS_PER_COL 10
#define GP_ROW_H 12

typedef struct {
    uint8_t code;
    const char *name;
} key_opt_t;

/* ADB keyboard keycodes exposed in the mapping picker. */
static const key_opt_t g_key_opts[] = {
    { CRISP_GP_KEY_NONE, "None" },
    { 0x00, "A" }, { 0x0B, "B" }, { 0x08, "C" }, { 0x02, "D" },
    { 0x0E, "E" }, { 0x03, "F" }, { 0x05, "G" }, { 0x04, "H" },
    { 0x22, "I" }, { 0x26, "J" }, { 0x28, "K" }, { 0x25, "L" },
    { 0x2E, "M" }, { 0x2D, "N" }, { 0x1F, "O" }, { 0x23, "P" },
    { 0x0C, "Q" }, { 0x0F, "R" }, { 0x01, "S" }, { 0x11, "T" },
    { 0x20, "U" }, { 0x09, "V" }, { 0x0D, "W" }, { 0x07, "X" },
    { 0x10, "Y" }, { 0x06, "Z" },
    { 0x1D, "0" }, { 0x12, "1" }, { 0x13, "2" }, { 0x14, "3" },
    { 0x15, "4" }, { 0x17, "5" }, { 0x16, "6" }, { 0x1A, "7" },
    { 0x1C, "8" }, { 0x19, "9" },
    { 0x31, "Space" }, { 0x24, "Return" }, { 0x35, "Escape" },
    { 0x33, "Backspace" }, { 0x30, "Tab" }, { 0x39, "Caps Lock" },
    { 0x1B, "-" }, { 0x18, "=" }, { 0x21, "[" }, { 0x1E, "]" },
    { 0x2A, "\\" }, { 0x0A, "#" }, { 0x29, ";" }, { 0x27, "'" },
    { 0x32, "`" }, { 0x2B, "," }, { 0x2F, "." }, { 0x2C, "/" },
    { 0x3B, "Left Arrow" }, { 0x3C, "Right Arrow" },
    { 0x3D, "Down Arrow" }, { 0x3E, "Up Arrow" },
    { 0x36, "Left Ctrl" }, { 0x37, "Left Cmd" },
    { 0x38, "Left Shift" }, { 0x3A, "Left Option" },
    { 0x7B, "Right Shift" }, { 0x7C, "Right Option" },
    { 0x7D, "Right Ctrl" },
    { 0x72, "Help" }, { 0x73, "Home" }, { 0x74, "Page Up" },
    { 0x75, "Forward Del" }, { 0x77, "End" }, { 0x79, "Page Down" },
    { 0x47, "Clear" },
    { 0x7A, "F1" }, { 0x78, "F2" }, { 0x63, "F3" }, { 0x76, "F4" },
    { 0x60, "F5" }, { 0x61, "F6" }, { 0x62, "F7" }, { 0x64, "F8" },
    { 0x65, "F9" }, { 0x6D, "F10" }, { 0x67, "F11" }, { 0x6F, "F12" },
    { 0x69, "F13" }, { 0x6B, "F14" }, { 0x71, "F15" }, { 0x6A, "F16" },
    { 0x6C, "F17" }, { 0x6E, "F18" }, { 0x70, "F19" },
    { 0x4B, "Kp /" }, { 0x43, "Kp *" }, { 0x4E, "Kp -" },
    { 0x45, "Kp +" }, { 0x4C, "Kp Enter" }, { 0x52, "Kp 0" },
    { 0x53, "Kp 1" }, { 0x54, "Kp 2" }, { 0x55, "Kp 3" },
    { 0x56, "Kp 4" }, { 0x57, "Kp 5" }, { 0x58, "Kp 6" },
    { 0x59, "Kp 7" }, { 0x5B, "Kp 8" }, { 0x5C, "Kp 9" },
    { 0x41, "Kp ." }, { 0x51, "Kp =" },
};
#define KEY_OPTION_COUNT ((int)(sizeof(g_key_opts) / sizeof(g_key_opts[0])))

static const char *const g_ctrl_names[CRISP_GP_CONTROLS] = {
    "Up", "Down", "Left", "Right",
    "Square/X", "Cross/A", "Circle/B", "Tri/Y",
    "L1", "R1", "L2", "R2", "Select", "Start", "L3", "R3",
    "RStick Up", "RStick Down", "RStick Left", "RStick Right"
};

static const char *key_label(uint8_t code, char *tmp, size_t cap)
{
    int i;
    for (i = 0; i < KEY_OPTION_COUNT; i++) {
        if (g_key_opts[i].code == code)
            return g_key_opts[i].name;
    }
    snprintf(tmp, cap, "Key %u", (unsigned)code);
    return tmp;
}

static void set_msg(const char *s)
{
    strncpy(g_msg, s, sizeof(g_msg) - 1);
    g_msg[sizeof(g_msg) - 1] = '\0';
}

static int load_profile(int id);

static void apply_changes(void)
{
    if (ui_open_wombat_set(&g_ow) == 0) {
        set_msg("Settings saved to open-wombat.");
    } else {
        (void)ui_open_wombat_get(&g_ow);
        set_msg("Could not update open-wombat.");
    }
}

static const char *wombat_status_text(void)
{
    if (g_last_err == CRISP_WOMBAT_ERR_PROTOCOL ||
        (g_ow.present && g_ow.protocol == 2))
        return "Firmware/OS protocol mismatch. Flash open-wombat 0.7.3.";
    if (g_last_err == CRISP_WOMBAT_ERR_TRANSFER)
        return "Transfer failed. Click Refresh to reload from the adapter.";
    if (!g_ow.present || g_last_err == CRISP_WOMBAT_ERR_NOT_PRESENT)
        return "open-wombat not detected. Click Refresh after attaching it.";
    if (g_last_err == CRISP_WOMBAT_ERR_CHECKSUM)
        return "Profile checksum failed. Click Refresh to reload.";
    return "open-wombat status unknown. Click Refresh.";
}

static void wombat_clear_profiles(void)
{
    memset(&g_gp, 0, sizeof(g_gp));
    memset(&g_prof, 0, sizeof(g_prof));
    memset(g_name_valid, 0, sizeof(g_name_valid));
    memset(g_name_cache, 0, sizeof(g_name_cache));
    g_cur_prof = 0;
    g_is_new = 0;
    g_unsaved = 0;
}

static void gp_build_list(void)
{
    int total = 0;
    int i;

    if (g_gp.present) {
        total = CRISP_GP_BUILTIN_COUNT + (int)g_gp.custom_count;
        if (total > CRISP_GP_MAX_PROFILES)
            total = CRISP_GP_MAX_PROFILES;
    }
    for (i = 0; i < total; i++) {
        const char *base;
        if (!g_name_valid[i]) {
            crisp_gamepad_profile_t p;
            memset(&p, 0, sizeof(p));
            if (ui_open_wombat_gamepad_read(i, &p) == 0) {
                strncpy(g_name_cache[i], p.name, CRISP_GP_NAME_LEN - 1);
                g_name_cache[i][CRISP_GP_NAME_LEN - 1] = '\0';
                g_name_valid[i] = 1;
            } else if (i < CRISP_GP_BUILTIN_COUNT) {
                strncpy(g_name_cache[i], i == 0 ? "Arrows" : "WASD",
                        CRISP_GP_NAME_LEN - 1);
                g_name_cache[i][CRISP_GP_NAME_LEN - 1] = '\0';
            } else {
                snprintf(g_name_cache[i], CRISP_GP_NAME_LEN, "Profile %d",
                         i - CRISP_GP_BUILTIN_COUNT + 1);
            }
        }
        base = g_name_cache[i];
        if (i < CRISP_GP_BUILTIN_COUNT) {
            if (i == g_gp.active)
                snprintf(g_list_text[i], sizeof(g_list_text[i]),
                         "* %s [built-in]", base);
            else
                snprintf(g_list_text[i], sizeof(g_list_text[i]),
                         "%s [built-in]", base);
        } else {
            if (i == g_gp.active)
                snprintf(g_list_text[i], sizeof(g_list_text[i]), "* %s", base);
            else
                snprintf(g_list_text[i], sizeof(g_list_text[i]), "%s", base);
        }
        g_list_ptrs[i] = g_list_text[i];
    }
    memset(&g_list, 0, sizeof(g_list));
    g_list.items = g_list_ptrs;
    g_list.count = (int16_t)total;
    g_list.row_h = 13;
    g_list.flags = UI_W_FOCUSED;
    g_list.sb.step = 1;
    g_list.sb.content = total;
    g_list.selected = (!g_is_new && g_cur_prof >= 0 && g_cur_prof < total)
                          ? (int16_t)g_cur_prof : -1;
    if (g_list.selected >= 0)
        g_list.sb.pos = g_list.selected;
}

static void gp_refresh_info(void)
{
    crisp_gamepad_info_t info;
    int rc;

    memset(&info, 0, sizeof(info));
    rc = ui_open_wombat_gamepad_info(&info);
    if (rc == 0) {
        g_gp = info;
        g_last_err = 0;
    } else {
        wombat_clear_profiles();
        g_last_err = rc;
        g_gp.protocol = info.protocol;
        g_gp.pad[0] = info.pad[0];
    }
    gp_build_list();
}

static int wombat_reload(void)
{
    int rc = ui_open_wombat_refresh();
    memset(&g_ow, 0, sizeof(g_ow));
    g_present = 0;
    g_last_err = rc;
    if (ui_open_wombat_get(&g_ow) == 0 && g_ow.present)
        g_present = 1;
    if (rc != 0) {
        wombat_clear_profiles();
        if (g_ow.present && g_ow.protocol == 2)
            g_last_err = CRISP_WOMBAT_ERR_PROTOCOL;
        set_msg(wombat_status_text());
        gp_build_list();
        return 0;
    }
    gp_refresh_info();
    if (g_gp.present) {
        int id = g_gp.active;
        if (id < 0 || id >= CRISP_GP_BUILTIN_COUNT + (int)g_gp.custom_count)
            id = 0;
        if (!load_profile(id))
            gp_build_list();
        set_msg("Reloaded settings and profiles from open-wombat.");
        return 1;
    }
    set_msg(wombat_status_text());
    return 0;
}

static int load_profile(int id)
{
    crisp_gamepad_profile_t p;
    memset(&p, 0, sizeof(p));
    if (ui_open_wombat_gamepad_read(id, &p) != 0 &&
        ui_open_wombat_gamepad_read(id, &p) != 0) {
        if (ui_open_wombat_refresh() == 0 &&
            ui_open_wombat_gamepad_read(id, &p) == 0) {
            /* recovered after one refresh */
        } else {
            set_msg("Could not read profile from open-wombat. Click Refresh.");
            return 0;
        }
    }
    if (id >= 0 && id < CRISP_GP_MAX_PROFILES) {
        strncpy(g_name_cache[id], p.name, CRISP_GP_NAME_LEN - 1);
        g_name_cache[id][CRISP_GP_NAME_LEN - 1] = '\0';
        g_name_valid[id] = 1;
    }
    g_prof = p;
    g_prof.id = (uint8_t)id;
    g_prof.builtin = (uint8_t)(id < CRISP_GP_BUILTIN_COUNT ? 1 : 0);
    g_cur_prof = id;
    g_is_new = 0;
    g_unsaved = 0;
    if (id >= CRISP_GP_BUILTIN_COUNT) {
        strncpy(g_name_cache[id], g_prof.name, CRISP_GP_NAME_LEN - 1);
        g_name_cache[id][CRISP_GP_NAME_LEN - 1] = '\0';
        g_name_valid[id] = 1;
    }
    g_list.selected = (int16_t)id;
    return 1;
}

void settings_wombat_init(void)
{
    memset(&g_ow, 0, sizeof(g_ow));
    g_msg[0] = '\0';
    g_present = 0;
    g_last_err = 0;
    g_tab = 0;
    wombat_clear_profiles();
    (void)wombat_reload();
}

int settings_wombat_present(void)
{
    /* Keep the page reachable so Refresh can recover a late attach. */
    return 1;
}

static void draw_radio(int x, int y, const char *label, int selected)
{
    ui_radio_t rb;
    gfx_rect_t r;

    memset(&rb, 0, sizeof(rb));
    rb.label = label;
    rb.value = 1;
    r.x = (int16_t)x;
    r.y = (int16_t)y;
    r.w = 120;
    r.h = 13;
    ui_w_radio_draw(&r, &rb, selected ? 1 : 0);
}

static void tabs_geom(const gfx_rect_t *page, gfx_rect_t *r0, gfx_rect_t *r1)
{
    int w0 = gfx_measure_text("General") + 18;
    int w1 = gfx_measure_text("Controllers") + 18;
    if (w0 < 68) w0 = 68;
    if (w1 < 88) w1 = 88;
    r0->x = page->x;
    r0->y = page->y;
    r0->w = (int16_t)w0;
    r0->h = 15;
    r1->x = (int16_t)(page->x + w0 + 2);
    r1->y = page->y;
    r1->w = (int16_t)w1;
    r1->h = 15;
}

static void refresh_geom(const gfx_rect_t *page, gfx_rect_t *r)
{
    r->w = 58;
    r->h = 15;
    r->x = (int16_t)(page->x + page->w - r->w - 8);
    r->y = page->y;
}

static void draw_tab(const gfx_rect_t *r, const char *label, int sel)
{
    gfx_fill_rect(r, GFX_PAT_WHITE);
    gfx_frame_rect(r);
    if (sel) {
        gfx_rect_t open_r;
        open_r.x = (int16_t)(r->x + 1);
        open_r.y = (int16_t)(r->y + r->h - 1);
        open_r.w = (int16_t)(r->w - 2);
        open_r.h = 1;
        gfx_fill_rect(&open_r, GFX_PAT_WHITE);
    }
    if (sel)
        gfx_draw_bold(r->x + 8, r->y + 2, label);
    else
        gfx_draw_text(r->x + 8, r->y + 2, label);
}

static void draw_general_tab(const gfx_rect_t *page)
{
    int x = page->x;
    int y = page->y;
    int i;
    int colw = (page->w - 8) / SCALE_COUNT;
    char status[72];

    if (!g_ow.present)
        snprintf(status, sizeof(status), "%s", wombat_status_text());
    else if (g_ow.scroll_mode == CRISP_WOMBAT_SCROLL_WHEEL)
        snprintf(status, sizeof(status), "Connected - true wheel active");
    else
        snprintf(status, sizeof(status), "Connected - arrow-key scrolling");
    gfx_draw_text(x, y + 20, status);
    gfx_hline(x, y + 34, page->w - 8);

    gfx_draw_bold(x, y + 40, "Right button");
    draw_radio(x + 8, y + 53, "Ctrl-click (classic Mac)",
               g_ow.right_click_mode == CRISP_WOMBAT_RIGHT_CTRL_LEFT);
    draw_radio(x + 8, y + 68, "Real right button",
               g_ow.right_click_mode == CRISP_WOMBAT_RIGHT_REAL);

    gfx_draw_bold(x, y + 86, "Mouse speed");
    for (i = 0; i < SCALE_COUNT; i++) {
        char lab[8];
        snprintf(lab, sizeof(lab), "%ux", g_scales[i]);
        draw_radio(x + 8 + i * colw, y + 99, lab,
                   g_ow.mouse_scale == g_scales[i]);
    }

    gfx_draw_bold(x, y + 115, "Scroll wheel");
    draw_radio(x + 8, y + 128, "True wheel (recommended)",
               g_ow.scroll_mode == CRISP_WOMBAT_SCROLL_WHEEL);
    draw_radio(x + 8, y + 143, "Arrow keys (classic Mac)",
               g_ow.scroll_mode == CRISP_WOMBAT_SCROLL_ARROWS);

    if (g_msg[0])
        gfx_draw_text(x, y + 164, g_msg);
    else
        gfx_draw_text(x, y + 164, "Changes save directly to the adapter.");
}

static void gp_list_geom(const gfx_rect_t *page, gfx_rect_t *r)
{
    r->x = page->x;
    r->y = (int16_t)(page->y + 19);
    r->w = (int16_t)(page->w - 8);
    r->h = 70;         /* 5 visible rows of 13 px */
}

static void gp_buttons_geom(const gfx_rect_t *page, gfx_rect_t *newb,
                            gfx_rect_t *renb, gfx_rect_t *useb,
                            gfx_rect_t *saveb)
{
    int x = page->x;
    int y = page->y + 92;
    newb->x = (int16_t)x;        newb->y = (int16_t)y;
    newb->w = 42;                newb->h = 16;
    renb->x = (int16_t)(x + 44); renb->y = (int16_t)y;
    renb->w = 50;                renb->h = 16;
    useb->x = (int16_t)(x + 96); useb->y = (int16_t)y;
    useb->w = 38;                useb->h = 16;
    saveb->x = (int16_t)(x + 136); saveb->y = (int16_t)y;
    saveb->w = 42;                 saveb->h = 16;
}

static void gp_control_geom(const gfx_rect_t *page, int idx, gfx_rect_t *r)
{
    int col = idx / GP_ROWS_PER_COL;
    int row = idx % GP_ROWS_PER_COL;
    int colw = (page->w - 8) / GP_COLS;
    r->x = (int16_t)(page->x + col * colw);
    r->y = (int16_t)(page->y + 112 + row * GP_ROW_H);
    r->w = (int16_t)(colw - 2);
    r->h = GP_ROW_H - 1;
}

static void draw_controller_tab(const gfx_rect_t *page)
{
    gfx_rect_t lr, newb, renb, useb, saveb;
    int x = page->x;
    int y = page->y;
    int i;

    if (!g_gp.present) {
        gfx_draw_text(x, y + 24, wombat_status_text());
        gfx_draw_text(x, y + 40, "Click Refresh to reload the adapter.");
        return;
    }

    gp_list_geom(page, &lr);
    g_list.sb.viewport = (lr.h - 4) / 13;
    if (g_list.sb.viewport < 1)
        g_list.sb.viewport = 1;
    g_list.sb.content = g_list.count;
    if (g_list.sb.pos > g_list.sb.content - g_list.sb.viewport)
        g_list.sb.pos = g_list.sb.content - g_list.sb.viewport;
    if (g_list.sb.pos < 0)
        g_list.sb.pos = 0;
    ui_w_list_draw(&lr, &g_list);

    gp_buttons_geom(page, &newb, &renb, &useb, &saveb);
    ui_draw_button(&newb, "New", 0);
    ui_draw_button(&renb, "Rename", 0);
    ui_draw_button(&useb, (!g_is_new && g_prof.id == g_gp.active) ? "Active" : "Use", 0);
    ui_draw_button(&saveb, "Save", 0);
    if (g_unsaved)
        gfx_draw_text(x + 184, y + 96, "Unsaved");
    else if (g_prof.builtin)
        gfx_draw_text(x + 184, y + 96, "Built-in");
    else
        gfx_draw_text(x + 184, y + 96, "Custom");

    for (i = 0; i < CRISP_GP_CONTROLS; i++) {
        gfx_rect_t rr;
        char ktmp[12];
        const char *kname;
        int kw;

        gp_control_geom(page, i, &rr);
        gfx_draw_text(rr.x + 1, rr.y + 1, g_ctrl_names[i]);
        kname = key_label(g_prof.keys[i], ktmp, sizeof(ktmp));
        kw = gfx_measure_text(kname);
        if (kw > rr.w / 2)
            kw = rr.w / 2;
        gfx_draw_text(rr.x + rr.w - kw - 1, rr.y + 1, kname);
    }

    if (g_msg[0])
        gfx_draw_text(x, y + 236, g_msg);
    else
        gfx_draw_text(x, y + 236, "Click a control to choose a key.");
}

void settings_wombat_draw(const gfx_rect_t *page)
{
    gfx_rect_t r0, r1, rb;

    tabs_geom(page, &r0, &r1);
    refresh_geom(page, &rb);
    gfx_hline(page->x, (int16_t)(page->y + 14), (int16_t)(page->w - 8));
    draw_tab(&r0, "General", g_tab == 0);
    draw_tab(&r1, "Controllers", g_tab == 1);
    ui_draw_button(&rb, "Refresh", 0);

    if (g_tab == 0)
        draw_general_tab(page);
    else
        draw_controller_tab(page);
}

/* Modal list of all keyboard keys for mapping one control. */
static int key_picker_run(int current)
{
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa, c, list_r;
    ui_list_t list;
    const char *labels[KEY_OPTION_COUNT];
    int i, win, chosen = -1;
    int initial = 0;

    for (i = 0; i < KEY_OPTION_COUNT; i++) {
        labels[i] = g_key_opts[i].name;
        if (g_key_opts[i].code == (uint8_t)current)
            initial = i;
    }
    memset(&list, 0, sizeof(list));
    list.items = labels;
    list.count = (int16_t)KEY_OPTION_COUNT;
    list.selected = (int16_t)initial;
    list.row_h = 13;
    list.flags = UI_W_FOCUSED;
    list.sb.step = 1;

    ui_get_work_area(&wa);
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.title = "Choose Key";
    d.w = 220;
    d.h = 244;
    if (d.h > wa.h - 8)
        d.h = (int16_t)(wa.h - 8);
    d.x = (int16_t)(wa.x + (wa.w - d.w) / 2);
    d.y = (int16_t)(wa.y + (wa.h - d.h) / 2);
    win = ui_win_create(&d);
    if (win < 0)
        return -1;
    ui_win_set_overflow(win, UI_OVERFLOW_CLIP);

    if (ui_win_content(win, &c) != 0) {
        ui_win_destroy(win);
        return -1;
    }
    list_r.x = (int16_t)(c.x + 4);
    list_r.y = (int16_t)(c.y + 4);
    list_r.w = (int16_t)(c.w - 8);
    list_r.h = (int16_t)(c.h - 26);
    list.sb.viewport = (list_r.h - 4) / 13;
    if (list.sb.viewport < 1)
        list.sb.viewport = 1;
    list.sb.content = list.count;
    if (list.selected >= list.sb.viewport)
        list.sb.pos = list.selected - list.sb.viewport + 1;

    for (;;) {
        if (ui_wait_event_for(win, &ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win)
            break;
        if (ev.type == UI_EV_REDRAW) {
            if (ui_win_begin_draw(win) == 0) {
                if (ui_win_content(win, &c) == 0) {
                    do {
                        gfx_fill_rect(&c, GFX_PAT_WHITE);
                        ui_w_list_draw(&list_r, &list);
                        gfx_draw_text(c.x + 4, (int16_t)(c.y + c.h - 15),
                                      "Enter/double-click picks, Esc cancels");
                    } while (ui_win_more_draw(win));
                }
                ui_win_end_draw();
            }
            continue;
        }
        if (ev.win != (uint16_t)win)
            continue;
        if (ev.type == UI_EV_KEY && ev.key == UI_KEY_ESC)
            break;
        {
            int lr = ui_w_list_event(&list_r, &list, &ev);
            if (lr == 2) {
                chosen = list.selected;
                break;
            }
        }
    }
    ui_win_destroy(win);
    if (chosen >= 0 && chosen < KEY_OPTION_COUNT)
        return (int)g_key_opts[chosen].code;
    return -1;
}

static void save_profile(void)
{
    int assigned;
    int was_new = g_is_new;

    if (!g_gp.present)
        return;
    if (g_prof.name[0] == '\0')
        strcpy(g_prof.name, "Profile");
    assigned = ui_open_wombat_gamepad_save(g_is_new ? g_prof.id : g_cur_prof,
                                           &g_prof);
    if (assigned < 0) {
        set_msg("Could not save profile on open-wombat.");
        return;
    }
    g_prof.id = (uint8_t)assigned;
    g_cur_prof = assigned;
    g_prof.builtin = (uint8_t)(assigned < CRISP_GP_BUILTIN_COUNT ? 1 : 0);
    g_is_new = 0;
    g_unsaved = 0;
    if (assigned >= 0 && assigned < CRISP_GP_MAX_PROFILES) {
        strncpy(g_name_cache[assigned], g_prof.name, CRISP_GP_NAME_LEN - 1);
        g_name_cache[assigned][CRISP_GP_NAME_LEN - 1] = '\0';
        g_name_valid[assigned] = 1;
    }
    gp_refresh_info();
    if (was_new) {
        if (ui_open_wombat_gamepad_set_active(assigned) == 0) {
            gp_refresh_info();
            set_msg("Profile saved and activated.");
        } else {
            set_msg("Profile saved.");
        }
    } else {
        set_msg("Profile saved.");
    }
    g_list.selected = (int16_t)assigned;
}

static int controller_event(const gfx_rect_t *page, const ui_event_t *ev)
{
    gfx_rect_t lr, newb, renb, useb, saveb;
    int old_sel;

    if (!g_gp.present)
        return 0;
    gp_list_geom(page, &lr);
    g_list.sb.viewport = (lr.h - 4) / 13;
    if (g_list.sb.viewport < 1)
        g_list.sb.viewport = 1;
    g_list.sb.content = g_list.count;
    if (g_list.sb.pos > g_list.sb.content - g_list.sb.viewport)
        g_list.sb.pos = g_list.sb.content - g_list.sb.viewport;
    if (g_list.sb.pos < 0)
        g_list.sb.pos = 0;

    old_sel = g_list.selected;
    if (ev->type == UI_EV_MOUSE_DOWN || ev->type == UI_EV_MOUSE_UP ||
        ev->type == UI_EV_MOUSE_MOVE || ev->type == UI_EV_MOUSE_WHEEL ||
        ev->type == UI_EV_DOUBLE_CLICK || ev->type == UI_EV_KEY) {
        if (ui_w_list_event(&lr, &g_list, ev)) {
            if (g_list.selected != old_sel &&
                g_list.selected >= 0 && g_list.selected < g_list.count) {
                (void)load_profile(g_list.selected);
            }
            return 1;
        }
    }
    if (ev->type != UI_EV_MOUSE_UP)
        return 0;

    gp_buttons_geom(page, &newb, &renb, &useb, &saveb);
    if (gfx_rect_contains(&newb, ev->x, ev->y)) {
        char pname[CRISP_GP_NAME_LEN];
        crisp_gamepad_profile_t def;
        int i;
        if (g_gp.custom_count >= CRISP_GP_MAX_CUSTOM) {
            set_msg("Profile limit reached (8 custom).");
            return 1;
        }
        snprintf(pname, sizeof(pname), "Profile %d",
                 (int)g_gp.custom_count + 1);
        if (ui_prompt("New Profile", "Profile name:", pname,
                      (int)sizeof(pname)) != 0)
            return 1;
        if (pname[0] == '\0')
            strcpy(pname, "Profile");
        memset(&g_prof, 0, sizeof(g_prof));
        g_prof.id = (uint8_t)(CRISP_GP_BUILTIN_COUNT + g_gp.custom_count);
        g_prof.builtin = 0;
        strncpy(g_prof.name, pname, CRISP_GP_NAME_LEN - 1);
        g_prof.name[CRISP_GP_NAME_LEN - 1] = '\0';
        if (ui_open_wombat_gamepad_read(0, &def) == 0) {
            memcpy(g_prof.keys, def.keys, CRISP_GP_CONTROLS);
        } else {
            for (i = 0; i < CRISP_GP_CONTROLS; i++)
                g_prof.keys[i] = CRISP_GP_KEY_NONE;
        }
        g_cur_prof = g_prof.id;
        g_is_new = 1;
        g_unsaved = 1;
        g_list.selected = -1;
        set_msg("Map controls, then click Save.");
        return 1;
    }
    if (gfx_rect_contains(&renb, ev->x, ev->y)) {
        char pname[CRISP_GP_NAME_LEN];
        strncpy(pname, g_prof.name, sizeof(pname) - 1);
        pname[sizeof(pname) - 1] = '\0';
        if (ui_prompt("Profile Name", "Profile name:", pname,
                      (int)sizeof(pname)) != 0)
            return 1;
        if (pname[0] != '\0') {
            strncpy(g_prof.name, pname, CRISP_GP_NAME_LEN - 1);
            g_prof.name[CRISP_GP_NAME_LEN - 1] = '\0';
            if (g_cur_prof >= 0 && g_cur_prof < CRISP_GP_MAX_PROFILES) {
                strncpy(g_name_cache[g_cur_prof], g_prof.name,
                        CRISP_GP_NAME_LEN - 1);
                g_name_cache[g_cur_prof][CRISP_GP_NAME_LEN - 1] = '\0';
                g_name_valid[g_cur_prof] = 1;
            }
            g_unsaved = 1;
            gp_build_list();
            if (!g_is_new)
                g_list.selected = (int16_t)g_cur_prof;
            set_msg("Name changed. Click Save to store.");
        }
        return 1;
    }
    if (gfx_rect_contains(&useb, ev->x, ev->y)) {
        if (g_is_new) {
            set_msg("Save this profile before activating it.");
            return 1;
        }
        if (g_prof.id == g_gp.active) {
            set_msg("Profile is already active.");
            return 1;
        }
        if (ui_open_wombat_gamepad_set_active(g_prof.id) == 0) {
            gp_refresh_info();
            set_msg("Profile activated on open-wombat.");
        } else {
            set_msg("Could not activate profile.");
        }
        return 1;
    }
    if (gfx_rect_contains(&saveb, ev->x, ev->y)) {
        save_profile();
        return 1;
    }
    {
        int idx;
        for (idx = 0; idx < CRISP_GP_CONTROLS; idx++) {
            gfx_rect_t rr;
            gp_control_geom(page, idx, &rr);
            if (gfx_rect_contains(&rr, ev->x, ev->y)) {
                int chosen;
                chosen = key_picker_run((int)g_prof.keys[idx]);
                if (chosen >= 0) {
                    g_prof.keys[idx] = (uint8_t)chosen;
                    g_unsaved = 1;
                    set_msg("Key changed. Click Save to store.");
                    return 1;
                }
                return 0;
            }
        }
    }
    return 0;
}

static int general_event(const gfx_rect_t *page, const ui_event_t *ev)
{
    int x = page->x;
    int y = page->y;
    int colw;
    int i;

    if (!g_ow.present)
        return 0;

    if (ev->y >= y + 52 && ev->y < y + 66 && ev->x >= x + 4 &&
        ev->x < x + page->w) {
        if (g_ow.right_click_mode != CRISP_WOMBAT_RIGHT_CTRL_LEFT) {
            g_ow.right_click_mode = CRISP_WOMBAT_RIGHT_CTRL_LEFT;
            apply_changes();
            return 1;
        }
        return 0;
    }
    if (ev->y >= y + 67 && ev->y < y + 81 && ev->x >= x + 4 &&
        ev->x < x + page->w) {
        if (g_ow.right_click_mode != CRISP_WOMBAT_RIGHT_REAL) {
            g_ow.right_click_mode = CRISP_WOMBAT_RIGHT_REAL;
            apply_changes();
            return 1;
        }
        return 0;
    }
    colw = (page->w - 8) / SCALE_COUNT;
    if (ev->y >= y + 98 && ev->y < y + 112) {
        for (i = 0; i < SCALE_COUNT; i++) {
            int rx = x + 4 + i * colw;
            if (ev->x >= rx && ev->x < rx + colw) {
                if (g_ow.mouse_scale != g_scales[i]) {
                    g_ow.mouse_scale = g_scales[i];
                    apply_changes();
                    return 1;
                }
                return 0;
            }
        }
        return 0;
    }
    if (ev->y >= y + 127 && ev->y < y + 141) {
        if (g_ow.scroll_mode != CRISP_WOMBAT_SCROLL_WHEEL) {
            g_ow.scroll_mode = CRISP_WOMBAT_SCROLL_WHEEL;
            apply_changes();
            return 1;
        }
        return 0;
    }
    if (ev->y >= y + 142 && ev->y < y + 156) {
        if (g_ow.scroll_mode != CRISP_WOMBAT_SCROLL_ARROWS) {
            g_ow.scroll_mode = CRISP_WOMBAT_SCROLL_ARROWS;
            apply_changes();
            return 1;
        }
        return 0;
    }
    return 0;
}

int settings_wombat_event(const gfx_rect_t *page, const ui_event_t *ev)
{
    gfx_rect_t r0, r1;

    if (!page || !ev)
        return 0;
    if ((ev->type == UI_EV_MOUSE_DOWN || ev->type == UI_EV_MOUSE_UP ||
         ev->type == UI_EV_MOUSE_MOVE || ev->type == UI_EV_MOUSE_WHEEL ||
         ev->type == UI_EV_DOUBLE_CLICK) &&
        (ev->x < page->x || ev->x >= page->x + page->w))
        return 0;

    if (ev->type == UI_EV_MOUSE_UP) {
        gfx_rect_t rb;
        tabs_geom(page, &r0, &r1);
        refresh_geom(page, &rb);
        if (gfx_rect_contains(&rb, ev->x, ev->y)) {
            (void)wombat_reload();
            return 2;
        }
        if (gfx_rect_contains(&r0, ev->x, ev->y)) {
            g_tab = 0;
            g_msg[0] = '\0';
            return 1;
        }
        if (gfx_rect_contains(&r1, ev->x, ev->y)) {
            g_tab = 1;
            g_msg[0] = '\0';
            gp_refresh_info();
            return 1;
        }
    }
    if (g_tab == 0)
        return ev->type == UI_EV_MOUSE_UP ? general_event(page, ev) : 0;
    return controller_event(page, ev);
}
