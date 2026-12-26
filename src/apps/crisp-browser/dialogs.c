/*
 * the crisp browser — picture windows, native download/session dialogs,
 * and native UI_WIN_SETTINGS window.
 */
#include "browser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* ---- Picture windows ---- */

enum {
    PIC_CMD_SAVE = 500,
    PIC_CMD_CLOSE = 501
};

static const ui_menu_item_t g_pic_file_items[] = {
    { PIC_CMD_SAVE,  0, "Save MacPaint", 's', UI_MOD_CMD, 0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { PIC_CMD_CLOSE, 0, "Close", 'w', UI_MOD_CMD, 0, 0 }
};

static const ui_menu_t g_pic_menus[] = {
    { "File", g_pic_file_items, 3 }
};

static void pic_draw(int idx)
{
    const struct pic *p = &g_br.pics[idx];
    gfx_rect_t c;
    gfx_bitblt_req_t req;

    if (p->win <= 0 || !p->bits)
        return;
    if (ui_win_content(p->win, &c) != 0)
        return;

    ui_frame_begin();
    if (ui_win_begin_draw(p->win) == 0) {
        do {
            gfx_rect_t full = { 0, 0, c.w, c.h };
            gfx_fill_rect(&full, GFX_PAT_WHITE);
            req.src = p->bits;
            req.src_stride = (uint16_t)(((p->w + 15) / 16) * 2);
            req.sx = 0;
            req.sy = 0;
            req.dx = 0;
            req.dy = 0;
            req.w = (int16_t)(p->w < c.w ? p->w : c.w);
            req.h = (int16_t)(p->h < c.h ? p->h : c.h);
            req.mode = GFX_BLIT_COPY;
            gfx_bitblt(&req);
        } while (ui_win_more_draw(p->win) > 0);
        ui_win_end_draw();
    }
    ui_frame_end();
}

static void pic_close_idx(int idx)
{
    if (idx < 0 || idx >= PIC_MAX)
        return;
    if (g_br.pics[idx].win > 0) {
        ui_win_destroy(g_br.pics[idx].win);
        g_br.pics[idx].win = 0;
    }
    img_free(&g_br.pics[idx]);
}

void pic_close_all(void)
{
    int i;
    for (i = 0; i < PIC_MAX; i++)
        pic_close_idx(i);
}

void pic_open_data(const unsigned char *data, int len, const char *title)
{
    gfx_rect_t wa;
    ui_win_desc_t wd;
    struct pic p;
    char err[96];
    int slot = -1, i;
    int max_w, max_h, ww, wh;

    memset(&p, 0, sizeof(p));
    ui_get_work_area(&wa);
    max_w = wa.w - 40;
    max_h = wa.h - 60;
    if (max_w < 120) max_w = 120;
    if (max_h < 100) max_h = 100;

    if (img_decode(data, len, max_w, max_h, &p, err, sizeof(err)) != 0) {
        browser_set_status(err);
        crisp_beep();
        return;
    }

    for (i = 0; i < PIC_MAX; i++) {
        if (g_br.pics[i].win <= 0) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        pic_close_idx(0);
        slot = 0;
    }

    snprintf(p.title, sizeof(p.title), "%s", (title && title[0]) ? title : "Picture");
    ww = p.w + 8;
    wh = p.h + 26;
    if (ww < 120) ww = 120;
    if (wh < 80) wh = 80;
    if (ww > wa.w - 16) ww = wa.w - 16;
    if (wh > wa.h - 16) wh = wa.h - 16;

    memset(&wd, 0, sizeof(wd));
    wd.x = (int16_t)(wa.x + 24 + slot * 18);
    wd.y = (int16_t)(wa.y + 24 + slot * 18);
    wd.w = (int16_t)ww;
    wd.h = (int16_t)wh;
    wd.title = p.title;
    wd.type = UI_WIN_DOCUMENT;
    wd.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_CLOSE_BTN |
               UI_WF_MOVABLE | UI_WF_BORDER | UI_WF_SHADOW | UI_WF_NO_MARGIN;

    p.win = ui_win_create(&wd);
    if (p.win <= 0) {
        img_free(&p);
        browser_set_status("Could not open picture window.");
        return;
    }
    ui_win_set_menu(p.win, g_pic_menus, 1, 0);
    g_br.pics[slot] = p;
    pic_draw(slot);
}

void pic_open_url(const char *url)
{
    unsigned char *body = NULL;
    int blen = 0;
    struct http_info info;
    char err[128];
    char fetch[ADDR_MAX];
    char fname[96];

    if (!url || !url[0])
        return;
    if (strncasecmp(url, "https://", 8) == 0 && g_br.prefs.https_frogfind)
        frog_url(fetch, sizeof(fetch), 1, url);
    else
        snprintf(fetch, sizeof(fetch), "%s", url);

    ui_busy_begin("Loading picture...", UI_BUSY_CURSOR_ONLY);
    browser_set_status("Loading picture...");
    if (url_get(fetch, &body, &blen, &info, err, sizeof(err), NULL, NULL, &g_br.stop_flag) != HTTP_OK) {
        ui_busy_end();
        browser_set_status(err);
        return;
    }
    ui_busy_end();

    http_url_filename(url, fname, sizeof(fname));
    pic_open_data(body, blen, fname);
    free(body);
    browser_set_status(g_br.cur_url);
}

int pic_handle_event(const ui_event_t *ev)
{
    int i;
    for (i = 0; i < PIC_MAX; i++) {
        if (g_br.pics[i].win <= 0 || ev->win != g_br.pics[i].win)
            continue;
        if (ev->type == UI_EV_REDRAW || ev->type == UI_EV_RESIZE) {
            pic_draw(i);
            return 1;
        }
        if (ev->type == UI_EV_CLOSE) {
            pic_close_idx(i);
            return 1;
        }
        if (ev->type == UI_EV_MENU) {
            if (ev->key == PIC_CMD_CLOSE) {
                pic_close_idx(i);
                return 1;
            }
            if (ev->key == PIC_CMD_SAVE) {
                char dir[128], path[256], msg[160];
                browser_downloads_dir(dir, sizeof(dir));
                snprintf(path, sizeof(path), "Picture%d.pntg", i + 1);
                if (ui_save_file_in_dir("Save MacPaint", dir, ".pntg", path, sizeof(path)) == 0) {
                    if (img_save_pntg(&g_br.pics[i], path) == 0)
                        snprintf(msg, sizeof(msg), "Saved %s", path);
                    else
                        snprintf(msg, sizeof(msg), "Failed saving %s", path);
                    browser_set_status(msg);
                }
                return 1;
            }
        }
        return 1;
    }
    return 0;
}

/* ---- Native download save dialog ---- */

void download_save(const unsigned char *data, int len, const char *filename, const char *mime)
{
    char dir[128];
    char path[256];
    char msg[160];
    FILE *fp;
    (void)mime;

    if (!data || len <= 0)
        return;
    browser_downloads_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s", (filename && filename[0]) ? filename : "download.bin");
    if (ui_save_file_in_dir("Save Download", dir, "", path, sizeof(path)) != 0)
        return;

    fp = fopen(path, "wb");
    if (!fp) {
        ui_alert(BROWSER_TITLE, "Could not write download file.");
        return;
    }
    fwrite(data, 1, (size_t)len, fp);
    fclose(fp);
    snprintf(msg, sizeof(msg), "Saved %s (%d KB)", path, (len + 1023) / 1024);
    browser_set_status(msg);
}

/* ---- Native Save Session dialog ---- */

void session_save_dialog(void)
{
    char name[48];
    struct saved_session s;
    int i;

    snprintf(name, sizeof(name), "Session %d", g_br.sess.n + 1);
    if (ui_prompt("Save Session", "Session name:", name, sizeof(name)) != 0 || !name[0])
        return;

    memset(&s, 0, sizeof(s));
    snprintf(s.name, sizeof(s.name), "%s", name);
    s.save_all = g_br.prefs.session_save_all;
    s.active = g_br.cur_tab;
    s.ntabs = g_br.ntabs;
    for (i = 0; i < g_br.ntabs && i < SURF_TAB_MAX; i++) {
        snprintf(s.tab[i].url, sizeof(s.tab[0].url), "%s", g_br.tabs[i].url);
        snprintf(s.tab[i].title, sizeof(s.tab[0].title), "%s", g_br.tabs[i].title);
        s.tab[i].top_line = g_br.tabs[i].top_line;
        if (s.save_all)
            cache_stage_commit(&g_br.cache, i, s.name);
    }

    if (sessions_save(&g_br.sess, &s) == 0) {
        char msg[96];
        snprintf(msg, sizeof(msg), "Saved session \"%s\".", s.name);
        browser_set_status(msg);
        browser_rebuild_sidebar();
        render_draw_sidebar();
    } else {
        ui_alert(BROWSER_TITLE, "Could not save session.");
    }
}

/* ---- Native UI_WIN_SETTINGS window ---- */

static const ui_sidebar_item_t g_st_items[] = {
    { "Startup",  0, 0 },
    { "Browsing", 0, 0 },
    { "Images",   0, 0 },
    { "Sessions", 0, 0 }
};

static const int g_sc_opts[4] = { 4, 6, 8, 12 };
static const int g_mh_opts[3] = { 160, 260, 360 };

static void st_rects(gfx_rect_t *sb_r, gfx_rect_t *pane_r,
                     gfx_rect_t *cancel_r, gfx_rect_t *save_r)
{
    gfx_rect_t c, rem, foot;
    ui_win_content(g_br.swin, &c);
    rem.x = 0; rem.y = 0; rem.w = c.w; rem.h = c.h;
    foot = gfx_rect_split_bottom(&rem, 30, 0);
    *sb_r = gfx_rect_split_left(&rem, 88, 0);
    *pane_r = gfx_rect_inset(&rem, 8, 6);

    save_r->w = 64; save_r->h = 20;
    save_r->x = (int16_t)(foot.x + foot.w - 72);
    save_r->y = (int16_t)(foot.y + 5);
    cancel_r->w = 64; cancel_r->h = 20;
    cancel_r->x = (int16_t)(save_r->x - 72);
    cancel_r->y = save_r->y;
}

static void st_draw_cb(int x, int y, int w, const char *label, int checked)
{
    gfx_rect_t r = { (int16_t)x, (int16_t)y, (int16_t)w, 16 };
    ui_checkbox_t cb;
    memset(&cb, 0, sizeof(cb));
    cb.label = label;
    cb.checked = checked ? 1 : 0;
    ui_w_checkbox_draw(&r, &cb);
}

static void st_draw(void)
{
    gfx_rect_t c, sb_r, pane_r, cancel_r, save_r;
    ui_button_t bt;
    int x, y;

    if (g_br.swin <= 0)
        return;
    ui_win_content(g_br.swin, &c);
    st_rects(&sb_r, &pane_r, &cancel_r, &save_r);

    ui_frame_begin();
    if (ui_win_begin_draw(g_br.swin) == 0) {
        do {
            gfx_rect_t full = { 0, 0, c.w, c.h };
            gfx_fill_rect(&full, GFX_PAT_WHITE);
            ui_w_sidebar_draw(&sb_r, &g_br.st_sb);
            gfx_hline(0, c.h - 30, c.w);

            x = pane_r.x;
            y = pane_r.y;
            if (g_br.st_page == 0) {
                gfx_draw_bold(x, y, "Startup & Window");
                y += 18;
                st_draw_cb(x, y, pane_r.w, "Restore open tabs on launch", g_br.st_draft.restore_tabs);
                y += 20;
                st_draw_cb(x, y, pane_r.w, "Remember window size & position", g_br.st_draft.remember_win);
                y += 20;
                st_draw_cb(x, y, pane_r.w, "Remember sidebar state", g_br.st_draft.remember_sb);
                y += 24;
                {
                    gfx_rect_t br = { (int16_t)x, (int16_t)y, 130, 20 };
                    ui_draw_button(&br, "Reset Home Page", 0);
                }
            } else if (g_br.st_page == 1) {
                int i;
                gfx_draw_bold(x, y, "Browsing & Rendering");
                y += 18;
                st_draw_cb(x, y, pane_r.w, "Route https:// through FrogFind", g_br.st_draft.https_frogfind);
                y += 20;
                st_draw_cb(x, y, pane_r.w, "Underline links", g_br.st_draft.underline_links);
                y += 20;
                st_draw_cb(x, y, pane_r.w, "Open new tabs in background", g_br.st_draft.open_tabs_bg);
                y += 20;
                st_draw_cb(x, y, pane_r.w, "Simple fast mono rendering", g_br.st_draft.simple_render);
                y += 20;
                st_draw_cb(x, y, pane_r.w, "Show web page alt-text on hover", g_br.st_show_alt_text);
                y += 24;
                gfx_draw_bold(x, y, "Scroll lines per step:");
                y += 16;
                for (i = 0; i < 4; i++) {
                    char lab[8];
                    gfx_rect_t rr = { (int16_t)(x + i * 52), (int16_t)y, 48, 16 };
                    ui_radio_t rb;
                    snprintf(lab, sizeof(lab), "%d", g_sc_opts[i]);
                    memset(&rb, 0, sizeof(rb));
                    rb.label = lab;
                    rb.value = (int16_t)g_sc_opts[i];
                    ui_w_radio_draw(&rr, &rb, (int16_t)g_br.st_draft.scroll_lines);
                }
            } else if (g_br.st_page == 2) {
                int i;
                gfx_draw_bold(x, y, "Inline Images");
                y += 18;
                st_draw_cb(x, y, pane_r.w, "Auto-load inline images", g_br.st_draft.inline_imgs);
                y += 20;
                st_draw_cb(x, y, pane_r.w, "Show framed image placeholders", g_br.st_draft.img_placeholders);
                y += 24;
                gfx_draw_bold(x, y, "Max inline image height:");
                y += 16;
                for (i = 0; i < 3; i++) {
                    char lab[16];
                    gfx_rect_t rr = { (int16_t)(x + i * 74), (int16_t)y, 70, 16 };
                    ui_radio_t rb;
                    snprintf(lab, sizeof(lab), "%d px", g_mh_opts[i]);
                    memset(&rb, 0, sizeof(rb));
                    rb.label = lab;
                    rb.value = (int16_t)g_mh_opts[i];
                    ui_w_radio_draw(&rr, &rb, (int16_t)g_br.st_draft.img_max_h);
                }
            } else {
                gfx_draw_bold(x, y, "Sessions & Saved Data");
                y += 18;
                st_draw_cb(x, y, pane_r.w, "Save open tabs offline on quit", g_br.st_draft.save_tabs_on_quit);
                y += 20;
                st_draw_cb(x, y, pane_r.w, "Save all pages when saving session", g_br.st_draft.session_save_all);
                y += 20;
                st_draw_cb(x, y, pane_r.w, "Ask before restoring multiple tabs", g_br.st_draft.prompt_restore_tabs);
                y += 24;
                {
                    gfx_rect_t b1 = { (int16_t)x, (int16_t)y, 118, 20 };
                    gfx_rect_t b2 = { (int16_t)(x + 124), (int16_t)y, 118, 20 };
                    ui_draw_button(&b1, "Clear Bookmarks", 0);
                    ui_draw_button(&b2, "Clear Saved Sites", 0);
                }
            }

            if (g_br.st_msg[0])
                gfx_draw_text_ex(pane_r.x, pane_r.y + pane_r.h - 14,
                                 g_br.st_msg, -1, UI_FONT_BODY, GFX_TEXT_NORMAL);

            memset(&bt, 0, sizeof(bt));
            bt.label = "Cancel";
            ui_w_button_draw(&cancel_r, &bt);
            bt.label = "Save";
            bt.flags = UI_W_DEFAULT;
            ui_w_button_draw(&save_r, &bt);
        } while (ui_win_more_draw(g_br.swin) > 0);
        ui_win_end_draw();
    }
    ui_frame_end();
}

void settings_open(void)
{
    gfx_rect_t wa;
    ui_win_desc_t wd;

    if (g_br.swin > 0) {
        ui_win_raise(g_br.swin);
        return;
    }

    g_br.st_draft = g_br.prefs;
    g_br.st_show_alt_text = g_br.show_alt_text;
    g_br.st_page = 0;
    g_br.st_msg[0] = '\0';
    memset(&g_br.st_sb, 0, sizeof(g_br.st_sb));
    g_br.st_sb.items = g_st_items;
    g_br.st_sb.count = 4;
    g_br.st_sb.selected = 0;
    g_br.st_sb.width = 88;

    ui_get_work_area(&wa);
    memset(&wd, 0, sizeof(wd));
    wd.w = 360;
    wd.h = 248;
    wd.x = (int16_t)(wa.x + (wa.w - wd.w) / 2);
    wd.y = (int16_t)(wa.y + (wa.h - wd.h) / 2);
    wd.title = "the crisp browser settings";
    wd.type = UI_WIN_SETTINGS;
    wd.parent = (uint16_t)g_br.win;
    wd.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_CLOSE_BTN |
               UI_WF_MOVABLE | UI_WF_BORDER | UI_WF_SHADOW | UI_WF_NO_MARGIN;

    g_br.swin = ui_win_create(&wd);
    if (g_br.swin > 0)
        st_draw();
}

void settings_close(void)
{
    if (g_br.swin > 0) {
        ui_win_destroy(g_br.swin);
        g_br.swin = 0;
    }
}

int settings_handle_event(const ui_event_t *ev)
{
    gfx_rect_t sb_r, pane_r, cancel_r, save_r;

    if (g_br.swin <= 0 || ev->win != g_br.swin)
        return 0;

    if (ev->type == UI_EV_CLOSE) {
        settings_close();
        return 1;
    }
    if (ev->type == UI_EV_REDRAW || ev->type == UI_EV_RESIZE) {
        st_draw();
        return 1;
    }
    if (ev->type == UI_EV_KEY && ev->key == UI_KEY_ESC) {
        settings_close();
        return 1;
    }

    st_rects(&sb_r, &pane_r, &cancel_r, &save_r);

    if (ui_w_sidebar_event(&sb_r, &g_br.st_sb, ev) > 0) {
        g_br.st_page = g_br.st_sb.selected;
        g_br.st_msg[0] = '\0';
        st_draw();
        return 1;
    }

    if (ev->type == UI_EV_MOUSE_DOWN) {
        int x = pane_r.x;
        int y = pane_r.y + 18;

        if (gfx_rect_contains(&cancel_r, ev->x, ev->y)) {
            settings_close();
            return 1;
        }
        if (gfx_rect_contains(&save_r, ev->x, ev->y)) {
            g_br.prefs = g_br.st_draft;
            g_br.show_alt_text = g_br.st_show_alt_text ? 1 : 0;
            if (!g_br.show_alt_text)
                ui_tooltip_hide(&g_br.tip);
            prefs_save(&g_br.prefs);
            settings_close();
            render_draw_all();
            return 1;
        }

        if (g_br.st_page == 0) {
            if (ev->x >= x && ev->y >= y && ev->y < y + 18)
                g_br.st_draft.restore_tabs = !g_br.st_draft.restore_tabs;
            else if (ev->x >= x && ev->y >= y + 20 && ev->y < y + 38)
                g_br.st_draft.remember_win = !g_br.st_draft.remember_win;
            else if (ev->x >= x && ev->y >= y + 40 && ev->y < y + 58)
                g_br.st_draft.remember_sb = !g_br.st_draft.remember_sb;
            else if (ev->x >= x && ev->x < x + 130 && ev->y >= y + 64 && ev->y < y + 86) {
                char hdir[160];
                browser_home_dir(hdir, sizeof(hdir));
                home_bundle_extract(hdir, 1);
                snprintf(g_br.st_msg, sizeof(g_br.st_msg), "Home page restored.");
            }
            st_draw();
            return 1;
        } else if (g_br.st_page == 1) {
            int i;
            if (ev->x >= x && ev->y >= y && ev->y < y + 18)
                g_br.st_draft.https_frogfind = !g_br.st_draft.https_frogfind;
            else if (ev->x >= x && ev->y >= y + 20 && ev->y < y + 38)
                g_br.st_draft.underline_links = !g_br.st_draft.underline_links;
            else if (ev->x >= x && ev->y >= y + 40 && ev->y < y + 58)
                g_br.st_draft.open_tabs_bg = !g_br.st_draft.open_tabs_bg;
            else if (ev->x >= x && ev->y >= y + 60 && ev->y < y + 78)
                g_br.st_draft.simple_render = !g_br.st_draft.simple_render;
            else if (ev->x >= x && ev->y >= y + 80 && ev->y < y + 98)
                g_br.st_show_alt_text = !g_br.st_show_alt_text;
            else if (ev->y >= y + 120 && ev->y < y + 138) {
                for (i = 0; i < 4; i++) {
                    if (ev->x >= x + i * 52 && ev->x < x + i * 52 + 48)
                        g_br.st_draft.scroll_lines = g_sc_opts[i];
                }
            }
            st_draw();
            return 1;
        } else if (g_br.st_page == 2) {
            int i;
            if (ev->x >= x && ev->y >= y && ev->y < y + 18)
                g_br.st_draft.inline_imgs = !g_br.st_draft.inline_imgs;
            else if (ev->x >= x && ev->y >= y + 20 && ev->y < y + 38)
                g_br.st_draft.img_placeholders = !g_br.st_draft.img_placeholders;
            else if (ev->y >= y + 60 && ev->y < y + 78) {
                for (i = 0; i < 3; i++) {
                    if (ev->x >= x + i * 74 && ev->x < x + i * 74 + 70)
                        g_br.st_draft.img_max_h = g_mh_opts[i];
                }
            }
            st_draw();
            return 1;
        } else {
            if (ev->x >= x && ev->y >= y && ev->y < y + 18)
                g_br.st_draft.save_tabs_on_quit = !g_br.st_draft.save_tabs_on_quit;
            else if (ev->x >= x && ev->y >= y + 20 && ev->y < y + 38)
                g_br.st_draft.session_save_all = !g_br.st_draft.session_save_all;
            else if (ev->x >= x && ev->y >= y + 40 && ev->y < y + 58)
                g_br.st_draft.prompt_restore_tabs = !g_br.st_draft.prompt_restore_tabs;
            else if (ev->x >= x && ev->x < x + 118 && ev->y >= y + 64 && ev->y < y + 86) {
                g_br.bms.n = 0;
                bm_save(&g_br.bms);
                browser_rebuild_sidebar();
                render_draw_sidebar();
                snprintf(g_br.st_msg, sizeof(g_br.st_msg), "Bookmarks cleared.");
            } else if (ev->x >= x + 124 && ev->x < x + 242 && ev->y >= y + 64 && ev->y < y + 86) {
                cache_clear(&g_br.cache);
                browser_rebuild_sidebar();
                render_draw_sidebar();
                snprintf(g_br.st_msg, sizeof(g_br.st_msg), "Saved sites cleared.");
            }
            st_draw();
            return 1;
        }
    }

    return 1;
}
