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

#define CRISP_API_VERSION  4

#define API_VERSION           0
#define API_UI_INIT           1
#define API_UI_SHUTDOWN       2
#define API_UI_WIN_CREATE     3
#define API_UI_WIN_DESTROY    4
#define API_UI_WIN_MOVE       5
#define API_UI_POLL_EVENT     6
#define API_UI_WAIT_EVENT     7
#define API_GFX_GET_INFO      8
#define API_GFX_CLEAR         9
#define API_GFX_FILL_RECT     10
#define API_GFX_FRAME_RECT    11
#define API_GFX_HLINE         12
#define API_GFX_VLINE         13
#define API_GFX_DRAW_TEXT     14
#define API_GFX_MEASURE       15
#define API_IPC_SEND          16
#define API_IPC_RECV          17
#define API_LOCK_ACQUIRE      18
#define API_LOCK_RELEASE      19
#define API_MOUSE_GET         20
#define API_UI_WIN_GET        21
#define API_GFX_SET_CLIP      22
#define API_GFX_RESET_CLIP    23
#define API_GFX_INVERT        24
#define API_GFX_BOX           25
#define API_GFX_SEP           26
#define API_UI_WIN_CONTENT    27
#define API_UI_DRAW_BUTTON    28
#define API_UI_WIN_RAISE      29
#define API_UI_WIN_FRONT      30
#define API_UI_WIN_BEGIN      31
#define API_UI_WIN_END        32
#define API_UI_WIN_ORDER      33
#define API_UI_WIN_MORE       34
#define API_GFX_PUSH_CLIP     35
#define API_GFX_POP_CLIP      36
#define API_GFX_SCROLL_RECT   37
#define API_GFX_SET_ORIGIN    38
#define API_UI_WIN_RESIZE     39
#define API_UI_WIN_INVALIDATE 40
#define API_UI_WIN_SET_FLAGS  41
#define API_UI_WIN_MINIMIZE   42
#define API_UI_WIN_MAXIMIZE   43
#define API_UI_WIN_SHADE      44
#define API_UI_GET_WORK_AREA  45
#define API_UI_GET_METRICS    46
#define API_UI_CAPTURE_SET    47
#define API_UI_CAPTURE_REL    48
#define API_UI_TIMER_SET      49
#define API_UI_TIMER_CANCEL   50
#define API_UI_WIN_SET_TITLE  51
#define API_UI_DRAW_SCROLLBAR 52
#define API_UI_SCROLLBAR_EV   53
#define API_UI_SET_BTN_SIDE   54
#define API_UI_SET_DBLCLICK   55
#define API_UI_FRAME_BEGIN    56
#define API_UI_FRAME_END      57
#define API_UI_WIN_SET_MENU   58
#define API_UI_WIN_MENU_SHOW  59
#define API_UI_WIN_SET_CTX    60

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
#define UI_BUTTON_DEFAULT  2

#define UI_SB_VERTICAL     0
#define UI_SB_HORIZONTAL   1

#define UI_TITLE_BTNS_LEFT  0
#define UI_TITLE_BTNS_RIGHT 1

#define UI_DBLCLICK_NONE     0
#define UI_DBLCLICK_SHADE    1
#define UI_DBLCLICK_MAXIMIZE 2

/* Window type presets (z-layer + default chrome/behavior flags) */
#define UI_WIN_DOCUMENT    0
#define UI_WIN_SETTINGS    1
#define UI_WIN_MODAL       2
#define UI_WIN_PALETTE     3
#define UI_WIN_POPUP       4
#define UI_WIN_TOOLTIP     5
#define UI_WIN_TOAST       6
#define UI_WIN_OVERLAY     7
#define UI_WIN_FULLSCREEN  8
#define UI_WIN_DESKTOP     9
#define UI_WIN_PANEL       10
#define UI_WIN_SYS_MODAL   11

/* Composable window chrome and behavior flags */
#define UI_WF_CUSTOM          (1UL << 0)
#define UI_WF_TITLEBAR        (1UL << 1)
#define UI_WF_SLIM_TITLE      (1UL << 2)
#define UI_WF_CLOSE_BTN       (1UL << 3)
#define UI_WF_MIN_BTN         (1UL << 4)
#define UI_WF_MAX_BTN         (1UL << 5)
#define UI_WF_SHADE_BTN       (1UL << 6)
#define UI_WF_RESIZABLE       (1UL << 7)
#define UI_WF_MOVABLE         (1UL << 8)
#define UI_WF_BORDER          (1UL << 9)
#define UI_WF_DOUBLE_BORDER   (1UL << 10)
#define UI_WF_SHADOW          (1UL << 11)
#define UI_WF_NO_ACTIVATE     (1UL << 12)
#define UI_WF_MODAL           (1UL << 13)
#define UI_WF_DISMISS_OUTSIDE (1UL << 14)
#define UI_WF_CLICK_THROUGH   (1UL << 15)
#define UI_WF_NO_MARGIN       (1UL << 16)
#define UI_WF_CONFINED        (1UL << 17)
#define UI_WF_CRITICAL        (1UL << 18) /* blocks & dims parent window, stays paired with it */
#define UI_WF_SYS_CRITICAL    (1UL << 19) /* blocks & dims entire system */

#define UI_EV_NONE         0
#define UI_EV_REDRAW       1
#define UI_EV_MOUSE_MOVE   2
#define UI_EV_MOUSE_DOWN   3
#define UI_EV_MOUSE_UP     4
#define UI_EV_KEY          5
#define UI_EV_CLOSE        6
#define UI_EV_RESIZE       7
#define UI_EV_FOCUS        8
#define UI_EV_MINIMIZE     9
#define UI_EV_SHADE        10
#define UI_EV_TIMER        11
#define UI_EV_KEY_UP       12
#define UI_EV_DOUBLE_CLICK 13
#define UI_EV_MENU         14
#define UI_EV_CONTEXT      15

#define UI_KEY_ESC     27
#define UI_KEY_ENTER   13
#define UI_KEY_BACK    8

#define UI_MOD_SHIFT   0x0001
#define UI_MOD_CTRL    0x0002
#define UI_MOD_CMD     0x0004
#define UI_MOD_OPT     0x0008

#define UI_MENU_FIXED      0x0001
#define UI_MI_DISABLED     0x0001
#define UI_MI_CHECKED      0x0002
#define UI_MI_SEPARATOR    0x0004
#define UI_MI_SUBMENU      0x0008

#define UI_MENU_MAX        8
#define UI_MENU_ITEM_MAX   16
#define UI_MENU_LABEL_MAX  15
#define UI_MENU_DEPTH_MAX  4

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
    uint16_t    type;      /* UI_WIN_* */
    uint16_t    parent;    /* parent window id (0 = none) */
    uint32_t    flags;     /* 0 = type defaults, or UI_WF_CUSTOM | ... */
    int16_t     min_w;     /* 0 = default minimum */
    int16_t     min_h;     /* 0 = default minimum */
    int16_t     max_w;     /* 0 = unlimited */
    int16_t     max_h;     /* 0 = unlimited */
} ui_win_desc_t;

typedef struct {
    uint16_t border;
    uint16_t title_h;
    uint16_t slim_title_h;
    uint16_t content_margin;
    uint16_t button_h;
    uint16_t font_h;
    uint16_t grow_size;
    uint16_t pad;
    uint16_t scrollbar_w;
} ui_metrics_t;

typedef struct {
    int32_t  pos;
    int32_t  content;
    int32_t  viewport;
    int32_t  step;
    uint16_t flags;
    uint8_t  drag_part;
    uint8_t  pad;
    int16_t  drag_off;
    int16_t  reserved;
} ui_scrollbar_t;

typedef struct ui_menu_item {
    uint16_t    id;         /* 0 = separator or unused */
    uint16_t    flags;      /* UI_MI_* */
    const char *label;
    uint16_t    accel_key;
    uint16_t    accel_mods;
    const struct ui_menu_item *submenu; /* nested items, or NULL */
    uint16_t    nsub;                   /* 0 = leaf; max depth UI_MENU_DEPTH_MAX */
} ui_menu_item_t;

typedef struct {
    const char           *title;
    const ui_menu_item_t *items;
    uint16_t              nitems;
} ui_menu_t;

typedef struct {
    uint16_t type;
    uint16_t win;
    int16_t  x;
    int16_t  y;
    uint16_t key;
    uint16_t buttons;
    uint16_t mods;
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
