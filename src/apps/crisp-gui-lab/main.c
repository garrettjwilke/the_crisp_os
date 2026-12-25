/*
 * /bin/crisp-gui-lab — shared-API window sketch
 *
 * Shows content margins, boxes, separators, pattern fills, and a button
 * that opens a second window.
 */
#include <crisp_user.h>
#include <crisp_gui.h>

static int g_main;
static int g_panel;
static int g_pressed;

static int in_rect(const gfx_rect_t *r, int x, int y)
{
    return x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h;
}

static void button_rect(const gfx_rect_t *content, gfx_rect_t *out)
{
    out->w = 132;
    out->h = 20;
    out->x = content->x;
    out->y = (int16_t)(content->y + content->h - out->h);
}

static void draw_swatch(int x, int y, uint32_t pat)
{
    gfx_rect_t r;
    r.x = (int16_t)x;
    r.y = (int16_t)y;
    r.w = 28;
    r.h = 18;
    gfx_box(&r, GFX_BOX_FILL, pat);
}

static void draw_open_button(void)
{
    gfx_rect_t content;
    gfx_rect_t btn;

    if (ui_win_content(g_main, &content) != 0)
        return;
    button_rect(&content, &btn);
    if (ui_win_begin_draw(g_main) != 0)
        return;
    do {
        ui_draw_button(&btn, "Open panel", g_pressed ? UI_BUTTON_PRESSED : 0);
    } while (ui_win_more_draw(g_main));
    ui_win_end_draw();
}

static void draw_main_window(void)
{
    gfx_rect_t c;
    gfx_rect_t box;
    gfx_rect_t inset;
    gfx_rect_t btn;
    int x;

    if (ui_win_begin_draw(g_main) != 0)
        return;
    if (ui_win_content(g_main, &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    do {
    gfx_draw_text(c.x, c.y, "Margins, boxes, separators");
    gfx_separator(c.x, c.y + 18, c.w, GFX_SEP_GRAY);

    box.x = c.x;
    box.y = (int16_t)(c.y + 26);
    box.w = c.w;
    box.h = 46;
    gfx_box(&box, GFX_BOX_FRAME, GFX_PAT_WHITE);
    gfx_draw_text(box.x + 8, box.y + 6, "Framed box");
    gfx_separator(box.x + 8, box.y + 24, box.w - 16, GFX_SEP_DOUBLE);
    gfx_draw_text(box.x + 8, box.y + 28, "Double separator");

    inset.w = (int16_t)(c.w / 2 - 4);
    inset.h = 54;
    inset.x = c.x;
    inset.y = (int16_t)(box.y + box.h + 8);
    gfx_box(&inset, GFX_BOX_INSET, GFX_PAT_LTGRAY);
    gfx_draw_text(inset.x + 8, inset.y + 8, "Inset box");
    gfx_separator(inset.x + 8, inset.y + 26, inset.w - 16, GFX_SEP_H);
    gfx_draw_text(inset.x + 8, inset.y + 32, "Plain rule");

    x = inset.x + inset.w + 10;
    gfx_draw_text(x, inset.y, "Fills");
    draw_swatch(x, inset.y + 18, GFX_PAT_WHITE);
    draw_swatch(x + 32, inset.y + 18, GFX_PAT_LTGRAY);
    draw_swatch(x + 64, inset.y + 18, GFX_PAT_GRAY);
    draw_swatch(x + 96, inset.y + 18, GFX_PAT_DKGRAY);

    button_rect(&c, &btn);
    ui_draw_button(&btn, "Open panel", g_pressed ? UI_BUTTON_PRESSED : 0);
    } while (ui_win_more_draw(g_main));
    ui_win_end_draw();
}

static void draw_panel_window(void)
{
    gfx_rect_t c;
    gfx_rect_t box;

    if (g_panel <= 0)
        return;
    if (ui_win_begin_draw(g_panel) != 0)
        return;
    if (ui_win_content(g_panel, &c) != 0 || c.w <= 0 || c.h <= 0) {
        ui_win_end_draw();
        return;
    }

    do {
    gfx_draw_text(c.x, c.y, "Second window");
    gfx_separator(c.x, c.y + 18, c.w, GFX_SEP_GRAY | GFX_SEP_DOUBLE);
    gfx_draw_text(c.x, c.y + 26, "Opened from the button.");

    box.x = c.x;
    box.y = (int16_t)(c.y + 48);
    box.w = (int16_t)(c.w - 16);
    box.h = (int16_t)(c.h - 48);
    if (box.h < 24)
        box.h = 24;
    gfx_box(&box, GFX_BOX_DOUBLE, GFX_PAT_WHITE);
    gfx_draw_text(box.x + 8, box.y + 8, "Double frame");
    if (box.w > 40)
        gfx_separator(box.x + box.w - 14, box.y + 6, box.h - 12, GFX_SEP_V);
    } while (ui_win_more_draw(g_panel));
    ui_win_end_draw();
}

static void draw_all(void)
{
    int ids[4];
    int n;
    int i;

    n = ui_win_order(ids, 4);
    for (i = 0; i < n; i++) {
        if (ids[i] == g_main)
            draw_main_window();
        else if (ids[i] == g_panel)
            draw_panel_window();
    }
}

static void open_panel(void)
{
    ui_win_desc_t desc;

    if (g_panel > 0) {
        ui_win_raise(g_panel);
        return;
    }
    desc.x = 250;
    desc.y = 78;
    desc.w = 230;
    desc.h = 160;
    desc.title = "Panel";
    g_panel = ui_win_create(&desc);
}

int main(int argc, char **argv)
{
    ui_win_desc_t desc;
    ui_event_t ev;
    gfx_rect_t content;
    gfx_rect_t btn;

    (void)argc;
    (void)argv;

    if (ui_init() != 0)
        return 1;

    desc.x = 16;
    desc.y = 16;
    desc.w = 360;
    desc.h = 230;
    desc.title = "crisp-gui-lab";
    g_main = ui_win_create(&desc);
    if (g_main < 0) {
        ui_shutdown();
        return 1;
    }

    for (;;) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE) {
            if (ev.win == (uint16_t)g_panel) {
                ui_win_destroy(g_panel);
                g_panel = 0;
                g_pressed = 0;
            } else if (ev.win == (uint16_t)g_main) {
                break;
            }
            continue;
        }
        if (ev.type == UI_EV_KEY && (ev.key == UI_KEY_ESC || ev.key == 'q' || ev.key == 'Q'))
            break;
        if (ev.type == UI_EV_MOUSE_DOWN && ev.win == (uint16_t)g_main &&
            ui_win_content(g_main, &content) == 0) {
            button_rect(&content, &btn);
            if (in_rect(&btn, ev.x, ev.y)) {
                g_pressed = 1;
                draw_open_button();
            }
        }
        if (ev.type == UI_EV_MOUSE_UP) {
            int hit = 0;
            if (g_pressed && ui_win_content(g_main, &content) == 0) {
                button_rect(&content, &btn);
                hit = in_rect(&btn, ev.x, ev.y);
            }
            if (g_pressed) {
                g_pressed = 0;
                draw_open_button();
            }
            if (hit)
                open_panel();
        }
        if (ev.type == UI_EV_REDRAW)
            draw_all();
    }

    if (g_panel > 0)
        ui_win_destroy(g_panel);
    ui_win_destroy(g_main);
    ui_shutdown();
    return 0;
}
