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

#define CRISP_API_VERSION  28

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
#define API_GFX_FONT_COUNT    61
#define API_GFX_FONT_INFO     62
#define API_GFX_FONT_FIND     63
#define API_GFX_SET_FONT      64
#define API_GFX_GET_FONT      65
#define API_GFX_FONT_HEIGHT   66
#define API_GFX_DRAW_TEXT_EX  67
#define API_GFX_MEASURE_EX    68
#define API_RT_LAYOUT         69
#define API_RT_DRAW           70
#define API_RT_SCROLL         71
#define API_RT_HIT_TEST       72
#define API_UI_WIN_BEGIN_SCR  73
#define API_RT_SELECT_UPDATE  74
#define API_UI_W_FOCUS_RING   75
#define API_UI_W_CHECKBOX_DR  76
#define API_UI_W_CHECKBOX_EV  77
#define API_UI_W_RADIO_DR     78
#define API_UI_W_RADIO_EV     79
#define API_UI_W_TEXT_DR      80
#define API_UI_W_TEXT_EV      81
#define API_UI_W_LIST_DR      82
#define API_UI_W_LIST_EV      83
#define API_UI_W_PROGRESS_DR  84
#define API_UI_W_DROPDOWN_DR  85
#define API_UI_W_DROPDOWN_POP 86
#define API_UI_W_DROPDOWN_EV  87
#define API_GFX_BITBLT        88
#define API_GFX_DRAW_ICON     89
#define API_UI_WIN_LIST       90
#define API_UI_APP_LAUNCH     91
#define API_UI_APP_FOCUS      92
#define API_UI_W_BUTTON_DR    93
#define API_UI_W_BUTTON_EV    94
#define API_UI_W_TEXTVIEW_DR  95
#define API_UI_W_TEXTVIEW_EV  96
#define API_UI_W_TABLE_DR     97
#define API_UI_W_TABLE_EV     98
#define API_UI_W_SIDEBAR_DR   99
#define API_UI_W_SIDEBAR_EV   100
#define API_UI_W_TABS_DR      101
#define API_UI_W_TABS_EV      102
#define API_UI_W_SPLIT_DR     103
#define API_UI_W_SPLIT_EV     104
#define API_UI_W_TOOLBAR_DR   105
#define API_UI_W_TOOLBAR_EV   106
#define API_UI_W_STATUS_DR    107
#define API_UI_W_CRUMB_DR     108
#define API_UI_W_CRUMB_EV     109
#define API_UI_W_DISCLOSE_DR  110
#define API_UI_W_DISCLOSE_EV  111
#define API_UI_SET_CURSOR     112
#define API_UI_CLIP_SET       113
#define API_UI_CLIP_GET       114
#define API_UI_CLIP_HAS       115
#define API_UI_HOTKEY_REG     116
#define API_UI_HOTKEY_UNREG   117
#define API_UI_DND_BEGIN      118
#define API_UI_DND_GET        119
#define API_RT_COPY_SEL       120
#define API_RT_HANDLE_KEY     121
#define API_RT_SEARCH         122
#define API_SND_BEEP          123
#define API_SND_PLAY          124
#define API_UI_WIN_OVERFLOW   125
#define API_UI_WIN_CONTENT_SZ 126
#define API_GFX_FILL_PAT      127
#define API_GFX_BOX_PAT       128
#define API_GFX_DRAW_ICON_SZ  129
#define API_UI_SET_THEME_PATS 130
#define API_UI_GET_THEME_PATS 131
#define API_UI_WIN_SET_BG_PAT 132
#define API_UI_WIN_SET_TI_PAT 133
#define API_UI_WIN_SET_ICON   134
#define API_UI_WIN_DROP_EN    135
#define API_UI_WIN_DROP_MIME  136
#define API_UI_DND_BEGIN_EX   137
#define API_UI_DND_GET_EX     138
#define API_UI_OUTLINE_SHOW   139
#define API_UI_OUTLINE_HIDE   140
#define API_UI_SESSION_LIST   141
#define API_UI_WIN_INFO       142
#define API_UI_IS_OWNER       143
#define API_MOUSE_SET_SPEED   144
#define API_MOUSE_GET_SPEED   145
#define API_GFX_ICON_LABEL    146
#define API_UI_APP_LAUNCH_ARG 147
#define API_UI_APP_OPEN_ARG   148
#define API_UI_WIN_SET_GEOM   149
#define API_UI_WIN_XOR_RECT   150
#define API_UI_WIN_MENU_FLAGS 151
#define API_UI_WAIT_EVENT_TO  152
#define API_UI_W_TERM_RESET   153
#define API_UI_W_TERM_FEED    154
#define API_UI_W_TERM_DRAW    155
#define API_UI_W_TERM_KEY     156
#define API_UI_W_TERM_FIT     157
#define API_UI_FLOAT_LABEL_SHOW 158
#define API_UI_FLOAT_LABEL_HIDE 159
#define API_UI_SET_THEME_FONTS  160
#define API_UI_GET_THEME_FONTS  161
#define API_GFX_GET_BUILTIN_PAT 162
#define API_UI_BUSY_BEGIN       163
#define API_UI_BUSY_END         164
#define API_UI_BUSY_UPDATE      165
#define API_UI_WIN_GET_SCROLL   166
#define API_UI_WIN_SET_SCROLL   167
#define API_UI_WIN_FULLSCREEN   168
#define API_UI_SET_DOCK_HIDE_MAX 169
#define API_UI_W_TABSIDE_LAY    170
#define API_UI_W_TABSIDE_DR     171
#define API_UI_W_TABSIDE_EV     172
#define API_UI_APP_ICON         173
#define API_UI_FILE_ICON        174
#define API_GFX_TRUNCATE_TEXT   175
#define API_UI_WIN_SET_UNSAVED  176
#define API_UI_WIN_POWER_NOTIFY 177
#define API_UI_TOAST            178
#define API_UI_TOAST_EX         179
#define API_UI_SET_THIN_TITLE   180
#define API_UI_WIN_POPUP_CTX    181
#define API_UI_IDLE_QUERY       182
#define API_GFX_XOR_SEGS        183
#define API_UI_BUSY_CANCELLED   184
#define API_UI_WIN_BEGIN_SCR_REDRAW 185
#define API_GFX_BATCH          186
#define API_UI_PERF_GET        187
#define API_UI_WIN_POWER_REPLY 188
#define API_UI_WAIT_EVENT_WIN  189
#define API_UI_BUSY_PROGRESS   190
#define API_GFX_FILL_ROUND     191
#define API_GFX_FRAME_ROUND    192
#define API_GFX_BLIT_MANY      193
#define API_UI_OPEN_WOMBAT_GET 194
#define API_UI_OPEN_WOMBAT_SET 195
#define API_UI_OPEN_WOMBAT_GP_INFO 196
#define API_UI_OPEN_WOMBAT_GP_READ 197
#define API_UI_OPEN_WOMBAT_GP_SAVE 198
#define API_UI_OPEN_WOMBAT_GP_ACTIVE 199
#define API_UI_OPEN_WOMBAT_REFRESH 200

typedef struct {
    uint32_t api_calls;
    uint32_t batches;
    uint32_t batch_prims;
    uint32_t fills;
    uint32_t fill_pixels;
    uint32_t texts;
    uint32_t bitblts;
    uint32_t strip_moves;
    uint32_t strip_pixels;
    uint32_t scroll_redraws;
    uint32_t redraw_pieces;
} ui_perf_t;

/* Bounded primitive batch replayed under one TRAP. Text pointers refer to app
 * memory and remain valid because replay is synchronous. */
#define GFX_BATCH_MAX 12
#define GFX_BATCH_TEXT_MAX 40
#define GFX_BATCH_FILL   1
#define GFX_BATCH_HLINE  2
#define GFX_BATCH_VLINE  3
#define GFX_BATCH_TEXT   4
#define GFX_BATCH_TEXT_EX 5
#define GFX_BATCH_INVERT 6
#define GFX_BATCH_ROUND_FILL  7  /* font_id = corner radius, style = pattern */
#define GFX_BATCH_ROUND_FRAME 8  /* font_id = corner radius, style = thickness */

typedef struct {
    uint8_t     op;
    uint8_t     pad;
    int16_t     x;
    int16_t     y;
    int16_t     w;
    int16_t     h;
    uint32_t    style;    /* fill pattern or text style */
    int16_t     font_id;
    int16_t     len;
    char        text[GFX_BATCH_TEXT_MAX];
} gfx_batch_cmd_t;

typedef struct {
    uint16_t        count;
    uint16_t        pad;
    gfx_batch_cmd_t cmd[GFX_BATCH_MAX];
} gfx_batch_t;

/* Toast click actions for ui_toast_ex() */
#define UI_TOAST_ACT_NONE   0U
#define UI_TOAST_ACT_FOCUS  1U
#define UI_TOAST_ACT_LAUNCH 2U

typedef struct {
    const char *title;
    const char *msg;
    uint16_t    action;    /* UI_TOAST_ACT_* */
    uint16_t    flags;     /* reserved, 0 = default (top-right) */
    const char *app_path;  /* for UI_TOAST_ACT_LAUNCH */
    const char *app_arg;   /* optional arg for UI_TOAST_ACT_LAUNCH */
} ui_toast_desc_t;

/* Built-in font IDs (IDs 5..31 are loaded on demand from /etc/fonts/) */
#define GFX_FONT_CHICAGO_12   0
#define GFX_FONT_GENEVA_9     1
#define GFX_FONT_GENEVA_12    2
#define GFX_FONT_MONACO_9     3
#define GFX_FONT_TERMINUS_14  4
#define GFX_FONT_CURRENT      (-1)

/* Semantic UI typography roles */
#define UI_FONT_BODY          GFX_FONT_GENEVA_9
#define UI_FONT_HEADER        GFX_FONT_GENEVA_12
#define UI_FONT_CHROME        GFX_FONT_CHICAGO_12
#define UI_FONT_MONO          GFX_FONT_MONACO_9

/* Font info flags */
#define GFX_FONT_F_MONO       (1U << 0)
#define GFX_FONT_F_SERIF      (1U << 1)
#define GFX_FONT_F_BOLD       (1U << 2)
#define GFX_FONT_F_ITALIC     (1U << 3)
#define GFX_FONT_F_ROM        (1U << 8)
#define GFX_FONT_F_DISK       (1U << 9)

/* Text draw styles (bitmask for gfx_draw_text_ex / rt_span_t.style) */
#define GFX_TEXT_NORMAL       0U
#define GFX_TEXT_INVERT       (1U << 0)
#define GFX_TEXT_OPAQUE       (1U << 1)
#define GFX_TEXT_BOLD         (1U << 2)
#define GFX_TEXT_ITALIC       (1U << 3)
#define GFX_TEXT_UNDERLINE    (1U << 4)
#define GFX_TEXT_STRIKE       (1U << 5)
#define GFX_TEXT_DIM          (1U << 6)

/* Rich text block kinds */
#define RT_BLK_PARA           0
#define RT_BLK_H1             1
#define RT_BLK_H2             2
#define RT_BLK_H3             3
#define RT_BLK_CODE           4
#define RT_BLK_QUOTE          5
#define RT_BLK_LIST           6
#define RT_BLK_HR             7

/* Rich text span flags */
#define RT_SPAN_BADGE         (1U << 0)
#define RT_SPAN_ICON          (1U << 1)
#define RT_SPAN_SEARCH        (1U << 2)

#define GFX_BLIT_COPY      0
#define GFX_BLIT_OR        1
#define GFX_BLIT_XOR       2
#define GFX_BLIT_AND       3
#define GFX_BLIT_BIC       4

#define GFX_PAT_WHITE      0
#define GFX_PAT_BLACK      1
#define GFX_PAT_GRAY       2
#define GFX_PAT_LTGRAY     3
#define GFX_PAT_DKGRAY     4
#define GFX_PAT_HSTRIPE    5
#define GFX_PAT_DIAG       6
#define GFX_PAT_DOTS       7
#define GFX_PAT_WAVE       8
#define GFX_PAT_BRICK      9
#define GFX_PAT_TILE32     10
#define GFX_PAT_COUNT      11
#define GFX_PAT_INHERIT    (-1)

#define GFX_ICON_SMALL     16
#define GFX_ICON_LARGE     32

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
#define UI_BUTTON_CANCEL   4
#define UI_BUTTON_TOGGLE   8
#define UI_BUTTON_ON       16
#define UI_BUTTON_DISABLED 32

#define UI_SB_VERTICAL     0
#define UI_SB_HORIZONTAL   1
#define UI_SB_DEFER        (1U << 1) /* app/ui_scroll_defer_t drives arrow-hold repeat & deferred render */
#define UI_SB_DEFERRING    (1U << 2) /* rapid deferred scroll active: draw patterned thumb */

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
#define UI_WF_SETTINGS_BTN    (1UL << 20) /* title-bar Settings cog button (inside menu toggle) */
#define UI_WF_FULLSCREEN_BTN  (1UL << 21) /* title-bar Fullscreen button; required to enter fullscreen */
#define UI_WF_START_MAXIMIZED (1UL << 22) /* create already maximized; stripped before first paint */
#define UI_WF_START_FULLSCREEN (1UL << 23) /* create already fullscreen; stripped before first paint */
#define UI_WF_HUD             (1UL << 24) /* always-on-top desktop chrome */
#define UI_WF_BLANK_CURSOR    (1UL << 25) /* hide the pointer while this window exists */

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
#define UI_EV_HOTKEY       16
#define UI_EV_DRAG_ENTER   17
#define UI_EV_DRAG_OVER    18
#define UI_EV_DRAG_LEAVE   19
#define UI_EV_DROP         20
#define UI_EV_OPEN         21
#define UI_EV_SETTINGS     22
#define UI_EV_POWER_REQ    23
#define UI_EV_MOUSE_WHEEL  24  /* ev.key is signed delta; positive = away / scroll up */
#define UI_EV_POWER_RESULT 25  /* ev.win = window, ev.key = UI_POWER_PROCEED/CANCEL */

/* Mouse button bits in ui_event_t.buttons and mouse_state_t.buttons.
 * bit 0 left, bit 1 right, bit 2 middle. Ctrl-click still opens context menus. */
#define UI_BTN_LEFT        1U
#define UI_BTN_RIGHT       2U
#define UI_BTN_MIDDLE      4U

/* Power action values for UI_EV_POWER_REQ (ev.key) / ui_win_power_notify() */
#define UI_POWER_OFF       0
#define UI_POWER_REBOOT    1
#define UI_POWER_QUIT      2

/* Reply values for UI_EV_POWER_RESULT (ev.key) / ui_win_power_reply() */
#define UI_POWER_PROCEED   0
#define UI_POWER_CANCEL    1

#define UI_KEY_TAB     9
#define UI_KEY_ESC     27
#define UI_KEY_ENTER   13
#define UI_KEY_BACK    8
#define UI_KEY_LEFT    0x101
#define UI_KEY_RIGHT   0x102
#define UI_KEY_DOWN    0x103
#define UI_KEY_UP      0x104
#define UI_KEY_HOME    0x105
#define UI_KEY_END     0x106
#define UI_KEY_DEL     0x107
#define UI_KEY_PGUP    0x108
#define UI_KEY_PGDN    0x109
#define UI_KEY_F11     0x11B

/* Shared widget state flags */
#define UI_W_FOCUSED   (1U << 0)
#define UI_W_DISABLED  (1U << 1)
#define UI_W_PRESSED   (1U << 2)
#define UI_W_DEFAULT   (1U << 3)
#define UI_W_CANCEL    (1U << 4)
#define UI_W_TOGGLE    (1U << 5)
#define UI_W_VERTICAL  (1U << 6)
#define UI_W_CLOSABLE  (1U << 7)
#define UI_W_RIGHT     (1U << 8)
#define UI_W_COLLAPSED   (1U << 9)
#define UI_W_SORTABLE    (1U << 10)
#define UI_W_COLLAPSIBLE (1U << 11)
#define UI_W_ADD_TAB     (1U << 12) /* ui_tabs_t: draw '+' button after last tab */
#define UI_W_ADDABLE     UI_W_ADD_TAB
#define UI_W_POPUP_UP    (1U << 13) /* ui_dropdown_t: open popup upward */

#define UI_TABLE_EV_SORT     3
#define UI_TABLE_EV_RESIZE   4
#define UI_TABLE_EV_RESIZING 5
#define UI_TABLE_EV_HEADER   6
#define UI_SIDEBAR_EV_TOGGLE 2
#define UI_SIDEBAR_EV_EJECT  5
#define UI_SB_EJECT          1U
#define UI_TABS_EV_SELECT    1
#define UI_TABS_EV_CLOSE     3
#define UI_TABS_EV_ADD       4
#define UI_SIDEBAR_COLLAPSED_W 14

#define UI_CURSOR_ARROW     0
#define UI_CURSOR_IBEAM     1
#define UI_CURSOR_HAND      2
#define UI_CURSOR_WAIT      3
#define UI_CURSOR_RESIZE_H  4
#define UI_CURSOR_RESIZE_V  5
#define UI_CURSOR_RESIZE_D  6
#define UI_CURSOR_NODROP    7
#define UI_CURSOR_RESIZE_D2 8
#define UI_CURSOR_COUNT     9

/* ui_busy_begin() flags */
#define UI_BUSY_CRITICAL    0U        /* wait cursor + block/discard all input + dimmed box if msg != NULL */
#define UI_BUSY_NO_DIM      (1U << 0) /* show wait box without dimming background */
#define UI_BUSY_CURSOR_ONLY (1U << 1) /* wait cursor + block/discard input, no box */
#define UI_BUSY_CANCELABLE  (1U << 2) /* wait box gets a Cancel button (click or Esc) */

#define UI_OVERFLOW_SCROLL  0  /* default: WM scrollbars when content overflows */
#define UI_OVERFLOW_RESIZE  1  /* grow the window to fit content */
#define UI_OVERFLOW_CLIP    2  /* clip; no bars and no auto-resize */

#define UI_CLIP_TEXT        0   /* text/plain */
#define UI_CLIP_URI         1   /* text/uri-list */
#define UI_CLIP_TEXT_MAX    4096
#define UI_CLIP_URI_MAX     1024
#define UI_MIME_MAX_LEN     24
#define UI_DROP_MIME_MAX    6

#define UI_TAB_MAX          8
#define UI_SIDEBAR_MAX      16
#define UI_TOOLBAR_MAX      8
#define UI_CRUMB_MAX        6
#define UI_TABLE_COLS_MAX   4
#define UI_HOTKEY_MAX       8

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
    uint16_t header_font_h;
    uint16_t body_font;
    uint16_t header_font;
    uint16_t chrome_font;
    uint16_t mono_font;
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

#define UI_WIN_INFO_TITLE 32
#define UI_WIN_INFO_APP   16

#define UI_WINFO_MAXIMIZED  (1U << 0)
#define UI_WINFO_FULLSCREEN (1U << 1)
#define UI_WINFO_UNSAVED    (1U << 2)

/* Snapshot of one window, including minimized windows.
 * The desktop owner may query any window; an app may query its own. */
typedef struct {
    uint16_t id;
    uint16_t pid;
    uint16_t type;
    uint16_t flags;
    uint8_t  minimized;
    uint8_t  focused;
    uint8_t  shaded;
    uint8_t  state_flags; /* UI_WINFO_* */
    char     title[UI_WIN_INFO_TITLE];
    char     app[UI_WIN_INFO_APP];
} ui_win_info_t;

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

/* open-wombat (ADB-USB Wombat firmware) detection and settings.
 * present is 1 only on ADB Macs with an open-wombat device answering the
 * private wheel/config handler. right_click_mode/scroll_mode values match
 * the device's settings; mouse_scale is 1..16. */
#define CRISP_WOMBAT_RIGHT_CTRL_LEFT 0
#define CRISP_WOMBAT_RIGHT_REAL      1
#define CRISP_WOMBAT_SCROLL_ARROWS   0
#define CRISP_WOMBAT_SCROLL_WHEEL    1
#define CRISP_WOMBAT_OK              0
#define CRISP_WOMBAT_ERR_NOT_PRESENT (-1)
#define CRISP_WOMBAT_ERR_PROTOCOL    (-2)
#define CRISP_WOMBAT_ERR_TRANSFER    (-3)
#define CRISP_WOMBAT_ERR_CHECKSUM    (-4)
typedef struct {
    uint8_t  present;
    uint8_t  protocol;
    uint8_t  right_click_mode;
    uint8_t  mouse_scale;
    uint8_t  scroll_mode;
    uint8_t  host_configured;
    uint8_t  pad[2];
} crisp_open_wombat_t;

/* open-wombat game controller profiles. Control key map order matches the
 * firmware: up, down, left, right, west, south, east, north, L1, R1, L2,
 * R2, select, start, L3, R3, right-stick up/down/left/right. Built-in
 * profiles are ids 0..3; custom profiles start at id 4. */
#define CRISP_GP_NAME_LEN      16
#define CRISP_GP_CONTROLS      20
#define CRISP_GP_MAX_PROFILES  10
#define CRISP_GP_BUILTIN_COUNT 2
#define CRISP_GP_MAX_CUSTOM    8
#define CRISP_GP_KEY_NONE      0xFF
typedef struct {
    uint8_t  id;
    uint8_t  builtin;
    uint8_t  pad[2];
    char     name[CRISP_GP_NAME_LEN];
    uint8_t  keys[CRISP_GP_CONTROLS];
    uint8_t  reserved[4];
} crisp_gamepad_profile_t;

typedef struct {
    uint8_t present;       /* 1 when open-wombat supports profiles (v3) */
    uint8_t protocol;
    uint8_t active;        /* active profile id */
    uint8_t custom_count;  /* number of custom profiles (ids 2..2+count-1) */
    uint8_t pad[4];        /* pad[0] = last CRISP_WOMBAT_ERR_* if present=0 */
} crisp_gamepad_info_t;

typedef struct {
    uint16_t id;
    uint16_t flags;
    uint8_t  height;
    uint8_t  ascent;
    uint8_t  descent;
    uint8_t  leading;
    uint8_t  max_width;
    uint8_t  row_bytes;
    uint16_t reserved;
    char     name[16];
} gfx_font_info_t;

typedef struct {
    int16_t     x;
    int16_t     y;
    int16_t     font_id;   /* GFX_FONT_CURRENT (-1) = active font */
    int16_t     len;       /* -1 = NUL-terminated */
    uint32_t    style;     /* GFX_TEXT_* bitmask */
    const char *text;
} gfx_text_req_t;

typedef struct {
    const char *src;
    char       *dst;
    int16_t     cap;
    int16_t     max_w;
    int16_t     font_id;   /* GFX_FONT_CURRENT (-1) = active font */
    int16_t     pad;
    const char *ellipsis;  /* NULL or "" = hard truncate without ellipsis */
} gfx_trunc_req_t;

typedef struct {
    const char *text;
    uint16_t    len;
    uint8_t     font_id;   /* 0xFF = block default font */
    uint8_t     style;     /* GFX_TEXT_* flags */
    uint16_t    link_id;   /* 0 = plain text, >0 = clickable link */
    uint16_t    flags;     /* RT_SPAN_* */
} rt_span_t;

typedef struct {
    uint8_t     kind;      /* RT_BLK_* */
    uint8_t     indent;    /* extra left indent in pixels */
    uint16_t    first_span;
    uint16_t    span_count;
    uint16_t    margin_top;
    uint16_t    reserved;
} rt_block_t;

typedef struct {
    uint16_t    block_idx;
    uint16_t    start_span;
    uint16_t    start_off;
    uint16_t    end_span;
    uint16_t    end_off;
    uint16_t    h;
    uint16_t    ascent;
    int32_t     y;
    int32_t     char_start;
} rt_line_t;

typedef struct gfx_icon gfx_icon_t;

/* rt_doc_t.flags */
#define RT_DOC_INVERT  (1U << 0)

typedef struct {
    const rt_block_t *blocks;
    uint16_t          block_count;
    uint16_t          reserved;
    const rt_span_t  *spans;
    uint16_t          span_count;
    uint16_t          line_cap;
    rt_line_t        *lines;
    uint16_t          line_count;
    uint16_t          layout_w;
    int32_t           total_h;
    int32_t           sel_start;
    int32_t           sel_end;
    uint16_t          hover_link;
    uint16_t          flags;     /* RT_DOC_* */
    int32_t           caret;
    const char       *search;
    uint16_t          search_len;
    uint16_t          icon_count;
    const gfx_icon_t *icons;
} rt_doc_t;

typedef struct {
    int32_t  char_index;
    uint16_t block_idx;
    uint16_t span_idx;
    uint16_t char_off;
    uint16_t link_id;
} rt_hit_t;

typedef struct {
    const rt_doc_t   *doc;
    const gfx_rect_t *view;
    int32_t           scroll_y;
    int16_t           x;
    int16_t           y;
    rt_hit_t         *out;
} rt_hit_req_t;

typedef struct {
    rt_doc_t         *doc;
    const gfx_rect_t *view;
    int32_t           scroll_y;
    int32_t           new_start;
    int32_t           new_end;
} rt_sel_req_t;

typedef struct {
    const uint8_t *src;
    uint16_t       src_stride;
    int16_t        sx;
    int16_t        sy;
    int16_t        dx;
    int16_t        dy;
    int16_t        w;
    int16_t        h;
    uint16_t       mode;     /* GFX_BLIT_* */
} gfx_bitblt_req_t;

typedef struct {
    int16_t x0;
    int16_t y0;
    int16_t x1;
    int16_t y1;
} gfx_seg_t;

typedef struct {
    uint32_t idle_ms;
    uint8_t  busy;
    uint8_t  pad[3];
} ui_idle_info_t;

struct gfx_icon {
    uint16_t       w;
    uint16_t       h;
    uint16_t       stride;
    uint16_t       reserved;
    const uint8_t *bits;
    const uint8_t *mask;     /* optional; 1 = opaque */
};

typedef struct {
    const gfx_icon_t *small; /* 16x16 variant (optional) */
    const gfx_icon_t *large; /* 32x32 main variant */
} gfx_icon_set_t;

typedef struct {
    uint8_t         w;       /* original tile width: 8, 16, or 32 */
    uint8_t         h;       /* tile height: 8, 16, or 32 (power of 2) */
    uint16_t        reserved;
    const uint32_t *rows;    /* h entries, each pre-tiled to 32 pixels wide */
} gfx_pattern_t;

typedef struct {
    uint16_t             active_title_pat;
    uint16_t             inactive_title_pat;
    uint16_t             slim_title_pat;
    uint16_t             desktop_pat;
    const gfx_pattern_t *active_title_custom;
    const gfx_pattern_t *inactive_title_custom;
    const gfx_pattern_t *slim_title_custom;
    const gfx_pattern_t *desktop_custom;
} ui_theme_pats_t;

typedef struct {
    int16_t body_font;
    int16_t header_font;
    int16_t chrome_font;
    int16_t mono_font;
} ui_theme_fonts_t;

typedef struct {
    int16_t              active_pat;   /* GFX_PAT_* or GFX_PAT_INHERIT (-1) */
    int16_t              inactive_pat; /* GFX_PAT_* or GFX_PAT_INHERIT (-1) */
    const gfx_pattern_t *active_custom;
    const gfx_pattern_t *inactive_custom;
} ui_title_pats_t;

/* Phase 5A retained-lite widget structs (app-owned, zero kernel heap) */
typedef struct {
    int16_t focused;   /* -1 = none, 0..count-1 */
    int16_t count;
} ui_focus_t;

typedef struct {
    const char *label;
    uint8_t     checked;
    uint8_t     pressed;
    uint16_t    flags;
} ui_checkbox_t;

typedef struct {
    const char *label;
    int16_t     value;
    uint8_t     pressed;
    uint8_t     pad;
    uint16_t    flags;
} ui_radio_t;

typedef struct {
    char       *buf;
    uint16_t    cap;       /* buffer capacity including NUL */
    uint16_t    len;
    uint16_t    cursor;
    uint16_t    scroll_x;
    const char *placeholder;
    uint16_t    flags;
    uint8_t     caret_on;
    uint8_t     pad;
    uint16_t    sel;       /* selection anchor; == cursor means no selection */
} ui_textfield_t;

/* Per-widget deferred-scroll state shared by list/table/sidebar/textview.
 * Kept in the app-owned widget struct so no kernel-side pointer table is
 * needed; timing and commit policy live in ui_w_scroll_filter(). */
typedef struct {
    int32_t  rendered_pos;
    uint32_t last_tick;
    uint16_t timer_id;
    uint8_t  pending;
    uint8_t  holding;
    uint8_t  pad[2];
} ui_w_scroll_t;

typedef struct {
    const char *const *items;
    int16_t            count;
    int16_t            selected;
    int16_t            row_h;    /* 0 = default (14px) */
    uint16_t           flags;
    ui_scrollbar_t     sb;
    ui_w_scroll_t      wscroll;
} ui_list_t;

typedef struct {
    int32_t     value;
    int32_t     max;
    const char *label;
    uint16_t    flags;
    uint16_t    pad;
} ui_progress_t;

typedef struct {
    const char *const *items;
    int16_t            count;
    int16_t            selected;
    uint8_t            open;
    uint8_t            pressed;
    uint16_t           flags;
} ui_dropdown_t;

typedef struct {
    const char *label;
    uint16_t    flags;
    uint8_t     pressed;
    uint8_t     on;
} ui_button_t;

typedef struct {
    char          *buf;
    uint16_t       cap;
    uint16_t       len;
    uint16_t       cursor;
    uint16_t       sel;
    int32_t        scroll_y;
    uint16_t       flags;
    uint8_t        caret_on;
    uint8_t        dragging;
    ui_scrollbar_t sb;
    ui_w_scroll_t  wscroll;
} ui_textview_t;

#define UI_TERM_MAX_COLS 80
#define UI_TERM_MAX_ROWS 24

typedef struct {
    uint8_t  cells[UI_TERM_MAX_ROWS][UI_TERM_MAX_COLS];
    uint8_t  rev[UI_TERM_MAX_ROWS][UI_TERM_MAX_COLS];
    int16_t  cols;
    int16_t  rows;
    int16_t  cx;
    int16_t  cy;
    uint8_t  reverse;
    uint8_t  cursor_on;
    uint8_t  esc;
    uint8_t  esc_n;
    int16_t  esc_p[4];
    uint16_t flags;
    uint8_t  scroll_lines;
    uint8_t  drawn_cursor_on;
    uint8_t  drawn;
    uint8_t  full_dirty;
    uint8_t  dirty_r0;
    uint8_t  dirty_r1;
    int16_t  drawn_cx;
    int16_t  drawn_cy;
} ui_term_t;

typedef struct {
    ui_term_t  *term;
    const char *buf;
    int16_t     len;
    int16_t     pad;
} ui_term_feed_t;

typedef struct {
    ui_term_t *term;
    uint16_t   key;
    uint16_t   mods;
    char      *out;
    int16_t    cap;
    int16_t    pad;
} ui_term_key_t;

typedef struct {
    const gfx_rect_t *r;
    int16_t          *cols;
    int16_t          *rows;
} ui_term_fit_t;

typedef struct {
    const char *const *cells; /* row-major, rows * cols */
    const char *const *headers;
    int16_t            rows;
    int16_t            cols;
    int16_t            selected;
    int16_t            row_h;
    uint16_t           flags;
    ui_scrollbar_t     sb;
    int8_t             sort_col;       /* -1 = none, 0..cols-1 = active sort column */
    uint8_t            sort_desc;      /* 0 = ascending, 1 = descending */
    uint8_t            sort_desc_mask; /* bit c = 1: column c defaults to descending */
    uint8_t            sort_pad;
    int16_t            col_w[UI_TABLE_COLS_MAX]; /* 0 = equal-width layout */
    uint8_t            resize_on;      /* 1 while a header divider is being dragged */
    int8_t             resize_div;     /* left column of the dragged divider */
    int16_t            resize_x;       /* preview divider x in content coords */
    ui_w_scroll_t      wscroll;
} ui_table_t;

typedef struct {
    const char *label;
    uint8_t     header; /* 1 = section header, not selectable */
    uint8_t     flags;  /* UI_SB_EJECT: trailing eject glyph */
} ui_sidebar_item_t;

typedef struct {
    const ui_sidebar_item_t *items;
    int16_t                  count;
    int16_t                  selected;
    int16_t                  width;
    uint16_t                 flags;
    ui_scrollbar_t           sb;
    ui_w_scroll_t            wscroll;
} ui_sidebar_t;

typedef struct {
    const char *const *labels;
    int16_t            count;
    int16_t            selected;
    int16_t            first; /* overflow scroll */
    uint16_t           flags; /* UI_W_CLOSABLE, UI_W_ADDABLE */
} ui_tabs_t;

typedef struct {
    int16_t  pos;     /* divider offset from left/top */
    int16_t  min_a;
    int16_t  min_b;
    uint8_t  dragging;
    uint8_t  pad;
    uint16_t flags;   /* UI_W_VERTICAL = stacked panes */
} ui_split_t;

typedef struct {
    const char *const *labels;
    int16_t            count;
    int16_t            pressed;
    uint16_t           flags;
} ui_toolbar_t;

typedef struct {
    const char *text;
    uint16_t    flags;
} ui_statusbar_t;

typedef struct {
    const char *const *parts;
    int16_t            count;
    int16_t            selected;
    uint16_t           flags;
} ui_breadcrumb_t;

typedef struct {
    const char *label;
    uint8_t     open;
    uint8_t     pressed;
    uint16_t    flags;
} ui_disclose_t;

typedef struct {
    int16_t  selected;
    int16_t  count;
} ui_pages_t;

#define UI_TABSIDE_MAX          8
#define UI_TABSIDE_EV_TAB       1  /* icon tab changed */
#define UI_TABSIDE_EV_LIST      2  /* list selection changed */
#define UI_TABSIDE_EV_ACTIVATE  3  /* list double-click or Return */

typedef struct {
    const gfx_icon_t *const *icons;
    const char *const       *labels;
    int16_t                  count;
    int16_t                  selected;
    int16_t                  extra_h; /* optional accessory row; 0 = none */
    uint16_t                 flags;
    ui_list_t               *list;
    gfx_rect_t               tabs_r;
    gfx_rect_t               label_r;
    gfx_rect_t               extra_r;
    gfx_rect_t               list_r;
} ui_tabsidebar_t;

typedef struct {
    uint16_t    mime; /* UI_CLIP_TEXT / UI_CLIP_URI */
    uint16_t    len;
    const void *data;
    void       *out;
    uint16_t    cap;
    uint16_t    pad;
} ui_clip_req_t;

typedef struct {
    uint16_t    mime;
    uint16_t    len;
    const void *data;
} ui_dnd_req_t;

typedef struct {
    const char *mime;
    const void *data;
    uint16_t    len;
    uint16_t    pad;
} ui_dnd_ex_req_t;

typedef struct {
    void       *out;
    uint16_t    cap;
    uint16_t    len;
    char        mime[UI_MIME_MAX_LEN];
} ui_dnd_data_t;

typedef struct {
    const uint8_t *pcm;
    uint16_t       len;
    uint16_t       pad;
} snd_play_req_t;

typedef struct {
    rt_doc_t         *doc;
    const gfx_rect_t *view;
    int32_t           scroll_y;
    uint16_t          key;
    uint16_t          mods;
} rt_key_req_t;

#endif /* THE_CRISP_API_H */
