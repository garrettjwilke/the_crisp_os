/*
 * Dedicated Settings page for an attached open-wombat ADB-USB adapter.
 *
 * The kernel exposes detection and settings through the open-wombat ADB
 * extension (handler 0x77). This page only appears when a device answers.
 */
#include "wombat_page.h"
#include <stdio.h>
#include <string.h>

static crisp_open_wombat_t g_ow;
static int g_present;
static char g_msg[64];

static const uint8_t g_scales[] = { 1, 2, 4, 8, 16 };
#define SCALE_COUNT 5

static void apply_changes(void)
{
    if (ui_open_wombat_set(&g_ow) == 0) {
        strncpy(g_msg, "Settings saved to open-wombat.", sizeof(g_msg) - 1);
        g_msg[sizeof(g_msg) - 1] = '\0';
    } else {
        (void)ui_open_wombat_get(&g_ow);
        strncpy(g_msg, "Could not update open-wombat.", sizeof(g_msg) - 1);
        g_msg[sizeof(g_msg) - 1] = '\0';
    }
}

void settings_wombat_init(void)
{
    memset(&g_ow, 0, sizeof(g_ow));
    g_msg[0] = '\0';
    g_present = 0;
    if (ui_open_wombat_get(&g_ow) == 0 && g_ow.present)
        g_present = 1;
}

int settings_wombat_present(void)
{
    return g_present;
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
    r.w = 96;
    r.h = 13;
    ui_w_radio_draw(&r, &rb, selected ? 1 : 0);
}

static int scale_index(uint8_t scale)
{
    int i;
    for (i = 0; i < SCALE_COUNT; i++) {
        if (g_scales[i] == scale)
            return i;
    }
    return -1;
}

void settings_wombat_draw(const gfx_rect_t *page)
{
    int x = page->x;
    int y = page->y;
    int i;
    int colw = (page->w - 8) / SCALE_COUNT;
    char status[72];

    gfx_draw_header(x, y + 4, "open-wombat");
    if (g_ow.scroll_mode == CRISP_WOMBAT_SCROLL_WHEEL)
        snprintf(status, sizeof(status), "Connected - true wheel active");
    else
        snprintf(status, sizeof(status), "Connected - arrow-key scrolling");
    gfx_draw_text(x, y + 27, status);
    gfx_hline(x, y + 43, page->w - 8);

    gfx_draw_bold(x, y + 51, "Right button");
    draw_radio(x + 8, y + 66, "Ctrl-click (classic Mac)",
               g_ow.right_click_mode == CRISP_WOMBAT_RIGHT_CTRL_LEFT);
    draw_radio(x + 8, y + 81, "Real right button",
               g_ow.right_click_mode == CRISP_WOMBAT_RIGHT_REAL);

    gfx_draw_bold(x, y + 100, "Mouse speed");
    for (i = 0; i < SCALE_COUNT; i++) {
        char lab[8];
        snprintf(lab, sizeof(lab), "%ux", g_scales[i]);
        draw_radio(x + 8 + i * colw, y + 115, lab,
                   g_ow.mouse_scale == g_scales[i]);
    }

    gfx_draw_bold(x, y + 135, "Scroll wheel");
    draw_radio(x + 8, y + 150, "True wheel (recommended)",
               g_ow.scroll_mode == CRISP_WOMBAT_SCROLL_WHEEL);
    draw_radio(x + 8, y + 165, "Arrow keys (classic Mac)",
               g_ow.scroll_mode == CRISP_WOMBAT_SCROLL_ARROWS);

    if (g_msg[0])
        gfx_draw_text(x, y + 186, g_msg);
    else
        gfx_draw_text(x, y + 186, "Changes save directly to the adapter.");
    (void)scale_index(g_ow.mouse_scale);
}

int settings_wombat_event(const gfx_rect_t *page, const ui_event_t *ev)
{
    int x = page->x;
    int y = page->y;
    int colw;
    int i;

    (void)scale_index(g_ow.mouse_scale);
    if (!g_present || !page || !ev || ev->type != UI_EV_MOUSE_UP)
        return 0;
    if (ev->x < page->x || ev->x >= page->x + page->w)
        return 0;

    if (ev->y >= y + 65 && ev->y < y + 79) {
        uint8_t want = CRISP_WOMBAT_RIGHT_CTRL_LEFT;
        if (ev->x >= x + 4 && ev->x < x + page->w) {
            if (g_ow.right_click_mode != want) {
                g_ow.right_click_mode = want;
                apply_changes();
                return 1;
            }
        }
        return 0;
    }
    if (ev->y >= y + 80 && ev->y < y + 94) {
        uint8_t want = CRISP_WOMBAT_RIGHT_REAL;
        if (ev->x >= x + 4 && ev->x < x + page->w &&
            g_ow.right_click_mode != want) {
            g_ow.right_click_mode = want;
            apply_changes();
            return 1;
        }
        return 0;
    }
    colw = (page->w - 8) / SCALE_COUNT;
    if (ev->y >= y + 114 && ev->y < y + 128) {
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
    if (ev->y >= y + 149 && ev->y < y + 163) {
        if (g_ow.scroll_mode != CRISP_WOMBAT_SCROLL_WHEEL) {
            g_ow.scroll_mode = CRISP_WOMBAT_SCROLL_WHEEL;
            apply_changes();
            return 1;
        }
        return 0;
    }
    if (ev->y >= y + 164 && ev->y < y + 178) {
        if (g_ow.scroll_mode != CRISP_WOMBAT_SCROLL_ARROWS) {
            g_ow.scroll_mode = CRISP_WOMBAT_SCROLL_ARROWS;
            apply_changes();
            return 1;
        }
        return 0;
    }
    return 0;
}
