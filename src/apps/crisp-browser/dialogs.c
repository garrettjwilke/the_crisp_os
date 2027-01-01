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
    if (strncasecmp(url, "https://", 8) == 0) {
        if (browser_is_crisp_proxy())
            snprintf(fetch, sizeof(fetch), "%s", url);
        else if (browser_is_protoweb())
            snprintf(fetch, sizeof(fetch), "http://%s", url + 8);
        else if (g_br.prefs.https_frogfind)
            frog_url(fetch, sizeof(fetch), 1, url);
        else
            snprintf(fetch, sizeof(fetch), "%s", url);
    } else {
        snprintf(fetch, sizeof(fetch), "%s", url);
    }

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

    snprintf(name, sizeof(name), "Session %d", g_br.sess->n + 1);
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
            cache_stage_commit(g_br.cache, i, s.name);
    }

    if (sessions_save(g_br.sess, &s) == 0) {
        char msg[96];
        snprintf(msg, sizeof(msg), "Saved session \"%s\".", s.name);
        browser_set_status(msg);
        browser_rebuild_sidebar();
        render_draw_sidebar();
    } else {
        ui_alert(BROWSER_TITLE, "Could not save session.");
    }
}

/* ---- Shared Multi-Page Settings Window (ui_settings_run) ---- */

enum {
    ST_ACT_CLEAR_BM = 1,
    ST_ACT_CLEAR_SAVED,
    ST_ACT_FIND_LOCAL_PROXY
};

static const int g_sc_opts[5] = { 1, 2, 4, 6, 8 };
static const int g_mh_opts[3] = { 160, 260, 360 };
static int g_st_scroll_idx;
static int g_st_maxh_idx;

/* Dynamic Proxy settings state */
static int g_st_proxy_kind;     /* 0=Direct, 1=Crisp Proxy, 2=Protoweb, 3=Custom */
static int g_st_proto_srv;      /* 0=Dallas T1, 1=Raleigh T1 */
static char g_st_crisp_port[8];
static char g_st_custom_port[8];
static char g_st_local_info[96];

static ui_setting_item_t g_st_proxy_items[10];
static ui_setting_page_t g_st_pages[5];

static const char *const g_proxy_kind_opts[] = {
    "Direct (No Proxy)",
    "Crisp Proxy",
    "Protoweb",
    "Custom HTTP Proxy"
};

static const char *const g_crisp_loc_opts[] = {
    "Server",
    "Local (Auto-find)"
};

static const char *const g_proto_srv_opts[] = {
    "Dallas T1 (wayback.protoweb.org)",
    "Raleigh T1 (wayback2.protoweb.org)"
};

static void st_refresh_local_info(void)
{
    if (g_br.crisp_proxy_local_host[0] && g_br.crisp_proxy_local_port > 0)
        snprintf(g_st_local_info, sizeof(g_st_local_info), "%s:%d",
                 g_br.crisp_proxy_local_host, g_br.crisp_proxy_local_port);
    else
        snprintf(g_st_local_info, sizeof(g_st_local_info), "Not found on LAN (127.0.0.1:8088)");
}

static void st_rebuild_proxy_page(void)
{
    int n = 0;

    g_st_proxy_items[n++] = (ui_setting_item_t){
        UI_SET_HEADER, 0, 0, "Proxy", 0, 0, 0, 0, 0
    };
    g_st_proxy_items[n++] = (ui_setting_item_t){
        UI_SET_RADIO, 4, 0, 0, &g_st_proxy_kind, g_proxy_kind_opts, 0, 0, 0
    };

    if (g_st_proxy_kind == 1) {
        /* Crisp Proxy */
        g_st_proxy_items[n++] = (ui_setting_item_t){
            UI_SET_RADIO, 2, 0, "Crisp Proxy mode:", &g_br.crisp_proxy_local,
            g_crisp_loc_opts, 0, 0, 0
        };
        if (g_br.crisp_proxy_local) {
            st_refresh_local_info();
            g_st_proxy_items[n++] = (ui_setting_item_t){
                UI_SET_INFO, 0, 0, "Detected:", 0, 0, g_st_local_info, 0, 0
            };
            g_st_proxy_items[n++] = (ui_setting_item_t){
                UI_SET_ACTION, 0, ST_ACT_FIND_LOCAL_PROXY, "Find Local Proxy", 0, 0, 0, 0, 0
            };
        } else {
            g_st_proxy_items[n++] = (ui_setting_item_t){
                UI_SET_TEXT, 0, 0, "Address:", 0, 0, g_br.crisp_proxy_host,
                (int)sizeof(g_br.crisp_proxy_host), 0
            };
            g_st_proxy_items[n++] = (ui_setting_item_t){
                UI_SET_TEXT, 0, 0, "Port:", 0, 0, g_st_crisp_port,
                (int)sizeof(g_st_crisp_port), 0
            };
            g_st_proxy_items[n++] = (ui_setting_item_t){
                UI_SET_TEXT, 0, 0, "Key:", 0, 0, g_br.crisp_proxy_key,
                (int)sizeof(g_br.crisp_proxy_key), 0
            };
        }
    } else if (g_st_proxy_kind == 2) {
        /* Protoweb */
        g_st_proxy_items[n++] = (ui_setting_item_t){
            UI_SET_RADIO, 2, 0, "Protoweb server:", &g_st_proto_srv,
            g_proto_srv_opts, 0, 0, 0
        };
    } else if (g_st_proxy_kind == 3) {
        /* Custom HTTP Proxy */
        g_st_proxy_items[n++] = (ui_setting_item_t){
            UI_SET_TEXT, 0, 0, "Host:", 0, 0, g_br.proxy_host,
            (int)sizeof(g_br.proxy_host), 0
        };
        g_st_proxy_items[n++] = (ui_setting_item_t){
            UI_SET_TEXT, 0, 0, "Port:", 0, 0, g_st_custom_port,
            (int)sizeof(g_st_custom_port), 0
        };
    }

    if (g_st_proxy_kind != 0) {
        g_st_proxy_items[n++] = (ui_setting_item_t){
            UI_SET_CHECK, 0, 0, "Bypass proxy for local addresses",
            &g_br.proxy_bypass_local, 0, 0, 0, 0
        };
    }

    g_st_pages[2].items = g_st_proxy_items;
    g_st_pages[2].nitems = n;
}

static void st_sync_proxy_from_ui(void)
{
    int p;
    p = atoi(g_st_crisp_port);
    if (p > 0 && p <= 65535)
        g_br.crisp_proxy_port = p;
    p = atoi(g_st_custom_port);
    if (p > 0 && p <= 65535)
        g_br.proxy_port = p;

    if (g_st_proxy_kind == 0) {
        g_br.proxy_mode = PROXY_NONE;
    } else if (g_st_proxy_kind == 1) {
        g_br.proxy_mode = PROXY_CRISP;
    } else if (g_st_proxy_kind == 2) {
        g_br.proxy_mode = (g_st_proto_srv == 1) ? PROXY_PROTOWEB_US2 : PROXY_PROTOWEB_US1;
        g_br.proxy_last_mode = g_br.proxy_mode;
    } else {
        g_br.proxy_mode = PROXY_CUSTOM;
        g_br.proxy_last_mode = PROXY_CUSTOM;
    }
}

static void st_on_change(void *ctx)
{
    (void)ctx;
    if (g_st_scroll_idx >= 0 && g_st_scroll_idx < 5)
        g_br.prefs.scroll_lines = g_sc_opts[g_st_scroll_idx];
    if (g_st_maxh_idx >= 0 && g_st_maxh_idx < 3)
        g_br.prefs.img_max_h = g_mh_opts[g_st_maxh_idx];

    st_sync_proxy_from_ui();
    browser_apply_proxy();
    st_rebuild_proxy_page();
    if (!g_br.show_alt_text)
        ui_tooltip_hide(&g_br.tip);
    prefs_save(&g_br.prefs);
    render_draw_all();
}

static void st_on_action(uint16_t id, void *ctx)
{
    (void)ctx;
    if (id == ST_ACT_CLEAR_BM) {
        g_br.bms->n = 0;
        bm_save(g_br.bms);
        browser_rebuild_sidebar();
        render_draw_sidebar();
        browser_set_status("Bookmarks cleared.");
    } else if (id == ST_ACT_CLEAR_SAVED) {
        cache_clear(g_br.cache);
        browser_rebuild_sidebar();
        render_draw_sidebar();
        browser_set_status("Saved sites cleared.");
    } else if (id == ST_ACT_FIND_LOCAL_PROXY) {
        g_br.crisp_proxy_local_host[0] = '\0';
        browser_discover_crisp_proxy(g_br.crisp_proxy_local_host,
                                     sizeof(g_br.crisp_proxy_local_host),
                                     &g_br.crisp_proxy_local_port);
        browser_apply_proxy();
        st_rebuild_proxy_page();
        render_draw_all();
    }
}

static void st_redraw_parent(void *ctx)
{
    (void)ctx;
    render_draw_all();
}

void settings_open(void)
{
    static const char *const speed_opts[] = { "1 line", "2 lines", "4 lines", "6 lines", "8 lines" };
    static const char *const maxh_opts[]  = { "160 px", "260 px", "360 px" };
    int i;

    if (g_br.proxy_mode == PROXY_CRISP)
        g_st_proxy_kind = 1;
    else if (g_br.proxy_mode == PROXY_PROTOWEB_US1 || g_br.proxy_mode == PROXY_PROTOWEB_US2)
        g_st_proxy_kind = 2;
    else if (g_br.proxy_mode == PROXY_CUSTOM)
        g_st_proxy_kind = 3;
    else
        g_st_proxy_kind = 0;

    g_st_proto_srv = (g_br.proxy_mode == PROXY_PROTOWEB_US2) ? 1 : 0;
    snprintf(g_st_crisp_port, sizeof(g_st_crisp_port), "%d",
             g_br.crisp_proxy_port > 0 ? g_br.crisp_proxy_port : 8088);
    snprintf(g_st_custom_port, sizeof(g_st_custom_port), "%d",
             g_br.proxy_port > 0 ? g_br.proxy_port : 7851);

    g_st_scroll_idx = 3; /* default 6 lines */
    for (i = 0; i < 5; i++) {
        if (g_sc_opts[i] == g_br.prefs.scroll_lines) {
            g_st_scroll_idx = i;
            break;
        }
    }
    g_st_maxh_idx = 1; /* default 260 px */
    for (i = 0; i < 3; i++) {
        if (g_mh_opts[i] == g_br.prefs.img_max_h) {
            g_st_maxh_idx = i;
            break;
        }
    }

    const ui_setting_item_t startup_items[] = {
        { UI_SET_HEADER, 0, 0, "Startup & Window", 0, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Restore open tabs on launch", &g_br.prefs.restore_tabs, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Remember window size & position", &g_br.prefs.remember_win, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Remember sidebar state", &g_br.prefs.remember_sb, 0, 0, 0, 0 }
    };

    const ui_setting_item_t browse_items[] = {
        { UI_SET_HEADER, 0, 0, "Browsing & Rendering", 0, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Route https:// through FrogFind", &g_br.prefs.https_frogfind, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Underline links", &g_br.prefs.underline_links, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Open new tabs in background", &g_br.prefs.open_tabs_bg, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Simple fast mono rendering", &g_br.prefs.simple_render, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Show web page alt-text on hover", &g_br.show_alt_text, 0, 0, 0, 0 },
        { UI_SET_RADIO,  5, 0, "Scroll speed:", &g_st_scroll_idx, speed_opts, 0, 0, 0 }
    };

    const ui_setting_item_t img_items[] = {
        { UI_SET_HEADER, 0, 0, "Inline Images", 0, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Auto-load inline images", &g_br.prefs.inline_imgs, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Show framed image placeholders", &g_br.prefs.img_placeholders, 0, 0, 0, 0 },
        { UI_SET_RADIO,  3, 0, "Max inline image height:", &g_st_maxh_idx, maxh_opts, 0, 0, 0 }
    };

    const ui_setting_item_t sess_items[] = {
        { UI_SET_HEADER, 0, 0, "Sessions & Saved Data", 0, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Save open tabs offline on quit", &g_br.prefs.save_tabs_on_quit, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Save all pages when saving session", &g_br.prefs.session_save_all, 0, 0, 0, 0 },
        { UI_SET_CHECK,  0, 0, "Ask before restoring multiple tabs", &g_br.prefs.prompt_restore_tabs, 0, 0, 0, 0 },
        { UI_SET_ACTION, 0, ST_ACT_CLEAR_BM, "Clear Bookmarks", 0, 0, 0, 0, 0 },
        { UI_SET_ACTION, 0, ST_ACT_CLEAR_SAVED, "Clear Saved Sites", 0, 0, 0, 0, 0 }
    };

    g_st_pages[0] = (ui_setting_page_t){ "Startup",  startup_items, (int)(sizeof(startup_items) / sizeof(startup_items[0])) };
    g_st_pages[1] = (ui_setting_page_t){ "Browsing", browse_items,  (int)(sizeof(browse_items) / sizeof(browse_items[0])) };
    g_st_pages[2] = (ui_setting_page_t){ "Proxy",    g_st_proxy_items, 0 };
    g_st_pages[3] = (ui_setting_page_t){ "Images",   img_items,     (int)(sizeof(img_items) / sizeof(img_items[0])) };
    g_st_pages[4] = (ui_setting_page_t){ "Sessions", sess_items,    (int)(sizeof(sess_items) / sizeof(sess_items[0])) };
    st_rebuild_proxy_page();

    ui_settings_desc_t desc;
    memset(&desc, 0, sizeof(desc));
    desc.title = "the crisp browser settings";
    desc.parent_win = g_br.win;
    desc.pages = g_st_pages;
    desc.npages = 5;
    desc.on_change = st_on_change;
    desc.on_action = st_on_action;
    desc.redraw_parent = st_redraw_parent;

    ui_settings_run(&desc);
    ui_win_invalidate(g_br.win, 0);
    render_draw_all();
}
