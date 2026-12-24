/*
 * /bin/crisp-gui-lab — first graphics API sketch: one shared-API window
 */
#include <crisp_user.h>
#include <crisp_gui.h>

int main(int argc, char **argv)
{
    ui_win_desc_t desc;
    ui_event_t ev;
    int win;

    (void)argc;
    (void)argv;

    if (ui_init() != 0)
        return 1;

    desc.x = 48;
    desc.y = 40;
    desc.w = 280;
    desc.h = 180;
    desc.title = "crisp-gui-lab";
    win = ui_win_create(&desc);
    if (win < 0) {
        ui_shutdown();
        return 1;
    }

    for (;;) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE)
            break;
        if (ev.type == UI_EV_KEY && (ev.key == UI_KEY_ESC || ev.key == 'q' || ev.key == 'Q'))
            break;
    }

    ui_win_destroy(win);
    ui_shutdown();
    return 0;
}
