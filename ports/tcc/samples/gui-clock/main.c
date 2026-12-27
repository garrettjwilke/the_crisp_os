/*
 * gui-clock — live <crisp_gui.h> digital clock using UI_EV_TIMER
 */
#include <crisp_gui.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define CLOCK_TIMER_ID 1

static void draw_clock(int win)
{
    gfx_rect_t r;
    if (ui_win_content(win, &r) != 0)
        return;
    r.x = 0;
    r.y = 0;

    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    char tbuf[32];
    char dbuf[32];
    if (tm) {
        snprintf(tbuf, sizeof(tbuf), "%02d:%02d:%02d",
                 tm->tm_hour, tm->tm_min, tm->tm_sec);
        snprintf(dbuf, sizeof(dbuf), "%04d-%02d-%02d",
                 tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday);
    } else {
        snprintf(tbuf, sizeof(tbuf), "00:00:00");
        snprintf(dbuf, sizeof(dbuf), "----/--/--");
    }

    ui_win_begin_draw(win);
    gfx_fill_rect(&r, GFX_PAT_WHITE);
    gfx_rect_t box = { 8, 8, (int16_t)(r.w - 16), (int16_t)(r.h - 16) };
    gfx_frame_rect(&box);
    gfx_draw_header(42, 32, tbuf);
    gfx_draw_text(48, 56, dbuf);
    ui_win_end_draw();
}

int main(void)
{
    if (ui_init() != 0)
        return 1;

    ui_win_desc_t d;
    memset(&d, 0, sizeof(d));
    d.x = 140;
    d.y = 90;
    d.w = 200;
    d.h = 92;
    d.min_w = 160;
    d.min_h = 80;
    d.title = "TCC Clock";
    int win = ui_win_create(&d);
    if (win < 0) {
        ui_shutdown();
        return 1;
    }

    draw_clock(win);
    ui_timer_set(win, CLOCK_TIMER_ID, 1000);

    ui_event_t ev;
    for (;;) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE)
            break;
        if (ev.type == UI_EV_KEY && (ev.key == 'q' || ev.key == 'Q' || ev.key == 27))
            break;
        if (ev.type == UI_EV_TIMER) {
            draw_clock(win);
            ui_timer_set(win, CLOCK_TIMER_ID, 1000);
        } else if (ev.type == UI_EV_REDRAW || ev.type == UI_EV_RESIZE) {
            draw_clock(win);
        }
    }

    ui_timer_cancel(win, CLOCK_TIMER_ID);
    ui_win_destroy(win);
    ui_shutdown();
    return 0;
}
