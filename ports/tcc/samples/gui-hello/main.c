/*
 * gui-hello — minimal <crisp_gui.h> window app compiled with TinyCC
 */
#include <crisp_gui.h>
#include <stdio.h>
#include <string.h>

static void draw_window(int win)
{
    gfx_rect_t r;
    if (ui_win_content(win, &r) != 0)
        return;
    r.x = 0;
    r.y = 0;
    ui_win_begin_draw(win);
    gfx_fill_rect(&r, GFX_PAT_WHITE);
    gfx_rect_t box = { 8, 8, (int16_t)(r.w - 16), (int16_t)(r.h - 16) };
    gfx_frame_rect(&box);
    gfx_draw_text(20, 26, "Compiled natively with TinyCC!");
    gfx_draw_text(20, 46, "Press Q or close this window.");
    ui_win_end_draw();
}

int main(int argc, char **argv)
{
    gfx_info_t info;
    if (gfx_get_info(&info) != 0) {
        printf("gui-hello: no framebuffer\n");
        return 1;
    }

    if (argc > 1 && strcmp(argv[1], "--info") == 0) {
        printf("GUI_HELLO_OK %dx%d api=%d\n",
               info.width, info.height, crisp_api_version());
        return 0;
    }

    if (ui_init() != 0)
        return 1;

    ui_win_desc_t d;
    memset(&d, 0, sizeof(d));
    d.x = 80;
    d.y = 60;
    d.w = 280;
    d.h = 110;
    d.min_w = 200;
    d.min_h = 80;
    d.title = "TCC GUI Hello";
    int win = ui_win_create(&d);
    if (win < 0) {
        ui_shutdown();
        return 1;
    }

    draw_window(win);

    ui_event_t ev;
    for (;;) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE)
            break;
        if (ev.type == UI_EV_KEY && (ev.key == 'q' || ev.key == 'Q' || ev.key == 27))
            break;
        if (ev.type == UI_EV_REDRAW || ev.type == UI_EV_RESIZE)
            draw_window(win);
    }

    ui_win_destroy(win);
    ui_shutdown();
    return 0;
}
