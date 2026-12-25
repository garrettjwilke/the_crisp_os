/*
 * the crisp OS — TRAP #1 shared GUI/GFX API numbers and ABI structs
 *
 * Calling convention matches TRAP #0:
 *   d0 = function number, d1-d4 = args, return in d0.
 * Pointers are physical addresses (flat no-MMU address space).
 */
#ifndef THE_CRISP_API_H
#define THE_CRISP_API_H

#include <stdint.h>

#define CRISP_API_VERSION  1

#define API_VERSION        0
#define API_UI_INIT        1
#define API_UI_SHUTDOWN    2
#define API_UI_WIN_CREATE  3
#define API_UI_WIN_DESTROY 4
#define API_UI_WIN_MOVE    5
#define API_UI_POLL_EVENT  6
#define API_UI_WAIT_EVENT  7
#define API_GFX_GET_INFO   8
#define API_GFX_CLEAR      9
#define API_GFX_FILL_RECT  10
#define API_GFX_FRAME_RECT 11
#define API_GFX_HLINE      12
#define API_GFX_VLINE      13
#define API_GFX_DRAW_TEXT  14
#define API_GFX_MEASURE    15
#define API_IPC_SEND       16
#define API_IPC_RECV       17
#define API_LOCK_ACQUIRE   18
#define API_LOCK_RELEASE   19
#define API_MOUSE_GET      20
#define API_UI_WIN_GET     21
#define API_GFX_SET_CLIP   22
#define API_GFX_RESET_CLIP 23
#define API_GFX_INVERT     24
#define API_GFX_BOX        25
#define API_GFX_SEP        26
#define API_UI_WIN_CONTENT 27
#define API_UI_DRAW_BUTTON 28
#define API_UI_WIN_RAISE   29
#define API_UI_WIN_FRONT   30
#define API_UI_WIN_BEGIN   31
#define API_UI_WIN_END     32
#define API_UI_WIN_ORDER   33
#define API_UI_WIN_MORE    34

#define GFX_PAT_WHITE      0
#define GFX_PAT_BLACK      1
#define GFX_PAT_GRAY       2
#define GFX_PAT_LTGRAY     3
#define GFX_PAT_DKGRAY     4

#define GFX_BOX_FRAME      0
#define GFX_BOX_FILL       1
#define GFX_BOX_DOUBLE     2
#define GFX_BOX_INSET      3

#define GFX_SEP_H          0
#define GFX_SEP_V          1
#define GFX_SEP_DOUBLE     2
#define GFX_SEP_GRAY       4

#define UI_BUTTON_PRESSED  1

#define UI_EV_NONE     0
#define UI_EV_REDRAW   1
#define UI_EV_MOUSE_MOVE 2
#define UI_EV_MOUSE_DOWN 3
#define UI_EV_MOUSE_UP   4
#define UI_EV_KEY      5
#define UI_EV_CLOSE    6

#define UI_KEY_ESC     27
#define UI_KEY_ENTER   13
#define UI_KEY_BACK    8

typedef struct {
    uint16_t width;
    uint16_t height;
    uint16_t stride;
    uint16_t bpp;
} gfx_info_t;

typedef struct {
    int16_t x;
    int16_t y;
    int16_t w;
    int16_t h;
} gfx_rect_t;

typedef struct {
    int16_t     x;
    int16_t     y;
    int16_t     w;
    int16_t     h;
    const char *title;
} ui_win_desc_t;

typedef struct {
    uint16_t type;
    uint16_t win;
    int16_t  x;
    int16_t  y;
    uint16_t key;
    uint16_t buttons;
} ui_event_t;

typedef struct {
    uint32_t type;
    uint32_t a;
    uint32_t b;
    uint32_t c;
} ipc_msg_t;

typedef struct {
    int16_t  x;
    int16_t  y;
    uint16_t buttons;
} mouse_state_t;

#endif /* THE_CRISP_API_H */
