/*
 * gui-sketch — interactive <crisp_gui.h> mouse drawing pad
 *
 * Controls:
 *   Drag mouse to paint 3x3 ink stamps
 *   Press C to clear the canvas
 *   Press Q or Esc (or close window) to quit
 */
#include <crisp_gui.h>
#include <stdio.h>
#include <string.h>

#define MAX_PTS 1024

typedef struct {
    int16_t x;
    int16_t y;
} Point;

static Point g_pts[MAX_PTS];
static int   g_npts;

static void draw_canvas(int win)
{
    gfx_rect_t r;
    if (ui_win_content(win, &r) != 0)
        return;
    r.x = 0;
    r.y = 0;
    ui_win_begin_draw(win);
    gfx_fill_rect(&r, GFX_PAT_WHITE);
    gfx_draw_text(8, 12, "Drag to draw | C: clear | Q: quit");
    gfx_hline(0, 18, r.w);
    for (int i = 0; i < g_npts; i++) {
        gfx_rect_t dot = { (int16_t)(g_pts[i].x - 1), (int16_t)(g_pts[i].y - 1), 3, 3 };
        gfx_fill_rect(&dot, GFX_PAT_BLACK);
    }
    ui_win_end_draw();
}

static void add_dot(int win, int16_t x, int16_t y)
{
    if (y <= 19)
        return;
    if (g_npts < MAX_PTS) {
        g_pts[g_npts].x = x;
        g_pts[g_npts].y = y;
        g_npts++;
    }
    ui_win_begin_draw(win);
    gfx_rect_t dot = { (int16_t)(x - 1), (int16_t)(y - 1), 3, 3 };
    gfx_fill_rect(&dot, GFX_PAT_BLACK);
    ui_win_end_draw();
}

int main(void)
{
    if (ui_init() != 0)
        return 1;

    ui_win_desc_t d;
    memset(&d, 0, sizeof(d));
    d.x = 70;
    d.y = 40;
    d.w = 340;
    d.h = 220;
    d.min_w = 200;
    d.min_h = 120;
    d.title = "TCC Sketch Pad";
    int win = ui_win_create(&d);
    if (win < 0) {
        ui_shutdown();
        return 1;
    }

    draw_canvas(win);

    ui_event_t ev;
    int drawing = 0;
    for (;;) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE)
            break;
        if (ev.type == UI_EV_KEY) {
            if (ev.key == 'q' || ev.key == 'Q' || ev.key == 27)
                break;
            if (ev.key == 'c' || ev.key == 'C') {
                g_npts = 0;
                draw_canvas(win);
            }
        } else if (ev.type == UI_EV_MOUSE_DOWN) {
            drawing = 1;
            add_dot(win, ev.x, ev.y);
        } else if (ev.type == UI_EV_MOUSE_UP) {
            drawing = 0;
        } else if (ev.type == UI_EV_MOUSE_MOVE && drawing) {
            add_dot(win, ev.x, ev.y);
        } else if (ev.type == UI_EV_REDRAW || ev.type == UI_EV_RESIZE) {
            draw_canvas(win);
        }
    }

    ui_win_destroy(win);
    ui_shutdown();
    return 0;
}
