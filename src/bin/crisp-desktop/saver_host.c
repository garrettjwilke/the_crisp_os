/*
 * Full-screen blank window shared by the desktop and Settings preview.
 * The first paint rebuilds the frame. Later frames scroll, invert, or
 * patch, and any key or click closes the window.
 *
 * REDRAW events are posted with no window id, so the frame timer is armed
 * here at start. Preview swallows mouse and keys for CRISP_SAVER_GRACE_MS
 * so the click that opened it cannot dismiss the first frame.
 */
#include "crisp_saver.h"
#include <string.h>

void crisp_saver_host_init(crisp_saver_host_t *h)
{
    if (!h)
        return;
    memset(h, 0, sizeof(*h));
    h->win = -1;
    h->index = -1;
}

int crisp_saver_host_active(const crisp_saver_host_t *h)
{
    return h && h->win > 0;
}

int crisp_saver_host_matches(const crisp_saver_host_t *h, int index, const int *param)
{
    if (!h || h->win <= 0 || !param)
        return 0;
    return h->index == index && h->param[0] == param[0] && h->param[1] == param[1];
}

static void clamp_params(const crisp_saver_def_t *def, int *param)
{
    int i;
    for (i = 0; i < def->nparams && i < CRISP_SAVER_PARAMS; i++) {
        if (param[i] < def->param[i].min)
            param[i] = def->param[i].min;
        if (param[i] > def->param[i].max)
            param[i] = def->param[i].max;
    }
}

static void host_paint(crisp_saver_host_t *h, int force)
{
    const crisp_saver_def_t *def;
    gfx_info_t fb;
    int rc;

    def = crisp_saver_get(h->index);
    if (!def || !def->step)
        return;
    gfx_get_info(&fb);
    h->ctx.w = (int)fb.width;
    h->ctx.h = (int)fb.height;
    h->ctx.frame = h->frame;
    h->ctx.param[0] = h->param[0];
    h->ctx.param[1] = h->param[1];
    h->ctx.force = force;
    if (!force && ui_win_begin_scroll(h->win) == 0) {
        rc = def->step(&h->ctx);
        if (rc == CRISP_SAVER_INVERT)
            crisp_saver_invert(&h->ctx);
        ui_win_end_draw();
        return;
    }
    h->ctx.force = 1;
    if (ui_win_begin_draw(h->win) != 0)
        return;
    rc = def->step(&h->ctx);
    if (rc == CRISP_SAVER_INVERT)
        crisp_saver_invert(&h->ctx);
    ui_win_end_draw();
}

static void host_arm_frame(crisp_saver_host_t *h)
{
    if (h->win > 0)
        ui_timer_set(h->win, CRISP_SAVER_TIMER, CRISP_SAVER_FRAME_MS);
}

static int host_wake_event(uint16_t type)
{
    return type == UI_EV_MOUSE_MOVE || type == UI_EV_MOUSE_DOWN ||
           type == UI_EV_MOUSE_UP || type == UI_EV_MOUSE_WHEEL ||
           type == UI_EV_KEY || type == UI_EV_KEY_UP;
}

void crisp_saver_host_stop(crisp_saver_host_t *h)
{
    int win;
    if (!h || h->win <= 0)
        return;
    win = h->win;
    h->win = -1;
    h->index = -1;
    ui_win_destroy(win);
}

void crisp_saver_host_start(crisp_saver_host_t *h, int index, const int *param, int preview)
{
    const crisp_saver_def_t *def;
    ui_win_desc_t d;

    if (!h)
        return;
    if (h->win > 0)
        crisp_saver_host_stop(h);
    if (index < 0 || index >= crisp_saver_count())
        index = 0;
    def = crisp_saver_get(index);
    memset(h, 0, sizeof(*h));
    h->win = -1;
    h->index = index;
    h->preview = preview ? 1 : 0;
    h->grace = preview ? 1 : 0;
    if (param) {
        h->param[0] = param[0];
        h->param[1] = param[1];
    } else {
        h->param[0] = def->param[0].def;
        h->param[1] = def->param[1].def;
    }
    clamp_params(def, h->param);

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_FULLSCREEN;
    d.flags = UI_WF_CUSTOM | UI_WF_HUD | UI_WF_NO_ACTIVATE |
              UI_WF_NO_MARGIN | UI_WF_BLANK_CURSOR;
    h->win = ui_win_create(&d);
    if (h->win <= 0) {
        h->win = -1;
        h->index = -1;
        h->grace = 0;
        return;
    }
    /* Paint now. A later REDRAW has win == 0, so waiting for it never
     * armed the frame timer and the blank stayed invisible. */
    host_paint(h, 1);
    if (h->win <= 0)
        return;
    host_arm_frame(h);
    if (h->grace)
        ui_timer_set(h->win, CRISP_SAVER_GRACE_TIMER, CRISP_SAVER_GRACE_MS);
}

int crisp_saver_host_event(crisp_saver_host_t *h, const ui_event_t *ev)
{
    if (!h || !ev || h->win <= 0)
        return 0;

    /* REDRAW is broadcast with win == 0. Paint the saver, but leave the
     * frame timer alone: re-arming it here postpones the next frame, and a
     * desktop that stays dirty re-posts REDRAW faster than 60 ms, so the
     * animation never advances. The owner still has to run its own REDRAW
     * path so covered windows can drop their dirty flags. */
    if (ev->type == UI_EV_REDRAW) {
        host_paint(h, 1);
        return 1;
    }
    if (ev->win != (uint16_t)h->win)
        return 0;

    if (ev->type == UI_EV_TIMER && ev->key == CRISP_SAVER_GRACE_TIMER) {
        h->grace = 0;
        return 1;
    }
    if (ev->type == UI_EV_TIMER && ev->key == CRISP_SAVER_TIMER) {
        h->frame++;
        host_paint(h, 0);
        if (h->win > 0)
            host_arm_frame(h);
        return 1;
    }
    if (host_wake_event(ev->type)) {
        if (h->grace)
            return 1;
        crisp_saver_host_stop(h);
        return 1;
    }
    return 1;
}
