/*
 * the crisp kernel — TRAP #1 resident API dispatcher
 */
#include "gui.h"
#include "proc.h"
#include "kalloc.h"

int32_t api_dispatch(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    (void)a4;
    switch (num) {
    case API_VERSION:
        return CRISP_API_VERSION;

    case API_UI_INIT:
        return ui_init();
    case API_UI_SHUTDOWN:
        return ui_shutdown();
    case API_UI_WIN_CREATE:
        return ui_win_create((const ui_win_desc_t *)(uintptr_t)a1);
    case API_UI_WIN_DESTROY:
        return ui_win_destroy((int)a1);
    case API_UI_WIN_MOVE:
        return ui_win_move((int)a1, (int)a2, (int)a3);
    case API_UI_WIN_GET:
        return ui_win_get((int)a1, (ui_win_desc_t *)(uintptr_t)a2);
    case API_UI_POLL_EVENT:
        return ui_poll_event((ui_event_t *)(uintptr_t)a1);
    case API_UI_WAIT_EVENT:
        return ui_wait_event((ui_event_t *)(uintptr_t)a1);

    case API_GFX_GET_INFO:
        gfx_get_info((gfx_info_t *)(uintptr_t)a1);
        return 0;
    case API_GFX_CLEAR:
        gfx_clear(a1);
        return 0;
    case API_GFX_FILL_RECT: {
        const gfx_rect_t *r = (const gfx_rect_t *)(uintptr_t)a1;
        if (!r)
            return -1;
        gfx_fill_rect(r->x, r->y, r->w, r->h, a2);
        return 0;
    }
    case API_GFX_FRAME_RECT: {
        const gfx_rect_t *r = (const gfx_rect_t *)(uintptr_t)a1;
        if (!r)
            return -1;
        gfx_frame_rect(r->x, r->y, r->w, r->h);
        return 0;
    }
    case API_GFX_HLINE:
        gfx_hline((int)a1, (int)a2, (int)a3);
        return 0;
    case API_GFX_VLINE:
        gfx_vline((int)a1, (int)a2, (int)a3);
        return 0;
    case API_GFX_DRAW_TEXT:
        gfx_draw_text((int)a1, (int)a2, (const char *)(uintptr_t)a3, (int)a4);
        return 0;
    case API_GFX_MEASURE:
        return gfx_measure_text((const char *)(uintptr_t)a1);

    case API_IPC_SEND:
        return ipc_send((uint16_t)a1, (const ipc_msg_t *)(uintptr_t)a2);
    case API_IPC_RECV:
        return ipc_recv((ipc_msg_t *)(uintptr_t)a1, (int)a2);
    case API_LOCK_ACQUIRE:
        crisp_lock_acquire((volatile uint8_t *)(uintptr_t)a1);
        return 0;
    case API_LOCK_RELEASE:
        crisp_lock_release((volatile uint8_t *)(uintptr_t)a1);
        return 0;
    case API_MOUSE_GET:
        mouse_get((mouse_state_t *)(uintptr_t)a1);
        return 0;

    default:
        return -1;
    }
}
