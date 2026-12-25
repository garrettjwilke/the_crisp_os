/*
 * the crisp OS — provisional window chrome metrics
 *
 * First-pass sketch only. Change these values to restyle every GUI app.
 * Mac 1-bit: 0 = white, 1 = black.
 */
#ifndef THE_CRISP_UI_THEME_H
#define THE_CRISP_UI_THEME_H

#define UI_DESK_PATTERN     0x00000000UL  /* white desktop */
#define UI_WIN_FILL         0x00U         /* white content */
#define UI_FRAME_BLACK      1
#define UI_BORDER           1
#define UI_TITLE_H          19
#define UI_SLIM_TITLE_H     14
#define UI_MENU_H           16
#define UI_TITLE_PAD_X      6
#define UI_CLOSE_SIZE       11
#define UI_SLIM_BTN_SIZE    8
#define UI_CLOSE_INSET      5
#define UI_BTN_GAP          3
#define UI_TITLE_BTN_SIDE   0             /* 0 = left, 1 = right */
#define UI_TITLE_DBLCLICK   1             /* 0 = none, 1 = shade, 2 = maximize */
#define UI_GROW_SIZE        11
#define UI_TITLE_INVERT     0             /* plain white title bar */
#define UI_WIN_DEFAULT_X    48
#define UI_WIN_DEFAULT_Y    40
#define UI_WIN_DEFAULT_W    280
#define UI_WIN_DEFAULT_H    180
#define UI_FONT_W           6
#define UI_FONT_H           12
#define UI_CONTENT_MARGIN   10
#define UI_BUTTON_H         18
#define UI_BUTTON_PAD_X     12
#define UI_BOX_PAD          6
#define UI_PAD              8
#define UI_SCROLLBAR_W      14

#endif /* THE_CRISP_UI_THEME_H */
