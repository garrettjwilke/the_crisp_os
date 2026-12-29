/*
 * Pixel-art pattern editor modal for /bin/settings (8x8, 16x16, 32x32)
 */
#include "pat_editor.h"
#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <stdio.h>
#include <string.h>

#define UNDO_MAX 16

typedef struct {
    uint8_t  size;
    uint32_t rows[32];
} pat_snap_t;

typedef struct {
    crisp_pat_t cur;
    pat_snap_t  undo[UNDO_MAX];
    int         undo_n;
    int         paint_color; /* 1 = black, 0 = white */
    int         drawing;
    int         last_gx;
    int         last_gy;
    char        save_name[CRISP_PAT_NAME_MAX];
} ed_state_t;

static void sync_pat_hdr(crisp_pat_t *p)
{
    p->pat.w = p->size;
    p->pat.h = p->size;
    p->pat.reserved = 0;
    p->pat.rows = p->rows;
}

static void undo_push(ed_state_t *ed)
{
    if (ed->undo_n >= UNDO_MAX) {
        memmove(&ed->undo[0], &ed->undo[1], (UNDO_MAX - 1) * sizeof(pat_snap_t));
        ed->undo_n = UNDO_MAX - 1;
    }
    ed->undo[ed->undo_n].size = ed->cur.size;
    memcpy(ed->undo[ed->undo_n].rows, ed->cur.rows, sizeof(ed->cur.rows));
    ed->undo_n++;
}

static int undo_pop(ed_state_t *ed)
{
    if (ed->undo_n <= 0)
        return 0;
    ed->undo_n--;
    ed->cur.size = ed->undo[ed->undo_n].size;
    memcpy(ed->cur.rows, ed->undo[ed->undo_n].rows, sizeof(ed->cur.rows));
    sync_pat_hdr(&ed->cur);
    return 1;
}

static int get_px(const crisp_pat_t *p, int x, int y)
{
    if (x < 0 || y < 0 || x >= (int)p->size || y >= (int)p->size)
        return 0;
    return (int)((p->rows[y] >> (31 - x)) & 1U);
}

static int set_px(crisp_pat_t *p, int x, int y, int val)
{
    uint32_t raw, bit, next;
    int sz = (int)p->size;
    if (x < 0 || y < 0 || x >= sz || y >= sz)
        return 0;
    if (sz == 8)
        raw = (p->rows[y] >> 24) & 0xFFU;
    else if (sz == 16)
        raw = (p->rows[y] >> 16) & 0xFFFFU;
    else
        raw = p->rows[y];
    bit = 1U << (sz - 1 - x);
    next = val ? (raw | bit) : (raw & ~bit);
    if (next == raw)
        return 0;
    p->rows[y] = crisp_pat_tile_bits(p->size, next);
    return 1;
}

static void change_size(ed_state_t *ed, uint8_t new_sz)
{
    int old_sz = (int)ed->cur.size;
    uint32_t next_rows[32];
    int y;

    if (new_sz == ed->cur.size)
        return;
    undo_push(ed);
    memset(next_rows, 0, sizeof(next_rows));
    for (y = 0; y < (int)new_sz; y++) {
        uint32_t src = ed->cur.rows[y % old_sz];
        if (new_sz == 8)
            next_rows[y] = crisp_pat_tile_bits(8, (src >> 24) & 0xFFU);
        else if (new_sz == 16)
            next_rows[y] = crisp_pat_tile_bits(16, (src >> 16) & 0xFFFFU);
        else
            next_rows[y] = src;
    }
    ed->cur.size = new_sz;
    memcpy(ed->cur.rows, next_rows, sizeof(next_rows));
    sync_pat_hdr(&ed->cur);
}

static void load_initial(ed_state_t *ed, const char *ref)
{
    uint16_t bid = GFX_PAT_WHITE;
    memset(ed, 0, sizeof(*ed));
    ed->paint_color = 1;
    ed->last_gx = -1;
    ed->last_gy = -1;
    ed->cur.size = 8;
    sync_pat_hdr(&ed->cur);

    if (!ref || !ref[0])
        return;
    if (crisp_pat_load_ref(ref, &bid, &ed->cur)) {
        strncpy(ed->save_name, ed->cur.name, sizeof(ed->save_name) - 1);
        sync_pat_hdr(&ed->cur);
        return;
    }
    {
        gfx_pattern_t bp;
        uint32_t rows[32];
        memset(rows, 0, sizeof(rows));
        if (gfx_get_builtin_pat((int)bid, &bp, rows) == 0 &&
            (bp.h == 8 || bp.h == 16 || bp.h == 32)) {
            ed->cur.size = bp.h;
            memcpy(ed->cur.rows, rows, sizeof(rows));
            sync_pat_hdr(&ed->cur);
        }
    }
}

typedef struct {
    gfx_rect_t b8, b16, b32;
    gfx_rect_t bblk, bwht;
    gfx_rect_t grid;
    gfx_rect_t prev;
    gfx_rect_t bundo, binv, bclr;
    gfx_rect_t bcancel, bsave;
} ed_rects_t;

static void ed_layout(const gfx_rect_t *c, ed_rects_t *r)
{
    int rx = c->x + 148;
    int bw = c->w - 154;
    int half = (bw - 4) / 2;

    r->b8.x = (int16_t)(c->x + 6);   r->b8.y = (int16_t)(c->y + 4);  r->b8.w = 36;  r->b8.h = 16;
    r->b16.x = (int16_t)(c->x + 44); r->b16.y = (int16_t)(c->y + 4); r->b16.w = 42; r->b16.h = 16;
    r->b32.x = (int16_t)(c->x + 88); r->b32.y = (int16_t)(c->y + 4); r->b32.w = 42; r->b32.h = 16;

    r->bblk.x = (int16_t)rx;                r->bblk.y = (int16_t)(c->y + 4); r->bblk.w = (int16_t)half; r->bblk.h = 16;
    r->bwht.x = (int16_t)(rx + half + 4);   r->bwht.y = (int16_t)(c->y + 4); r->bwht.w = (int16_t)half; r->bwht.h = 16;

    r->grid.x = (int16_t)(c->x + 6);
    r->grid.y = (int16_t)(c->y + 26);
    r->grid.w = 130;
    r->grid.h = 130;

    r->prev.x = (int16_t)rx;
    r->prev.y = (int16_t)(c->y + 38);
    r->prev.w = (int16_t)bw;
    r->prev.h = 72;

    r->bundo.x = (int16_t)rx;             r->bundo.y = (int16_t)(c->y + 116); r->bundo.w = (int16_t)bw;   r->bundo.h = 16;
    r->binv.x = (int16_t)rx;              r->binv.y = (int16_t)(c->y + 136);  r->binv.w = (int16_t)half;  r->binv.h = 16;
    r->bclr.x = (int16_t)(rx + half + 4); r->bclr.y = (int16_t)(c->y + 136);  r->bclr.w = (int16_t)half;  r->bclr.h = 16;

    r->bsave.w = 64; r->bsave.h = 18;
    r->bsave.x = (int16_t)(c->x + c->w - 6 - r->bsave.w);
    r->bsave.y = (int16_t)(c->y + 168);

    r->bcancel.w = 64; r->bcancel.h = 18;
    r->bcancel.x = (int16_t)(r->bsave.x - 6 - r->bcancel.w);
    r->bcancel.y = r->bsave.y;
}

static void ed_draw(int win, const ed_state_t *ed)
{
    gfx_rect_t c;
    ed_rects_t r;
    int sz = (int)ed->cur.size;
    int cell = 128 / sz;
    int gx, gy;

    if (ui_win_begin_draw(win) != 0)
        return;
    if (ui_win_content(win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        ed_layout(&c, &r);
        gfx_fill_rect(&c, GFX_PAT_WHITE);

        ui_draw_button(&r.b8,  "8x8",   sz == 8  ? UI_BUTTON_PRESSED : 0);
        ui_draw_button(&r.b16, "16x16", sz == 16 ? UI_BUTTON_PRESSED : 0);
        ui_draw_button(&r.b32, "32x32", sz == 32 ? UI_BUTTON_PRESSED : 0);

        ui_draw_button(&r.bblk, "Black", ed->paint_color ? UI_BUTTON_PRESSED : 0);
        ui_draw_button(&r.bwht, "White", !ed->paint_color ? UI_BUTTON_PRESSED : 0);

        /* Pixel grid */
        gfx_frame_rect(&r.grid);
        for (gy = 0; gy < sz; gy++) {
            for (gx = 0; gx < sz; gx++) {
                gfx_rect_t px;
                px.x = (int16_t)(r.grid.x + 1 + gx * cell);
                px.y = (int16_t)(r.grid.y + 1 + gy * cell);
                px.w = (int16_t)cell;
                px.h = (int16_t)cell;
                gfx_fill_rect(&px, get_px(&ed->cur, gx, gy) ? GFX_PAT_BLACK : GFX_PAT_WHITE);
            }
        }
        /* Gridlines for 8x8 and 16x16 */
        if (sz <= 16) {
            int i;
            for (i = 1; i < sz; i++) {
                gfx_vline(r.grid.x + 1 + i * cell, r.grid.y + 1, 128);
                gfx_hline(r.grid.x + 1, r.grid.y + 1 + i * cell, 128);
            }
        }

        /* Live tiled preview */
        gfx_draw_text(r.prev.x, r.prev.y - 13, "Preview:");
        {
            gfx_rect_t inner = gfx_rect_inset(&r.prev, 1, 1);
            gfx_fill_pattern(&inner, &ed->cur.pat);
            gfx_frame_rect(&r.prev);
        }

        ui_draw_button(&r.bundo, ed->undo_n > 0 ? "Undo (Cmd-Z)" : "Undo", 0);
        ui_draw_button(&r.binv, "Invert", 0);
        ui_draw_button(&r.bclr, "Clear", 0);

        gfx_hline(c.x + 6, c.y + 162, c.w - 12);
        ui_draw_button(&r.bcancel, "Cancel", 0);
        ui_draw_button(&r.bsave, "Save...", UI_BUTTON_DEFAULT);
    } while (ui_win_more_draw(win));
    ui_win_end_draw();
}

static int grid_cell_at(const gfx_rect_t *grid, int sz, int x, int y, int *gx, int *gy)
{
    int cell = 128 / sz;
    int rx = x - (grid->x + 1);
    int ry = y - (grid->y + 1);
    if (rx < 0 || ry < 0 || rx >= 128 || ry >= 128)
        return 0;
    *gx = rx / cell;
    *gy = ry / cell;
    return *gx >= 0 && *gx < sz && *gy >= 0 && *gy < sz;
}

static void (*g_ed_parent_redraw)(void);

int settings_pat_editor_run(const char *initial_ref, char *saved_ref_out, size_t cap)
{
    ed_state_t ed;
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa, c;
    ed_rects_t r;
    int win;
    int saved = 0;

    load_initial(&ed, initial_ref);
    ui_get_work_area(&wa);
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.w = 304;
    d.h = 224;
    d.x = (int16_t)(wa.x + (wa.w - d.w) / 2);
    d.y = (int16_t)(wa.y + (wa.h - d.h) / 3);
    d.title = "Pattern Editor";
    win = ui_win_create(&d);
    if (win < 0)
        return 0;

    for (;;) {
        if (ui_wait_event_for(win, &ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win)
            break;
        if (ev.type == UI_EV_REDRAW) {
            settings_redraw_parent();
            if (g_ed_parent_redraw)
                g_ed_parent_redraw();
            ed_draw(win, &ed);
            continue;
        }
        if (ev.win != (uint16_t)win)
            continue;
        if (ui_win_content(win, &c) != 0)
            continue;
        ed_layout(&c, &r);

        if (ev.type == UI_EV_KEY) {
            if (ev.key == UI_KEY_ESC)
                break;
            if ((ev.mods & UI_MOD_CMD) && (ev.key == 'z' || ev.key == 'Z')) {
                if (undo_pop(&ed))
                    ui_win_invalidate(win, 0);
            }
            continue;
        }

        if (ev.type == UI_EV_MOUSE_DOWN) {
            int gx, gy;
            if (grid_cell_at(&r.grid, (int)ed.cur.size, ev.x, ev.y, &gx, &gy)) {
                undo_push(&ed);
                ed.drawing = 1;
                ed.last_gx = gx;
                ed.last_gy = gy;
                ui_capture_set(win);
                if (set_px(&ed.cur, gx, gy, ed.paint_color)) {
                    ui_win_invalidate(win, &r.grid);
                    ui_win_invalidate(win, &r.prev);
                }
            } else if (gfx_rect_contains(&r.b8, ev.x, ev.y)) {
                change_size(&ed, 8);
                ui_win_invalidate(win, 0);
            } else if (gfx_rect_contains(&r.b16, ev.x, ev.y)) {
                change_size(&ed, 16);
                ui_win_invalidate(win, 0);
            } else if (gfx_rect_contains(&r.b32, ev.x, ev.y)) {
                change_size(&ed, 32);
                ui_win_invalidate(win, 0);
            } else if (gfx_rect_contains(&r.bblk, ev.x, ev.y)) {
                ed.paint_color = 1;
                ui_win_invalidate(win, 0);
            } else if (gfx_rect_contains(&r.bwht, ev.x, ev.y)) {
                ed.paint_color = 0;
                ui_win_invalidate(win, 0);
            } else if (gfx_rect_contains(&r.bundo, ev.x, ev.y)) {
                if (undo_pop(&ed))
                    ui_win_invalidate(win, 0);
            } else if (gfx_rect_contains(&r.binv, ev.x, ev.y)) {
                int y;
                undo_push(&ed);
                for (y = 0; y < (int)ed.cur.size; y++)
                    ed.cur.rows[y] = ~ed.cur.rows[y];
                ui_win_invalidate(win, 0);
            } else if (gfx_rect_contains(&r.bclr, ev.x, ev.y)) {
                undo_push(&ed);
                memset(ed.cur.rows, 0, sizeof(ed.cur.rows));
                ui_win_invalidate(win, 0);
            } else if (gfx_rect_contains(&r.bcancel, ev.x, ev.y)) {
                break;
            } else if (gfx_rect_contains(&r.bsave, ev.x, ev.y)) {
                char dir[128];
                if (crisp_pat_dir(dir, sizeof(dir)) == 0 &&
                    ui_save_file_in_dir("Save Pattern", dir, ".pat",
                                        ed.save_name, (int)sizeof(ed.save_name)) == 0) {
                    if (crisp_pat_save(ed.save_name, &ed.cur) == 0) {
                        if (saved_ref_out && cap > 0)
                            snprintf(saved_ref_out, cap, "custom:%s", ed.save_name);
                        saved = 1;
                        break;
                    }
                }
                ui_win_invalidate(win, 0);
            }
            continue;
        }

        if (ev.type == UI_EV_MOUSE_MOVE && ed.drawing) {
            int gx, gy;
            if (!(ev.buttons & 1)) {
                ed.drawing = 0;
                ui_capture_release();
            } else if (grid_cell_at(&r.grid, (int)ed.cur.size, ev.x, ev.y, &gx, &gy)) {
                if (gx != ed.last_gx || gy != ed.last_gy) {
                    ed.last_gx = gx;
                    ed.last_gy = gy;
                    if (set_px(&ed.cur, gx, gy, ed.paint_color)) {
                        ui_win_invalidate(win, &r.grid);
                        ui_win_invalidate(win, &r.prev);
                    }
                }
            }
            continue;
        }

        if (ev.type == UI_EV_MOUSE_UP && ed.drawing) {
            ed.drawing = 0;
            ed.last_gx = -1;
            ed.last_gy = -1;
            ui_capture_release();
            continue;
        }
    }

    ui_win_destroy(win);
    return saved;
}

/* ---- Visual Pattern Picker Modal Popup ---- */

#define PICK_CUSTOM_MAX 19

typedef struct {
    crisp_pat_t       cpats[PICK_CUSTOM_MAX];
    int               ncpats;
    char              base_ref[CRISP_PAT_REF_MAX];
    crisp_pat_xform_t xf;
    char              cur_ref[CRISP_PAT_REF_MAX];
} pick_state_t;

static void pick_sync_ref(pick_state_t *ps)
{
    crisp_pat_format_ref(ps->base_ref, &ps->xf, ps->cur_ref, sizeof(ps->cur_ref));
}

static void pick_reload(pick_state_t *ps)
{
    char names[PICK_CUSTOM_MAX][CRISP_PAT_NAME_MAX];
    int n = crisp_pat_list(names, PICK_CUSTOM_MAX);
    int i;
    ps->ncpats = 0;
    for (i = 0; i < n; i++) {
        if (crisp_pat_load(names[i], &ps->cpats[ps->ncpats]) == 0)
            ps->ncpats++;
    }
}

static void pick_ref_at(const pick_state_t *ps, int idx, char *out, size_t cap)
{
    if (idx < GFX_PAT_COUNT)
        snprintf(out, cap, "%d", idx);
    else
        snprintf(out, cap, "custom:%s", ps->cpats[idx - GFX_PAT_COUNT].name);
}

static void pick_swatch_rect(const gfx_rect_t *c, int idx, gfx_rect_t *out)
{
    int cols = 5;
    int sw_w = 48, sw_h = 28, gap_x = 6, gap_y = 5;
    int col = idx % cols;
    int row = idx / cols;
    out->x = (int16_t)(c->x + 8 + col * (sw_w + gap_x));
    out->y = (int16_t)(c->y + 6 + row * (sw_h + gap_y));
    out->w = (int16_t)sw_w;
    out->h = (int16_t)sw_h;
}

static void pick_xform_rects(const gfx_rect_t *c, gfx_rect_t *hflip,
                             gfx_rect_t *vflip, gfx_rect_t *rot)
{
    int y = c->y + c->h - 48;
    hflip->x = (int16_t)(c->x + 8);   hflip->y = (int16_t)(y + 2); hflip->w = 72; hflip->h = 14;
    vflip->x = (int16_t)(c->x + 86);  vflip->y = (int16_t)(y + 2); vflip->w = 72; vflip->h = 14;
    rot->x   = (int16_t)(c->x + 166); rot->y   = (int16_t)y;       rot->w   = (int16_t)(c->w - 174); rot->h = 16;
}

static void pick_btn_rects(const gfx_rect_t *c, gfx_rect_t *bnew,
                           gfx_rect_t *bedit, gfx_rect_t *bdone)
{
    int by = c->y + c->h - 22;
    bnew->x = (int16_t)(c->x + 8);  bnew->y = (int16_t)by; bnew->w = 68; bnew->h = 18;
    bedit->x = (int16_t)(c->x + 82); bedit->y = (int16_t)by; bedit->w = 68; bedit->h = 18;
    bdone->w = 64; bdone->h = 18;
    bdone->x = (int16_t)(c->x + c->w - 8 - bdone->w);
    bdone->y = (int16_t)by;
}

static void pick_draw(int win, const pick_state_t *ps)
{
    static const char *const rot_labs[4] = {
        "Rot: 0", "Rot: 90", "Rot: 180", "Rot: 270"
    };
    gfx_rect_t c, bnew, bedit, bdone, sr, hf, vf, rot_r;
    ui_checkbox_t cb;
    int total = GFX_PAT_COUNT + ps->ncpats;
    int i;

    if (ui_win_begin_draw(win) != 0)
        return;
    if (ui_win_content(win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        gfx_fill_rect(&c, GFX_PAT_WHITE);
        for (i = 0; i < total && i < 25; i++) {
            char ref[CRISP_PAT_REF_MAX];
            int sel;
            gfx_rect_t inner;
            pick_ref_at(ps, i, ref, sizeof(ref));
            sel = (strcmp(ps->base_ref, ref) == 0);
            pick_swatch_rect(&c, i, &sr);
            inner = gfx_rect_inset(&sr, sel ? 2 : 1, sel ? 2 : 1);
            gfx_fill_rect(&sr, GFX_PAT_WHITE);
            if (sel && (ps->xf.hflip || ps->xf.vflip || (ps->xf.rot & 3) != 0)) {
                uint16_t bid = GFX_PAT_LTGRAY;
                crisp_pat_t xcp;
                if (crisp_pat_load_ref(ps->cur_ref, &bid, &xcp))
                    gfx_fill_pattern(&inner, &xcp.pat);
                else
                    gfx_fill_rect(&inner, bid);
            } else if (i < GFX_PAT_COUNT) {
                gfx_fill_rect(&inner, (uint32_t)i);
            } else {
                gfx_fill_pattern(&inner, &ps->cpats[i - GFX_PAT_COUNT].pat);
            }
            gfx_frame_rect(&sr);
            if (sel) {
                gfx_rect_t f2 = gfx_rect_inset(&sr, 1, 1);
                gfx_frame_rect(&f2);
            }
        }

        /* Transform controls: H Flip, V Flip, Rotation */
        pick_xform_rects(&c, &hf, &vf, &rot_r);
        gfx_hline(c.x + 8, hf.y - 6, c.w - 16);
        memset(&cb, 0, sizeof(cb));
        cb.label = "H Flip";
        cb.checked = ps->xf.hflip ? 1 : 0;
        {
            gfx_rect_t cbr = { hf.x, hf.y, 12, 12 };
            ui_w_checkbox_draw(&cbr, &cb);
        }
        cb.label = "V Flip";
        cb.checked = ps->xf.vflip ? 1 : 0;
        {
            gfx_rect_t cbr = { vf.x, vf.y, 12, 12 };
            ui_w_checkbox_draw(&cbr, &cb);
        }
        ui_draw_button(&rot_r, rot_labs[ps->xf.rot & 3], 0);

        pick_btn_rects(&c, &bnew, &bedit, &bdone);
        gfx_hline(c.x + 8, bdone.y - 6, c.w - 16);
        ui_draw_button(&bnew, "New...", 0);
        ui_draw_button(&bedit, "Edit...", 0);
        ui_draw_button(&bdone, "Done", UI_BUTTON_DEFAULT);
    } while (ui_win_more_draw(win));
    ui_win_end_draw();
}

static int         g_pick_win;
static const pick_state_t *g_pick_ps;

static void pick_redraw_for_child(void)
{
    if (g_pick_win > 0 && g_pick_ps)
        pick_draw(g_pick_win, g_pick_ps);
}

int settings_pat_picker_run(const char *title, char *cur_ref, size_t cap,
                            pat_pick_cb_t on_pick, void *ctx)
{
    pick_state_t ps;
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa, c, bnew, bedit, bdone, sr, hf, vf, rot_r;
    int win;
    int changed = 0;

    memset(&ps, 0, sizeof(ps));
    if (cur_ref && cur_ref[0])
        crisp_pat_parse_ref(cur_ref, ps.base_ref, sizeof(ps.base_ref), &ps.xf);
    else
        strcpy(ps.base_ref, "3");
    pick_sync_ref(&ps);
    pick_reload(&ps);

    ui_get_work_area(&wa);
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_MODAL;
    d.w = 292;
    d.h = 266;
    d.x = (int16_t)(wa.x + (wa.w - d.w) / 2);
    d.y = (int16_t)(wa.y + (wa.h - d.h) / 3);
    d.title = title ? title : "Patterns";
    win = ui_win_create(&d);
    if (win < 0)
        return 0;
    g_pick_win = win;
    g_pick_ps = &ps;
    g_ed_parent_redraw = pick_redraw_for_child;

    for (;;) {
        if (ui_wait_event_for(win, &ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)win)
            break;
        if (ev.type == UI_EV_REDRAW) {
            settings_redraw_parent();
            pick_draw(win, &ps);
            continue;
        }
        if (ev.win != (uint16_t)win)
            continue;
        if (ev.type == UI_EV_KEY && (ev.key == UI_KEY_ESC || ev.key == UI_KEY_ENTER))
            break;
        if (ev.type != UI_EV_MOUSE_UP)
            continue;
        if (ui_win_content(win, &c) != 0)
            continue;

        pick_btn_rects(&c, &bnew, &bedit, &bdone);
        if (gfx_rect_contains(&bdone, ev.x, ev.y))
            break;
        pick_xform_rects(&c, &hf, &vf, &rot_r);
        if (gfx_rect_contains(&hf, ev.x, ev.y)) {
            ps.xf.hflip = ps.xf.hflip ? 0 : 1;
            pick_sync_ref(&ps);
            changed = 1;
            if (on_pick)
                on_pick(ps.cur_ref, ctx);
            ui_win_invalidate(win, 0);
            continue;
        }
        if (gfx_rect_contains(&vf, ev.x, ev.y)) {
            ps.xf.vflip = ps.xf.vflip ? 0 : 1;
            pick_sync_ref(&ps);
            changed = 1;
            if (on_pick)
                on_pick(ps.cur_ref, ctx);
            ui_win_invalidate(win, 0);
            continue;
        }
        if (gfx_rect_contains(&rot_r, ev.x, ev.y)) {
            static const char *const rot_opts[4] = {
                "0 degrees", "90 degrees", "180 degrees", "270 degrees"
            };
            gfx_rect_t anchor;
            ui_win_desc_t wd;
            gfx_rect_t content;
            int pick;
            int dx, dy;

            memset(&anchor, 0, sizeof(anchor));
            if (ui_win_get(win, &wd) == 0 && ui_win_content(win, &content) == 0) {
                dx = (wd.w - content.w) / 2;
                dy = wd.h - content.h - dx;
                if (dy < 0)
                    dy = 0;
                anchor.x = (int16_t)(wd.x + dx + rot_r.x);
                anchor.y = (int16_t)(wd.y + dy + rot_r.y);
                anchor.w = rot_r.w;
                anchor.h = rot_r.h;
            }
            pick = ui_choice_picker("Rotation", rot_opts, 4, ps.xf.rot & 3,
                                    anchor.w > 0 ? &anchor : 0);
            if (pick >= 0 && pick < 4 && pick != (ps.xf.rot & 3)) {
                ps.xf.rot = (uint8_t)pick;
                pick_sync_ref(&ps);
                changed = 1;
                if (on_pick)
                    on_pick(ps.cur_ref, ctx);
            }
            ui_win_raise(win);
            ui_win_invalidate(win, 0);
            continue;
        }
        if (gfx_rect_contains(&bnew, ev.x, ev.y)) {
            char saved_ref[CRISP_PAT_REF_MAX];
            if (settings_pat_editor_run(0, saved_ref, sizeof(saved_ref))) {
                pick_reload(&ps);
                strncpy(ps.base_ref, saved_ref, sizeof(ps.base_ref) - 1);
                ps.base_ref[sizeof(ps.base_ref) - 1] = '\0';
                memset(&ps.xf, 0, sizeof(ps.xf));
                pick_sync_ref(&ps);
                changed = 1;
                if (on_pick)
                    on_pick(ps.cur_ref, ctx);
            }
            ui_win_invalidate(win, 0);
            continue;
        }
        if (gfx_rect_contains(&bedit, ev.x, ev.y)) {
            char saved_ref[CRISP_PAT_REF_MAX];
            if (settings_pat_editor_run(ps.cur_ref, saved_ref, sizeof(saved_ref))) {
                pick_reload(&ps);
                strncpy(ps.base_ref, saved_ref, sizeof(ps.base_ref) - 1);
                ps.base_ref[sizeof(ps.base_ref) - 1] = '\0';
                memset(&ps.xf, 0, sizeof(ps.xf));
                pick_sync_ref(&ps);
                changed = 1;
                if (on_pick)
                    on_pick(ps.cur_ref, ctx);
            }
            ui_win_invalidate(win, 0);
            continue;
        }
        {
            int total = GFX_PAT_COUNT + ps.ncpats;
            int i;
            for (i = 0; i < total && i < 25; i++) {
                pick_swatch_rect(&c, i, &sr);
                if (gfx_rect_contains(&sr, ev.x, ev.y)) {
                    char ref[CRISP_PAT_REF_MAX];
                    pick_ref_at(&ps, i, ref, sizeof(ref));
                    if (strcmp(ps.base_ref, ref) != 0) {
                        strncpy(ps.base_ref, ref, sizeof(ps.base_ref) - 1);
                        ps.base_ref[sizeof(ps.base_ref) - 1] = '\0';
                        pick_sync_ref(&ps);
                        changed = 1;
                        if (on_pick)
                            on_pick(ps.cur_ref, ctx);
                        ui_win_invalidate(win, 0);
                    }
                    break;
                }
            }
        }
    }

    g_ed_parent_redraw = 0;
    g_pick_win = 0;
    g_pick_ps = 0;
    ui_win_destroy(win);
    if (changed && cur_ref && cap > 0) {
        strncpy(cur_ref, ps.cur_ref, cap - 1);
        cur_ref[cap - 1] = '\0';
    }
    return changed;
}
