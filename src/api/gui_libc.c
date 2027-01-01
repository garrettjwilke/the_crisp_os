/*
 * the crisp OS — TRAP #1 GUI/GFX userland stubs (libcrisp.a)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "crisp_gui.h"
#include "crisp_config.h"

extern int32_t api_raw_call0(uint32_t num);
extern int32_t api_raw_call1(uint32_t num, uint32_t a1);
extern int32_t api_raw_call2(uint32_t num, uint32_t a1, uint32_t a2);
extern int32_t api_raw_call3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);
extern int32_t api_raw_call4(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);

/* Primitive batch: active only inside a successful window draw transaction.
 * Any non-batched API call flushes queued primitives first, preserving order
 * around clip changes, rich text, widgets, bitblts and scroll operations. */
static gfx_batch_t g_batch;
static uint8_t g_batch_active;
static uint8_t g_batch_enabled = 1;
static void gfx_batch_flush(void);

void ui_draw_batch_set(int enabled)
{
    if (!enabled) {
        gfx_batch_flush();
        g_batch_active = 0;
    }
    g_batch_enabled = enabled ? 1 : 0;
}

static void gfx_batch_flush(void)
{
    if (g_batch.count > 0) {
        api_raw_call1(API_GFX_BATCH, (uint32_t)(uintptr_t)&g_batch);
        g_batch.count = 0;
    }
}

static void gfx_batch_start(void)
{
    g_batch.count = 0;
    g_batch_active = 1;
}

static void gfx_batch_stop(void)
{
    gfx_batch_flush();
    g_batch_active = 0;
}

static int gfx_batch_append(uint8_t op, int x, int y, int w, int h,
                            uint32_t style, const char *text,
                            int font_id, int len)
{
    gfx_batch_cmd_t *c;
    int n = 0;

    if (!g_batch_active)
        return 0;
    if (text) {
        if (len < 0)
            n = (int)strlen(text);
        else
            n = len;
        /* Locals on the app stack must not outlive the draw call: inline short
         * strings and leave long ones on the immediate TRAP path. */
        if (n >= GFX_BATCH_TEXT_MAX) {
            gfx_batch_flush();
            return 0;
        }
    }
    if (g_batch.count >= GFX_BATCH_MAX)
        gfx_batch_flush();
    c = &g_batch.cmd[g_batch.count++];
    c->op = op;
    c->pad = 0;
    c->x = (int16_t)x;
    c->y = (int16_t)y;
    c->w = (int16_t)w;
    c->h = (int16_t)h;
    c->style = style;
    c->font_id = (int16_t)font_id;
    c->len = (int16_t)n;
    if (text) {
        int i;
        for (i = 0; i < n; i++)
            c->text[i] = text[i];
        c->text[n] = '\0';
    } else {
        c->text[0] = '\0';
    }
    return 1;
}

static int gfx_batch_passthrough(uint32_t num)
{
    switch (num) {
    case API_VERSION:
    case API_GFX_GET_INFO:
    case API_GFX_MEASURE:
    case API_GFX_FONT_COUNT:
    case API_GFX_FONT_INFO:
    case API_GFX_FONT_FIND:
    case API_GFX_GET_FONT:
    case API_GFX_FONT_HEIGHT:
    case API_GFX_MEASURE_EX:
    case API_UI_WIN_CONTENT:
    case API_UI_WIN_INFO:
    case API_UI_GET_METRICS:
    case API_UI_GET_WORK_AREA:
        return 1;
    default:
        return 0;
    }
}

static void gfx_batch_gate(uint32_t num)
{
    if (g_batch_active && g_batch.count > 0 && !gfx_batch_passthrough(num))
        gfx_batch_flush();
}

int32_t api_call0(uint32_t num)
{
    gfx_batch_gate(num);
    return api_raw_call0(num);
}

int32_t api_call1(uint32_t num, uint32_t a1)
{
    gfx_batch_gate(num);
    return api_raw_call1(num, a1);
}

int32_t api_call2(uint32_t num, uint32_t a1, uint32_t a2)
{
    gfx_batch_gate(num);
    return api_raw_call2(num, a1, a2);
}

int32_t api_call3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3)
{
    gfx_batch_gate(num);
    return api_raw_call3(num, a1, a2, a3);
}

int32_t api_call4(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    gfx_batch_gate(num);
    return api_raw_call4(num, a1, a2, a3, a4);
}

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
    if (!r)
        return -1;
    if (gfx_batch_append(GFX_BATCH_FILL, r->x, r->y, r->w, r->h, pattern,
                         0, 0, 0))
        return 0;
    return (int)api_call2(API_GFX_FILL_RECT, (uint32_t)(uintptr_t)r, pattern);
}

int gfx_frame_rect(const gfx_rect_t *r)
{
    return (int)api_call1(API_GFX_FRAME_RECT, (uint32_t)(uintptr_t)r);
}

int gfx_hline(int x, int y, int w)
{
    if (gfx_batch_append(GFX_BATCH_HLINE, x, y, w, 1, 0, 0, 0, 0))
        return 0;
    return (int)api_call3(API_GFX_HLINE, (uint32_t)x, (uint32_t)y, (uint32_t)w);
}

int gfx_vline(int x, int y, int h)
{
    if (gfx_batch_append(GFX_BATCH_VLINE, x, y, 1, h, 0, 0, 0, 0))
        return 0;
    return (int)api_call3(API_GFX_VLINE, (uint32_t)x, (uint32_t)y, (uint32_t)h);
}

int gfx_draw_text(int x, int y, const char *s)
{
    if (gfx_batch_append(GFX_BATCH_TEXT, x, y, 0, 0, 0, s, 0, -1))
        return 0;
    return (int)api_call4(API_GFX_DRAW_TEXT, (uint32_t)x, (uint32_t)y,
                          (uint32_t)(uintptr_t)s, 0);
}

int gfx_measure_text(const char *s)
{
    return (int)api_call1(API_GFX_MEASURE, (uint32_t)(uintptr_t)s);
}

int gfx_font_count(void)
{
    return (int)api_call0(API_GFX_FONT_COUNT);
}

int gfx_font_info(int id, gfx_font_info_t *out)
{
    return (int)api_call2(API_GFX_FONT_INFO, (uint32_t)id, (uint32_t)(uintptr_t)out);
}

int gfx_font_find(const char *name)
{
    return (int)api_call1(API_GFX_FONT_FIND, (uint32_t)(uintptr_t)name);
}

int gfx_set_font(int id)
{
    return (int)api_call1(API_GFX_SET_FONT, (uint32_t)id);
}

int gfx_get_font(void)
{
    return (int)api_call0(API_GFX_GET_FONT);
}

int gfx_font_height(void)
{
    return (int)api_call0(API_GFX_FONT_HEIGHT);
}

int gfx_draw_text_ex(int x, int y, const char *s, int len, int font_id, uint32_t style)
{
    gfx_text_req_t req;
    if (gfx_batch_append(GFX_BATCH_TEXT_EX, x, y, 0, 0, style, s,
                         font_id, len))
        return 0;
    req.x = (int16_t)x;
    req.y = (int16_t)y;
    req.font_id = (int16_t)font_id;
    req.len = (int16_t)len;
    req.style = style;
    req.text = s;
    return (int)api_call1(API_GFX_DRAW_TEXT_EX, (uint32_t)(uintptr_t)&req);
}

int gfx_measure_text_ex(const char *s, int len, int font_id, uint32_t style)
{
    gfx_text_req_t req;
    req.x = 0;
    req.y = 0;
    req.font_id = (int16_t)font_id;
    req.len = (int16_t)len;
    req.style = style;
    req.text = s;
    return (int)api_call1(API_GFX_MEASURE_EX, (uint32_t)(uintptr_t)&req);
}

int rt_layout(rt_doc_t *doc, int width)
{
    return (int)api_call2(API_RT_LAYOUT, (uint32_t)(uintptr_t)doc, (uint32_t)width);
}

int rt_draw(const rt_doc_t *doc, const gfx_rect_t *view, int32_t scroll_y)
{
    return (int)api_call3(API_RT_DRAW, (uint32_t)(uintptr_t)doc,
                          (uint32_t)(uintptr_t)view, (uint32_t)scroll_y);
}

int rt_scroll(const rt_doc_t *doc, const gfx_rect_t *view, int32_t old_y, int32_t new_y)
{
    return (int)api_call4(API_RT_SCROLL, (uint32_t)(uintptr_t)doc,
                          (uint32_t)(uintptr_t)view, (uint32_t)old_y, (uint32_t)new_y);
}

int rt_hit_test(const rt_doc_t *doc, const gfx_rect_t *view, int32_t scroll_y,
                int x, int y, rt_hit_t *out)
{
    rt_hit_req_t req;
    req.doc = doc;
    req.view = view;
    req.scroll_y = scroll_y;
    req.x = (int16_t)x;
    req.y = (int16_t)y;
    req.out = out;
    return (int)api_call1(API_RT_HIT_TEST, (uint32_t)(uintptr_t)&req);
}

int rt_select_update(rt_doc_t *doc, const gfx_rect_t *view, int32_t scroll_y,
                     int32_t new_start, int32_t new_end)
{
    rt_sel_req_t req;
    req.doc = doc;
    req.view = view;
    req.scroll_y = scroll_y;
    req.new_start = new_start;
    req.new_end = new_end;
    return (int)api_call1(API_RT_SELECT_UPDATE, (uint32_t)(uintptr_t)&req);
}

int gfx_set_clip(const gfx_rect_t *r)
{
    return (int)api_call1(API_GFX_SET_CLIP, (uint32_t)(uintptr_t)r);
}

int gfx_reset_clip(void)
{
    return (int)api_call0(API_GFX_RESET_CLIP);
}

int gfx_push_clip(const gfx_rect_t *r)
{
    return (int)api_call1(API_GFX_PUSH_CLIP, (uint32_t)(uintptr_t)r);
}

int gfx_pop_clip(void)
{
    return (int)api_call0(API_GFX_POP_CLIP);
}

int gfx_bitblt(const gfx_bitblt_req_t *req)
{
    return (int)api_call1(API_GFX_BITBLT, (uint32_t)(uintptr_t)req);
}

int gfx_blit_many(const gfx_bitblt_req_t *reqs, int count)
{
    if (!reqs || count <= 0)
        return -1;
    return (int)api_call2(API_GFX_BLIT_MANY, (uint32_t)(uintptr_t)reqs,
                          (uint32_t)count);
}

void gfx_blit_batch_reset(gfx_blit_batch_t *b)
{
    if (b)
        b->count = 0;
}

void gfx_blit_batch_flush(gfx_blit_batch_t *b)
{
    if (!b || b->count <= 0)
        return;
    gfx_blit_many(b->req, b->count);
    b->count = 0;
}

void gfx_blit_batch_add(gfx_blit_batch_t *b, const uint8_t *src,
                        int src_stride, int x, int y, int w, int h, int mode)
{
    gfx_bitblt_req_t *q;
    if (!b || !src || w <= 0 || h <= 0)
        return;
    if (b->count >= GFX_BLIT_BATCH_MAX)
        gfx_blit_batch_flush(b);
    q = &b->req[b->count++];
    q->src = src;
    q->src_stride = (uint16_t)src_stride;
    q->sx = 0;
    q->sy = 0;
    q->dx = (int16_t)x;
    q->dy = (int16_t)y;
    q->w = (int16_t)w;
    q->h = (int16_t)h;
    q->mode = (uint16_t)mode;
}

int gfx_draw_icon(int x, int y, const gfx_icon_t *icon)
{
    return (int)api_call3(API_GFX_DRAW_ICON, (uint32_t)x, (uint32_t)y,
                          (uint32_t)(uintptr_t)icon);
}

int gfx_scroll_rect(const gfx_rect_t *r, int dx, int dy)
{
    return (int)api_call3(API_GFX_SCROLL_RECT, (uint32_t)(uintptr_t)r,
                          (uint32_t)dx, (uint32_t)dy);
}

int gfx_set_origin(int x, int y)
{
    return (int)api_call2(API_GFX_SET_ORIGIN, (uint32_t)x, (uint32_t)y);
}

int gfx_invert_rect(const gfx_rect_t *r)
{
    if (!r)
        return -1;
    if (gfx_batch_append(GFX_BATCH_INVERT, r->x, r->y, r->w, r->h,
                         0, 0, 0, 0))
        return 0;
    return (int)api_call1(API_GFX_INVERT, (uint32_t)(uintptr_t)r);
}

int gfx_xor_segs(const gfx_seg_t *segs, int n)
{
    return (int)api_call2(API_GFX_XOR_SEGS, (uint32_t)(uintptr_t)segs, (uint32_t)n);
}

int gfx_box(const gfx_rect_t *r, uint32_t style, uint32_t fill)
{
    return (int)api_call3(API_GFX_BOX, (uint32_t)(uintptr_t)r, style, fill);
}

int gfx_separator(int x, int y, int len, uint32_t flags)
{
    return (int)api_call4(API_GFX_SEP, (uint32_t)x, (uint32_t)y,
                          (uint32_t)len, flags);
}

int ui_perf_get(ui_perf_t *out)
{
    return (int)api_call1(API_UI_PERF_GET, (uint32_t)(uintptr_t)out);
}

int ui_init(void)
{
    return (int)api_call0(API_UI_INIT);
}

int ui_win_create(const ui_win_desc_t *desc)
{
    return (int)api_call1(API_UI_WIN_CREATE, (uint32_t)(uintptr_t)desc);
}

int ui_win_move(int win, int x, int y)
{
    return (int)api_call3(API_UI_WIN_MOVE, (uint32_t)win, (uint32_t)x, (uint32_t)y);
}

int ui_win_resize(int win, int w, int h)
{
    return (int)api_call3(API_UI_WIN_RESIZE, (uint32_t)win, (uint32_t)w, (uint32_t)h);
}

int ui_win_set_geom(int win, const gfx_rect_t *r)
{
    return (int)api_call2(API_UI_WIN_SET_GEOM, (uint32_t)win, (uint32_t)(uintptr_t)r);
}

int ui_win_invalidate(int win, const gfx_rect_t *r)
{
    return (int)api_call2(API_UI_WIN_INVALIDATE, (uint32_t)win, (uint32_t)(uintptr_t)r);
}

int ui_win_set_flags(int win, uint32_t flags)
{
    return (int)api_call2(API_UI_WIN_SET_FLAGS, (uint32_t)win, flags);
}

int ui_win_set_title(int win, const char *title)
{
    return (int)api_call2(API_UI_WIN_SET_TITLE, (uint32_t)win, (uint32_t)(uintptr_t)title);
}

int ui_win_minimize(int win, int minimized)
{
    return (int)api_call2(API_UI_WIN_MINIMIZE, (uint32_t)win, (uint32_t)minimized);
}

int ui_win_maximize(int win, int maximized)
{
    return (int)api_call2(API_UI_WIN_MAXIMIZE, (uint32_t)win, (uint32_t)maximized);
}

int ui_win_fullscreen(int win, int fullscreen)
{
    return (int)api_call2(API_UI_WIN_FULLSCREEN, (uint32_t)win, (uint32_t)fullscreen);
}

int ui_set_dock_hide_on_max(int enabled)
{
    return (int)api_call1(API_UI_SET_DOCK_HIDE_MAX, (uint32_t)enabled);
}

int ui_win_shade(int win, int shaded)
{
    return (int)api_call2(API_UI_WIN_SHADE, (uint32_t)win, (uint32_t)shaded);
}

int ui_win_get(int win, ui_win_desc_t *out)
{
    return (int)api_call2(API_UI_WIN_GET, (uint32_t)win, (uint32_t)(uintptr_t)out);
}

int ui_win_content(int win, gfx_rect_t *out)
{
    return (int)api_call2(API_UI_WIN_CONTENT, (uint32_t)win, (uint32_t)(uintptr_t)out);
}

int ui_win_raise(int win)
{
    return (int)api_call1(API_UI_WIN_RAISE, (uint32_t)win);
}

int ui_win_front(void)
{
    return (int)api_call0(API_UI_WIN_FRONT);
}

static int ui_begin_batch_call(uint32_t num, int win)
{
    int r;
    gfx_batch_stop();
    r = (int)api_raw_call1(num, (uint32_t)win);
    if (r == 0 && g_batch_enabled)
        gfx_batch_start();
    return r;
}

int ui_win_begin_draw(int win)
{
    return ui_begin_batch_call(API_UI_WIN_BEGIN, win);
}

int ui_win_begin_scroll(int win)
{
    return ui_begin_batch_call(API_UI_WIN_BEGIN_SCR, win);
}

int ui_win_begin_scroll_redraw(int win)
{
    return ui_begin_batch_call(API_UI_WIN_BEGIN_SCR_REDRAW, win);
}

int ui_win_more_draw(int win)
{
    int r;
    gfx_batch_flush();
    r = (int)api_raw_call1(API_UI_WIN_MORE, (uint32_t)win);
    if (r != 0 && g_batch_enabled)
        gfx_batch_start();
    else
        g_batch_active = 0;
    return r;
}

int ui_win_end_draw(void)
{
    gfx_batch_stop();
    return (int)api_raw_call0(API_UI_WIN_END);
}

int ui_win_order(int *ids, int max)
{
    return (int)api_call2(API_UI_WIN_ORDER, (uint32_t)(uintptr_t)ids, (uint32_t)max);
}

int ui_win_list(int *ids, int max)
{
    return (int)api_call2(API_UI_WIN_LIST, (uint32_t)(uintptr_t)ids, (uint32_t)max);
}

int ui_session_list(ui_win_info_t *out, int max)
{
    return (int)api_call2(API_UI_SESSION_LIST, (uint32_t)(uintptr_t)out, (uint32_t)max);
}

int ui_win_info(int win, ui_win_info_t *out)
{
    return (int)api_call2(API_UI_WIN_INFO, (uint32_t)win, (uint32_t)(uintptr_t)out);
}

int ui_is_owner(void)
{
    return (int)api_call0(API_UI_IS_OWNER);
}

int ui_mouse_set_speed(int speed)
{
    return (int)api_call1(API_MOUSE_SET_SPEED, (uint32_t)speed);
}

int ui_mouse_get_speed(void)
{
    return (int)api_call0(API_MOUSE_GET_SPEED);
}

int ui_open_wombat_get(crisp_open_wombat_t *out)
{
    return (int)api_call1(API_UI_OPEN_WOMBAT_GET, (uint32_t)(uintptr_t)out);
}

int ui_open_wombat_set(const crisp_open_wombat_t *in)
{
    return (int)api_call1(API_UI_OPEN_WOMBAT_SET, (uint32_t)(uintptr_t)in);
}

int ui_open_wombat_gamepad_info(crisp_gamepad_info_t *out)
{
    return (int)api_call1(API_UI_OPEN_WOMBAT_GP_INFO, (uint32_t)(uintptr_t)out);
}

int ui_open_wombat_gamepad_read(int id, crisp_gamepad_profile_t *out)
{
    return (int)api_call2(API_UI_OPEN_WOMBAT_GP_READ, (uint32_t)id,
                          (uint32_t)(uintptr_t)out);
}

int ui_open_wombat_gamepad_save(int id, const crisp_gamepad_profile_t *in)
{
    return (int)api_call2(API_UI_OPEN_WOMBAT_GP_SAVE, (uint32_t)id,
                          (uint32_t)(uintptr_t)in);
}

int ui_open_wombat_gamepad_set_active(int id)
{
    return (int)api_call1(API_UI_OPEN_WOMBAT_GP_ACTIVE, (uint32_t)id);
}

int ui_open_wombat_refresh(void)
{
    return (int)api_call0(API_UI_OPEN_WOMBAT_REFRESH);
}

int ui_app_launch(const char *path)
{
    return (int)api_call1(API_UI_APP_LAUNCH, (uint32_t)(uintptr_t)path);
}

int ui_app_launch_arg(const char *path, const char *arg)
{
    return (int)api_call2(API_UI_APP_LAUNCH_ARG, (uint32_t)(uintptr_t)path,
                          (uint32_t)(uintptr_t)arg);
}

int ui_app_open_arg(char *out, int cap)
{
    return (int)api_call2(API_UI_APP_OPEN_ARG, (uint32_t)(uintptr_t)out, (uint32_t)cap);
}

int ui_app_focus(uint16_t pid)
{
    return (int)api_call1(API_UI_APP_FOCUS, (uint32_t)pid);
}

int ui_get_work_area(gfx_rect_t *out)
{
    return (int)api_call1(API_UI_GET_WORK_AREA, (uint32_t)(uintptr_t)out);
}

int ui_get_metrics(ui_metrics_t *out)
{
    return (int)api_call1(API_UI_GET_METRICS, (uint32_t)(uintptr_t)out);
}

int ui_set_title_btn_side(int side)
{
    return (int)api_call1(API_UI_SET_BTN_SIDE, (uint32_t)side);
}

int ui_set_title_dblclick(int action)
{
    return (int)api_call1(API_UI_SET_DBLCLICK, (uint32_t)action);
}

int ui_set_thin_title(int on)
{
    return (int)api_call1(API_UI_SET_THIN_TITLE, (uint32_t)on);
}

int ui_frame_begin(void)
{
    return (int)api_call0(API_UI_FRAME_BEGIN);
}

int ui_frame_end(void)
{
    return (int)api_call0(API_UI_FRAME_END);
}

int ui_capture_set(int win)
{
    return (int)api_call1(API_UI_CAPTURE_SET, (uint32_t)win);
}

int ui_capture_release(void)
{
    return (int)api_call0(API_UI_CAPTURE_REL);
}

int ui_timer_set(int win, uint16_t id, uint32_t ms)
{
    return (int)api_call3(API_UI_TIMER_SET, (uint32_t)win, (uint32_t)id, ms);
}

void ui_idle_query(ui_idle_info_t *out)
{
    api_call1(API_UI_IDLE_QUERY, (uint32_t)(uintptr_t)out);
}

int ui_timer_cancel(int win, uint16_t id)
{
    return (int)api_call2(API_UI_TIMER_CANCEL, (uint32_t)win, (uint32_t)id);
}

int ui_draw_button(const gfx_rect_t *r, const char *label, uint32_t flags)
{
    return (int)api_call3(API_UI_DRAW_BUTTON, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)label, flags);
}

int ui_draw_scrollbar(const gfx_rect_t *r, const ui_scrollbar_t *sb)
{
    return (int)api_call2(API_UI_DRAW_SCROLLBAR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)sb);
}

int ui_scrollbar_event(const gfx_rect_t *r, ui_scrollbar_t *sb, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_SCROLLBAR_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)sb, (uint32_t)(uintptr_t)ev);
}

int ui_w_focus_ring(const gfx_rect_t *r)
{
    return (int)api_call1(API_UI_W_FOCUS_RING, (uint32_t)(uintptr_t)r);
}

int ui_w_checkbox_draw(const gfx_rect_t *r, const ui_checkbox_t *cb)
{
    return (int)api_call2(API_UI_W_CHECKBOX_DR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)cb);
}

int ui_w_checkbox_event(const gfx_rect_t *r, ui_checkbox_t *cb, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_CHECKBOX_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)cb, (uint32_t)(uintptr_t)ev);
}

int ui_w_radio_draw(const gfx_rect_t *r, const ui_radio_t *rb, int16_t group_val)
{
    return (int)api_call3(API_UI_W_RADIO_DR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)rb, (uint32_t)(int32_t)group_val);
}

int ui_w_radio_event(const gfx_rect_t *r, ui_radio_t *rb, int16_t *group_val, const ui_event_t *ev)
{
    return (int)api_call4(API_UI_W_RADIO_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)rb, (uint32_t)(uintptr_t)group_val,
                          (uint32_t)(uintptr_t)ev);
}

int ui_w_textfield_draw(const gfx_rect_t *r, const ui_textfield_t *tf)
{
    return (int)api_call2(API_UI_W_TEXT_DR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)tf);
}

int ui_w_textfield_event(const gfx_rect_t *r, ui_textfield_t *tf, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_TEXT_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)tf, (uint32_t)(uintptr_t)ev);
}

int ui_w_list_draw(const gfx_rect_t *r, ui_list_t *list)
{
    return (int)api_call2(API_UI_W_LIST_DR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)list);
}

int ui_w_list_event(const gfx_rect_t *r, ui_list_t *list, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_LIST_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)list, (uint32_t)(uintptr_t)ev);
}

int ui_w_progress_draw(const gfx_rect_t *r, const ui_progress_t *pb)
{
    return (int)api_call2(API_UI_W_PROGRESS_DR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)pb);
}

int ui_w_dropdown_draw(const gfx_rect_t *r, const ui_dropdown_t *dd)
{
    return (int)api_call2(API_UI_W_DROPDOWN_DR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)dd);
}

int ui_w_dropdown_draw_popup(const gfx_rect_t *r, const ui_dropdown_t *dd)
{
    return (int)api_call2(API_UI_W_DROPDOWN_POP, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)dd);
}

int ui_w_dropdown_event(const gfx_rect_t *r, ui_dropdown_t *dd, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_DROPDOWN_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)dd, (uint32_t)(uintptr_t)ev);
}

int ui_w_button_draw(const gfx_rect_t *r, const ui_button_t *bt)
{
    return (int)api_call2(API_UI_W_BUTTON_DR, (uint32_t)(uintptr_t)r, (uint32_t)(uintptr_t)bt);
}

int ui_w_button_event(const gfx_rect_t *r, ui_button_t *bt, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_BUTTON_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)bt, (uint32_t)(uintptr_t)ev);
}

int ui_w_textview_draw(const gfx_rect_t *r, ui_textview_t *tv)
{
    return (int)api_call2(API_UI_W_TEXTVIEW_DR, (uint32_t)(uintptr_t)r, (uint32_t)(uintptr_t)tv);
}

int ui_w_textview_event(const gfx_rect_t *r, ui_textview_t *tv, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_TEXTVIEW_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)tv, (uint32_t)(uintptr_t)ev);
}

int ui_w_table_draw(const gfx_rect_t *r, ui_table_t *tb)
{
    return (int)api_call2(API_UI_W_TABLE_DR, (uint32_t)(uintptr_t)r, (uint32_t)(uintptr_t)tb);
}

int ui_w_table_event(const gfx_rect_t *r, ui_table_t *tb, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_TABLE_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)tb, (uint32_t)(uintptr_t)ev);
}

int ui_w_sidebar_draw(const gfx_rect_t *r, ui_sidebar_t *sb)
{
    return (int)api_call2(API_UI_W_SIDEBAR_DR, (uint32_t)(uintptr_t)r, (uint32_t)(uintptr_t)sb);
}

int ui_w_sidebar_event(const gfx_rect_t *r, ui_sidebar_t *sb, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_SIDEBAR_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)sb, (uint32_t)(uintptr_t)ev);
}

int ui_w_tabs_draw(const gfx_rect_t *r, ui_tabs_t *tb)
{
    return (int)api_call2(API_UI_W_TABS_DR, (uint32_t)(uintptr_t)r, (uint32_t)(uintptr_t)tb);
}

int ui_w_tabs_event(const gfx_rect_t *r, ui_tabs_t *tb, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_TABS_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)tb, (uint32_t)(uintptr_t)ev);
}

int ui_w_split_draw(const gfx_rect_t *r, const ui_split_t *sp)
{
    return (int)api_call2(API_UI_W_SPLIT_DR, (uint32_t)(uintptr_t)r, (uint32_t)(uintptr_t)sp);
}

int ui_w_split_event(const gfx_rect_t *r, ui_split_t *sp, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_SPLIT_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)sp, (uint32_t)(uintptr_t)ev);
}

int ui_w_toolbar_draw(const gfx_rect_t *r, const ui_toolbar_t *tb)
{
    return (int)api_call2(API_UI_W_TOOLBAR_DR, (uint32_t)(uintptr_t)r, (uint32_t)(uintptr_t)tb);
}

int ui_w_toolbar_event(const gfx_rect_t *r, ui_toolbar_t *tb, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_TOOLBAR_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)tb, (uint32_t)(uintptr_t)ev);
}

int ui_w_tabsidebar_layout(const gfx_rect_t *r, ui_tabsidebar_t *ts)
{
    return (int)api_call2(API_UI_W_TABSIDE_LAY, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)ts);
}

int ui_w_tabsidebar_draw(const gfx_rect_t *r, ui_tabsidebar_t *ts)
{
    return (int)api_call2(API_UI_W_TABSIDE_DR, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)ts);
}

int ui_w_tabsidebar_event(const gfx_rect_t *r, ui_tabsidebar_t *ts, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_TABSIDE_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)ts, (uint32_t)(uintptr_t)ev);
}

int ui_w_statusbar_draw(const gfx_rect_t *r, const ui_statusbar_t *st)
{
    return (int)api_call2(API_UI_W_STATUS_DR, (uint32_t)(uintptr_t)r, (uint32_t)(uintptr_t)st);
}

int ui_w_breadcrumb_draw(const gfx_rect_t *r, const ui_breadcrumb_t *bc)
{
    return (int)api_call2(API_UI_W_CRUMB_DR, (uint32_t)(uintptr_t)r, (uint32_t)(uintptr_t)bc);
}

int ui_w_breadcrumb_event(const gfx_rect_t *r, ui_breadcrumb_t *bc, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_CRUMB_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)bc, (uint32_t)(uintptr_t)ev);
}

int ui_w_disclose_draw(const gfx_rect_t *r, const ui_disclose_t *ds)
{
    return (int)api_call2(API_UI_W_DISCLOSE_DR, (uint32_t)(uintptr_t)r, (uint32_t)(uintptr_t)ds);
}

int ui_w_disclose_event(const gfx_rect_t *r, ui_disclose_t *ds, const ui_event_t *ev)
{
    return (int)api_call3(API_UI_W_DISCLOSE_EV, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)ds, (uint32_t)(uintptr_t)ev);
}

int ui_set_cursor(int shape)
{
    return (int)api_call1(API_UI_SET_CURSOR, (uint32_t)shape);
}

int ui_win_set_overflow(int win, int mode)
{
    return (int)api_call2(API_UI_WIN_OVERFLOW, (uint32_t)win, (uint32_t)mode);
}

int ui_win_set_content_size(int win, int w, int h)
{
    return (int)api_call3(API_UI_WIN_CONTENT_SZ, (uint32_t)win, (uint32_t)w, (uint32_t)h);
}

int ui_win_get_scroll(int win, int *x, int *y)
{
    return (int)api_call3(API_UI_WIN_GET_SCROLL, (uint32_t)win,
                          (uint32_t)(uintptr_t)x, (uint32_t)(uintptr_t)y);
}

int ui_win_set_scroll(int win, int x, int y)
{
    return (int)api_call3(API_UI_WIN_SET_SCROLL, (uint32_t)win, (uint32_t)x, (uint32_t)y);
}

int ui_clip_set(int mime, const void *data, uint16_t len)
{
    ui_clip_req_t req;
    req.mime = (uint16_t)mime;
    req.len = len;
    req.data = data;
    req.out = 0;
    req.cap = 0;
    req.pad = 0;
    return (int)api_call1(API_UI_CLIP_SET, (uint32_t)(uintptr_t)&req);
}

int ui_clip_get(int mime, void *out, uint16_t cap)
{
    ui_clip_req_t req;
    req.mime = (uint16_t)mime;
    req.len = 0;
    req.data = 0;
    req.out = out;
    req.cap = cap;
    req.pad = 0;
    return (int)api_call1(API_UI_CLIP_GET, (uint32_t)(uintptr_t)&req);
}

int ui_clip_has(int mime)
{
    return (int)api_call1(API_UI_CLIP_HAS, (uint32_t)mime);
}

int ui_hotkey_register(uint16_t key, uint16_t mods)
{
    return (int)api_call2(API_UI_HOTKEY_REG, (uint32_t)key, (uint32_t)mods);
}

int ui_hotkey_unregister(uint16_t key, uint16_t mods)
{
    return (int)api_call2(API_UI_HOTKEY_UNREG, (uint32_t)key, (uint32_t)mods);
}

int ui_dnd_begin(int mime, const void *data, uint16_t len)
{
    ui_dnd_req_t req;
    req.mime = (uint16_t)mime;
    req.len = len;
    req.data = data;
    return (int)api_call1(API_UI_DND_BEGIN, (uint32_t)(uintptr_t)&req);
}

int ui_dnd_get(void *out, uint16_t cap, uint16_t *mime)
{
    ui_clip_req_t req;
    int n;
    req.mime = 0;
    req.len = 0;
    req.data = 0;
    req.out = out;
    req.cap = cap;
    req.pad = 0;
    n = (int)api_call1(API_UI_DND_GET, (uint32_t)(uintptr_t)&req);
    if (mime)
        *mime = req.mime;
    return n;
}

int rt_copy_selection(rt_doc_t *doc)
{
    return (int)api_call1(API_RT_COPY_SEL, (uint32_t)(uintptr_t)doc);
}

int rt_handle_key(rt_doc_t *doc, uint16_t key, uint16_t mods)
{
    rt_key_req_t req;
    req.doc = doc;
    req.view = 0;
    req.scroll_y = 0;
    req.key = key;
    req.mods = mods;
    return (int)api_call1(API_RT_HANDLE_KEY, (uint32_t)(uintptr_t)&req);
}

int rt_search(rt_doc_t *doc, const char *needle)
{
    return (int)api_call2(API_RT_SEARCH, (uint32_t)(uintptr_t)doc, (uint32_t)(uintptr_t)needle);
}

int crisp_beep(void)
{
    return (int)api_call0(API_SND_BEEP);
}

int crisp_snd_play(const uint8_t *pcm, uint16_t len)
{
    snd_play_req_t req;
    req.pcm = pcm;
    req.len = len;
    req.pad = 0;
    return (int)api_call1(API_SND_PLAY, (uint32_t)(uintptr_t)&req);
}

int ui_win_set_menu(int win, const ui_menu_t *menus, int nmenus, uint32_t flags)
{
    return (int)api_call4(API_UI_WIN_SET_MENU, (uint32_t)win,
                          (uint32_t)(uintptr_t)menus, (uint32_t)nmenus, flags);
}

int ui_win_menu_show(int win, int visible)
{
    return (int)api_call2(API_UI_WIN_MENU_SHOW, (uint32_t)win, (uint32_t)visible);
}

int ui_win_menu_set_item_flags(int win, uint16_t item_id, uint16_t flags)
{
    return (int)api_call3(API_UI_WIN_MENU_FLAGS, (uint32_t)win,
                          (uint32_t)item_id, (uint32_t)flags);
}

void ui_dirty_reset(ui_dirty_t *d)
{
    if (!d)
        return;
    d->box.x = d->box.y = d->box.w = d->box.h = 0;
    d->any = 0;
}

void ui_dirty_add(ui_dirty_t *d, const gfx_rect_t *r)
{
    int x0, y0, x1, y1, rx1, ry1;
    if (!d || !r || r->w <= 0 || r->h <= 0)
        return;
    if (!d->any) {
        d->box = *r;
        d->any = 1;
        return;
    }
    x0 = d->box.x < r->x ? d->box.x : r->x;
    y0 = d->box.y < r->y ? d->box.y : r->y;
    x1 = d->box.x + d->box.w;
    y1 = d->box.y + d->box.h;
    rx1 = r->x + r->w;
    ry1 = r->y + r->h;
    if (rx1 > x1) x1 = rx1;
    if (ry1 > y1) y1 = ry1;
    d->box.x = (int16_t)x0;
    d->box.y = (int16_t)y0;
    d->box.w = (int16_t)(x1 - x0);
    d->box.h = (int16_t)(y1 - y0);
}

int ui_dirty_invalidate(ui_dirty_t *d, int win, const gfx_rect_t *r)
{
    int rc;
    if (!r)
        return -1;
    ui_dirty_add(d, r);
    rc = ui_win_invalidate(win, r);
    return rc;
}

int ui_win_xor_rect(int win, const gfx_rect_t *r)
{
    return (int)api_call2(API_UI_WIN_XOR_RECT, (uint32_t)win, (uint32_t)(uintptr_t)r);
}

int ui_float_label_show(int cx, int bottom_y, const char *text)
{
    return (int)api_call3(API_UI_FLOAT_LABEL_SHOW, (uint32_t)cx, (uint32_t)bottom_y,
                          (uint32_t)(uintptr_t)text);
}

int ui_float_label_hide(void)
{
    return (int)api_call0(API_UI_FLOAT_LABEL_HIDE);
}

int ui_win_set_context_menu(int win, const ui_menu_item_t *items, int nitems)
{
    return (int)api_call3(API_UI_WIN_SET_CTX, (uint32_t)win,
                          (uint32_t)(uintptr_t)items, (uint32_t)nitems);
}

int ui_win_popup_context(int win, int16_t x, int16_t y)
{
    return (int)api_call3(API_UI_WIN_POPUP_CTX, (uint32_t)win,
                          (uint32_t)(uint16_t)x, (uint32_t)(uint16_t)y);
}

int ui_w_term_reset(ui_term_t *t, int cols, int rows)
{
    return (int)api_call3(API_UI_W_TERM_RESET, (uint32_t)(uintptr_t)t,
                          (uint32_t)cols, (uint32_t)rows);
}

int ui_w_term_feed(ui_term_t *t, const char *buf, int len)
{
    ui_term_feed_t rq;
    rq.term = t;
    rq.buf = buf;
    rq.len = (int16_t)len;
    rq.pad = 0;
    return (int)api_call1(API_UI_W_TERM_FEED, (uint32_t)(uintptr_t)&rq);
}

int ui_w_term_draw(const gfx_rect_t *r, ui_term_t *t)
{
    return (int)api_call2(API_UI_W_TERM_DRAW, (uint32_t)(uintptr_t)r,
                          (uint32_t)(uintptr_t)t);
}

int ui_w_term_key(ui_term_t *t, uint16_t key, uint16_t mods, char *out, int cap)
{
    ui_term_key_t rq;
    rq.term = t;
    rq.key = key;
    rq.mods = mods;
    rq.out = out;
    rq.cap = (int16_t)cap;
    rq.pad = 0;
    return (int)api_call1(API_UI_W_TERM_KEY, (uint32_t)(uintptr_t)&rq);
}

int ui_w_term_fit(const gfx_rect_t *r, int *cols, int *rows)
{
    ui_term_fit_t rq;
    int16_t c = 0, rw = 0;
    int rc;
    rq.r = r;
    rq.cols = &c;
    rq.rows = &rw;
    rc = (int)api_call1(API_UI_W_TERM_FIT, (uint32_t)(uintptr_t)&rq);
    if (cols) *cols = c;
    if (rows) *rows = rw;
    return rc;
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

int gfx_fill_pattern(const gfx_rect_t *r, const gfx_pattern_t *pat)
{
    return (int)api_call2(API_GFX_FILL_PAT, (uint32_t)(uintptr_t)r, (uint32_t)(uintptr_t)pat);
}

int gfx_fill_round_rect(const gfx_rect_t *r, int radius, uint32_t pattern)
{
    if (!r)
        return -1;
    if (gfx_batch_append(GFX_BATCH_ROUND_FILL, r->x, r->y, r->w, r->h,
                         pattern, 0, radius, 0))
        return 0;
    return (int)api_call3(API_GFX_FILL_ROUND, (uint32_t)(uintptr_t)r,
                          (uint32_t)radius, pattern);
}

int gfx_frame_round_rect(const gfx_rect_t *r, int radius, int thickness)
{
    if (!r)
        return -1;
    if (gfx_batch_append(GFX_BATCH_ROUND_FRAME, r->x, r->y, r->w, r->h,
                         (uint32_t)thickness, 0, radius, 0))
        return 0;
    return (int)api_call3(API_GFX_FRAME_ROUND, (uint32_t)(uintptr_t)r,
                          (uint32_t)radius, (uint32_t)thickness);
}

int gfx_box_pattern(const gfx_rect_t *r, uint32_t style, const gfx_pattern_t *pat)
{
    return (int)api_call3(API_GFX_BOX_PAT, (uint32_t)(uintptr_t)r, style, (uint32_t)(uintptr_t)pat);
}

int gfx_draw_icon_size(int x, int y, const gfx_icon_set_t *set, int size)
{
    return (int)api_call4(API_GFX_DRAW_ICON_SZ, (uint32_t)x, (uint32_t)y,
                          (uint32_t)(uintptr_t)set, (uint32_t)size);
}

int gfx_draw_icon_label(int cx, int y, const char *s, int selected)
{
    return (int)api_call4(API_GFX_ICON_LABEL, (uint32_t)cx, (uint32_t)y,
                          (uint32_t)(uintptr_t)s, (uint32_t)selected);
}

int ui_set_theme_pats(const ui_theme_pats_t *pats)
{
    return (int)api_call1(API_UI_SET_THEME_PATS, (uint32_t)(uintptr_t)pats);
}

int ui_get_theme_pats(ui_theme_pats_t *out)
{
    return (int)api_call1(API_UI_GET_THEME_PATS, (uint32_t)(uintptr_t)out);
}

int ui_set_theme_fonts(const ui_theme_fonts_t *fonts)
{
    return (int)api_call1(API_UI_SET_THEME_FONTS, (uint32_t)(uintptr_t)fonts);
}

int ui_get_theme_fonts(ui_theme_fonts_t *out)
{
    return (int)api_call1(API_UI_GET_THEME_FONTS, (uint32_t)(uintptr_t)out);
}

int gfx_get_builtin_pat(int id, gfx_pattern_t *out, uint32_t *rows_out)
{
    return (int)api_call3(API_GFX_GET_BUILTIN_PAT, (uint32_t)id,
                          (uint32_t)(uintptr_t)out, (uint32_t)(uintptr_t)rows_out);
}

int ui_win_set_bg_pat(int win, uint32_t pat_id, const gfx_pattern_t *custom)
{
    return (int)api_call3(API_UI_WIN_SET_BG_PAT, (uint32_t)win, pat_id, (uint32_t)(uintptr_t)custom);
}

int ui_win_set_title_pat(int win, const ui_title_pats_t *pats)
{
    return (int)api_call2(API_UI_WIN_SET_TI_PAT, (uint32_t)win, (uint32_t)(uintptr_t)pats);
}

int ui_win_set_icon(int win, const gfx_icon_set_t *icon)
{
    return (int)api_call2(API_UI_WIN_SET_ICON, (uint32_t)win, (uint32_t)(uintptr_t)icon);
}

int ui_win_set_drop_enabled(int win, int enabled)
{
    return (int)api_call2(API_UI_WIN_DROP_EN, (uint32_t)win, (uint32_t)enabled);
}

int ui_win_accept_drop_mime(int win, const char *mime)
{
    return (int)api_call2(API_UI_WIN_DROP_MIME, (uint32_t)win, (uint32_t)(uintptr_t)mime);
}

int ui_outline_show(int win, const gfx_rect_t *r)
{
    return (int)api_call2(API_UI_OUTLINE_SHOW, (uint32_t)win, (uint32_t)(uintptr_t)r);
}

int ui_outline_hide(void)
{
    return (int)api_call0(API_UI_OUTLINE_HIDE);
}

int ui_busy_begin(const char *msg, uint32_t flags)
{
    return (int)api_call2(API_UI_BUSY_BEGIN, (uint32_t)(uintptr_t)msg, flags);
}

int ui_busy_update(const char *msg)
{
    return (int)api_call1(API_UI_BUSY_UPDATE, (uint32_t)(uintptr_t)msg);
}

int ui_busy_progress(const char *msg, int32_t value, int32_t max)
{
    return (int)api_call3(API_UI_BUSY_PROGRESS, (uint32_t)(uintptr_t)msg,
                          (uint32_t)value, (uint32_t)max);
}

int ui_busy_end(void)
{
    return (int)api_call0(API_UI_BUSY_END);
}

int ui_busy_cancelled(void)
{
    return (int)api_call0(API_UI_BUSY_CANCELLED);
}

const gfx_icon_set_t *ui_app_icon(const char *name)
{
    return (const gfx_icon_set_t *)(uintptr_t)api_call1(API_UI_APP_ICON,
                                                        (uint32_t)(uintptr_t)name);
}

const gfx_icon_set_t *ui_file_icon(const char *name, uint16_t mode)
{
    return (const gfx_icon_set_t *)(uintptr_t)api_call2(API_UI_FILE_ICON,
                                                        (uint32_t)(uintptr_t)name,
                                                        (uint32_t)mode);
}

int gfx_truncate_text(const char *src, char *dst, int cap, int max_w,
                      const char *ellipsis)
{
    gfx_trunc_req_t req;
    req.src = src;
    req.dst = dst;
    req.cap = (int16_t)cap;
    req.max_w = (int16_t)max_w;
    req.font_id = GFX_FONT_CURRENT;
    req.pad = 0;
    req.ellipsis = ellipsis;
    return (int)api_call1(API_GFX_TRUNCATE_TEXT, (uint32_t)(uintptr_t)&req);
}

int gfx_font_resolve(const char *name, int fallback_id)
{
    int id;
    if (name && name[0]) {
        id = gfx_font_find(name);
        if (id >= 0)
            return id;
    }
    return fallback_id;
}

const char *gfx_font_display_name(const char *stored, int fallback_id,
                                  char *buf, int cap)
{
    gfx_font_info_t fi;
    int id = gfx_font_resolve(stored, fallback_id);
    if (!buf || cap <= 0)
        return stored ? stored : "";
    if (gfx_font_info(id, &fi) == 0 && fi.name[0]) {
        int i = 0;
        while (i + 1 < cap && fi.name[i]) {
            buf[i] = fi.name[i];
            i++;
        }
        buf[i] = '\0';
        return buf;
    }
    if (stored && stored[0]) {
        int i = 0;
        while (i + 1 < cap && stored[i]) {
            buf[i] = stored[i];
            i++;
        }
        buf[i] = '\0';
        return buf;
    }
    buf[0] = '\0';
    return buf;
}

gfx_rect_t gfx_rect_from_drag(const gfx_rect_t *bounds,
                              int x0, int y0, int x1, int y1)
{
    gfx_rect_t r;
    int a = x0 < x1 ? x0 : x1;
    int b = x0 < x1 ? x1 : x0;
    int c = y0 < y1 ? y0 : y1;
    int d = y0 < y1 ? y1 : y0;
    if (bounds) {
        if (a < bounds->x) a = bounds->x;
        if (c < bounds->y) c = bounds->y;
        if (b > bounds->x + bounds->w) b = bounds->x + bounds->w;
        if (d > bounds->y + bounds->h) d = bounds->y + bounds->h;
    }
    if (b < a) b = a;
    if (d < c) d = c;
    r.x = (int16_t)a;
    r.y = (int16_t)c;
    r.w = (int16_t)(b - a);
    r.h = (int16_t)(d - c);
    return r;
}

void ui_win_center(ui_win_desc_t *d, int w, int h)
{
    gfx_rect_t wa;
    if (!d)
        return;
    ui_get_work_area(&wa);
    d->w = (int16_t)w;
    d->h = (int16_t)h;
    d->x = (int16_t)(wa.x + (wa.w - w) / 2);
    d->y = (int16_t)(wa.y + (wa.h - h) / 3);
}

int ui_dnd_begin_ex(const char *mime, const void *data, uint16_t len)
{
    ui_dnd_ex_req_t req;
    req.mime = mime;
    req.data = data;
    req.len = len;
    req.pad = 0;
    return (int)api_call1(API_UI_DND_BEGIN_EX, (uint32_t)(uintptr_t)&req);
}

int ui_dnd_get_ex(void *out, uint16_t cap, char *mime_out, uint16_t mime_cap)
{
    ui_dnd_data_t d;
    int r;
    d.out = out;
    d.cap = cap;
    d.len = 0;
    d.mime[0] = '\0';
    r = (int)api_call1(API_UI_DND_GET_EX, (uint32_t)(uintptr_t)&d);
    if (r >= 0 && mime_out && mime_cap > 0) {
        uint16_t i = 0;
        while (i + 1 < mime_cap && d.mime[i]) {
            mime_out[i] = d.mime[i];
            i++;
        }
        mime_out[i] = '\0';
    }
    return r;
}

extern uint32_t get_ticks(void);

static void sd_clamp_pos(ui_scrollbar_t *sb)
{
    int32_t max_pos = sb->content - sb->viewport;
    if (max_pos < 0)
        max_pos = 0;
    if (sb->pos < 0)
        sb->pos = 0;
    if (sb->pos > max_pos)
        sb->pos = max_pos;
}

static uint32_t sd_ms_to_ticks(uint16_t ms, uint16_t def_ms)
{
    uint32_t m = ms ? (uint32_t)ms : (uint32_t)def_ms;
    uint32_t t = (m * 60U + 999U) / 1000U;
    return t ? t : 1U;
}

/* ---- Shared scroll view controller ------------------------------------- */

static void sv_set_pending(ui_scroll_view_t *v, int on)
{
    v->pending = on ? 1 : 0;
    if (v->sb) {
        if (on)
            v->sb->flags |= UI_SB_DEFERRING;
        else
            v->sb->flags &= (uint16_t)~UI_SB_DEFERRING;
    }
}

static void sv_preview(ui_scroll_view_t *v)
{
    if (!v || !v->paint_chrome)
        return;
    if (ui_win_begin_scroll(v->win) == 0) {
        v->paint_chrome(v->ctx, 1);
        ui_win_end_draw();
    }
}

static void sv_commit_fallback(ui_scroll_view_t *v)
{
    v->rendered_pos = v->sb->pos;
    sv_set_pending(v, 0);
    /* Let the app paint through its normal full-window path at the
     * committed offset instead of relying on a generic window redraw. */
    if (v->redraw_all)
        v->redraw_all(v->ctx);
    else
        ui_win_invalidate(v->win, 0);
}

static void sv_commit(ui_scroll_view_t *v)
{
    gfx_rect_t clip;
    int32_t old_pos, delta;
    int horiz, extent, ad, strip;

    if (!v || !v->sb)
        return;
    old_pos = v->rendered_pos;
    if (v->sb->pos == old_pos) {
        sv_set_pending(v, 0);
        sv_preview(v);
        return;
    }

    clip = v->view_r;
    if (clip.w <= 0 || clip.h <= 0 || !v->paint_content) {
        sv_commit_fallback(v);
        return;
    }
    horiz = (v->sb->flags & UI_SB_HORIZONTAL) != 0;
    extent = horiz ? clip.w : clip.h;
    delta = (v->sb->pos - old_pos) * (v->unit > 0 ? v->unit : 1);
    ad = delta < 0 ? -delta : delta;
    strip = ad > 0 && ad < extent;

    /* Fast path: uncovered window, shift existing pixels and paint the strip. */
    if (strip && ui_win_begin_scroll(v->win) == 0) {
        if (horiz) {
            gfx_scroll_rect(&clip, -delta, 0);
            if (delta > 0) {
                clip.x = (int16_t)(clip.x + clip.w - ad);
                clip.w = (int16_t)ad;
            } else {
                clip.w = (int16_t)ad;
            }
        } else {
            gfx_scroll_rect(&clip, 0, -delta);
            if (delta > 0) {
                clip.y = (int16_t)(clip.y + clip.h - ad);
                clip.h = (int16_t)ad;
            } else {
                clip.h = (int16_t)ad;
            }
        }
        v->rendered_pos = v->sb->pos;
        sv_set_pending(v, 0);
        v->paint_content(v->ctx, &clip, v->sb->pos);
        if (v->paint_chrome)
            v->paint_chrome(v->ctx, 0);
        ui_win_end_draw();
        return;
    }

    /* Covered window (or a large jump): repaint the viewport only, clipped to
     * each visible piece. The app's chrome outside the viewport is untouched. */
    if (ui_win_begin_scroll_redraw(v->win) == 0) {
        v->rendered_pos = v->sb->pos;
        sv_set_pending(v, 0);
        clip = v->view_r;
        do {
            v->paint_content(v->ctx, &clip, v->sb->pos);
            if (v->paint_chrome)
                v->paint_chrome(v->ctx, 0);
        } while (ui_win_more_draw(v->win));
        ui_win_end_draw();
        return;
    }

    sv_commit_fallback(v);
}

static void sv_schedule(ui_scroll_view_t *v)
{
    uint32_t now = get_ticks();
    uint32_t rapid_ticks = sd_ms_to_ticks(v->rapid_ms, 180);
    uint32_t settle_ms = v->settle_ms ? (uint32_t)v->settle_ms : 180U;
    int rapid = v->pending ||
                (v->last_tick != 0 && (now - v->last_tick) <= rapid_ticks);

    v->last_tick = now;
    if (rapid) {
        sv_set_pending(v, 1);
        ui_timer_set(v->win, v->timer_id, settle_ms);
        sv_preview(v);
    } else {
        sv_commit(v);
    }
}

void ui_scroll_view_init(ui_scroll_view_t *v, int win, uint16_t timer_id,
                         ui_scrollbar_t *sb, const gfx_rect_t *view_r,
                         const gfx_rect_t *sb_r,
                         ui_scroll_paint_fn paint_content,
                         ui_scroll_chrome_fn paint_chrome,
                         ui_scroll_redraw_fn redraw_all, void *ctx)
{
    uint8_t *p;
    unsigned int i;

    if (!v)
        return;
    p = (uint8_t *)v;
    for (i = 0; i < sizeof(*v); i++)
        p[i] = 0;
    v->win = win;
    v->timer_id = timer_id;
    v->sb = sb;
    v->paint_content = paint_content;
    v->paint_chrome = paint_chrome;
    v->redraw_all = redraw_all;
    v->ctx = ctx;
    v->unit = 1;
    if (view_r)
        v->view_r = *view_r;
    if (sb_r)
        v->sb_r = *sb_r;
    if (sb) {
        sb->flags |= UI_SB_DEFER;
        sb->flags &= (uint16_t)~UI_SB_DEFERRING;
        v->rendered_pos = sb->pos;
    }
}

void ui_scroll_view_set_geometry(ui_scroll_view_t *v,
                                 const gfx_rect_t *view_r,
                                 const gfx_rect_t *sb_r)
{
    if (!v)
        return;
    if (view_r)
        v->view_r = *view_r;
    if (sb_r)
        v->sb_r = *sb_r;
}

void ui_scroll_view_set_unit(ui_scroll_view_t *v, int32_t pixels_per_unit)
{
    if (!v)
        return;
    v->unit = pixels_per_unit > 0 ? pixels_per_unit : 1;
}

int32_t ui_scroll_view_pos(const ui_scroll_view_t *v)
{
    if (!v)
        return 0;
    return v->rendered_pos;
}

void ui_scroll_view_sync(ui_scroll_view_t *v, int32_t rendered_pos)
{
    if (!v)
        return;
    v->rendered_pos = rendered_pos;
    sv_set_pending(v, 0);
}

void ui_scroll_view_cancel(ui_scroll_view_t *v)
{
    if (!v)
        return;
    if (v->pending || v->holding)
        ui_timer_cancel(v->win, v->timer_id);
    sv_set_pending(v, 0);
    v->holding = 0;
    if (v->sb)
        v->sb->drag_part = 0;
}

void ui_scroll_view_commit(ui_scroll_view_t *v)
{
    if (!v || !v->sb)
        return;
    if (v->pending || v->holding)
        ui_timer_cancel(v->win, v->timer_id);
    v->holding = 0;
    v->sb->drag_part = 0;
    sv_set_pending(v, 0);
    if (v->sb->pos != v->rendered_pos)
        sv_commit(v);
    else
        sv_preview(v);
}

int ui_scroll_view_scroll(ui_scroll_view_t *v, int32_t new_pos)
{
    int32_t old_pos;

    if (!v || !v->sb)
        return 0;
    old_pos = v->sb->pos;
    v->sb->pos = new_pos;
    sd_clamp_pos(v->sb);
    if (v->sb->pos == old_pos && !v->pending)
        return 1;
    sv_schedule(v);
    return 1;
}

static void sv_cancel_to_rendered(ui_scroll_view_t *v)
{
    if (v->pending || v->holding)
        ui_timer_cancel(v->win, v->timer_id);
    v->holding = 0;
    v->sb->drag_part = 0;
    v->sb->pos = v->rendered_pos;
    sv_set_pending(v, 0);
}

int ui_scroll_view_event(ui_scroll_view_t *v, const ui_event_t *ev)
{
    uint32_t repeat_ms;
    int was_drag;

    if (!v || !v->sb || !ev)
        return 0;
    repeat_ms = v->repeat_ms ? (uint32_t)v->repeat_ms : 50U;

    /* Clicking content abandons an uncommitted preview and acts on what the
     * user can actually see. Scrollbar clicks and wheel input keep the target. */
    if (ev->type == UI_EV_MOUSE_DOWN && v->pending &&
        !gfx_rect_contains(&v->sb_r, ev->x, ev->y)) {
        sv_cancel_to_rendered(v);
        sv_preview(v);
    }

    if (ev->type == UI_EV_TIMER && ev->key == v->timer_id) {
        if (v->sb->drag_part == 1 || v->sb->drag_part == 2) {
            int32_t step = v->sb->step > 0 ? v->sb->step : 1;
            int32_t old_pos = v->sb->pos;
            v->sb->pos += (v->sb->drag_part == 1) ? -step : step;
            sd_clamp_pos(v->sb);
            v->holding = 1;
            v->last_tick = get_ticks();
            sv_set_pending(v, 1);
            if (v->sb->pos != old_pos) {
                ui_timer_set(v->win, v->timer_id, repeat_ms);
                sv_preview(v);
            }
            return 1;
        }
        v->holding = 0;
        if (v->pending) {
            sv_set_pending(v, 0);
            if (v->sb->pos != v->rendered_pos)
                sv_commit(v);
            else
                sv_preview(v);
        }
        return 1;
    }

    if (ev->type == UI_EV_MOUSE_UP) {
        was_drag = v->sb->drag_part;
        if (was_drag == 0)
            return 0;
        ui_scrollbar_event(&v->sb_r, v->sb, ev);
        v->holding = 0;
        ui_timer_cancel(v->win, v->timer_id);
        if (v->pending || v->sb->pos != v->rendered_pos)
            sv_commit(v);
        else
            sv_preview(v);
        return 1;
    }

    if (ev->type == UI_EV_MOUSE_MOVE && v->sb->drag_part == 3) {
        v->last_tick = get_ticks();
        if (ui_scrollbar_event(&v->sb_r, v->sb, ev)) {
            sv_set_pending(v, 1);
            sv_preview(v);
        }
        return 1;
    }

    if (ev->type == UI_EV_MOUSE_DOWN) {
        if (!ui_scrollbar_event(&v->sb_r, v->sb, ev))
            return 0;
        if (v->sb->drag_part == 3) {
            v->last_tick = get_ticks();
            sv_set_pending(v, 1);
            sv_preview(v);
            return 1;
        }
        if (v->sb->drag_part == 1 || v->sb->drag_part == 2) {
            uint32_t now = get_ticks();
            uint32_t rapid_ticks = sd_ms_to_ticks(v->rapid_ms, 180);
            int rapid = v->pending ||
                        (v->last_tick != 0 &&
                         (now - v->last_tick) <= rapid_ticks);
            v->holding = 1;
            v->last_tick = now;
            ui_timer_set(v->win, v->timer_id, 260U);
            if (rapid) {
                sv_set_pending(v, 1);
                sv_preview(v);
            } else {
                sv_commit(v);
            }
            return 1;
        }
        sv_schedule(v);
        return 1;
    }

    if (ev->type == UI_EV_MOUSE_WHEEL) {
        int inside = gfx_rect_contains(&v->view_r, ev->x, ev->y) ||
                     gfx_rect_contains(&v->sb_r, ev->x, ev->y);
        if (!inside)
            return 0;
        if (ui_scrollbar_event(&v->sb_r, v->sb, ev))
            sv_schedule(v);
        else
            sv_preview(v);
        return 1;
    }

    return 0;
}

int ui_win_set_unsaved(int win, int unsaved)
{
    return (int)api_call2(API_UI_WIN_SET_UNSAVED, (uint32_t)win, (uint32_t)unsaved);
}

int ui_win_power_notify(int win, int action)
{
    return (int)api_call2(API_UI_WIN_POWER_NOTIFY, (uint32_t)win, (uint32_t)action);
}

int ui_win_power_reply(int win, int result)
{
    return (int)api_call2(API_UI_WIN_POWER_REPLY, (uint32_t)win, (uint32_t)result);
}

int ui_toast(const char *title, const char *msg)
{
    return (int)api_call2(API_UI_TOAST, (uint32_t)(uintptr_t)title,
                          (uint32_t)(uintptr_t)msg);
}

int ui_toast_ex(const ui_toast_desc_t *desc)
{
    return (int)api_call1(API_UI_TOAST_EX, (uint32_t)(uintptr_t)desc);
}

#define UI_GEOM_WATCH_MAX 8
#define UI_GEOM_APP_MAX   24

typedef struct {
    int     win;
    char    app[UI_GEOM_APP_MAX];
    int16_t x, y, w, h;
    uint8_t maximized;
    uint8_t fullscreen;
    uint8_t used;
} ui_geom_watch_t;

static ui_geom_watch_t g_geom[UI_GEOM_WATCH_MAX];

static int geom_path(const char *app_id, char *out, size_t cap)
{
    if (!app_id || !app_id[0])
        return -1;
    return crisp_config_app_path(app_id, "window", out, cap);
}

static int geom_buf_int(const char *buf, const char *key, int def, int min_v, int max_v)
{
    char val[32];
    int v;
    if (crisp_config_buf_get(buf, key, val, sizeof(val)) != 0 || !val[0])
        return def;
    v = atoi(val);
    if (v < min_v) v = min_v;
    if (v > max_v) v = max_v;
    return v;
}

static int geom_load(const char *app_id, int *x, int *y, int *w, int *h,
                     int *maximized, int *fullscreen)
{
    char path[160];
    char buf[512];
    int sw, sh;

    if (geom_path(app_id, path, sizeof(path)) != 0)
        return -1;
    if (crisp_config_read_file(path, buf, sizeof(buf)) < 0)
        return -1;
    sw = geom_buf_int(buf, "w", 0, 0, 4096);
    sh = geom_buf_int(buf, "h", 0, 0, 4096);
    if (sw < 64 || sh < 40)
        return -1;
    if (x)
        *x = geom_buf_int(buf, "x", 0, -4096, 4096);
    if (y)
        *y = geom_buf_int(buf, "y", 0, -4096, 4096);
    if (w)
        *w = sw;
    if (h)
        *h = sh;
    if (maximized)
        *maximized = geom_buf_int(buf, "maximized", 0, 0, 1);
    if (fullscreen)
        *fullscreen = geom_buf_int(buf, "fullscreen", 0, 0, 1);
    return 0;
}

static int geom_save_values(const char *app_id, int x, int y, int w, int h,
                            int maximized, int fullscreen)
{
    char path[160];
    char buf[160];

    if (geom_path(app_id, path, sizeof(path)) != 0)
        return -1;
    snprintf(buf, sizeof(buf),
             "x=%d\ny=%d\nw=%d\nh=%d\nmaximized=%d\nfullscreen=%d\n",
             x, y, w, h, maximized ? 1 : 0, fullscreen ? 1 : 0);
    return crisp_config_write(path, buf);
}

static ui_geom_watch_t *geom_find(int win)
{
    int i;
    for (i = 0; i < UI_GEOM_WATCH_MAX; i++) {
        if (g_geom[i].used && g_geom[i].win == win)
            return &g_geom[i];
    }
    return 0;
}

static void geom_capture(ui_geom_watch_t *g)
{
    ui_win_desc_t cur;
    ui_win_info_t wi;
    int maximized = 0;
    int fullscreen = 0;

    if (!g || !g->used)
        return;
    if (ui_win_info(g->win, &wi) == 0) {
        maximized = (wi.state_flags & UI_WINFO_MAXIMIZED) ? 1 : 0;
        fullscreen = (wi.state_flags & UI_WINFO_FULLSCREEN) ? 1 : 0;
        g->maximized = (uint8_t)maximized;
        g->fullscreen = (uint8_t)fullscreen;
    } else {
        maximized = g->maximized;
        fullscreen = g->fullscreen;
    }
    if (!maximized && !fullscreen && ui_win_get(g->win, &cur) == 0) {
        g->x = cur.x;
        g->y = cur.y;
        g->w = cur.w;
        g->h = cur.h;
    }
}

static void geom_flush(ui_geom_watch_t *g)
{
    if (!g || !g->used || !g->app[0] || g->w < 64 || g->h < 40)
        return;
    geom_save_values(g->app, g->x, g->y, g->w, g->h, g->maximized, g->fullscreen);
}

static void geom_poll_saves(void)
{
    int i;
    for (i = 0; i < UI_GEOM_WATCH_MAX; i++) {
        ui_geom_watch_t *g = &g_geom[i];
        int16_t ox, oy, ow, oh;
        uint8_t om, of;
        if (!g->used)
            continue;
        ox = g->x;
        oy = g->y;
        ow = g->w;
        oh = g->h;
        om = g->maximized;
        of = g->fullscreen;
        geom_capture(g);
        if (g->x != ox || g->y != oy || g->w != ow || g->h != oh ||
            g->maximized != om || g->fullscreen != of)
            geom_flush(g);
    }
}

static void geom_unwatch(int win, int save)
{
    ui_geom_watch_t *g = geom_find(win);
    if (!g)
        return;
    if (save) {
        geom_capture(g);
        geom_flush(g);
    }
    memset(g, 0, sizeof(*g));
}

static void geom_save_all(void)
{
    int i;
    for (i = 0; i < UI_GEOM_WATCH_MAX; i++) {
        if (!g_geom[i].used)
            continue;
        geom_capture(&g_geom[i]);
        geom_flush(&g_geom[i]);
    }
}

int ui_win_geom_restore(ui_win_desc_t *desc, const char *app_id)
{
    gfx_rect_t wa;
    int x, y, w, h;
    int min_w, min_h;
    int maximized = 0;
    int fullscreen = 0;

    if (!desc || geom_load(app_id, &x, &y, &w, &h, &maximized, &fullscreen) != 0)
        return -1;
    ui_get_work_area(&wa);
    min_w = desc->min_w > 0 ? desc->min_w : 64;
    min_h = desc->min_h > 0 ? desc->min_h : 40;
    if (w < min_w)
        w = min_w;
    if (h < min_h)
        h = min_h;
    if (w > wa.w)
        w = wa.w;
    if (h > wa.h)
        h = wa.h;
    if (x < wa.x)
        x = wa.x;
    if (y < wa.y)
        y = wa.y;
    if (x + w > wa.x + wa.w)
        x = wa.x + wa.w - w;
    if (y + h > wa.y + wa.h)
        y = wa.y + wa.h - h;
    if (x < wa.x)
        x = wa.x;
    if (y < wa.y)
        y = wa.y;
    desc->x = (int16_t)x;
    desc->y = (int16_t)y;
    desc->w = (int16_t)w;
    desc->h = (int16_t)h;
    desc->flags &= ~(UI_WF_START_MAXIMIZED | UI_WF_START_FULLSCREEN);
    if (fullscreen)
        desc->flags |= UI_WF_START_FULLSCREEN;
    else if (maximized)
        desc->flags |= UI_WF_START_MAXIMIZED;
    return 0;
}

int ui_win_geom_watch(int win, const char *app_id)
{
    ui_geom_watch_t *g;
    int i;

    if (win <= 0 || !app_id || !app_id[0])
        return -1;
    g = geom_find(win);
    if (!g) {
        for (i = 0; i < UI_GEOM_WATCH_MAX; i++) {
            if (!g_geom[i].used) {
                g = &g_geom[i];
                break;
            }
        }
    }
    if (!g)
        return -1;
    memset(g, 0, sizeof(*g));
    g->used = 1;
    g->win = win;
    strncpy(g->app, app_id, UI_GEOM_APP_MAX - 1);
    geom_capture(g);
    return 0;
}

int ui_win_geom_apply(int win, const char *app_id)
{
    int maximized = 0;
    int fullscreen = 0;

    if (win <= 0 || geom_load(app_id, 0, 0, 0, 0, &maximized, &fullscreen) != 0)
        return -1;
    if (fullscreen) {
        if (ui_win_fullscreen(win, 1) == 0)
            return 0;
        maximized = 1;
    }
    if (maximized)
        return ui_win_maximize(win, 1);
    return 0;
}

int ui_shutdown(void)
{
    geom_save_all();
    return (int)api_call0(API_UI_SHUTDOWN);
}

int ui_win_destroy(int win)
{
    geom_unwatch(win, 1);
    return (int)api_call1(API_UI_WIN_DESTROY, (uint32_t)win);
}

static int geom_event_check(const ui_event_t *ev, int rc)
{
    if (rc <= 0 || !ev)
        return 0;
    switch (ev->type) {
    case UI_EV_REDRAW:
    case UI_EV_RESIZE:
    case UI_EV_FOCUS:
    case UI_EV_MINIMIZE:
    case UI_EV_SHADE:
        return 1;
    default:
        return 0;
    }
}

int ui_poll_event(ui_event_t *out)
{
    int rc = (int)api_call1(API_UI_POLL_EVENT, (uint32_t)(uintptr_t)out);
    if (geom_event_check(out, rc))
        geom_poll_saves();
    return rc;
}

int ui_wait_event(ui_event_t *out)
{
    int rc = (int)api_call1(API_UI_WAIT_EVENT, (uint32_t)(uintptr_t)out);
    if (geom_event_check(out, rc))
        geom_poll_saves();
    return rc;
}

int ui_wait_event_timeout(ui_event_t *out, uint32_t ms)
{
    int rc = (int)api_call2(API_UI_WAIT_EVENT_TO, (uint32_t)(uintptr_t)out, ms);
    if (geom_event_check(out, rc))
        geom_poll_saves();
    return rc;
}

int ui_wait_event_for(int win, ui_event_t *out)
{
    int rc = (int)api_call2(API_UI_WAIT_EVENT_WIN, (uint32_t)win,
                            (uint32_t)(uintptr_t)out);
    if (geom_event_check(out, rc))
        geom_poll_saves();
    return rc;
}
