/*
 * the crisp browser — native Crisp OS web browser built on NugSurf core
 */
#ifndef CRISP_BROWSER_H
#define CRISP_BROWSER_H

#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <crisp_config.h>
#include <crisp_help.h>
#include <crisp_net.h>

#include "http.h"
#include "html.h"
#include "img.h"
#include "prefs.h"
#include "bookmarks.h"
#include "cache.h"
#include "sessions.h"

#define BROWSER_TITLE    "the crisp browser"
#define ADDR_MAX         1024
#define HIST_MAX         32
#define TAB_H            20
#define TOOLBAR_H        26
#define STATUS_H         18
#define SB_HDR_H         44
#define SB_SEARCH_H      24
#define SB_SESS_BAR_H    24

enum {
    SB_BOOKMARKS = 0,
    SB_SESSIONS  = 1,
    SB_SAVED     = 2
};

enum {
    PROXY_NONE         = 0, /* Direct HTTP (default) */
    PROXY_PROTOWEB_US1 = 1, /* wayback.protoweb.org:7851 (Dallas T1) */
    PROXY_PROTOWEB_US2 = 2, /* wayback2.protoweb.org:7851 (Raleigh T1) */
    PROXY_CUSTOM       = 3, /* User-defined host:port */
    PROXY_CRISP        = 4  /* Self-hosted Crisp Proxy (HTTPS + Reader mode) */
};

enum {
    TB_SIDEBAR = 0,
    TB_BACK,
    TB_FWD,
    TB_RELOAD,
    TB_STOP,
    TB_HOME,
    TB_SAVE_SITE,
    TB_COUNT
};

#define TB_BTN_W   22
#define TB_BTN_GAP 2

struct browser_tab {
    char url[ADDR_MAX];
    char title[64];
    int  top_line;
    int  loaded;
    int  has_page;
    int  layout_cols;
    struct html_page *page;
    unsigned char *raw_doc;
    int  raw_doc_len;
    char raw_doc_mime[64];
    char hist[HIST_MAX][ADDR_MAX];
    int  hist_n;
    int  hist_i;
};

struct browser_layout {
    gfx_rect_t content;
    gfx_rect_t crisp_proxy_btn_r;
    gfx_rect_t tab_r;
    gfx_rect_t toolbar_r;
    gfx_rect_t tb_btns_r;
    gfx_rect_t addr_r;
    gfx_rect_t status_r;
    gfx_rect_t body_r;
    gfx_rect_t sb_r;
    gfx_rect_t sb_tabs_r;
    gfx_rect_t sb_label_r;
    gfx_rect_t sb_action_r;
    gfx_rect_t sb_search_r;
    gfx_rect_t sb_list_r;
    gfx_rect_t split_r;
    gfx_rect_t view_r;
    gfx_rect_t vscroll_r;
};

/* Reset only the header/count fields of an html_page. Large inline arrays
 * (links/imgs/forms/ctrls) are not cleared; consumers only inspect entries
 * below the counts, and html_parse/html_parse_plain fill them as they go. */
static inline void browser_page_clear(struct html_page *p)
{
    if (!p)
        return;
    p->title[0] = '\0';
    p->lines = NULL;
    p->lfmt = NULL;
    p->lstyle = NULL;
    p->nlines = 0;
    p->lines_cap = 0;
    p->nlinks = 0;
    p->nimgs = 0;
    p->nforms = 0;
    p->nctrls = 0;
}

struct browser_state {
    int win;
    int running;
    int loading;
    volatile int stop_flag;
    int is_max;
    int is_true_fs;
    int max_mode;   /* 0=Screen Fill, 1=True Fullscreen */

    /* Typography metrics (from kernel font info) */
    int fw;         /* mono char advance */
    int fh;         /* line row height */
    int body_fh;    /* UI_FONT_BODY height */
    int hdr_fh;     /* UI_FONT_HEADER height */

    /* Active page & raw buffer */
    struct html_page *page;
    char cur_url[ADDR_MAX];
    unsigned char *raw_doc;
    int raw_doc_len;
    char raw_doc_mime[64];
    int top_line;
    int hover_link; /* index into page.links[], or -1 */
    int hover_img;  /* index into page.imgs[], or -1 */
    int focus_addr;
    int focus_ctrl; /* index into page.ctrls[], or -1 */
    int focus_search;
    int open_dropdown; /* index into page.ctrls[] with open popup, or -1 */

    /* Tabs (heap array; initialized per opened slot) */
    struct browser_tab *tabs;
    int ntabs;
    int cur_tab;
    ui_tabs_t ui_tabs;
    const char *tab_labels[SURF_TAB_MAX];
    char tab_label_buf[SURF_TAB_MAX][28];

    /* Chrome widgets */
    int tb_held;    /* pressed toolbar button index, or -1 */
    int crisp_proxy_btn_held; /* 1 while tabs-bar Crisp Proxy button is pressed */
    char addr_buf[ADDR_MAX];
    ui_textfield_t addr_tf;
    ui_scrollbar_t vscroll;
    ui_scroll_view_t vscroll_view;
    ui_statusbar_t ui_status;
    char status_buf[128];

    /* Sidebar */
    ui_split_t split;
    ui_tabsidebar_t tabsb;
    ui_list_t sb_list;
    const char *sb_items[CACHE_MAX];
    char (*sb_labels)[48];
    int sb_map[CACHE_MAX]; /* maps visible list row -> underlying index */
    char sb_search_buf[64];
    ui_textfield_t sb_search_tf;
    ui_button_t sb_save_btn;

    /* Persistent state (index containers are heap-allocated at startup) */
    struct nugsurf_prefs prefs;
    struct bookmarks *bms;
    struct session_list *sess;
    struct cache_index *cache;

    /* Picture windows */
    struct pic pics[PIC_MAX];

    /* Context menu target */
    char ctx_url[ADDR_MAX];
    int  ctx_img_idx;
    int  ctx_sb_idx;

    /* Current cursor & hover tooltip (web page alt-text only, off by default) */
    int cur_cursor;
    int show_alt_text;
    ui_tooltip_t tip;

    /* HTTP proxy / Protoweb / Crisp Proxy state (persisted in prefs) */
    int  proxy_mode;
    int  proxy_last_mode;
    char proxy_host[128];
    int  proxy_port;
    int  proxy_bypass_local;
    char crisp_proxy_host[128];
    int  crisp_proxy_port;
    char crisp_proxy_key[64];
    int  crisp_proxy_local;          /* 0 = Server, 1 = Local auto-discover */
    char crisp_proxy_local_host[64]; /* runtime discovered LAN/local IP */
    int  crisp_proxy_local_port;

    /* Computed layout */
    struct browser_layout lay;
};

extern struct browser_state g_br;

/* storage.c */
int  strcasecmp(const char *a, const char *b);
int  strncasecmp(const char *a, const char *b, size_t n);
void browser_downloads_dir(char *out, int cap);

/* render.c */
void render_init_metrics(void);
void render_compute_layout(void);
int  render_vis_rows(void);
int  render_page_cols(void);
void render_sync_scrollbar(void);
void render_draw_all(void);
void render_draw_viewport(void);
void render_draw_rows(int r0, int r1);
void render_draw_line_range(int l0, int l1);
void render_draw_toolbar(void);
void render_draw_crisp_proxy_btn(void);
void render_draw_tabs(void);
void render_draw_status(void);
void render_draw_addr(void);
void render_draw_ctrl(int ci);
void render_draw_vscroll_only(void);
void render_draw_sidebar(void);
void render_scroll_to(int new_top);
void render_scroll_view_init(void);
void render_scroll_view_cancel(void);
void render_scroll_view_sync(void);
int  render_tb_enabled(int idx);
int  render_tb_hit(int mx, int my);
int  render_hit_link(int mx, int my);
int  render_hit_img(int mx, int my);
int  render_hit_ctrl(int mx, int my);
int  render_ctrl_rect(int ci, gfx_rect_t *out);
void render_update_cursor(int mx, int my);

/* dialogs.c */
void pic_open_url(const char *url);
void pic_open_data(const unsigned char *data, int len, const char *title);
void pic_close_all(void);
int  pic_handle_event(const ui_event_t *ev);
void download_save(const unsigned char *data, int len, const char *filename, const char *mime);
void settings_open(void);
void session_save_dialog(void);

/* main.c actions exposed to dialogs/render */
void browser_set_status(const char *msg);
void browser_apply_proxy(void);
void browser_toggle_crisp_proxy(void);
int  browser_discover_crisp_proxy(char *host_out, int host_cap, int *port_out);
int  browser_is_protoweb(void);
int  browser_is_crisp_proxy(void);
void browser_navigate(const char *raw, int push, int use_cache);
void browser_open_tab(const char *url, int switch_to);
void browser_close_tab(int idx);
void browser_switch_tab(int idx);
void browser_submit_form(int form_idx, int submit_ctrl);
void browser_rebuild_sidebar(void);
void browser_reflow_page(void);
void browser_save_session_state(void);

#endif /* CRISP_BROWSER_H */
