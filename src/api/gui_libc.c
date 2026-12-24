/*
 * the crisp OS — TRAP #1 GUI/GFX userland stubs (libcrisp.a)
 */
#include <stdint.h>
#include "crisp_gui.h"

extern int32_t api_call0(uint32_t num);
extern int32_t api_call1(uint32_t num, uint32_t a1);
extern int32_t api_call2(uint32_t num, uint32_t a1, uint32_t a2);
extern int32_t api_call3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);
extern int32_t api_call4(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);

int crisp_api_version(void)
{
    return (int)api_call0(API_VERSION);
}

int gfx_get_info(gfx_info_t *out)
{
    return (int)api_call1(API_GFX_GET_INFO, (uint32_t)(uintptr_t)out);
}

int gfx_clear(uint32_t pattern)
{
    return (int)api_call1(API_GFX_CLEAR, pattern);
}

int gfx_fill_rect(const gfx_rect_t *r, uint32_t pattern)
{
    return (int)api_call2(API_GFX_FILL_RECT, (uint32_t)(uintptr_t)r, pattern);
}

int gfx_frame_rect(const gfx_rect_t *r)
{
    return (int)api_call1(API_GFX_FRAME_RECT, (uint32_t)(uintptr_t)r);
}

int gfx_hline(int x, int y, int w)
{
    return (int)api_call3(API_GFX_HLINE, (uint32_t)x, (uint32_t)y, (uint32_t)w);
}

int gfx_vline(int x, int y, int h)
{
    return (int)api_call3(API_GFX_VLINE, (uint32_t)x, (uint32_t)y, (uint32_t)h);
}

int gfx_draw_text(int x, int y, const char *s)
{
    return (int)api_call4(API_GFX_DRAW_TEXT, (uint32_t)x, (uint32_t)y,
                          (uint32_t)(uintptr_t)s, 0);
}

int gfx_measure_text(const char *s)
{
    return (int)api_call1(API_GFX_MEASURE, (uint32_t)(uintptr_t)s);
}

int ui_init(void)
{
    return (int)api_call0(API_UI_INIT);
}

int ui_shutdown(void)
{
    return (int)api_call0(API_UI_SHUTDOWN);
}

int ui_win_create(const ui_win_desc_t *desc)
{
    return (int)api_call1(API_UI_WIN_CREATE, (uint32_t)(uintptr_t)desc);
}

int ui_win_destroy(int win)
{
    return (int)api_call1(API_UI_WIN_DESTROY, (uint32_t)win);
}

int ui_win_move(int win, int x, int y)
{
    return (int)api_call3(API_UI_WIN_MOVE, (uint32_t)win, (uint32_t)x, (uint32_t)y);
}

int ui_win_get(int win, ui_win_desc_t *out)
{
    return (int)api_call2(API_UI_WIN_GET, (uint32_t)win, (uint32_t)(uintptr_t)out);
}

int ui_poll_event(ui_event_t *out)
{
    return (int)api_call1(API_UI_POLL_EVENT, (uint32_t)(uintptr_t)out);
}

int ui_wait_event(ui_event_t *out)
{
    return (int)api_call1(API_UI_WAIT_EVENT, (uint32_t)(uintptr_t)out);
}

int ipc_send(uint16_t dest_pid, const ipc_msg_t *msg)
{
    return (int)api_call2(API_IPC_SEND, (uint32_t)dest_pid, (uint32_t)(uintptr_t)msg);
}

int ipc_recv(ipc_msg_t *out, int wait)
{
    return (int)api_call2(API_IPC_RECV, (uint32_t)(uintptr_t)out, (uint32_t)wait);
}

void crisp_lock_acquire(volatile uint8_t *lock)
{
    api_call1(API_LOCK_ACQUIRE, (uint32_t)(uintptr_t)lock);
}

void crisp_lock_release(volatile uint8_t *lock)
{
    api_call1(API_LOCK_RELEASE, (uint32_t)(uintptr_t)lock);
}

int mouse_get(mouse_state_t *out)
{
    return (int)api_call1(API_MOUSE_GET, (uint32_t)(uintptr_t)out);
}
