/*
 * the crisp kernel — TRAP #1 resident API dispatcher
 */
#include "gui.h"
#include "proc.h"
#include "kalloc.h"

int32_t api_dispatch(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    if (num != API_UI_PERF_GET)
        g_ui_perf.api_calls++;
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
    case API_UI_WIN_RESIZE:
        return ui_win_resize((int)a1, (int)a2, (int)a3);
    case API_UI_WIN_SET_GEOM:
        return ui_win_set_geom((int)a1, (const gfx_rect_t *)(uintptr_t)a2);
    case API_UI_WIN_INVALIDATE:
        return ui_win_invalidate((int)a1, (const gfx_rect_t *)(uintptr_t)a2);
    case API_UI_WIN_XOR_RECT:
        return ui_win_xor_rect((int)a1, (const gfx_rect_t *)(uintptr_t)a2);
    case API_UI_WIN_SET_FLAGS:
        return ui_win_set_flags((int)a1, a2);
    case API_UI_WIN_SET_TITLE:
        return ui_win_set_title((int)a1, (const char *)(uintptr_t)a2);
    case API_UI_WIN_MINIMIZE:
        return ui_win_minimize((int)a1, (int)a2);
    case API_UI_WIN_MAXIMIZE:
        return ui_win_maximize((int)a1, (int)a2);
    case API_UI_WIN_FULLSCREEN:
        return ui_win_fullscreen((int)a1, (int)a2);
    case API_UI_SET_DOCK_HIDE_MAX:
        return ui_set_dock_hide_on_max((int)a1);
    case API_UI_WIN_SHADE:
        return ui_win_shade((int)a1, (int)a2);
    case API_UI_WIN_GET:
        return ui_win_get((int)a1, (ui_win_desc_t *)(uintptr_t)a2);
    case API_UI_WIN_CONTENT:
        return ui_win_content((int)a1, (gfx_rect_t *)(uintptr_t)a2);
    case API_UI_WIN_RAISE:
        return ui_win_raise((int)a1);
    case API_UI_WIN_FRONT:
        return ui_win_front();
    case API_UI_WIN_BEGIN:
        return ui_win_begin_draw((int)a1);
    case API_UI_WIN_BEGIN_SCR:
        return ui_win_begin_scroll((int)a1);
    case API_UI_WIN_BEGIN_SCR_REDRAW:
        return ui_win_begin_scroll_redraw((int)a1);
    case API_UI_WIN_MORE:
        return ui_win_more_draw((int)a1);
    case API_UI_WIN_END:
        ui_win_end_draw();
        return 0;
    case API_UI_WIN_ORDER:
        return ui_win_order((int *)(uintptr_t)a1, (int)a2);
    case API_UI_WIN_LIST:
        return ui_win_list((int *)(uintptr_t)a1, (int)a2);
    case API_UI_SESSION_LIST:
        return ui_session_list((ui_win_info_t *)(uintptr_t)a1, (int)a2);
    case API_UI_WIN_INFO:
        return ui_win_info((int)a1, (ui_win_info_t *)(uintptr_t)a2);
    case API_UI_IS_OWNER:
        return ui_is_owner();
    case API_UI_APP_LAUNCH:
        return ui_app_launch((const char *)(uintptr_t)a1);
    case API_UI_APP_LAUNCH_ARG:
        return ui_app_launch_arg((const char *)(uintptr_t)a1,
                                 (const char *)(uintptr_t)a2);
    case API_UI_APP_OPEN_ARG:
        return ui_app_open_arg((char *)(uintptr_t)a1, (int)a2);
    case API_UI_APP_FOCUS:
        return ui_app_focus((uint16_t)a1);
    case API_UI_GET_WORK_AREA:
        ui_get_work_area((gfx_rect_t *)(uintptr_t)a1);
        return 0;
    case API_UI_GET_METRICS:
        ui_get_metrics((ui_metrics_t *)(uintptr_t)a1);
        return 0;
    case API_UI_SET_BTN_SIDE:
        return ui_set_title_btn_side((int)a1);
    case API_UI_SET_DBLCLICK:
        return ui_set_title_dblclick((int)a1);
    case API_UI_SET_THIN_TITLE:
        return ui_set_thin_title((int)a1);
    case API_UI_FRAME_BEGIN:
        ui_frame_begin();
        return 0;
    case API_UI_FRAME_END:
        ui_frame_end();
        return 0;
    case API_UI_CAPTURE_SET:
        return ui_capture_set((int)a1);
    case API_UI_CAPTURE_REL:
        ui_capture_release();
        return 0;
    case API_UI_TIMER_SET:
        return ui_timer_set((int)a1, (uint16_t)a2, a3);
    case API_UI_TIMER_CANCEL:
        return ui_timer_cancel((int)a1, (uint16_t)a2);
    case API_UI_DRAW_BUTTON:
        ui_draw_button((const gfx_rect_t *)(uintptr_t)a1,
                       (const char *)(uintptr_t)a2, a3);
        return 0;
    case API_UI_DRAW_SCROLLBAR:
        ui_draw_scrollbar((const gfx_rect_t *)(uintptr_t)a1,
                          (const ui_scrollbar_t *)(uintptr_t)a2);
        return 0;
    case API_UI_SCROLLBAR_EV:
        return ui_scrollbar_event((const gfx_rect_t *)(uintptr_t)a1,
                                  (ui_scrollbar_t *)(uintptr_t)a2,
                                  (const ui_event_t *)(uintptr_t)a3);
    case API_UI_POLL_EVENT:
        return ui_poll_event((ui_event_t *)(uintptr_t)a1);
    case API_UI_WAIT_EVENT:
        return ui_wait_event((ui_event_t *)(uintptr_t)a1);
    case API_UI_WAIT_EVENT_TO:
        return ui_wait_event_timeout((ui_event_t *)(uintptr_t)a1, a2);
    case API_UI_WAIT_EVENT_WIN:
        return ui_wait_event_for((int)a1, (ui_event_t *)(uintptr_t)a2);
    case API_UI_WIN_SET_MENU:
        return ui_win_set_menu((int)a1, (const ui_menu_t *)(uintptr_t)a2,
                               (int)a3, a4);
    case API_UI_WIN_MENU_SHOW:
        return ui_win_menu_show((int)a1, (int)a2);
    case API_UI_WIN_MENU_FLAGS:
        return ui_win_menu_set_item_flags((int)a1, (uint16_t)a2, (uint16_t)a3);
    case API_UI_WIN_SET_CTX:
        return ui_win_set_context_menu((int)a1,
                                       (const ui_menu_item_t *)(uintptr_t)a2,
                                       (int)a3);
    case API_UI_WIN_POPUP_CTX:
        return ui_win_popup_context((int)a1, (int16_t)a2, (int16_t)a3);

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
    case API_GFX_BATCH: {
        const gfx_batch_t *b = (const gfx_batch_t *)(uintptr_t)a1;
        int i, n;
        if (!b)
            return -1;
        n = b->count;
        if (n > GFX_BATCH_MAX)
            n = GFX_BATCH_MAX;
        g_ui_perf.batches++;
        g_ui_perf.batch_prims += (uint32_t)n;
        for (i = 0; i < n; i++) {
            const gfx_batch_cmd_t *c = &b->cmd[i];
            if (c->op == GFX_BATCH_FILL) {
                gfx_fill_rect(c->x, c->y, c->w, c->h, c->style);
            } else if (c->op == GFX_BATCH_HLINE) {
                gfx_hline(c->x, c->y, c->w);
            } else if (c->op == GFX_BATCH_VLINE) {
                gfx_vline(c->x, c->y, c->h);
            } else if (c->op == GFX_BATCH_TEXT) {
                gfx_draw_text(c->x, c->y, c->text, 0);
            } else if (c->op == GFX_BATCH_TEXT_EX) {
                gfx_text_req_t req;
                req.x = c->x;
                req.y = c->y;
                req.font_id = c->font_id;
                req.len = c->len;
                req.style = c->style;
                req.text = c->text;
                gfx_draw_text_ex(&req);
            } else if (c->op == GFX_BATCH_INVERT) {
                gfx_invert_rect(c->x, c->y, c->w, c->h);
            } else if (c->op == GFX_BATCH_ROUND_FILL) {
                gfx_fill_round_rect(c->x, c->y, c->w, c->h, c->font_id, c->style);
            } else if (c->op == GFX_BATCH_ROUND_FRAME) {
                gfx_frame_round_rect(c->x, c->y, c->w, c->h, c->font_id, (int)c->style);
            }
        }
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
    case API_GFX_SET_CLIP: {
        const gfx_rect_t *r = (const gfx_rect_t *)(uintptr_t)a1;
        if (!r)
            return -1;
        gfx_set_clip(r);
        return 0;
    }
    case API_GFX_RESET_CLIP:
        gfx_reset_clip();
        return 0;
    case API_GFX_PUSH_CLIP:
        return gfx_push_clip((const gfx_rect_t *)(uintptr_t)a1);
    case API_GFX_POP_CLIP:
        return gfx_pop_clip();
    case API_GFX_SCROLL_RECT:
        gfx_scroll_rect((const gfx_rect_t *)(uintptr_t)a1, (int)(int32_t)a2, (int)(int32_t)a3);
        return 0;
    case API_GFX_BITBLT:
        return gfx_bitblt((const gfx_bitblt_req_t *)(uintptr_t)a1);
    case API_GFX_BLIT_MANY:
        gfx_blit_many((const gfx_bitblt_req_t *)(uintptr_t)a1, (int)a2);
        return 0;
    case API_GFX_DRAW_ICON:
        return gfx_draw_icon((int)(int32_t)a1, (int)(int32_t)a2,
                             (const gfx_icon_t *)(uintptr_t)a3);
    case API_GFX_SET_ORIGIN:
        gfx_set_origin((int)(int32_t)a1, (int)(int32_t)a2);
        return 0;
    case API_GFX_INVERT: {
        const gfx_rect_t *r = (const gfx_rect_t *)(uintptr_t)a1;
        if (!r)
            return -1;
        gfx_invert_rect(r->x, r->y, r->w, r->h);
        return 0;
    }
    case API_GFX_XOR_SEGS:
        gfx_xor_segs((const gfx_seg_t *)(uintptr_t)a1, (int)a2);
        return 0;
    case API_GFX_BOX: {
        const gfx_rect_t *r = (const gfx_rect_t *)(uintptr_t)a1;
        if (!r)
            return -1;
        gfx_box(r->x, r->y, r->w, r->h, a2, a3);
        return 0;
    }
    case API_GFX_SEP:
        gfx_separator((int)a1, (int)a2, (int)a3, a4);
        return 0;
    case API_GFX_FONT_COUNT:
        return gfx_font_count();
    case API_GFX_FONT_INFO:
        return gfx_font_info((int)a1, (gfx_font_info_t *)(uintptr_t)a2);
    case API_GFX_FONT_FIND:
        return gfx_font_find((const char *)(uintptr_t)a1);
    case API_GFX_SET_FONT:
        return gfx_set_font((int)a1);
    case API_GFX_GET_FONT:
        return gfx_get_font();
    case API_GFX_FONT_HEIGHT:
        return gfx_font_height();
    case API_GFX_DRAW_TEXT_EX:
        gfx_draw_text_ex((const gfx_text_req_t *)(uintptr_t)a1);
        return 0;
    case API_GFX_MEASURE_EX:
        return gfx_measure_text_ex((const gfx_text_req_t *)(uintptr_t)a1);
    case API_RT_LAYOUT:
        return rt_layout((rt_doc_t *)(uintptr_t)a1, (int)a2);
    case API_RT_DRAW:
        rt_draw((const rt_doc_t *)(uintptr_t)a1,
                (const gfx_rect_t *)(uintptr_t)a2, (int32_t)a3);
        return 0;
    case API_RT_SCROLL:
        rt_scroll((const rt_doc_t *)(uintptr_t)a1,
                  (const gfx_rect_t *)(uintptr_t)a2, (int32_t)a3, (int32_t)a4);
        return 0;
    case API_RT_HIT_TEST:
        return rt_hit_test((const rt_hit_req_t *)(uintptr_t)a1);
    case API_RT_SELECT_UPDATE:
        rt_select_update((const rt_sel_req_t *)(uintptr_t)a1);
        return 0;
    case API_UI_W_FOCUS_RING:
        ui_w_focus_ring((const gfx_rect_t *)(uintptr_t)a1);
        return 0;
    case API_UI_W_CHECKBOX_DR:
        ui_w_checkbox_draw((const gfx_rect_t *)(uintptr_t)a1,
                           (const ui_checkbox_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_CHECKBOX_EV:
        return ui_w_checkbox_event((const gfx_rect_t *)(uintptr_t)a1,
                                   (ui_checkbox_t *)(uintptr_t)a2,
                                   (const ui_event_t *)(uintptr_t)a3);
    case API_UI_W_RADIO_DR:
        ui_w_radio_draw((const gfx_rect_t *)(uintptr_t)a1,
                        (const ui_radio_t *)(uintptr_t)a2, (int16_t)a3);
        return 0;
    case API_UI_W_RADIO_EV:
        return ui_w_radio_event((const gfx_rect_t *)(uintptr_t)a1,
                                (ui_radio_t *)(uintptr_t)a2,
                                (int16_t *)(uintptr_t)a3,
                                (const ui_event_t *)(uintptr_t)a4);
    case API_UI_W_TEXT_DR:
        ui_w_textfield_draw((const gfx_rect_t *)(uintptr_t)a1,
                            (const ui_textfield_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_TEXT_EV:
        return ui_w_textfield_event((const gfx_rect_t *)(uintptr_t)a1,
                                    (ui_textfield_t *)(uintptr_t)a2,
                                    (const ui_event_t *)(uintptr_t)a3);
    case API_UI_W_LIST_DR:
        ui_w_list_draw((const gfx_rect_t *)(uintptr_t)a1,
                       (ui_list_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_LIST_EV:
        return ui_w_list_event((const gfx_rect_t *)(uintptr_t)a1,
                               (ui_list_t *)(uintptr_t)a2,
                               (const ui_event_t *)(uintptr_t)a3);
    case API_UI_W_PROGRESS_DR:
        ui_w_progress_draw((const gfx_rect_t *)(uintptr_t)a1,
                           (const ui_progress_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_DROPDOWN_DR:
        ui_w_dropdown_draw((const gfx_rect_t *)(uintptr_t)a1,
                           (const ui_dropdown_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_DROPDOWN_POP:
        ui_w_dropdown_draw_popup((const gfx_rect_t *)(uintptr_t)a1,
                                 (const ui_dropdown_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_DROPDOWN_EV:
        return ui_w_dropdown_event((const gfx_rect_t *)(uintptr_t)a1,
                                   (ui_dropdown_t *)(uintptr_t)a2,
                                   (const ui_event_t *)(uintptr_t)a3);

    case API_UI_W_BUTTON_DR:
        ui_w_button_draw((const gfx_rect_t *)(uintptr_t)a1,
                         (const ui_button_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_BUTTON_EV:
        return ui_w_button_event((const gfx_rect_t *)(uintptr_t)a1,
                                 (ui_button_t *)(uintptr_t)a2,
                                 (const ui_event_t *)(uintptr_t)a3);
    case API_UI_W_TEXTVIEW_DR:
        ui_w_textview_draw((const gfx_rect_t *)(uintptr_t)a1,
                           (ui_textview_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_TEXTVIEW_EV:
        return ui_w_textview_event((const gfx_rect_t *)(uintptr_t)a1,
                                   (ui_textview_t *)(uintptr_t)a2,
                                   (const ui_event_t *)(uintptr_t)a3);
    case API_UI_W_TABLE_DR:
        ui_w_table_draw((const gfx_rect_t *)(uintptr_t)a1,
                        (ui_table_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_TABLE_EV:
        return ui_w_table_event((const gfx_rect_t *)(uintptr_t)a1,
                                (ui_table_t *)(uintptr_t)a2,
                                (const ui_event_t *)(uintptr_t)a3);
    case API_UI_W_SIDEBAR_DR:
        ui_w_sidebar_draw((const gfx_rect_t *)(uintptr_t)a1,
                          (ui_sidebar_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_SIDEBAR_EV:
        return ui_w_sidebar_event((const gfx_rect_t *)(uintptr_t)a1,
                                  (ui_sidebar_t *)(uintptr_t)a2,
                                  (const ui_event_t *)(uintptr_t)a3);
    case API_UI_W_TABS_DR:
        ui_w_tabs_draw((const gfx_rect_t *)(uintptr_t)a1,
                       (ui_tabs_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_TABS_EV:
        return ui_w_tabs_event((const gfx_rect_t *)(uintptr_t)a1,
                               (ui_tabs_t *)(uintptr_t)a2,
                               (const ui_event_t *)(uintptr_t)a3);
    case API_UI_W_TABSIDE_LAY:
        ui_w_tabsidebar_layout((const gfx_rect_t *)(uintptr_t)a1,
                               (ui_tabsidebar_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_TABSIDE_DR:
        ui_w_tabsidebar_draw((const gfx_rect_t *)(uintptr_t)a1,
                             (ui_tabsidebar_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_TABSIDE_EV:
        return ui_w_tabsidebar_event((const gfx_rect_t *)(uintptr_t)a1,
                                     (ui_tabsidebar_t *)(uintptr_t)a2,
                                     (const ui_event_t *)(uintptr_t)a3);
    case API_UI_W_SPLIT_DR:
        ui_w_split_draw((const gfx_rect_t *)(uintptr_t)a1,
                        (const ui_split_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_SPLIT_EV:
        return ui_w_split_event((const gfx_rect_t *)(uintptr_t)a1,
                                (ui_split_t *)(uintptr_t)a2,
                                (const ui_event_t *)(uintptr_t)a3);
    case API_UI_W_TOOLBAR_DR:
        ui_w_toolbar_draw((const gfx_rect_t *)(uintptr_t)a1,
                          (const ui_toolbar_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_TOOLBAR_EV:
        return ui_w_toolbar_event((const gfx_rect_t *)(uintptr_t)a1,
                                  (ui_toolbar_t *)(uintptr_t)a2,
                                  (const ui_event_t *)(uintptr_t)a3);
    case API_UI_W_STATUS_DR:
        ui_w_statusbar_draw((const gfx_rect_t *)(uintptr_t)a1,
                            (const ui_statusbar_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_CRUMB_DR:
        ui_w_breadcrumb_draw((const gfx_rect_t *)(uintptr_t)a1,
                             (const ui_breadcrumb_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_CRUMB_EV:
        return ui_w_breadcrumb_event((const gfx_rect_t *)(uintptr_t)a1,
                                     (ui_breadcrumb_t *)(uintptr_t)a2,
                                     (const ui_event_t *)(uintptr_t)a3);
    case API_UI_W_DISCLOSE_DR:
        ui_w_disclose_draw((const gfx_rect_t *)(uintptr_t)a1,
                           (const ui_disclose_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_DISCLOSE_EV:
        return ui_w_disclose_event((const gfx_rect_t *)(uintptr_t)a1,
                                   (ui_disclose_t *)(uintptr_t)a2,
                                   (const ui_event_t *)(uintptr_t)a3);
    case API_UI_SET_CURSOR:
        return ui_set_cursor((int)a1);
    case API_UI_WIN_OVERFLOW:
        return ui_win_set_overflow((int)a1, (int)a2);
    case API_UI_WIN_CONTENT_SZ:
        return ui_win_set_content_size((int)a1, (int)a2, (int)a3);
    case API_UI_WIN_GET_SCROLL:
        return ui_win_get_scroll((int)a1, (int *)(uintptr_t)a2, (int *)(uintptr_t)a3);
    case API_UI_WIN_SET_SCROLL:
        return ui_win_set_scroll((int)a1, (int)a2, (int)a3);
    case API_UI_CLIP_SET:
        return ui_clip_set((const ui_clip_req_t *)(uintptr_t)a1);
    case API_UI_CLIP_GET:
        return ui_clip_get((ui_clip_req_t *)(uintptr_t)a1);
    case API_UI_CLIP_HAS:
        return ui_clip_has((int)a1);
    case API_UI_HOTKEY_REG:
        return ui_hotkey_register((uint16_t)a1, (uint16_t)a2);
    case API_UI_HOTKEY_UNREG:
        return ui_hotkey_unregister((uint16_t)a1, (uint16_t)a2);
    case API_UI_DND_BEGIN:
        return ui_dnd_begin((const ui_dnd_req_t *)(uintptr_t)a1);
    case API_UI_DND_GET:
        return ui_dnd_get((ui_clip_req_t *)(uintptr_t)a1);
    case API_UI_DND_BEGIN_EX:
        return ui_dnd_begin_ex((const ui_dnd_ex_req_t *)(uintptr_t)a1);
    case API_UI_DND_GET_EX:
        return ui_dnd_get_ex((ui_dnd_data_t *)(uintptr_t)a1);
    case API_GFX_FILL_PAT: {
        const gfx_rect_t *r = (const gfx_rect_t *)(uintptr_t)a1;
        if (!r)
            return -1;
        gfx_fill_pattern(r->x, r->y, r->w, r->h, (const gfx_pattern_t *)(uintptr_t)a2);
        return 0;
    }
    case API_GFX_BOX_PAT: {
        const gfx_rect_t *r = (const gfx_rect_t *)(uintptr_t)a1;
        if (!r)
            return -1;
        gfx_box_pattern(r->x, r->y, r->w, r->h, a2, (const gfx_pattern_t *)(uintptr_t)a3);
        return 0;
    }
    case API_GFX_DRAW_ICON_SZ:
        return gfx_draw_icon_size((int)a1, (int)a2,
                                  (const gfx_icon_set_t *)(uintptr_t)a3, (int)a4);
    case API_GFX_ICON_LABEL:
        return gfx_draw_icon_label((int)a1, (int)a2, (const char *)(uintptr_t)a3, (int)a4);
    case API_UI_SET_THEME_PATS:
        return ui_set_theme_pats((const ui_theme_pats_t *)(uintptr_t)a1);
    case API_UI_GET_THEME_PATS:
        ui_get_theme_pats((ui_theme_pats_t *)(uintptr_t)a1);
        return 0;
    case API_UI_WIN_SET_BG_PAT:
        return ui_win_set_bg_pat((int)a1, a2, (const gfx_pattern_t *)(uintptr_t)a3);
    case API_UI_WIN_SET_TI_PAT:
        return ui_win_set_title_pat((int)a1, (const ui_title_pats_t *)(uintptr_t)a2);
    case API_UI_WIN_SET_ICON:
        return ui_win_set_icon((int)a1, (const gfx_icon_set_t *)(uintptr_t)a2);
    case API_UI_WIN_DROP_EN:
        return ui_win_set_drop_enabled((int)a1, (int)a2);
    case API_UI_WIN_DROP_MIME:
        return ui_win_accept_drop_mime((int)a1, (const char *)(uintptr_t)a2);
    case API_UI_OUTLINE_SHOW:
        return ui_outline_show((int)a1, (const gfx_rect_t *)(uintptr_t)a2);
    case API_UI_OUTLINE_HIDE:
        ui_outline_hide();
        return 0;
    case API_UI_FLOAT_LABEL_SHOW:
        return ui_float_label_show((int)a1, (int)a2, (const char *)(uintptr_t)a3);
    case API_UI_FLOAT_LABEL_HIDE:
        ui_float_label_hide();
        return 0;
    case API_UI_SET_THEME_FONTS:
        return ui_set_theme_fonts((const ui_theme_fonts_t *)(uintptr_t)a1);
    case API_UI_GET_THEME_FONTS:
        ui_get_theme_fonts((ui_theme_fonts_t *)(uintptr_t)a1);
        return 0;
    case API_GFX_GET_BUILTIN_PAT:
        return gfx_get_builtin_pat((int)a1, (gfx_pattern_t *)(uintptr_t)a2,
                                   (uint32_t *)(uintptr_t)a3);
    case API_RT_COPY_SEL:
        return rt_copy_selection((rt_doc_t *)(uintptr_t)a1);
    case API_RT_HANDLE_KEY:
        return rt_handle_key((const rt_key_req_t *)(uintptr_t)a1);
    case API_RT_SEARCH:
        return rt_search((rt_doc_t *)(uintptr_t)a1, (const char *)(uintptr_t)a2);
    case API_SND_BEEP:
        snd_beep();
        return 0;
    case API_SND_PLAY: {
        const snd_play_req_t *rq = (const snd_play_req_t *)(uintptr_t)a1;
        if (!rq)
            return -1;
        return snd_play(rq->pcm, rq->len);
    }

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
    case API_MOUSE_SET_SPEED:
        return mouse_set_speed((int)a1);
    case API_MOUSE_GET_SPEED:
        return mouse_get_speed();

    case API_UI_W_TERM_RESET:
        ui_w_term_reset((ui_term_t *)(uintptr_t)a1, (int)a2, (int)a3);
        return 0;
    case API_UI_W_TERM_FEED: {
        const ui_term_feed_t *rq = (const ui_term_feed_t *)(uintptr_t)a1;
        if (!rq)
            return -1;
        ui_w_term_feed(rq->term, rq->buf, rq->len);
        return 0;
    }
    case API_UI_W_TERM_DRAW:
        ui_w_term_draw((const gfx_rect_t *)(uintptr_t)a1, (ui_term_t *)(uintptr_t)a2);
        return 0;
    case API_UI_W_TERM_KEY: {
        ui_term_key_t *rq = (ui_term_key_t *)(uintptr_t)a1;
        if (!rq)
            return -1;
        return ui_w_term_key(rq->term, rq->key, rq->mods, rq->out, rq->cap);
    }
    case API_UI_W_TERM_FIT: {
        ui_term_fit_t *rq = (ui_term_fit_t *)(uintptr_t)a1;
        int cols = 0, rows = 0, rc;
        if (!rq)
            return -1;
        rc = ui_w_term_fit(rq->r, &cols, &rows);
        if (rq->cols) *rq->cols = (int16_t)cols;
        if (rq->rows) *rq->rows = (int16_t)rows;
        return rc;
    }

    case API_UI_BUSY_BEGIN:
        return ui_busy_begin((const char *)(uintptr_t)a1, a2);
    case API_UI_BUSY_END:
        return ui_busy_end();
    case API_UI_BUSY_UPDATE:
        return ui_busy_update((const char *)(uintptr_t)a1);
    case API_UI_BUSY_PROGRESS:
        return ui_busy_progress((const char *)(uintptr_t)a1, (int)a2, (int)a3);
    case API_UI_BUSY_CANCELLED:
        return ui_busy_cancelled();
    case API_UI_OPEN_WOMBAT_GET:
        return kbd_open_wombat_info((crisp_open_wombat_t *)(uintptr_t)a1);
    case API_UI_OPEN_WOMBAT_SET:
        return kbd_open_wombat_apply((const crisp_open_wombat_t *)(uintptr_t)a1);
    case API_UI_OPEN_WOMBAT_GP_INFO:
        return kbd_open_wombat_gamepad_info(
            (crisp_gamepad_info_t *)(uintptr_t)a1);
    case API_UI_OPEN_WOMBAT_GP_READ:
        return kbd_open_wombat_gamepad_read(
            (int)a1, (crisp_gamepad_profile_t *)(uintptr_t)a2);
    case API_UI_OPEN_WOMBAT_GP_SAVE:
        return kbd_open_wombat_gamepad_save(
            (int)a1, (const crisp_gamepad_profile_t *)(uintptr_t)a2);
    case API_UI_OPEN_WOMBAT_GP_ACTIVE:
        return kbd_open_wombat_gamepad_set_active((int)a1);
    case API_UI_OPEN_WOMBAT_REFRESH:
        return kbd_open_wombat_refresh();
    case API_UI_PERF_GET:
        return ui_perf_get((ui_perf_t *)(uintptr_t)a1);
    case API_UI_APP_ICON:
        return (int32_t)(uintptr_t)ui_app_icon((const char *)(uintptr_t)a1);
    case API_UI_FILE_ICON:
        return (int32_t)(uintptr_t)ui_file_icon((const char *)(uintptr_t)a1, (uint16_t)a2);
    case API_GFX_TRUNCATE_TEXT:
        return gfx_truncate_text((const gfx_trunc_req_t *)(uintptr_t)a1);
    case API_UI_WIN_SET_UNSAVED:
        return ui_win_set_unsaved((int)a1, (int)a2);
    case API_UI_WIN_POWER_NOTIFY:
        return ui_win_power_notify((int)a1, (int)a2);
    case API_UI_WIN_POWER_REPLY:
        return ui_win_power_reply((int)a1, (int)a2);
    case API_UI_TOAST:
        return ui_toast((const char *)(uintptr_t)a1, (const char *)(uintptr_t)a2);
    case API_UI_TOAST_EX:
        return ui_toast_ex((const ui_toast_desc_t *)(uintptr_t)a1);
    case API_UI_IDLE_QUERY:
        ui_idle_query((ui_idle_info_t *)(uintptr_t)a1);
        return 0;

    case API_GFX_FILL_ROUND: {
        const gfx_rect_t *r = (const gfx_rect_t *)(uintptr_t)a1;
        if (!r)
            return -1;
        gfx_fill_round_rect(r->x, r->y, r->w, r->h, (int)(int32_t)a2, a3);
        return 0;
    }
    case API_GFX_FRAME_ROUND: {
        const gfx_rect_t *r = (const gfx_rect_t *)(uintptr_t)a1;
        if (!r)
            return -1;
        gfx_frame_round_rect(r->x, r->y, r->w, r->h, (int)(int32_t)a2, (int)(int32_t)a3);
        return 0;
    }

    default:
        return -1;
    }
}
