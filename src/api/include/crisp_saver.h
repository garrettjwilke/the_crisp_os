/*
 * Shared screensaver modules. Linked into the desktop and Settings only.
 * Savers draw with the helpers below; they do not create windows.
 */
#ifndef CRISP_SAVER_H
#define CRISP_SAVER_H

#include <stdint.h>
#include "crisp_gui.h"

#define CRISP_SAVER_COUNT    4
#define CRISP_SAVER_PARAMS   2
#define CRISP_SAVER_FRAME_MS 60
#define CRISP_SAVER_TIMER    1
/* Preview ignores mouse and keys this long so the click's follow-through
 * does not cancel the blank before the first frame is on screen. */
#define CRISP_SAVER_GRACE_MS    500
#define CRISP_SAVER_GRACE_TIMER 2

#define CRISP_SAVER_PAINT    0
#define CRISP_SAVER_INVERT   1

typedef struct {
    const char *name;
    int         def;
    int         min;
    int         max;
} crisp_saver_param_t;

typedef struct {
    int      w;
    int      h;
    unsigned frame;
    int      param[CRISP_SAVER_PARAMS];
    int      force;                 /* 1 = paint the whole frame */
    int      priv[8];
} crisp_saver_ctx_t;

typedef struct {
    const char         *id;
    const char         *name;
    int                 nparams;
    crisp_saver_param_t param[CRISP_SAVER_PARAMS];
    int               (*step)(crisp_saver_ctx_t *ctx);
} crisp_saver_def_t;

int  crisp_saver_count(void);
const crisp_saver_def_t *crisp_saver_get(int index);
int  crisp_saver_find(const char *id);

void crisp_saver_fill(int x, int y, int w, int h, int black);
void crisp_saver_fill_pat(int x, int y, int w, int h, const gfx_pattern_t *pat);
void crisp_saver_invert(const crisp_saver_ctx_t *ctx);
void crisp_saver_scroll(const crisp_saver_ctx_t *ctx, int dx, int dy);
void crisp_saver_disc(int cx, int cy, int r, int black);
void crisp_saver_xor_segs(const gfx_seg_t *segs, int n);

typedef struct {
    int      win;
    int      index;
    int      preview;
    unsigned frame;
    int      param[CRISP_SAVER_PARAMS];
    int      grace;                 /* 1 = ignore wake input (preview only) */
    crisp_saver_ctx_t ctx;
} crisp_saver_host_t;

void crisp_saver_host_init(crisp_saver_host_t *h);
int  crisp_saver_host_active(const crisp_saver_host_t *h);
int  crisp_saver_host_matches(const crisp_saver_host_t *h, int index, const int *param);
void crisp_saver_host_start(crisp_saver_host_t *h, int index, const int *param, int preview);
void crisp_saver_host_stop(crisp_saver_host_t *h);
/* 1 = event belonged to the blank window and was consumed. */
int  crisp_saver_host_event(crisp_saver_host_t *h, const ui_event_t *ev);

#endif
