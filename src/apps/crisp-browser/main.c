/*
 * /bin/crisp-browser — "the crisp browser"
 *
 * Native Crisp OS web browser built on NugSurf's HTTP/HTML/image core and
 * Crisp OS's TRAP #1 fast rich-text drawing, strip-only scrolling, gfx_bitblt,
 * and kernel-resident widgets.
 */
#include "browser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>

struct browser_state g_br;

/* ---- Menu & Toolbar IDs ---- */

enum {
    CMD_NEWTAB = 1,
    CMD_CLOSETAB,
    CMD_OPEN_FILE,
    CMD_SAVE_SITE,
    CMD_SAVE_SESS,
    CMD_SETTINGS,
    CMD_QUIT,

    CMD_COPY_URL,
    CMD_FOCUS_ADDR,

    CMD_BACK,
    CMD_FWD,
    CMD_RELOAD,
    CMD_STOP,
    CMD_HOME,
    CMD_PROTOWEB,
    CMD_CRISP_PROXY,

    CMD_BM_ADD,
    CMD_BM_TOGGLE,

    CMD_SIMPLE_TOGGLE,
    CMD_IMGS_TOGGLE,
    CMD_FULL,

    CTX_OPEN_LINK = 100,
    CTX_OPEN_NEWTAB,
    CTX_COPY_LINK,
    CTX_OPEN_IMG,
    CTX_SB_DELETE
};

static const ui_menu_item_t g_file_items[] = {
    { CMD_NEWTAB,    0, "New Tab",      't', UI_MOD_CMD, 0, 0 },
    { CMD_CLOSETAB,  0, "Close Tab",    'w', UI_MOD_CMD, 0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_OPEN_FILE, 0, "Open File...", 'o', UI_MOD_CMD, 0, 0 },
    { CMD_SAVE_SITE, 0, "Save Offline", 's', UI_MOD_CMD, 0, 0 },
    { CMD_SAVE_SESS, 0, "Save Session",  0,  0,          0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_QUIT,      0, "Quit",         'q', UI_MOD_CMD, 0, 0 }
};

static const ui_menu_item_t g_edit_items[] = {
    { CMD_FOCUS_ADDR, 0, "Location",    'l', UI_MOD_CMD, 0, 0 },
    { CMD_COPY_URL,   0, "Copy URL",    'c', UI_MOD_CMD, 0, 0 }
};

static const ui_menu_item_t g_go_items[] = {
    { CMD_BACK,     0, "Back",             '[', UI_MOD_CMD, 0, 0 },
    { CMD_FWD,      0, "Forward",          ']', UI_MOD_CMD, 0, 0 },
    { CMD_RELOAD,   0, "Reload",           'r', UI_MOD_CMD, 0, 0 },
    { CMD_STOP,     0, "Stop",              0,  0,          0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_HOME,        0, "Home",              0,  0,          0, 0 },
    { CMD_PROTOWEB,    0, "Protoweb Gateway",  0,  0,          0, 0 },
    { CMD_CRISP_PROXY, 0, "Crisp Proxy Home",  0,  0,          0, 0 }
};

static const ui_menu_item_t g_bm_items[] = {
    { CMD_BM_ADD,    0, "Add Bookmark",   'd', UI_MOD_CMD, 0, 0 },
    { CMD_BM_TOGGLE, 0, "Toggle Sidebar", 'b', UI_MOD_CMD, 0, 0 }
};

static const ui_menu_item_t g_view_items[] = {
    { CMD_SIMPLE_TOGGLE, 0, "Simple Mono Mode", 0, 0, 0, 0 },
    { CMD_IMGS_TOGGLE,   0, "Inline Images",    0, 0, 0, 0 },
    { 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
    { CMD_FULL,          0, "Fullscreen",      'f', UI_MOD_CTRL, 0, 0 }
};

static const ui_menu_t g_menus[] = {
    { "File",      g_file_items, 8 },
    { "Edit",      g_edit_items, 2 },
    { "Go",        g_go_items,   8 },
    { "Bookmarks", g_bm_items,   2 },
    { "View",      g_view_items, 4 }
};

/* ---- Proxy / Protoweb helpers ---- */

int browser_is_protoweb(void)
{
    if (g_br.proxy_mode == PROXY_PROTOWEB_US1 || g_br.proxy_mode == PROXY_PROTOWEB_US2)
        return 1;
    if (g_br.proxy_mode == PROXY_CUSTOM && strstr(g_br.proxy_host, "protoweb.org") != NULL)
        return 1;
    return 0;
}

int browser_is_crisp_proxy(void)
{
    return g_br.proxy_mode == PROXY_CRISP;
}

int browser_discover_crisp_proxy(char *host_out, int host_cap, int *port_out)
{
    int s, tries;
    struct sockaddr_in dst, from;
    socklen_t flen;
    char buf[64];
    const char *probe = "CRISP_PROXY?";

    if (host_out && host_cap > 0)
        host_out[0] = '\0';
    if (port_out)
        *port_out = 8088;

    s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0)
        return -1;
#ifdef SO_BROADCAST
    {
        int on = 1;
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
    }
#endif

    for (tries = 0; tries < 2; tries++) {
        int wait_i;
        memset(&dst, 0, sizeof(dst));
        dst.sin_family = AF_INET;
        dst.sin_port = htons(8088);
        dst.sin_addr.s_addr = htonl(0xFFFFFFFFUL);
        sendto(s, probe, strlen(probe), 0, (struct sockaddr *)&dst, sizeof(dst));

        dst.sin_addr.s_addr = htonl(0x7F000001UL);
        sendto(s, probe, strlen(probe), 0, (struct sockaddr *)&dst, sizeof(dst));

        for (wait_i = 0; wait_i < 6; wait_i++) {
            fd_set rd;
            struct timeval tv;
            int r;
            FD_ZERO(&rd);
            FD_SET(s, &rd);
            tv.tv_sec = 0;
            tv.tv_usec = 60000;
            r = select(s + 1, &rd, NULL, NULL, &tv);
            if (r > 0) {
                int n;
                flen = sizeof(from);
                memset(&from, 0, sizeof(from));
                n = recvfrom(s, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&from, &flen);
                if (n > 0) {
                    buf[n] = '\0';
                    if (strncmp(buf, "CRISP_PROXY!", 12) == 0) {
                        uint32_t ip = ntohl(from.sin_addr.s_addr);
                        int port = atoi(buf + 12);
                        if (port <= 0 || port > 65535)
                            port = 8088;
                        if (host_out && host_cap > 0) {
                            snprintf(host_out, (size_t)host_cap, "%u.%u.%u.%u",
                                     (unsigned)((ip >> 24) & 255U),
                                     (unsigned)((ip >> 16) & 255U),
                                     (unsigned)((ip >> 8) & 255U),
                                     (unsigned)(ip & 255U));
                        }
                        if (port_out)
                            *port_out = port;
                        close(s);
                        return 0;
                    }
                }
            }
        }
    }

    close(s);
    return -1;
}

void browser_apply_proxy(void)
{
    if (g_br.proxy_mode == PROXY_PROTOWEB_US1) {
        http_set_proxy("wayback.protoweb.org", 7851, g_br.proxy_bypass_local);
        http_set_proxy_https(0);
        http_set_proxy_key(NULL);
    } else if (g_br.proxy_mode == PROXY_PROTOWEB_US2) {
        http_set_proxy("wayback2.protoweb.org", 7851, g_br.proxy_bypass_local);
        http_set_proxy_https(0);
        http_set_proxy_key(NULL);
    } else if (g_br.proxy_mode == PROXY_CUSTOM && g_br.proxy_host[0] && g_br.proxy_port > 0) {
        http_set_proxy(g_br.proxy_host, g_br.proxy_port, g_br.proxy_bypass_local);
        http_set_proxy_https(0);
        http_set_proxy_key(NULL);
    } else if (g_br.proxy_mode == PROXY_CRISP) {
        if (g_br.crisp_proxy_local) {
            if (!g_br.crisp_proxy_local_host[0]) {
                browser_discover_crisp_proxy(g_br.crisp_proxy_local_host,
                                             sizeof(g_br.crisp_proxy_local_host),
                                             &g_br.crisp_proxy_local_port);
            }
            if (g_br.crisp_proxy_local_host[0] && g_br.crisp_proxy_local_port > 0) {
                http_set_proxy(g_br.crisp_proxy_local_host, g_br.crisp_proxy_local_port,
                               g_br.proxy_bypass_local);
            } else {
                http_set_proxy("127.0.0.1", 8088, g_br.proxy_bypass_local);
            }
            http_set_proxy_https(1);
            http_set_proxy_key(NULL);
        } else if (g_br.crisp_proxy_host[0] && g_br.crisp_proxy_port > 0) {
            http_set_proxy(g_br.crisp_proxy_host, g_br.crisp_proxy_port, g_br.proxy_bypass_local);
            http_set_proxy_https(1);
            http_set_proxy_key(g_br.crisp_proxy_key);
        } else {
            http_set_proxy(NULL, 0, g_br.proxy_bypass_local);
            http_set_proxy_https(0);
            http_set_proxy_key(NULL);
        }
    } else {
        http_set_proxy(NULL, 0, g_br.proxy_bypass_local);
        http_set_proxy_https(0);
        http_set_proxy_key(NULL);
    }

    if (browser_is_crisp_proxy())
        g_br.addr_tf.placeholder = "Search or enter URL (Crisp Proxy)...";
    else if (browser_is_protoweb())
        g_br.addr_tf.placeholder = "Search Protoweb or enter URL...";
    else
        g_br.addr_tf.placeholder = "Enter URL or search...";
}

void browser_toggle_crisp_proxy(void)
{
    char msg[128];

    if (g_br.proxy_mode == PROXY_CRISP) {
        g_br.proxy_mode = PROXY_NONE;
    } else {
        if (g_br.proxy_mode >= PROXY_PROTOWEB_US1 && g_br.proxy_mode <= PROXY_CUSTOM)
            g_br.proxy_last_mode = g_br.proxy_mode;
        g_br.proxy_mode = PROXY_CRISP;
        if (g_br.crisp_proxy_local) {
            g_br.crisp_proxy_local_host[0] = '\0';
            browser_set_status("Finding local Crisp Proxy...");
        }
    }

    browser_apply_proxy();
    prefs_save(&g_br.prefs);
    render_draw_crisp_proxy_btn();
    render_draw_addr();

    if (g_br.proxy_mode == PROXY_CRISP) {
        if (g_br.crisp_proxy_local) {
            if (g_br.crisp_proxy_local_host[0])
                snprintf(msg, sizeof(msg), "[Crisp Proxy Local] %s:%d",
                         g_br.crisp_proxy_local_host, g_br.crisp_proxy_local_port);
            else
                snprintf(msg, sizeof(msg), "[Crisp Proxy Local] not found (using 127.0.0.1:8088)");
        } else {
            snprintf(msg, sizeof(msg), "[Crisp Proxy] enabled (%s:%d)",
                     g_br.crisp_proxy_host, g_br.crisp_proxy_port);
        }
    } else {
        snprintf(msg, sizeof(msg), "Crisp Proxy disabled (Direct)");
    }
    browser_set_status(msg);
}

/* ---- Status & title helpers ---- */

void browser_set_status(const char *msg)
{
    const char *m = msg ? msg : "";
    if (strcmp(g_br.status_buf, m) == 0)
        return;
    snprintf(g_br.status_buf, sizeof(g_br.status_buf), "%s", m);
    g_br.ui_status.text = g_br.status_buf;
    if (g_br.win > 0)
        render_draw_status();
}

static void set_addr_text(const char *u)
{
    size_t len;
    if (!u || strcasecmp(u, "about:home") == 0 || strcasecmp(u, "about:blank") == 0)
        u = "";
    len = strlen(u);
    if (len >= sizeof(g_br.addr_buf))
        len = sizeof(g_br.addr_buf) - 1;
    memcpy(g_br.addr_buf, u, len);
    g_br.addr_buf[len] = '\0';
    g_br.addr_tf.len = (uint16_t)len;
    g_br.addr_tf.cursor = (uint16_t)len;
    g_br.addr_tf.sel = (uint16_t)len;
    g_br.addr_tf.scroll_x = 0;
}

static void update_window_title(void)
{
    char title[96];
    if (g_br.page->title[0] &&
        strcmp(g_br.page->title, "nugsurf") != 0 &&
        strcmp(g_br.page->title, BROWSER_TITLE) != 0)
        snprintf(title, sizeof(title), "%s - %s", g_br.page->title, BROWSER_TITLE);
    else
        snprintf(title, sizeof(title), "%s", BROWSER_TITLE);
    ui_win_set_title(g_br.win, title);
}

static void sync_tab_labels(void)
{
    int i;
    for (i = 0; i < g_br.ntabs && i < SURF_TAB_MAX; i++) {
        const char *src = g_br.tabs[i].title[0] ? g_br.tabs[i].title :
                          (g_br.tabs[i].url[0] ? g_br.tabs[i].url : BROWSER_TITLE);
        if (strcmp(src, "nugsurf") == 0)
            src = "crisp browser";
        snprintf(g_br.tab_label_buf[i], sizeof(g_br.tab_label_buf[0]), "%.13s", src);
        g_br.tab_labels[i] = g_br.tab_label_buf[i];
    }
    g_br.ui_tabs.labels = g_br.tab_labels;
    g_br.ui_tabs.count = (int16_t)g_br.ntabs;
    g_br.ui_tabs.selected = (int16_t)g_br.cur_tab;
    g_br.ui_tabs.flags = UI_W_CLOSABLE | UI_W_ADD_TAB;
}

static void sync_menu_checks(void)
{
    ui_win_menu_set_item_flags(g_br.win, CMD_BM_TOGGLE,
                               g_br.prefs.bm_open ? UI_MI_CHECKED : 0);
    ui_win_menu_set_item_flags(g_br.win, CMD_SIMPLE_TOGGLE,
                               g_br.prefs.simple_render ? UI_MI_CHECKED : 0);
    ui_win_menu_set_item_flags(g_br.win, CMD_IMGS_TOGGLE,
                               g_br.prefs.inline_imgs ? UI_MI_CHECKED : 0);
}

/* ---- Sidebar list builder ---- */

void browser_rebuild_sidebar(void)
{
    int i, n = 0;

    if (g_br.prefs.sb_mode == SB_BOOKMARKS) {
        for (i = 0; i < g_br.bms->n && n < CACHE_MAX; i++) {
            snprintf(g_br.sb_labels[n], sizeof(g_br.sb_labels[0]), "%.44s",
                     g_br.bms->item[i].title[0] ? g_br.bms->item[i].title : g_br.bms->item[i].url);
            g_br.sb_items[n] = g_br.sb_labels[n];
            g_br.sb_map[n] = i;
            n++;
        }
    } else if (g_br.prefs.sb_mode == SB_SESSIONS) {
        for (i = 0; i < g_br.sess->n && n < CACHE_MAX; i++) {
            snprintf(g_br.sb_labels[n], sizeof(g_br.sb_labels[0]), "%.34s (%d)",
                     g_br.sess->item[i].name, g_br.sess->item[i].ntabs);
            g_br.sb_items[n] = g_br.sb_labels[n];
            g_br.sb_map[n] = i;
            n++;
        }
    } else {
        int idxs[CACHE_MAX];
        int cnt = cache_filter(g_br.cache, g_br.sb_search_buf, idxs, CACHE_MAX);
        for (i = 0; i < cnt && n < CACHE_MAX; i++) {
            const struct cache_entry *e = &g_br.cache->item[idxs[i]];
            snprintf(g_br.sb_labels[n], sizeof(g_br.sb_labels[0]), "%.34s (%dK)",
                     e->title[0] ? e->title : e->url, (e->size + 1023) / 1024);
            g_br.sb_items[n] = g_br.sb_labels[n];
            g_br.sb_map[n] = idxs[i];
            n++;
        }
    }

    g_br.sb_list.items = g_br.sb_items;
    g_br.sb_list.count = (int16_t)n;
    if (g_br.sb_list.selected >= n)
        g_br.sb_list.selected = (int16_t)(n - 1);
}

/* ---- Tab & history helpers ---- */

static void save_current_tab_meta(void)
{
    struct browser_tab *T = &g_br.tabs[g_br.cur_tab];
    snprintf(T->url, sizeof(T->url), "%s", g_br.cur_url);
    snprintf(T->title, sizeof(T->title), "%s",
             g_br.page->title[0] ? g_br.page->title : BROWSER_TITLE);
    T->top_line = g_br.top_line;
    T->loaded = 1;
}

static void hist_push(const char *url)
{
    struct browser_tab *T = &g_br.tabs[g_br.cur_tab];
    if (!url || !url[0])
        return;
    if (T->hist_i >= 0 && T->hist_i < T->hist_n && strcmp(T->hist[T->hist_i], url) == 0)
        return;
    if (T->hist_i + 1 < HIST_MAX) {
        T->hist_i++;
        T->hist_n = T->hist_i + 1;
    } else {
        int i;
        for (i = 0; i + 1 < HIST_MAX; i++)
            memcpy(T->hist[i], T->hist[i + 1], ADDR_MAX);
        T->hist_i = HIST_MAX - 1;
        T->hist_n = HIST_MAX;
    }
    snprintf(T->hist[T->hist_i], ADDR_MAX, "%s", url);
}

void browser_save_session_state(void)
{
    struct surf_session s;
    int i;
    save_current_tab_meta();
    memset(&s, 0, sizeof(s));
    s.active = g_br.cur_tab;
    s.ntabs = g_br.ntabs;
    for (i = 0; i < g_br.ntabs && i < SURF_TAB_MAX; i++) {
        snprintf(s.tab[i].url, sizeof(s.tab[0].url), "%s",
                 g_br.tabs[i].url[0] ? g_br.tabs[i].url : "about:home");
        snprintf(s.tab[i].title, sizeof(s.tab[0].title), "%s",
                 g_br.tabs[i].title[0] ? g_br.tabs[i].title : BROWSER_TITLE);
        s.tab[i].top_line = g_br.tabs[i].top_line;
    }
    surf_session_save(&s);
}

/* ---- URL classification & inline image loader ---- */

static int looks_like_url(const char *s)
{
    const char *p;
    if (!s || !s[0])
        return 0;
    if (strncasecmp(s, "http://", 7) == 0 ||
        strncasecmp(s, "https://", 8) == 0 ||
        strncasecmp(s, "file://", 7) == 0 ||
        strncasecmp(s, "home://", 7) == 0 ||
        strncasecmp(s, "about:", 6) == 0 ||
        s[0] == '/')
        return 1;
    if (strncasecmp(s, "localhost", 9) == 0 && (s[9] == 0 || s[9] == ':' || s[9] == '/'))
        return 1;
    for (p = s; *p; p++) {
        if (*p == ' ')
            return 0;
    }
    return strchr(s, '.') != NULL;
}

static void fetch_status_cb(const char *msg, void *ctx)
{
    ui_event_t ev;
    (void)ctx;
    if (msg) {
        browser_set_status(msg);
        ui_busy_update(msg);
    }
    while (ui_poll_event(&ev) > 0) {
        if (ev.type == UI_EV_REDRAW) {
            render_draw_all();
        } else if (ev.type == UI_EV_KEY &&
                   (ev.key == UI_KEY_ESC ||
                    ((ev.mods & UI_MOD_CMD) && ev.key == '.'))) {
            g_br.stop_flag = 1;
        } else if (ev.type == UI_EV_MOUSE_DOWN && ev.win == g_br.win &&
                   render_tb_hit(ev.x, ev.y) == TB_STOP) {
            g_br.stop_flag = 1;
        } else if (ev.type == UI_EV_CLOSE && ev.win == g_br.win) {
            g_br.stop_flag = 1;
            g_br.running = 0;
        }
    }
}

static void load_inline_images(void)
{
    int i, max_w, max_h;
    if (!g_br.prefs.inline_imgs || g_br.page->nimgs <= 0)
        return;

    max_w = g_br.lay.view_r.w - 12;
    if (max_w < 64) max_w = 64;
    max_h = g_br.prefs.img_max_h;

    for (i = 0; i < g_br.page->nimgs; i++) {
        struct html_img *I = &g_br.page->imgs[i];
        unsigned char *body = NULL;
        int blen = 0;
        struct http_info info;
        char err[96];
        char fetch[ADDR_MAX];
        ui_event_t ev;

        if (g_br.stop_flag)
            break;
        if (I->state != IMG_PENDING || !I->url[0])
            continue;

        while (ui_poll_event(&ev) > 0) {
            if (ev.type == UI_EV_REDRAW)
                render_draw_all();
            else if (ev.type == UI_EV_KEY &&
                     (ev.key == UI_KEY_ESC ||
                      ((ev.mods & UI_MOD_CMD) && ev.key == '.')))
                g_br.stop_flag = 1;
            else if (ev.type == UI_EV_MOUSE_DOWN && ev.win == g_br.win &&
                     render_tb_hit(ev.x, ev.y) == TB_STOP)
                g_br.stop_flag = 1;
        }
        if (g_br.stop_flag)
            break;

        if (strncasecmp(I->url, "https://", 8) == 0) {
            if (browser_is_crisp_proxy())
                snprintf(fetch, sizeof(fetch), "%s", I->url);
            else if (browser_is_protoweb())
                snprintf(fetch, sizeof(fetch), "http://%s", I->url + 8);
            else if (g_br.prefs.https_frogfind)
                frog_url(fetch, sizeof(fetch), 1, I->url);
            else {
                I->state = IMG_FAILED;
                continue;
            }
        } else {
            snprintf(fetch, sizeof(fetch), "%s", I->url);
        }

        if (url_get(fetch, &body, &blen, &info, err, sizeof(err), NULL, NULL, &g_br.stop_flag) == HTTP_OK) {
            if (img_decode(body, blen, max_w, max_h, &I->pic, err, sizeof(err)) == 0) {
                int need = (I->pic.h + g_br.fh - 1) / g_br.fh;
                if (need < 1) need = 1;
                I->state = IMG_LOADED;
                I->box_w = I->pic.w;
                I->box_h = I->pic.h;
                if (need != I->nlines)
                    html_img_set_lines(g_br.page, i, need);
            } else {
                I->state = IMG_FAILED;
            }
            free(body);
        } else {
            I->state = IMG_FAILED;
        }

        render_draw_viewport();
    }
}

static void show_error_page(const char *title, const char *msg)
{
    char buf[768];
    snprintf(buf, sizeof(buf),
             "<html><head><title>%s</title></head><body>"
             "<h1>%s</h1><p>%s</p>"
             "<p><a href=\"about:home\">Return to Home Page</a></p>"
             "</body></html>",
             title, title, msg);
    html_free(g_br.page);
    html_parse(g_br.page, buf, render_page_cols(), g_br.cur_url);
    g_br.top_line = 0;
    g_br.hover_link = -1;
    g_br.hover_img = -1;
    g_br.focus_ctrl = -1;
    g_br.open_dropdown = -1;
    update_window_title();
    save_current_tab_meta();
    sync_tab_labels();
    render_draw_all();
}

static void show_https_notice(const char *https_url)
{
    char frog[ADDR_MAX];
    char http_try[ADDR_MAX];
    char html[1536];

    frog_url(frog, sizeof(frog), 1, https_url);
    snprintf(http_try, sizeof(http_try), "http://%s", https_url + 8);
    snprintf(html, sizeof(html),
             "<html><head><title>HTTPS Required</title></head><body>"
             "<h1>HTTPS not supported natively</h1>"
             "<p>the crisp OS does not have native TLS. You can try plain HTTP, "
             "enable Protoweb via the plug button, or use FrogFind:</p>"
             "<p><a href=\"%s\">Try plain HTTP</a></p>"
             "<p><a href=\"%s\">Open via FrogFind</a></p>"
             "</body></html>",
             http_try, frog);

    snprintf(g_br.cur_url, sizeof(g_br.cur_url), "%s", https_url);
    set_addr_text(g_br.cur_url);
    html_free(g_br.page);
    html_parse(g_br.page, html, render_page_cols(), g_br.cur_url);
    g_br.top_line = 0;
    update_window_title();
    save_current_tab_meta();
    sync_tab_labels();
    render_draw_all();
}

static void store_raw_doc(const unsigned char *body, int blen, const char *mime)
{
    free(g_br.raw_doc);
    g_br.raw_doc = NULL;
    g_br.raw_doc_len = 0;
    snprintf(g_br.raw_doc_mime, sizeof(g_br.raw_doc_mime), "%s",
             (mime && mime[0]) ? mime : "text/html");
    if (body && blen > 0) {
        g_br.raw_doc = (unsigned char *)malloc((size_t)blen + 1);
        if (g_br.raw_doc) {
            memcpy(g_br.raw_doc, body, (size_t)blen);
            g_br.raw_doc[blen] = 0;
            g_br.raw_doc_len = blen;
        }
    }
}

/* Show a directly-opened image inside the current browser tab (no popup window). */
static void show_image_page(const char *final_url, const char *filename,
                            const unsigned char *body, int blen, int push)
{
    const char *furl = (final_url && final_url[0]) ? final_url : g_br.cur_url;
    const char *name = (filename && filename[0]) ? filename : "image";
    char html[1400];
    char msg[96];

    snprintf(g_br.cur_url, sizeof(g_br.cur_url), "%s", furl);
    set_addr_text(g_br.cur_url);
    if (push)
        hist_push(g_br.cur_url);

    snprintf(html, sizeof(html),
             "<html><head><title>%s</title></head><body>"
             "<img src=\"%s\" alt=\"%s\">"
             "</body></html>", name, furl, name);
    store_raw_doc((const unsigned char *)html, (int)strlen(html), "text/html");
    html_free(g_br.page);
    html_parse(g_br.page, html, render_page_cols(), furl);

    g_br.top_line = 0;
    g_br.hover_link = -1;
    g_br.hover_img = -1;
    g_br.focus_ctrl = -1;
    g_br.open_dropdown = -1;

    render_compute_layout();
    if (g_br.page->nimgs > 0) {
        struct html_img *I = &g_br.page->imgs[0];
        struct pic pic;
        char err[96];
        int max_w = g_br.lay.view_r.w - 12;
        int max_h = g_br.prefs.img_max_h;
        if (max_w < 64) max_w = 64;
        if (max_h < 64) max_h = 64;
        if (img_decode(body, blen, max_w, max_h, &pic, err, sizeof(err)) == 0) {
            int need = (pic.h + g_br.fh - 1) / g_br.fh;
            if (need < 1) need = 1;
            I->pic = pic;
            I->state = IMG_LOADED;
            I->box_w = pic.w;
            I->box_h = pic.h;
            if (need != I->nlines)
                html_img_set_lines(g_br.page, 0, need);
        } else {
            I->state = IMG_FAILED;
        }
    }

    update_window_title();
    save_current_tab_meta();
    sync_tab_labels();
    snprintf(msg, sizeof(msg), "%s (%d KB)", name, (blen + 1023) / 1024);
    browser_set_status(msg);
    render_draw_all();
}

static void display_response(const char *req_url, const char *final_url,
                             const char *mime, const char *filename,
                             const unsigned char *body, int blen,
                             int push, int from_cache)
{
    const char *furl = (final_url && final_url[0]) ? final_url : req_url;
    char status_msg[96];

    if (img_is_supported(body, blen) ||
        (mime && strncasecmp(mime, "image/", 6) == 0)) {
        show_image_page(furl, filename, body, blen, push);
        return;
    }

    if (mime && strncasecmp(mime, "text/", 5) != 0 &&
        strcasecmp(mime, "application/xhtml+xml") != 0) {
        download_save(body, blen, filename, mime);
        return;
    }

    snprintf(g_br.cur_url, sizeof(g_br.cur_url), "%s", furl);
    set_addr_text(g_br.cur_url);
    if (push)
        hist_push(g_br.cur_url);

    store_raw_doc(body, blen, mime);
    html_free(g_br.page);
    if (mime && strcasecmp(mime, "text/plain") == 0)
        html_parse_plain(g_br.page, (const char *)body, render_page_cols(), filename);
    else
        html_parse(g_br.page, (const char *)body, render_page_cols(), g_br.cur_url);

    g_br.top_line = 0;
    g_br.hover_link = -1;
    g_br.hover_img = -1;
    g_br.focus_ctrl = -1;
    g_br.open_dropdown = -1;

    update_window_title();
    save_current_tab_meta();
    sync_tab_labels();
    cache_stage_put(g_br.cur_tab, req_url, furl, g_br.page->title,
                    g_br.raw_doc_mime, body, blen);

    {
        const char *pfx = "";
        if (g_br.proxy_mode != PROXY_NONE) {
            if (browser_is_crisp_proxy())
                pfx = "[Crisp Proxy] ";
            else if (browser_is_protoweb())
                pfx = "[Protoweb] ";
            else
                pfx = "[Proxy] ";
        }
        if (from_cache)
            snprintf(status_msg, sizeof(status_msg), "[Saved] %d KB - %s", (blen + 1023) / 1024, furl);
        else
            snprintf(status_msg, sizeof(status_msg), "%s%d KB - %s", pfx, (blen + 1023) / 1024, furl);
    }
    snprintf(g_br.status_buf, sizeof(g_br.status_buf), "%s", status_msg);
    g_br.ui_status.text = g_br.status_buf;

    render_draw_all();
    load_inline_images();
}

typedef struct {
    char url[256];
    int  state;
    struct pic pic;
} reflow_img_cache_t;

void browser_reflow_page(void)
{
    static reflow_img_cache_t saved[HTML_MAX_IMGS];
    int nsaved = 0;
    int old_top = g_br.top_line;
    int need_load = 0;
    int show_busy;
    int i, j;

    if (!g_br.raw_doc || g_br.raw_doc_len <= 0)
        return;

    show_busy = (g_br.raw_doc_len >= 16384);
    if (show_busy)
        ui_busy_begin("Reflowing...", UI_BUSY_CURSOR_ONLY);

    /* Preserve already-decoded (or failed) inline images so resizing or
     * toggling fullscreen never re-downloads or re-decodes them. */
    for (i = 0; i < g_br.page->nimgs && nsaved < HTML_MAX_IMGS; i++) {
        struct html_img *I = &g_br.page->imgs[i];
        if ((I->state == IMG_LOADED && I->pic.bits) || I->state == IMG_FAILED) {
            snprintf(saved[nsaved].url, sizeof(saved[nsaved].url), "%s", I->url);
            saved[nsaved].state = I->state;
            saved[nsaved].pic = I->pic;
            I->pic.bits = NULL;
            nsaved++;
        }
    }

    html_free(g_br.page);
    if (strcasecmp(g_br.raw_doc_mime, "text/plain") == 0)
        html_parse_plain(g_br.page, (const char *)g_br.raw_doc, render_page_cols(), g_br.cur_url);
    else
        html_parse(g_br.page, (const char *)g_br.raw_doc, render_page_cols(), g_br.cur_url);

    for (i = 0; i < g_br.page->nimgs; i++) {
        struct html_img *I = &g_br.page->imgs[i];
        for (j = 0; j < nsaved; j++) {
            if (saved[j].state != IMG_PENDING && strcmp(saved[j].url, I->url) == 0) {
                I->state = saved[j].state;
                I->pic = saved[j].pic;
                saved[j].pic.bits = NULL;
                saved[j].state = IMG_PENDING;
                if (I->state == IMG_LOADED && I->pic.bits) {
                    int need = (I->pic.h + g_br.fh - 1) / g_br.fh;
                    if (need < 1) need = 1;
                    I->box_w = I->pic.w;
                    I->box_h = I->pic.h;
                    if (need != I->nlines)
                        html_img_set_lines(g_br.page, i, need);
                }
                break;
            }
        }
        if (I->state == IMG_PENDING)
            need_load = 1;
    }
    for (j = 0; j < nsaved; j++) {
        if (saved[j].pic.bits) {
            free(saved[j].pic.bits);
            saved[j].pic.bits = NULL;
        }
    }

    if (show_busy)
        ui_busy_end();

    g_br.top_line = old_top;
    g_br.hover_link = -1;
    g_br.hover_img = -1;
    g_br.focus_ctrl = -1;
    g_br.open_dropdown = -1;
    render_draw_all();
    if (need_load)
        load_inline_images();
}

static void set_loading(int on)
{
    g_br.loading = on;
    if (on) {
        g_br.stop_flag = 0;
        ui_busy_begin("Loading...", UI_BUSY_CURSOR_ONLY);
    } else {
        ui_busy_end();
    }
    if (g_br.win > 0)
        render_draw_toolbar();
}

static void show_blank_home(int push)
{
    static const char home_html[] =
        "<html><head><title>the crisp browser</title></head><body>"
        "<h1>the crisp browser</h1>"
        "</body></html>";

    snprintf(g_br.cur_url, sizeof(g_br.cur_url), "about:home");
    set_addr_text("");
    if (push)
        hist_push(g_br.cur_url);

    store_raw_doc((const unsigned char *)home_html, (int)(sizeof(home_html) - 1), "text/html");
    html_free(g_br.page);
    html_parse(g_br.page, home_html, render_page_cols(), g_br.cur_url);

    g_br.top_line = 0;
    g_br.hover_link = -1;
    g_br.hover_img = -1;
    g_br.focus_ctrl = -1;
    g_br.open_dropdown = -1;

    update_window_title();
    save_current_tab_meta();
    sync_tab_labels();
    browser_set_status("");
    render_draw_all();
}

void browser_navigate(const char *raw, int push, int use_cache)
{
    char url[ADDR_MAX];
    unsigned char *body = NULL;
    int blen = 0;
    struct http_info info;
    char err[128];
    int rc;

    if (!raw)
        return;
    while (*raw == ' ' || *raw == '\t')
        raw++;
    if (!raw[0])
        return;

    if (strcasecmp(raw, "about:home") == 0 || strcasecmp(raw, "about:blank") == 0) {
        show_blank_home(push);
        return;
    } else if (strncasecmp(raw, "http://", 7) == 0 ||
               strncasecmp(raw, "https://", 8) == 0 ||
               strncasecmp(raw, "file://", 7) == 0 ||
               strncasecmp(raw, "home://", 7) == 0) {
        snprintf(url, sizeof(url), "%s", raw);
    } else if (raw[0] == '/') {
        snprintf(url, sizeof(url), "file://%s", raw);
    } else if (looks_like_url(raw)) {
        snprintf(url, sizeof(url), "http://%s", raw);
    } else if (browser_is_crisp_proxy()) {
        char enc[256];
        http_url_encode(enc, sizeof(enc), raw, 1);
        snprintf(url, sizeof(url), "http://crisp.proxy/search?q=%s", enc);
    } else if (browser_is_protoweb()) {
        char enc[256];
        http_url_encode(enc, sizeof(enc), raw, 1);
        snprintf(url, sizeof(url), "http://google.com/search?q=%s", enc);
    } else {
        frog_url(url, sizeof(url), 0, raw);
    }

    if (strncasecmp(url, "https://", 8) == 0) {
        if (browser_is_crisp_proxy()) {
            /* Forwarded directly to Crisp Proxy via http_set_proxy_https(1) */
        } else if (browser_is_protoweb()) {
            char h[ADDR_MAX];
            snprintf(h, sizeof(h), "http://%s", url + 8);
            snprintf(url, sizeof(url), "%s", h);
        } else if (g_br.prefs.https_frogfind) {
            char f[ADDR_MAX];
            frog_url(f, sizeof(f), 1, url);
            snprintf(url, sizeof(url), "%s", f);
        } else {
            show_https_notice(url);
            return;
        }
    }

    if (use_cache) {
        char furl[ADDR_MAX], mime[64];
        if (cache_get(g_br.cache, url, furl, sizeof(furl), mime, sizeof(mime), &body, &blen) == 0) {
            char fn[96];
            http_url_filename(furl, fn, sizeof(fn));
            display_response(url, furl, mime, fn, body, blen, push, 1);
            free(body);
            return;
        }
    }

    set_loading(1);
    memset(&info, 0, sizeof(info));
    rc = url_get(url, &body, &blen, &info, err, sizeof(err),
                 fetch_status_cb, NULL, &g_br.stop_flag);
    set_loading(0);

    if (rc == HTTP_ERR_HTTPS) {
        if (!browser_is_protoweb() && g_br.prefs.https_frogfind && info.final_url[0]) {
            char f[ADDR_MAX];
            frog_url(f, sizeof(f), 1, info.final_url);
            browser_navigate(f, push, 0);
            return;
        }
        show_https_notice(info.final_url[0] ? info.final_url : url);
        return;
    }

    if (rc == HTTP_ERR_STOP) {
        browser_set_status("Stopped.");
        return;
    }

    if (rc != HTTP_OK || !body) {
        browser_set_status(err[0] ? err : "Failed to load page.");
        show_error_page("Could not load page", err[0] ? err : "Network or file error.");
        return;
    }

    display_response(url, info.final_url, info.content_type, info.filename,
                     body, blen, push, 0);
    free(body);
}

/* ---- Form submission ---- */

void browser_submit_form(int form_idx, int submit_ctrl)
{
    const struct html_form *F;
    char query[1024];
    int qlen = 0, i;

    if (form_idx < 0 || form_idx >= g_br.page->nforms)
        return;
    F = &g_br.page->forms[form_idx];
    query[0] = '\0';

    for (i = 0; i < g_br.page->nctrls; i++) {
        const struct html_ctrl *C = &g_br.page->ctrls[i];
        const char *v = NULL;
        char ek[128], ev[256];

        if (C->form_idx != form_idx || !C->name[0])
            continue;
        if (C->type == CTRL_RESET)
            continue;
        if (C->type == CTRL_SUBMIT && i != submit_ctrl)
            continue;
        if ((C->type == CTRL_CHECKBOX || C->type == CTRL_RADIO) && !C->checked)
            continue;

        if (C->type == CTRL_SELECT) {
            if (C->opts && C->sel_idx >= 0 && C->sel_idx < C->nopts)
                v = C->opts[C->sel_idx].value;
            else
                v = "";
        } else {
            v = C->val;
        }

        http_url_encode(ek, sizeof(ek), C->name, 1);
        http_url_encode(ev, sizeof(ev), v ? v : "", 1);
        if (qlen > 0 && qlen < (int)sizeof(query) - 2)
            query[qlen++] = '&';
        qlen += snprintf(query + qlen, sizeof(query) - (size_t)qlen, "%s=%s", ek, ev);
    }

    if (F->is_post) {
        unsigned char *body = NULL;
        int blen = 0;
        struct http_info info;
        char err[128];
        int rc;

        set_loading(1);
        memset(&info, 0, sizeof(info));
        rc = http_post(F->action, query, qlen, &body, &blen, &info,
                       err, sizeof(err), fetch_status_cb, NULL, &g_br.stop_flag);
        set_loading(0);

        if (rc == HTTP_OK && body) {
            display_response(F->action, info.final_url, info.content_type,
                             info.filename, body, blen, 1, 0);
            free(body);
        } else {
            show_error_page("Form POST failed", err[0] ? err : "Could not submit form.");
        }
    } else {
        char dest[ADDR_MAX + 512];
        if (qlen > 0) {
            const char *sep = strchr(F->action, '?') ? "&" : "?";
            snprintf(dest, sizeof(dest), "%s%s%s", F->action, sep, query);
        } else {
            snprintf(dest, sizeof(dest), "%s", F->action);
        }
        browser_navigate(dest, 1, 0);
    }
}

/* ---- Tab management ---- */

static void free_tab_page(struct browser_tab *T)
{
    if (T->page) {
        html_free(T->page);
        free(T->page);
        T->page = NULL;
    }
    free(T->raw_doc);
    T->raw_doc = NULL;
    T->raw_doc_len = 0;
    T->has_page = 0;
}

static void save_current_tab_state(void)
{
    struct browser_tab *T = &g_br.tabs[g_br.cur_tab];
    save_current_tab_meta();
    free_tab_page(T);
    if (g_br.page->nlines > 0 || g_br.raw_doc != NULL) {
        T->page = (struct html_page *)malloc(sizeof(struct html_page));
        if (T->page) {
            *T->page = *g_br.page;
            T->raw_doc = g_br.raw_doc;
            T->raw_doc_len = g_br.raw_doc_len;
            snprintf(T->raw_doc_mime, sizeof(T->raw_doc_mime), "%s", g_br.raw_doc_mime);
            T->layout_cols = render_page_cols();
            T->has_page = 1;
            browser_page_clear(g_br.page);
            g_br.raw_doc = NULL;
            g_br.raw_doc_len = 0;
            g_br.raw_doc_mime[0] = '\0';
        }
    }
}

static void restore_tab_state(int idx)
{
    struct browser_tab *T = &g_br.tabs[idx];

    html_free(g_br.page);
    free(g_br.raw_doc);
    *g_br.page = *T->page;
    free(T->page);
    T->page = NULL;
    g_br.raw_doc = T->raw_doc;
    g_br.raw_doc_len = T->raw_doc_len;
    snprintf(g_br.raw_doc_mime, sizeof(g_br.raw_doc_mime), "%s", T->raw_doc_mime);

    T->raw_doc = NULL;
    T->raw_doc_len = 0;
    T->has_page = 0;

    snprintf(g_br.cur_url, sizeof(g_br.cur_url), "%s", T->url);
    g_br.top_line = T->top_line;
    g_br.hover_link = -1;
    g_br.hover_img = -1;
    g_br.focus_ctrl = -1;
    g_br.open_dropdown = -1;
    set_addr_text(g_br.cur_url);
    update_window_title();
    browser_set_status(strcasecmp(g_br.cur_url, "about:home") == 0 ? "" : g_br.cur_url);

    if (T->layout_cols != render_page_cols() && g_br.raw_doc)
        browser_reflow_page();
    else
        render_draw_all();
}

void browser_switch_tab(int idx)
{
    int saved_top;
    if (idx < 0 || idx >= g_br.ntabs || idx == g_br.cur_tab)
        return;
    save_current_tab_state();
    g_br.cur_tab = idx;
    sync_tab_labels();
    if (g_br.tabs[idx].has_page) {
        restore_tab_state(idx);
        return;
    }
    saved_top = g_br.tabs[idx].top_line;
    browser_navigate(g_br.tabs[idx].url[0] ? g_br.tabs[idx].url : "about:home", 0, 1);
    if (saved_top > 0)
        render_scroll_to(saved_top);
}

void browser_open_tab(const char *url, int switch_to)
{
    int idx;
    if (g_br.ntabs >= SURF_TAB_MAX) {
        browser_set_status("Maximum 8 tabs open.");
        crisp_beep();
        return;
    }
    if (switch_to)
        save_current_tab_state();
    else
        save_current_tab_meta();
    idx = g_br.ntabs++;
    memset(&g_br.tabs[idx], 0, sizeof(g_br.tabs[idx]));
    g_br.tabs[idx].hist_i = -1;
    snprintf(g_br.tabs[idx].url, sizeof(g_br.tabs[0].url), "%s",
             (url && url[0]) ? url : "about:home");
    snprintf(g_br.tabs[idx].title, sizeof(g_br.tabs[0].title), "%s", BROWSER_TITLE);
    sync_tab_labels();
    if (switch_to) {
        g_br.cur_tab = idx;
        sync_tab_labels();
        browser_navigate(g_br.tabs[idx].url, 1, 0);
    } else {
        render_draw_tabs();
    }
}

void browser_close_tab(int idx)
{
    int i, old_n = g_br.ntabs;
    int closing_active;

    if (g_br.ntabs <= 1) {
        browser_navigate("about:home", 1, 0);
        return;
    }
    if (idx < 0 || idx >= g_br.ntabs)
        return;

    closing_active = (idx == g_br.cur_tab);
    if (closing_active) {
        html_free(g_br.page);
        free(g_br.raw_doc);
        g_br.raw_doc = NULL;
        g_br.raw_doc_len = 0;
    } else {
        free_tab_page(&g_br.tabs[idx]);
    }

    cache_stage_shift(idx, old_n);
    for (i = idx; i + 1 < g_br.ntabs; i++)
        g_br.tabs[i] = g_br.tabs[i + 1];
    memset(&g_br.tabs[g_br.ntabs - 1], 0, sizeof(g_br.tabs[0]));
    g_br.ntabs--;

    if (!closing_active) {
        if (idx < g_br.cur_tab)
            g_br.cur_tab--;
        sync_tab_labels();
        render_draw_tabs();
        return;
    }

    if (g_br.cur_tab >= g_br.ntabs)
        g_br.cur_tab = g_br.ntabs - 1;
    sync_tab_labels();
    if (g_br.tabs[g_br.cur_tab].has_page)
        restore_tab_state(g_br.cur_tab);
    else
        browser_navigate(g_br.tabs[g_br.cur_tab].url[0] ? g_br.tabs[g_br.cur_tab].url : "about:home", 0, 1);
}

/* ---- Menu / command dispatch ---- */

static void clear_text_focus(void)
{
    if (g_br.focus_ctrl >= 0 && g_br.focus_ctrl < g_br.page->nctrls) {
        g_br.page->ctrls[g_br.focus_ctrl].nf.tf.flags &= (uint16_t)~UI_W_FOCUSED;
        g_br.page->ctrls[g_br.focus_ctrl].nf.tf.caret_on = 0;
    }
    g_br.focus_addr = 0;
    g_br.addr_tf.flags &= (uint16_t)~UI_W_FOCUSED;
    g_br.addr_tf.caret_on = 0;
    g_br.focus_search = 0;
    g_br.sb_search_tf.flags &= (uint16_t)~UI_W_FOCUSED;
    g_br.sb_search_tf.caret_on = 0;
    g_br.focus_ctrl = -1;
}

static void handle_cmd(int cmd)
{
    struct browser_tab *T = &g_br.tabs[g_br.cur_tab];

    switch (cmd) {
    case CMD_NEWTAB:
        browser_open_tab("about:home", 1);
        break;
    case CMD_CLOSETAB:
        browser_close_tab(g_br.cur_tab);
        break;
    case CMD_OPEN_FILE: {
        char path[256];
        path[0] = '\0';
        {
            static const ui_file_type_t page_types[] = {
                { "Web pages", "text/html", ".html" },
                { "Text", "text/plain", ".txt" }
            };
            ui_file_browser_set_app("crisp-browser");
            if (ui_open_file_types(path, sizeof(path), page_types, 2) == 0 && path[0])
                browser_navigate(path, 1, 0);
        }
        break;
    }
    case CMD_SAVE_SITE:
        if (g_br.raw_doc && g_br.raw_doc_len > 0) {
            if (cache_put(g_br.cache, g_br.cur_url, g_br.cur_url, g_br.page->title,
                          g_br.raw_doc_mime, "Saved", g_br.raw_doc, g_br.raw_doc_len) == 0) {
                char msg[96];
                snprintf(msg, sizeof(msg), "Saved offline (%d KB).", (g_br.raw_doc_len + 1023) / 1024);
                browser_set_status(msg);
                browser_rebuild_sidebar();
                render_draw_sidebar();
                render_draw_toolbar();
            } else {
                browser_set_status("Could not save site offline.");
            }
        }
        break;
    case CMD_SAVE_SESS:
        session_save_dialog();
        break;
    case CMD_SETTINGS:
        settings_open();
        break;
    case CMD_QUIT:
        g_br.running = 0;
        break;
    case CMD_FOCUS_ADDR:
        clear_text_focus();
        g_br.open_dropdown = -1;
        g_br.focus_addr = 1;
        g_br.addr_tf.flags |= UI_W_FOCUSED;
        g_br.addr_tf.caret_on = 1;
        g_br.addr_tf.sel = 0;
        g_br.addr_tf.cursor = g_br.addr_tf.len;
        g_br.addr_tf.scroll_x = 0;
        render_draw_addr();
        break;
    case CMD_COPY_URL:
        ui_clip_set(UI_CLIP_TEXT, g_br.cur_url, (uint16_t)strlen(g_br.cur_url));
        browser_set_status("Copied URL to clipboard.");
        break;
    case CMD_BACK:
        if (T->hist_i > 0) {
            T->hist_i--;
            browser_navigate(T->hist[T->hist_i], 0, 0);
        }
        break;
    case CMD_FWD:
        if (T->hist_i + 1 < T->hist_n) {
            T->hist_i++;
            browser_navigate(T->hist[T->hist_i], 0, 0);
        }
        break;
    case CMD_RELOAD:
        browser_navigate(g_br.cur_url, 0, 0);
        break;
    case CMD_STOP:
        g_br.stop_flag = 1;
        break;
    case CMD_HOME:
        browser_navigate("about:home", 1, 0);
        break;
    case CMD_PROTOWEB:
        if (!browser_is_protoweb()) {
            g_br.proxy_mode = PROXY_PROTOWEB_US1;
            g_br.proxy_last_mode = PROXY_PROTOWEB_US1;
            browser_apply_proxy();
            prefs_save(&g_br.prefs);
            render_draw_crisp_proxy_btn();
            render_draw_addr();
        }
        browser_navigate("http://www.inode.com/", 1, 0);
        break;
    case CMD_CRISP_PROXY:
        if (!browser_is_crisp_proxy()) {
            if (g_br.proxy_mode >= PROXY_PROTOWEB_US1 && g_br.proxy_mode <= PROXY_CUSTOM)
                g_br.proxy_last_mode = g_br.proxy_mode;
            g_br.proxy_mode = PROXY_CRISP;
            browser_apply_proxy();
            prefs_save(&g_br.prefs);
            render_draw_crisp_proxy_btn();
            render_draw_addr();
        }
        browser_navigate("http://crisp.proxy/", 1, 0);
        break;
    case CMD_BM_ADD:
        if (bm_add(g_br.bms, g_br.page->title, g_br.cur_url) == 0) {
            browser_set_status("Bookmarked.");
            browser_rebuild_sidebar();
            render_draw_sidebar();
        } else {
            browser_set_status("Already bookmarked or list full.");
        }
        break;
    case CMD_BM_TOGGLE:
        g_br.prefs.bm_open = !g_br.prefs.bm_open;
        sync_menu_checks();
        render_compute_layout();
        browser_reflow_page();
        break;
    case CMD_SIMPLE_TOGGLE:
        g_br.prefs.simple_render = !g_br.prefs.simple_render;
        sync_menu_checks();
        render_draw_viewport();
        break;
    case CMD_IMGS_TOGGLE:
        g_br.prefs.inline_imgs = !g_br.prefs.inline_imgs;
        sync_menu_checks();
        if (g_br.prefs.inline_imgs)
            load_inline_images();
        else
            render_draw_viewport();
        break;
    case CMD_FULL: {
        ui_win_info_t wi;
        int on = 1;
        if (ui_win_info(g_br.win, &wi) == 0)
            on = (wi.state_flags & UI_WINFO_FULLSCREEN) ? 0 : 1;
        else
            on = !g_br.is_true_fs;
        ui_win_fullscreen(g_br.win, on);
        g_br.is_true_fs = on;
        g_br.is_max = on || g_br.is_max;
        if (!on && ui_win_info(g_br.win, &wi) == 0)
            g_br.is_max = (wi.state_flags & UI_WINFO_MAXIMIZED) ? 1 : 0;
        break;
    }
    case CTX_OPEN_LINK:
        if (g_br.ctx_url[0])
            browser_navigate(g_br.ctx_url, 1, 0);
        break;
    case CTX_OPEN_NEWTAB:
        if (g_br.ctx_url[0])
            browser_open_tab(g_br.ctx_url, !g_br.prefs.open_tabs_bg);
        break;
    case CTX_COPY_LINK:
        if (g_br.ctx_url[0]) {
            ui_clip_set(UI_CLIP_TEXT, g_br.ctx_url, (uint16_t)strlen(g_br.ctx_url));
            browser_set_status("Copied link URL.");
        }
        break;
    case CTX_OPEN_IMG:
        if (g_br.ctx_img_idx >= 0 && g_br.ctx_img_idx < g_br.page->nimgs &&
            g_br.page->imgs[g_br.ctx_img_idx].url[0])
            browser_navigate(g_br.page->imgs[g_br.ctx_img_idx].url, 1, 0);
        break;
    case CTX_SB_DELETE:
        if (g_br.ctx_sb_idx >= 0) {
            if (g_br.prefs.sb_mode == SB_BOOKMARKS)
                bm_del(g_br.bms, g_br.ctx_sb_idx);
            else if (g_br.prefs.sb_mode == SB_SESSIONS)
                sessions_del(g_br.sess, g_br.ctx_sb_idx);
            else
                cache_del(g_br.cache, g_br.ctx_sb_idx);
            browser_rebuild_sidebar();
            render_draw_sidebar();
        }
        break;
    default:
        break;
    }
}

/* ---- Sidebar activation ---- */

static void activate_sidebar_row(int row)
{
    int idx;
    if (row < 0 || row >= g_br.sb_list.count)
        return;
    idx = g_br.sb_map[row];

    if (g_br.prefs.sb_mode == SB_BOOKMARKS) {
        if (idx >= 0 && idx < g_br.bms->n)
            browser_navigate(g_br.bms->item[idx].url, 1, 0);
    } else if (g_br.prefs.sb_mode == SB_SESSIONS) {
        if (idx >= 0 && idx < g_br.sess->n) {
            const struct saved_session *S = &g_br.sess->item[idx];
            int i;
            g_br.ntabs = 0;
            for (i = 0; i < S->ntabs && i < SURF_TAB_MAX; i++) {
                memset(&g_br.tabs[i], 0, sizeof(g_br.tabs[i]));
                g_br.tabs[i].hist_i = -1;
                snprintf(g_br.tabs[i].url, sizeof(g_br.tabs[0].url), "%s", S->tab[i].url);
                snprintf(g_br.tabs[i].title, sizeof(g_br.tabs[0].title), "%s", S->tab[i].title);
                g_br.tabs[i].top_line = S->tab[i].top_line;
                g_br.ntabs++;
            }
            if (g_br.ntabs == 0)
                browser_open_tab("about:home", 1);
            else {
                g_br.cur_tab = (S->active >= 0 && S->active < g_br.ntabs) ? S->active : 0;
                sync_tab_labels();
                browser_navigate(g_br.tabs[g_br.cur_tab].url, 1, 1);
            }
        }
    } else {
        if (idx >= 0 && idx < g_br.cache->n)
            browser_navigate(g_br.cache->item[idx].url, 1, 1);
    }
}

/* ---- Main window event handler ---- */

static void handle_main_event(const ui_event_t *ev)
{
    int r;

    /* Global Ctrl+L / Cmd+L shortcut: focus and select-all URL bar */
    if (ev->type == UI_EV_KEY &&
        (ev->key == 0x0c ||
         ((ev->mods & (UI_MOD_CTRL | UI_MOD_CMD)) &&
          (ev->key == 'l' || ev->key == 'L')))) {
        handle_cmd(CMD_FOCUS_ADDR);
        return;
    }

    if (ev->type == UI_EV_CLOSE) {
        g_br.running = 0;
        return;
    }

    if (ev->type == UI_EV_SETTINGS) {
        settings_open();
        return;
    }

    if (ev->type == UI_EV_OPEN) {
        char arg[256];
        if (ui_app_open_arg(arg, sizeof(arg)) > 0 && arg[0])
            browser_navigate(arg, 1, 0);
        return;
    }

    if (ev->type == UI_EV_REDRAW || ev->type == UI_EV_RESIZE) {
        int was_resize = (ev->type == UI_EV_RESIZE);
        int old_cols = render_page_cols();
        ui_win_info_t wi;
        if (ui_win_info(g_br.win, &wi) == 0) {
            g_br.is_true_fs = (wi.state_flags & UI_WINFO_FULLSCREEN) ? 1 : 0;
            g_br.is_max = g_br.is_true_fs ||
                          ((wi.state_flags & UI_WINFO_MAXIMIZED) ? 1 : 0);
        }
        ui_event_t next;
        while (ui_poll_event(&next) > 0) {
            if (next.type == UI_EV_RESIZE)
                was_resize = 1;
            else if (next.type != UI_EV_REDRAW) {
                render_compute_layout();
                if (was_resize && render_page_cols() != old_cols && g_br.raw_doc)
                    browser_reflow_page();
                else
                    render_draw_all();
                handle_main_event(&next);
                return;
            }
        }
        render_compute_layout();
        if (was_resize && render_page_cols() != old_cols && g_br.raw_doc)
            browser_reflow_page();
        else
            render_draw_all();
        return;
    }

    if (ev->type == UI_EV_KEY) {
        if ((ev->mods & UI_MOD_CMD) && ev->key == ',') {
            settings_open();
            return;
        }
        if (ev->key == UI_KEY_F11 ||
            ((ev->mods & UI_MOD_CTRL) && (ev->key == 'f' || ev->key == 'F'))) {
            ui_event_t fake;
            memset(&fake, 0, sizeof(fake));
            fake.type = UI_EV_MENU;
            fake.key = CMD_FULL;
            handle_main_event(&fake);
            return;
        }
    }

    /* Shared scroll controller: preview during rapid input/drag, commit once. */
    if (ui_scroll_view_event(&g_br.vscroll_view, ev))
        return;

    if (ev->type == UI_EV_MENU) {
        handle_cmd((int)ev->key);
        return;
    }

    if (ev->type == UI_EV_CONTEXT) {
        static const ui_menu_item_t link_ctx[] = {
            { CTX_OPEN_LINK,   0, "Open Link",       0, 0, 0, 0 },
            { CTX_OPEN_NEWTAB, 0, "Open in New Tab", 0, 0, 0, 0 },
            { CTX_COPY_LINK,   0, "Copy Link URL",   0, 0, 0, 0 }
        };
        static const ui_menu_item_t img_ctx[] = {
            { CTX_OPEN_IMG,    0, "Open Picture",    0, 0, 0, 0 },
            { CTX_COPY_LINK,   0, "Copy Image URL",  0, 0, 0, 0 }
        };
        static const ui_menu_item_t sb_ctx[] = {
            { CTX_SB_DELETE,   0, "Delete",          0, 0, 0, 0 }
        };
        int lk = render_hit_link(ev->x, ev->y);
        int im = render_hit_img(ev->x, ev->y);
        g_br.ctx_url[0] = '\0';
        g_br.ctx_img_idx = -1;
        g_br.ctx_sb_idx = -1;

        if (lk >= 0 && g_br.page->links[lk].url) {
            snprintf(g_br.ctx_url, sizeof(g_br.ctx_url), "%s", g_br.page->links[lk].url);
            ui_win_set_context_menu(g_br.win, link_ctx, 3);
        } else if (im >= 0) {
            g_br.ctx_img_idx = im;
            snprintf(g_br.ctx_url, sizeof(g_br.ctx_url), "%s", g_br.page->imgs[im].url);
            ui_win_set_context_menu(g_br.win, img_ctx, 2);
        } else if (g_br.prefs.bm_open && gfx_rect_contains(&g_br.lay.sb_list_r, ev->x, ev->y)) {
            int row = g_br.sb_list.selected;
            if (row >= 0 && row < g_br.sb_list.count) {
                g_br.ctx_sb_idx = g_br.sb_map[row];
                ui_win_set_context_menu(g_br.win, sb_ctx, 1);
            }
        }
        return;
    }

    if (ev->type == UI_EV_MOUSE_MOVE) {
        if (g_br.prefs.bm_open && g_br.split.dragging) {
            if (ui_w_split_event(&g_br.lay.body_r, &g_br.split, ev) > 0) {
                g_br.prefs.bm_w = g_br.split.pos;
                render_compute_layout();
                render_draw_all();
            }
            return;
        }
        if (ev->buttons & 1) {
            if (g_br.focus_addr && ui_w_textfield_event(&g_br.lay.addr_r, &g_br.addr_tf, ev) > 0) {
                render_draw_addr();
                return;
            }
            if (g_br.focus_ctrl >= 0 && g_br.focus_ctrl < g_br.page->nctrls) {
                gfx_rect_t cr;
                if (render_ctrl_rect(g_br.focus_ctrl, &cr) &&
                    ui_w_textfield_event(&cr, &g_br.page->ctrls[g_br.focus_ctrl].nf.tf, ev) > 0) {
                    render_draw_ctrl(g_br.focus_ctrl);
                    return;
                }
            }
            if (g_br.focus_search && g_br.prefs.bm_open && g_br.prefs.sb_mode == SB_SAVED) {
                gfx_rect_t sr = gfx_rect_inset(&g_br.lay.sb_search_r, 3, 2);
                if (ui_w_textfield_event(&sr, &g_br.sb_search_tf, ev) > 0) {
                    render_draw_sidebar();
                    return;
                }
            }
        }
        render_update_cursor(ev->x, ev->y);
        return;
    }

    if (ev->type == UI_EV_MOUSE_UP) {
        if (g_br.crisp_proxy_btn_held) {
            int hit = gfx_rect_contains(&g_br.lay.crisp_proxy_btn_r, ev->x, ev->y);
            g_br.crisp_proxy_btn_held = 0;
            render_draw_crisp_proxy_btn();
            if (hit)
                browser_toggle_crisp_proxy();
            return;
        }
        if (g_br.prefs.bm_open && g_br.split.dragging) {
            ui_w_split_event(&g_br.lay.body_r, &g_br.split, ev);
            g_br.prefs.bm_w = g_br.split.pos;
            render_compute_layout();
            browser_reflow_page();
            return;
        }
        if (g_br.tb_held >= 0) {
            int btn = g_br.tb_held;
            int hit = render_tb_hit(ev->x, ev->y);
            g_br.tb_held = -1;
            render_draw_toolbar();
            if (hit == btn && render_tb_enabled(btn)) {
                if (btn == TB_SIDEBAR) handle_cmd(CMD_BM_TOGGLE);
                else if (btn == TB_BACK) handle_cmd(CMD_BACK);
                else if (btn == TB_FWD) handle_cmd(CMD_FWD);
                else if (btn == TB_RELOAD) handle_cmd(CMD_RELOAD);
                else if (btn == TB_STOP) handle_cmd(CMD_STOP);
                else if (btn == TB_HOME) handle_cmd(CMD_HOME);
                else if (btn == TB_SAVE_SITE) handle_cmd(CMD_SAVE_SITE);
            }
            return;
        }
        return;
    }

    /* Tabs-bar Crisp Proxy button press */
    if (ev->type == UI_EV_MOUSE_DOWN && gfx_rect_contains(&g_br.lay.crisp_proxy_btn_r, ev->x, ev->y)) {
        g_br.crisp_proxy_btn_held = 1;
        render_draw_crisp_proxy_btn();
        return;
    }

    /* Tab bar events (clicks + Ctrl-Tab + '+' new tab button) */
    r = ui_w_tabs_event(&g_br.lay.tab_r, &g_br.ui_tabs, ev);
    if (r == UI_TABS_EV_SELECT) {
        browser_switch_tab(g_br.ui_tabs.selected);
        return;
    } else if (r == UI_TABS_EV_CLOSE) {
        browser_close_tab(g_br.ui_tabs.selected);
        return;
    } else if (r == UI_TABS_EV_ADD) {
        handle_cmd(CMD_NEWTAB);
        return;
    }

    /* Toolbar press */
    if (ev->type == UI_EV_MOUSE_DOWN && gfx_rect_contains(&g_br.lay.tb_btns_r, ev->x, ev->y)) {
        int hit = render_tb_hit(ev->x, ev->y);
        if (hit >= 0 && render_tb_enabled(hit)) {
            g_br.tb_held = hit;
            render_draw_toolbar();
        }
        return;
    }

    /* Address bar */
    if (ev->type == UI_EV_MOUSE_DOWN && gfx_rect_contains(&g_br.lay.addr_r, ev->x, ev->y)) {
        int was_focused = g_br.focus_addr;
        int had_ctrl = (g_br.focus_ctrl >= 0);
        clear_text_focus();
        g_br.open_dropdown = -1;
        g_br.focus_addr = 1;
        g_br.addr_tf.flags |= UI_W_FOCUSED;
        g_br.addr_tf.caret_on = 1;
        if (!was_focused) {
            /* Browser exception: first single-click selects all URL text */
            g_br.addr_tf.sel = 0;
            g_br.addr_tf.cursor = g_br.addr_tf.len;
            g_br.addr_tf.scroll_x = 0;
        } else {
            /* Already focused: standard OS single/double/triple-click selection */
            ui_w_textfield_event(&g_br.lay.addr_r, &g_br.addr_tf, ev);
        }
        render_draw_addr();
        if (had_ctrl)
            render_draw_viewport();
        return;
    }
    if (g_br.focus_addr && ev->type == UI_EV_KEY) {
        if (ev->key == UI_KEY_ESC) {
            clear_text_focus();
            set_addr_text(g_br.cur_url);
            render_draw_addr();
            return;
        }
        g_br.addr_tf.flags |= UI_W_FOCUSED;
        r = ui_w_textfield_event(&g_br.lay.addr_r, &g_br.addr_tf, ev);
        if (r == 2) {
            clear_text_focus();
            render_draw_addr();
            browser_navigate(g_br.addr_buf, 1, 0);
            return;
        }
        if (r > 0) {
            /* Coalesce queued keystrokes before redrawing so rapid typing stays instant */
            ui_event_t next;
            while (ui_poll_event(&next) > 0) {
                if (next.type == UI_EV_KEY && next.win == g_br.win && next.key != UI_KEY_ESC) {
                    int r2 = ui_w_textfield_event(&g_br.lay.addr_r, &g_br.addr_tf, &next);
                    if (r2 == 2) {
                        clear_text_focus();
                        render_draw_addr();
                        browser_navigate(g_br.addr_buf, 1, 0);
                        return;
                    }
                } else {
                    render_draw_addr();
                    handle_main_event(&next);
                    return;
                }
            }
            render_draw_addr();
            return;
        }
    }

    /* Sidebar events */
    if (g_br.prefs.bm_open) {
        if (ui_w_split_event(&g_br.lay.body_r, &g_br.split, ev) > 0) {
            g_br.prefs.bm_w = g_br.split.pos;
            return;
        }
        if (ev->type == UI_EV_MOUSE_DOWN && gfx_rect_contains(&g_br.lay.sb_tabs_r, ev->x, ev->y)) {
            int sr;
            g_br.tabsb.selected = (int16_t)g_br.prefs.sb_mode;
            g_br.tabsb.list = &g_br.sb_list;
            sr = ui_w_tabsidebar_event(&g_br.lay.sb_r, &g_br.tabsb, ev);
            if (sr == UI_TABSIDE_EV_TAB && g_br.tabsb.selected != g_br.prefs.sb_mode) {
                g_br.prefs.sb_mode = g_br.tabsb.selected;
                g_br.focus_search = 0;
                browser_rebuild_sidebar();
                render_compute_layout();
                render_draw_all();
            }
            return;
        }
        if (g_br.prefs.sb_mode == SB_SESSIONS && ev->type == UI_EV_MOUSE_DOWN &&
            gfx_rect_contains(&g_br.lay.sb_action_r, ev->x, ev->y)) {
            session_save_dialog();
            return;
        }
        if (g_br.prefs.sb_mode == SB_SAVED) {
            gfx_rect_t sr = gfx_rect_inset(&g_br.lay.sb_search_r, 3, 2);
            if (ev->type == UI_EV_MOUSE_DOWN && gfx_rect_contains(&g_br.lay.sb_search_r, ev->x, ev->y)) {
                clear_text_focus();
                g_br.focus_search = 1;
                g_br.sb_search_tf.flags |= UI_W_FOCUSED;
                g_br.sb_search_tf.caret_on = 1;
                ui_w_textfield_event(&sr, &g_br.sb_search_tf, ev);
                render_draw_sidebar();
                return;
            }
            if (g_br.focus_search && ev->type == UI_EV_KEY) {
                if (ev->key == UI_KEY_ESC) {
                    clear_text_focus();
                    render_draw_sidebar();
                    return;
                }
                g_br.sb_search_tf.flags |= UI_W_FOCUSED;
                if (ui_w_textfield_event(&sr, &g_br.sb_search_tf, ev) > 0) {
                    browser_rebuild_sidebar();
                    render_draw_sidebar();
                    return;
                }
            }
        }
        if ((ev->type == UI_EV_MOUSE_DOWN || ev->type == UI_EV_DOUBLE_CLICK) &&
            gfx_rect_contains(&g_br.lay.sb_list_r, ev->x, ev->y)) {
            g_br.tabsb.selected = (int16_t)g_br.prefs.sb_mode;
            g_br.tabsb.list = &g_br.sb_list;
            r = ui_w_tabsidebar_event(&g_br.lay.sb_r, &g_br.tabsb, ev);
            if (r == UI_TABSIDE_EV_ACTIVATE || ev->type == UI_EV_DOUBLE_CLICK)
                activate_sidebar_row(g_br.sb_list.selected);
            else if (r == UI_TABSIDE_EV_LIST)
                render_draw_sidebar();
            return;
        }
    }

    /* Focused HTML form text control keyboard input */
    if (g_br.focus_ctrl >= 0 && g_br.focus_ctrl < g_br.page->nctrls && ev->type == UI_EV_KEY) {
        struct html_ctrl *C = &g_br.page->ctrls[g_br.focus_ctrl];
        gfx_rect_t cr;
        if (ev->key == UI_KEY_ESC) {
            int old_c = g_br.focus_ctrl;
            clear_text_focus();
            render_draw_ctrl(old_c);
            return;
        }
        if (render_ctrl_rect(g_br.focus_ctrl, &cr)) {
            C->nf.tf.flags |= UI_W_FOCUSED;
            r = ui_w_textfield_event(&cr, &C->nf.tf, ev);
            if (r == 2) {
                browser_submit_form(C->form_idx, -1);
                return;
            }
            if (r > 0) {
                ui_event_t next;
                while (ui_poll_event(&next) > 0) {
                    if (next.type == UI_EV_KEY && next.win == g_br.win && next.key != UI_KEY_ESC) {
                        int r2 = ui_w_textfield_event(&cr, &C->nf.tf, &next);
                        if (r2 == 2) {
                            browser_submit_form(C->form_idx, -1);
                            return;
                        }
                    } else {
                        render_draw_ctrl(g_br.focus_ctrl);
                        handle_main_event(&next);
                        return;
                    }
                }
                render_draw_ctrl(g_br.focus_ctrl);
                return;
            }
        }
    }

    /* Viewport mouse click */
    if (ev->type == UI_EV_MOUSE_DOWN && gfx_rect_contains(&g_br.lay.view_r, ev->x, ev->y)) {
        int ci, lk, im;
        int had_addr = g_br.focus_addr;

        clear_text_focus();
        if (had_addr)
            render_draw_addr();

        /* Handle open dropdown popup click first */
        if (g_br.open_dropdown >= 0 && g_br.open_dropdown < g_br.page->nctrls) {
            struct html_ctrl *C = &g_br.page->ctrls[g_br.open_dropdown];
            gfx_rect_t dr;
            if (C->type == CTRL_SELECT && render_ctrl_rect(g_br.open_dropdown, &dr)) {
                ui_dropdown_t dd;
                const char *labels[HTML_MAX_OPTS];
                int i, n = C->nopts;
                if (n > HTML_MAX_OPTS) n = HTML_MAX_OPTS;
                for (i = 0; i < n; i++)
                    labels[i] = C->opts[i].label[0] ? C->opts[i].label : C->opts[i].value;
                memset(&dd, 0, sizeof(dd));
                dd.items = labels;
                dd.count = (int16_t)n;
                dd.selected = (int16_t)C->sel_idx;
                dd.open = 1;
                if (ui_w_dropdown_event(&dr, &dd, ev) > 0) {
                    C->sel_idx = dd.selected;
                    g_br.open_dropdown = dd.open ? g_br.open_dropdown : -1;
                    render_draw_viewport();
                    return;
                }
            }
            g_br.open_dropdown = -1;
            render_draw_viewport();
        }

        ci = render_hit_ctrl(ev->x, ev->y);
        if (ci >= 0) {
            struct html_ctrl *C = &g_br.page->ctrls[ci];
            if (C->type == CTRL_TEXT || C->type == CTRL_PASSWORD || C->type == CTRL_TEXTAREA) {
                gfx_rect_t cr;
                g_br.focus_ctrl = ci;
                C->nf.tf.flags |= UI_W_FOCUSED;
                C->nf.tf.caret_on = 1;
                if (render_ctrl_rect(ci, &cr))
                    ui_w_textfield_event(&cr, &C->nf.tf, ev);
                render_draw_viewport();
            } else if (C->type == CTRL_CHECKBOX) {
                C->checked = !C->checked;
                render_draw_viewport();
            } else if (C->type == CTRL_RADIO) {
                int j;
                for (j = 0; j < g_br.page->nctrls; j++) {
                    if (g_br.page->ctrls[j].type == CTRL_RADIO &&
                        g_br.page->ctrls[j].form_idx == C->form_idx &&
                        strcmp(g_br.page->ctrls[j].name, C->name) == 0)
                        g_br.page->ctrls[j].checked = 0;
                }
                C->checked = 1;
                render_draw_viewport();
            } else if (C->type == CTRL_SUBMIT) {
                browser_submit_form(C->form_idx, ci);
            } else if (C->type == CTRL_RESET) {
                html_form_reset(g_br.page, C->form_idx);
                render_draw_viewport();
            } else if (C->type == CTRL_SELECT) {
                g_br.open_dropdown = (g_br.open_dropdown == ci) ? -1 : ci;
                render_draw_viewport();
            }
            return;
        }

        g_br.focus_ctrl = -1;
        lk = render_hit_link(ev->x, ev->y);
        if (lk >= 0 && g_br.page->links[lk].url) {
            browser_navigate(g_br.page->links[lk].url, 1, 0);
            return;
        }

        im = render_hit_img(ev->x, ev->y);
        if (im >= 0) {
            /* Linked images follow their link in this tab; plain images do
             * not spawn separate picture windows. */
            if (g_br.page->imgs[im].href[0])
                browser_navigate(g_br.page->imgs[im].href, 1, 0);
            return;
        }

        render_draw_addr();
        return;
    }

    /* Page navigation keyboard shortcuts (routed through deferred rapid-scroll) */
    if (ev->type == UI_EV_KEY) {
        int vis = render_vis_rows();
        int cur = g_br.vscroll_view.pending ? (int)g_br.vscroll.pos : g_br.top_line;
        int want = -1;
        if (ev->key == UI_KEY_DOWN || ev->key == 'j')
            want = cur + g_br.prefs.scroll_lines;
        else if (ev->key == UI_KEY_UP || ev->key == 'k')
            want = cur - g_br.prefs.scroll_lines;
        else if (ev->key == UI_KEY_PGDN || ev->key == ' ' || ev->key == UI_KEY_RIGHT)
            want = cur + (vis > 0 ? vis : 1);
        else if (ev->key == UI_KEY_PGUP || ev->key == UI_KEY_LEFT)
            want = cur - (vis > 0 ? vis : 1);
        else if (ev->key == UI_KEY_HOME)
            want = 0;
        else if (ev->key == UI_KEY_END)
            want = g_br.page->nlines;
        else if (ev->key == UI_KEY_ESC)
            g_br.stop_flag = 1;

        if (want >= 0) {
            int max_top = g_br.page->nlines - vis;
            if (max_top < 0) max_top = 0;
            if (want > max_top) want = max_top;
            render_scroll_to(want);
        }
    }
}

/* ---- Entry point ---- */

int main(int argc, char **argv)
{
    gfx_rect_t wa;
    ui_win_desc_t wd;
    ui_event_t ev;
    char open_arg[256];
    int has_open = 0;

    if (crisp_maybe_help(argc, argv, "crisp-browser"))
        return 0;

    if (ui_init() != 0)
        return 1;

    /* Large tab/index tables are heap arrays so launching the browser does not
     * zero hundreds of KB of BSS. Only opened/loaded entries are initialized. */
    g_br.tabs = (struct browser_tab *)malloc(sizeof(struct browser_tab) * SURF_TAB_MAX);
    g_br.sb_labels = (char (*)[48])malloc((size_t)CACHE_MAX * 48);
    g_br.bms = (struct bookmarks *)malloc(sizeof(*g_br.bms));
    g_br.sess = (struct session_list *)malloc(sizeof(*g_br.sess));
    g_br.cache = (struct cache_index *)malloc(sizeof(*g_br.cache));
    g_br.page = (struct html_page *)malloc(sizeof(*g_br.page));
    if (!g_br.tabs || !g_br.sb_labels || !g_br.bms || !g_br.sess ||
        !g_br.cache || !g_br.page) {
        ui_shutdown();
        return 1;
    }
    browser_page_clear(g_br.page);
    {
        struct browser_tab *T0 = &g_br.tabs[0];
        T0->url[0] = '\0';
        T0->title[0] = '\0';
        T0->top_line = 0;
        T0->loaded = 0;
        T0->has_page = 0;
        T0->layout_cols = 0;
        T0->page = NULL;
        T0->raw_doc = NULL;
        T0->raw_doc_len = 0;
        T0->raw_doc_mime[0] = '\0';
        T0->hist_n = 0;
        T0->hist_i = -1;
    }
    g_br.running = 1;
    g_br.hover_link = -1;
    g_br.hover_img = -1;
    g_br.focus_ctrl = -1;
    g_br.open_dropdown = -1;
    g_br.cur_cursor = UI_CURSOR_ARROW;

    prefs_load(&g_br.prefs);
    bm_load(g_br.bms);
    sessions_load_all(g_br.sess);
    cache_load_index(g_br.cache);

    render_init_metrics();

    ui_get_work_area(&wa);
    memset(&wd, 0, sizeof(wd));
    wd.w = (int16_t)(wa.w > 480 ? wa.w - 16 : wa.w - 8);
    wd.h = (int16_t)(wa.h > 300 ? wa.h - 16 : wa.h - 8);
    wd.x = (int16_t)(wa.x + (wa.w - wd.w) / 2);
    wd.y = (int16_t)(wa.y + (wa.h - wd.h) / 2);
    wd.title = BROWSER_TITLE;
    wd.type = UI_WIN_DOCUMENT;
    wd.min_w = 260;
    wd.min_h = 180;
    wd.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_CLOSE_BTN |
               UI_WF_MIN_BTN | UI_WF_MAX_BTN | UI_WF_FULLSCREEN_BTN |
               UI_WF_SETTINGS_BTN | UI_WF_RESIZABLE | UI_WF_MOVABLE |
               UI_WF_BORDER | UI_WF_SHADOW | UI_WF_NO_MARGIN;

    if (g_br.prefs.remember_win) {
        char wpath[160];
        if (crisp_config_app_path("crisp-browser", "window", wpath, sizeof(wpath)) == 0 &&
            crisp_config_get_int(wpath, "w", 0, 0, 4096) < 64 &&
            g_br.prefs.win_w >= 240 && g_br.prefs.win_h >= 160) {
            char body[128];
            snprintf(body, sizeof(body),
                     "x=%d\ny=%d\nw=%d\nh=%d\nmaximized=%d\nfullscreen=%d\n",
                     g_br.prefs.win_x, g_br.prefs.win_y,
                     g_br.prefs.win_w, g_br.prefs.win_h,
                     g_br.prefs.maximized ? 1 : 0,
                     (g_br.prefs.maximized && g_br.max_mode) ? 1 : 0);
            crisp_config_write(wpath, body);
        }
        ui_win_geom_restore(&wd, "crisp-browser");
    }

    g_br.win = ui_win_create(&wd);
    if (g_br.win <= 0) {
        ui_shutdown();
        return 1;
    }

    ui_win_set_icon(g_br.win, crisp_app_icon("crisp-browser"));
    if (g_br.prefs.remember_win) {
        ui_win_geom_watch(g_br.win, "crisp-browser");
        ui_win_geom_apply(g_br.win, "crisp-browser");
    }
    ui_win_set_menu(g_br.win, g_menus, 5, 0);
    ui_win_set_overflow(g_br.win, UI_OVERFLOW_CLIP);
    ui_tooltip_init(&g_br.tip, g_br.win);
    render_scroll_view_init();

    {
        ui_win_info_t wi;
        if (ui_win_info(g_br.win, &wi) == 0) {
            g_br.is_true_fs = (wi.state_flags & UI_WINFO_FULLSCREEN) ? 1 : 0;
            g_br.is_max = g_br.is_true_fs ||
                          ((wi.state_flags & UI_WINFO_MAXIMIZED) ? 1 : 0);
        }
    }

    /* Init chrome widgets */
    g_br.tb_held = -1;

    g_br.addr_tf.buf = g_br.addr_buf;
    g_br.addr_tf.cap = sizeof(g_br.addr_buf);
    browser_apply_proxy();

    g_br.sb_search_tf.buf = g_br.sb_search_buf;
    g_br.sb_search_tf.cap = sizeof(g_br.sb_search_buf);
    g_br.sb_search_tf.placeholder = "Filter saved...";

    g_br.sb_save_btn.label = "Save Session...";
    g_br.ui_status.text = g_br.status_buf;

    /* Initial tab */
    g_br.ntabs = 1;
    g_br.cur_tab = 0;
    g_br.tabs[0].hist_i = -1;
    snprintf(g_br.tabs[0].url, sizeof(g_br.tabs[0].url), "about:home");
    snprintf(g_br.tabs[0].title, sizeof(g_br.tabs[0].title), "%s", BROWSER_TITLE);
    sync_tab_labels();
    sync_menu_checks();
    browser_rebuild_sidebar();
    render_compute_layout();

    /* Determine initial page: CLI arg, ui_app_open_arg, restored session, or about:home */
    open_arg[0] = '\0';
    if (argc > 1 && argv[1] && argv[1][0]) {
        snprintf(open_arg, sizeof(open_arg), "%s", argv[1]);
        has_open = 1;
    } else if (ui_app_open_arg(open_arg, sizeof(open_arg)) > 0 && open_arg[0]) {
        has_open = 1;
    }

    if (has_open) {
        browser_navigate(open_arg, 1, 0);
    } else if (g_br.prefs.restore_tabs) {
        struct surf_session prev;
        if (surf_session_load(&prev) && prev.ntabs > 0) {
            int do_restore = 1;
            if (prev.ntabs > 1 && g_br.prefs.prompt_restore_tabs) {
                char msg[96];
                snprintf(msg, sizeof(msg), "Restore %d tabs from your last session?", prev.ntabs);
                do_restore = (ui_confirm(BROWSER_TITLE, msg) == 1);
            }
            if (do_restore) {
                int i;
                g_br.ntabs = 0;
                for (i = 0; i < prev.ntabs && i < SURF_TAB_MAX; i++) {
                    memset(&g_br.tabs[i], 0, sizeof(g_br.tabs[i]));
                    g_br.tabs[i].hist_i = -1;
                    snprintf(g_br.tabs[i].url, sizeof(g_br.tabs[0].url), "%s", prev.tab[i].url);
                    snprintf(g_br.tabs[i].title, sizeof(g_br.tabs[0].title), "%s", prev.tab[i].title);
                    g_br.tabs[i].top_line = prev.tab[i].top_line;
                    g_br.ntabs++;
                }
                g_br.cur_tab = (prev.active >= 0 && prev.active < g_br.ntabs) ? prev.active : 0;
                sync_tab_labels();
                browser_navigate(g_br.tabs[g_br.cur_tab].url, 1, 1);
            } else {
                browser_navigate("about:home", 1, 0);
            }
        } else {
            browser_navigate("about:home", 1, 0);
        }
    } else {
        browser_navigate("about:home", 1, 0);
    }

    while (g_br.running) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (pic_handle_event(&ev))
            continue;
        if (ui_tooltip_handle_event(&g_br.tip, &ev))
            continue;
        if (ev.win == g_br.win || ev.win == 0)
            handle_main_event(&ev);
    }

    if (g_br.prefs.save_tabs_on_quit) {
        int i;
        for (i = 0; i < g_br.ntabs; i++)
            cache_stage_commit(g_br.cache, i, "Saved");
    }
    browser_save_session_state();
    prefs_save(&g_br.prefs);
    cache_stage_clear_all();

    ui_tooltip_hide(&g_br.tip);
    pic_close_all();
    {
        int i;
        for (i = 0; i < g_br.ntabs; i++)
            free_tab_page(&g_br.tabs[i]);
    }
    html_free(g_br.page);
    free(g_br.page);
    free(g_br.raw_doc);
    free(g_br.tabs);
    free(g_br.sb_labels);
    free(g_br.bms);
    free(g_br.sess);
    free(g_br.cache);
    ui_win_destroy(g_br.win);
    ui_shutdown();
    return 0;
}
