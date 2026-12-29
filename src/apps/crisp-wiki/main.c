/*
 * /bin/crisp-wiki — "the crisp wiki"
 *
 * Offline Wikipedia reader for the crisp OS. Corpus: /wiki (SCSI 3 FAT).
 * Prefs: ~/.config/crisp-wiki/. Packed-corpus reader plus Crisp tabs,
 * tabbed sidebar, lists, and rich text.
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <crisp_help.h>
#include <crisp_config.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/time.h>

#include "crisp_ui_icons.h"
#include "wiki.h"
#include "prefs.h"
#include "bookmarks.h"
#include "session.h"

#define RT_BLK_CAP     1024
#define RT_SPAN_CAP    2048
#define RT_LINE_CAP    4096
#define TOC_MAX        64
#define HIST_MAX       32
#define SCROLL_TIMER   0x7E01
#define SIDE_TAB_CONTENTS  0
#define SIDE_TAB_BOOKMARKS 1
#define WIKI_TITLE         "the crisp wiki"
#define WIKI_APP           "crisp-wiki"

enum {
	CMD_NEWTAB = 1,
	CMD_CLOSETAB,
	CMD_BACK,
	CMD_BOOKMARK,
	CMD_BM_DELETE,
	CMD_RANDOM,
	CMD_SEARCH,
	CMD_BOOKMARKS,
	CMD_TOC,
	CMD_SIDEBAR,
	CMD_GAME,
	CMD_GAME_END,
	CMD_SETTINGS,
	CMD_COPY,
	CMD_QUIT,
	CTX_OPEN = 100,
	CTX_NEWTAB,
	CTX_COPYLINK,
	CTX_BM_OPEN,
	CTX_BM_NEWTAB,
	CTX_BM_DELETE
};

typedef struct {
	int  used;
	int  home;
	int  entry;
	int  scroll;
	int  nhist;
	int  hist[HIST_MAX];
	char title[WIKI_TITLE_MAX];
} tab_t;

static int g_win;
static ui_metrics_t g_m;
static struct nugwiki_prefs g_prefs;
static struct wiki_pack g_pack;
static int g_pack_ok;
static struct wiki_article g_art;
static int g_art_loaded;
static struct bookmarks *g_bms;
static tab_t *g_tabs;
static int g_ntabs;
static int g_cur;
static const char *g_tab_labels[SESSION_TAB_MAX];
static ui_tabs_t g_ui_tabs;
static ui_textfield_t g_query;
static char g_query_buf[WIKI_TITLE_MAX];
static ui_list_t g_hits;
static const char *g_hit_items[WIKI_SEARCH_MAX];
static char (*g_hit_titles)[WIKI_TITLE_MAX];
static int g_hit_entry[WIKI_SEARCH_MAX];
static int g_nhits;
static int g_searched;
static ui_list_t g_bm_list;
static const char *g_bm_items[BM_MAX];
static ui_list_t g_toc_list;
static const char *g_toc_items[TOC_MAX];
static char (*g_toc_titles)[80];
static uint16_t g_toc_blk[TOC_MAX];
static int g_ntoc;
static ui_tabsidebar_t g_side;
static ui_split_t g_split;
static const gfx_icon_t *g_side_icons[2];
static const char *g_side_labels[2];
static rt_block_t *g_blks;
static rt_span_t *g_spans;
static rt_line_t *g_lines;
static rt_doc_t g_doc;
static int g_doc_built;
static ui_scrollbar_t g_sb;
static ui_scroll_defer_t g_sb_defer;
static int32_t g_scroll_y;
static char g_status[80];
static ui_statusbar_t g_st;
static ui_event_t g_replay;
static int g_replay_on;
static int g_game;
static int g_game_done;
static int g_game_clicks;
static char g_game_end[WIKI_TITLE_MAX];
static long g_game_start_ms;
static unsigned g_rng = 1;
static int g_body_font;
static int g_head_font;
static char g_body_font_name[32];
static char g_head_font_name[32];
static int g_scroll_speed;
static int g_selecting;
static int32_t g_sel_anchor;
static int g_ctx_link;
static int g_ctx_bm;
static int g_cur_cursor = UI_CURSOR_ARROW;
static char g_session_info[48];
static const int g_scroll_speed_vals[4] = { 2, 4, 8, 12 };

typedef struct {
	gfx_rect_t c;
	gfx_rect_t tab_r;
	gfx_rect_t tool_r;
	gfx_rect_t side_r;
	gfx_rect_t split_r;
	gfx_rect_t body_r;
	gfx_rect_t sb_r;
	gfx_rect_t st_r;
	int        valid;
} wiki_layout_t;

static wiki_layout_t g_lay;

static void set_cursor_fast(int cur)
{
	if (g_cur_cursor != cur) {
		g_cur_cursor = cur;
		ui_set_cursor(cur);
	}
}

static tab_t *curtab(void);

static const ui_menu_item_t g_file_items[] = {
	{ CMD_NEWTAB, 0, "New Tab", 't', UI_MOD_CMD, 0, 0 },
	{ CMD_CLOSETAB, 0, "Close Tab", 'w', UI_MOD_CMD, 0, 0 },
	{ 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
	{ CMD_QUIT, 0, "Quit", 'q', UI_MOD_CMD, 0, 0 }
};
static const ui_menu_item_t g_edit_items[] = {
	{ CMD_SEARCH, 0, "Search", 'l', UI_MOD_CMD, 0, 0 },
	{ CMD_COPY, 0, "Copy", 'c', UI_MOD_CMD, 0, 0 }
};
static const ui_menu_item_t g_go_items[] = {
	{ CMD_BACK, 0, "Back", '[', UI_MOD_CMD, 0, 0 },
	{ CMD_RANDOM, 0, "Random Article", 'r', UI_MOD_CMD, 0, 0 },
	{ 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
	{ CMD_GAME, 0, "Wiki Game...", 0, 0, 0, 0 },
	{ CMD_GAME_END, 0, "End Wiki Game", 0, 0, 0, 0 }
};
static const ui_menu_item_t g_bm_menu_items[] = {
	{ CMD_BOOKMARK, 0, "Add Bookmark", 'd', UI_MOD_CMD, 0, 0 },
	{ CMD_SIDEBAR, 0, "Toggle Sidebar", 'b', UI_MOD_CMD, 0, 0 },
	{ 0, UI_MI_SEPARATOR, "", 0, 0, 0, 0 },
	{ CMD_BOOKMARKS, 0, "Show Bookmarks", 0, 0, 0, 0 },
	{ CMD_BM_DELETE, 0, "Delete Bookmark", 0, 0, 0, 0 }
};
static const ui_menu_item_t g_view_items[] = {
	{ CMD_TOC, 0, "Contents", 0, 0, 0, 0 },
	{ CMD_SETTINGS, 0, "Settings...", ',', UI_MOD_CMD, 0, 0 }
};
static const ui_menu_t g_menus[] = {
	{ "File", g_file_items, 4 },
	{ "Edit", g_edit_items, 2 },
	{ "Go", g_go_items, 5 },
	{ "Bookmarks", g_bm_menu_items, 5 },
	{ "View", g_view_items, 2 }
};

static const char *g_start_opts[] = { "Search", "Bookmarks" };
static const char *g_click_opts[] = { "Single", "Double" };
static const char *g_speed_opts[] = { "2 lines", "4 lines", "8 lines", "12 lines" };
static const char *g_side_opts[] = { "Left", "Right" };

static long now_ms(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (long)tv.tv_sec * 1000L + tv.tv_usec / 1000L;
}

static unsigned rnd(void)
{
	g_rng = g_rng * 1103515245u + 12345u;
	return g_rng;
}

static void update_window_title(void)
{
	tab_t *t = curtab();
	char title[96];

	if (t && !t->home && t->title[0])
		snprintf(title, sizeof(title), "%s - %s", t->title, WIKI_TITLE);
	else
		snprintf(title, sizeof(title), "%s", WIKI_TITLE);
	ui_win_set_title(g_win, title);
}

static void sync_menu_checks(void)
{
	ui_win_menu_set_item_flags(g_win, CMD_SIDEBAR,
				   g_prefs.toc_open ? UI_MI_CHECKED : 0);
}

static void set_status(const char *s)
{
	strncpy(g_status, s ? s : "", sizeof(g_status) - 1);
	g_status[sizeof(g_status) - 1] = '\0';
	g_st.text = g_status;
}

static tab_t *curtab(void)
{
	if (g_cur < 0 || g_cur >= g_ntabs)
		return NULL;
	return &g_tabs[g_cur];
}

static void refresh_tabs(void)
{
	int i;
	for (i = 0; i < g_ntabs; i++)
		g_tab_labels[i] = g_tabs[i].title[0] ? g_tabs[i].title : "Search";
	g_ui_tabs.labels = g_tab_labels;
	g_ui_tabs.count = (int16_t)g_ntabs;
	g_ui_tabs.selected = (int16_t)g_cur;
	g_ui_tabs.flags = UI_W_CLOSABLE | UI_W_ADDABLE;
}

static void refresh_hits(void)
{
	int i;
	for (i = 0; i < g_nhits; i++)
		g_hit_items[i] = g_hit_titles[i];
	g_hits.items = g_hit_items;
	g_hits.count = (int16_t)g_nhits;
	if (g_hits.selected >= g_nhits)
		g_hits.selected = g_nhits > 0 ? 0 : -1;
	g_hits.row_h = 14;
}

static void refresh_bms(void)
{
	int i;
	for (i = 0; i < g_bms->n; i++)
		g_bm_items[i] = g_bms->item[i].title;
	g_bm_list.items = g_bm_items;
	g_bm_list.count = (int16_t)g_bms->n;
	if (g_bm_list.selected >= g_bms->n)
		g_bm_list.selected = g_bms->n > 0 ? 0 : -1;
	g_bm_list.row_h = 14;
}

static void refresh_toc_list(void)
{
	int i;
	for (i = 0; i < g_ntoc; i++)
		g_toc_items[i] = g_toc_titles[i];
	g_toc_list.items = g_toc_items;
	g_toc_list.count = (int16_t)g_ntoc;
	if (g_toc_list.selected >= g_ntoc)
		g_toc_list.selected = g_ntoc > 0 ? 0 : -1;
	g_toc_list.row_h = 14;
}

static void sync_sidebar_list(void)
{
	if (g_prefs.toc_tab == SIDE_TAB_BOOKMARKS)
		g_side.list = &g_bm_list;
	else
		g_side.list = &g_toc_list;
	g_side.selected = (int16_t)g_prefs.toc_tab;
	g_side.icons = g_side_icons;
	g_side.labels = g_side_labels;
	g_side.count = 2;
	g_side.extra_h = 0;
}

static int resolve_font_id(const char *name, int fallback)
{
	return gfx_font_resolve(name, fallback);
}

static void font_name_for_id(int id, char *out, int cap)
{
	gfx_font_display_name(NULL, id, out, cap);
}

static void map_legacy_fonts(void)
{
	int body = UI_FONT_BODY;
	int head = UI_FONT_HEADER;

	if (g_prefs.font == 0) {
		body = GFX_FONT_GENEVA_9;
		head = GFX_FONT_GENEVA_9;
	} else if (g_prefs.font == 2) {
		body = GFX_FONT_GENEVA_12;
		head = GFX_FONT_CHICAGO_12;
	} else if (g_prefs.font == 3) {
		body = GFX_FONT_MONACO_9;
		head = GFX_FONT_GENEVA_12;
	}
	if (!g_prefs.body_font[0])
		font_name_for_id(body, g_prefs.body_font, (int)sizeof(g_prefs.body_font));
	if (!g_prefs.head_font[0])
		font_name_for_id(head, g_prefs.head_font, (int)sizeof(g_prefs.head_font));
}

static void sync_fonts(void)
{
	map_legacy_fonts();
	strncpy(g_body_font_name, g_prefs.body_font, sizeof(g_body_font_name) - 1);
	g_body_font_name[sizeof(g_body_font_name) - 1] = '\0';
	strncpy(g_head_font_name, g_prefs.head_font, sizeof(g_head_font_name) - 1);
	g_head_font_name[sizeof(g_head_font_name) - 1] = '\0';
	g_body_font = resolve_font_id(g_body_font_name, UI_FONT_BODY);
	g_head_font = resolve_font_id(g_head_font_name, UI_FONT_HEADER);
}

static void sync_scroll_speed_idx(void)
{
	int i, best = 2, bestd = 99;
	for (i = 0; i < 4; i++) {
		int d = g_prefs.scroll_lines - g_scroll_speed_vals[i];
		if (d < 0)
			d = -d;
		if (d < bestd) {
			bestd = d;
			best = i;
		}
	}
	g_scroll_speed = best;
}

static int try_open_corpus(void)
{
	static const char *paths[] = { "/wiki", "/tmp/nugwiki_fixture", NULL };
	int i;
	wiki_pack_init(&g_pack);
	for (i = 0; paths[i]; i++) {
		if (wiki_pack_open(&g_pack, paths[i]) == 0) {
			g_pack_ok = 1;
			set_status(paths[i]);
			return 0;
		}
	}
	g_pack_ok = 0;
	set_status("No corpus at /wiki");
	return -1;
}

static void build_doc(void)
{
	uint16_t nb = 0, ns = 0;
	uint32_t i = 0;
	int cur_link = 0;

	memset(&g_doc, 0, sizeof(g_doc));
	g_doc.blocks = g_blks;
	g_doc.spans = g_spans;
	g_doc.lines = g_lines;
	g_doc.line_cap = RT_LINE_CAP;
	g_doc.sel_start = -1;
	g_doc.sel_end = -1;
	g_doc.caret = -1;
	g_doc.hover_link = 0;
	g_doc_built = 0;
	g_ntoc = 0;
	if (!g_art_loaded || !g_blks || !g_spans || !g_lines) {
		refresh_toc_list();
		return;
	}

	if (g_art.title[0] && nb < RT_BLK_CAP && ns < RT_SPAN_CAP) {
		rt_block_t *blk = &g_blks[nb++];
		rt_span_t *sp = &g_spans[ns++];
		memset(blk, 0, sizeof(*blk));
		memset(sp, 0, sizeof(*sp));
		blk->kind = RT_BLK_H1;
		blk->first_span = 0;
		blk->span_count = 1;
		blk->margin_top = 4;
		sp->text = g_art.title;
		sp->len = (uint16_t)strlen(g_art.title);
		sp->font_id = (int16_t)g_head_font;
		sp->style = GFX_TEXT_BOLD;
	}

	while (i < g_art.len && nb < RT_BLK_CAP && ns < RT_SPAN_CAP) {
		uint32_t end, p;
		uint16_t first;
		uint8_t kind = RT_BLK_PARA;
		if (g_art.text[i] == '\n') {
			i++;
			continue;
		}
		end = i;
		{
			const char *nl = (const char *)memchr(g_art.text + i, '\n',
							      (size_t)(g_art.len - i));
			end = nl ? (uint32_t)(nl - g_art.text) : g_art.len;
		}
		if (g_art.style && (g_art.style[i] & STY_HEADING)) {
			kind = RT_BLK_H2;
			if (g_ntoc < TOC_MAX) {
				uint32_t tlen = end - i;
				if (tlen > 79)
					tlen = 79;
				memcpy(g_toc_titles[g_ntoc], g_art.text + i, (size_t)tlen);
				g_toc_titles[g_ntoc][tlen] = '\0';
				g_toc_blk[g_ntoc] = nb;
				g_ntoc++;
			}
		}
		first = ns;
		p = i;
		while (p < end && ns < RT_SPAN_CAP) {
			unsigned char st = g_art.style ? g_art.style[p] : 0;
			int lk = -1;
			uint32_t run;
			rt_span_t *sp;

			if (st & STY_LINK) {
				while (cur_link < g_art.nlinks && g_art.links[cur_link].end <= p)
					cur_link++;
				if (cur_link < g_art.nlinks &&
				    p >= g_art.links[cur_link].start &&
				    p < g_art.links[cur_link].end) {
					lk = cur_link;
					run = g_art.links[cur_link].end;
					if (run > end)
						run = end;
				} else {
					run = p + 1;
				}
			} else if (g_art.style) {
				int rem = (int)(end - p);
				int rlen = crisp_find_fmt_run((const uint8_t *)(g_art.style + p),
							      rem > 32767 ? 32767 : rem, st);
				run = p + (uint32_t)(rlen > 0 ? rlen : 1);
			} else {
				run = end;
			}

			sp = &g_spans[ns++];
			memset(sp, 0, sizeof(*sp));
			sp->text = g_art.text + p;
			sp->len = (uint16_t)(run - p);
			sp->font_id = (int16_t)((kind == RT_BLK_H2) ? g_head_font : g_body_font);
			if (kind == RT_BLK_H2 || (st & STY_BOLD) || (st & STY_HEADING))
				sp->style |= GFX_TEXT_BOLD;
			if (st & STY_ITALIC)
				sp->style |= GFX_TEXT_ITALIC;
			if (lk >= 0) {
				sp->style |= GFX_TEXT_UNDERLINE;
				sp->link_id = (uint16_t)(lk + 1);
			}
			p = run;
		}
		if (ns > first) {
			rt_block_t *blk = &g_blks[nb++];
			memset(blk, 0, sizeof(*blk));
			blk->kind = kind;
			blk->first_span = first;
			blk->span_count = (uint16_t)(ns - first);
			blk->margin_top = (kind == RT_BLK_H2) ? 10 : 6;
		}
		i = end;
	}
	g_doc.block_count = nb;
	g_doc.span_count = ns;
	g_doc_built = 1;
	refresh_toc_list();
}

static void layout_doc(int width)
{
	if (!g_doc_built)
		build_doc();
	if (g_doc_built && width > 8)
		rt_layout(&g_doc, width);
	g_sb.content = g_doc.total_h > 0 ? g_doc.total_h : 1;
}

static int load_entry(int entry, int push_hist)
{
	struct wiki_idx idx;
	tab_t *t = curtab();
	int show_busy = 0;

	if (!g_pack_ok || !t)
		return -1;
	if (wiki_read_entry(&g_pack, entry, &idx) != 0)
		return -1;
	if (idx.flags & WIKI_IDX_REDIRECT) {
		entry = (int)idx.offset;
		if (wiki_read_entry(&g_pack, entry, &idx) != 0)
			return -1;
	}
	if (idx.length > 16384u) {
		show_busy = 1;
		ui_busy_begin("Loading article...", UI_BUSY_CRITICAL);
	}
	wiki_article_free(&g_art);
	wiki_article_init(&g_art);
	if (wiki_load_article_idx(&g_pack, &idx, &g_art) != 0) {
		if (show_busy)
			ui_busy_end();
		ui_alert(WIKI_TITLE, "Could not load article.");
		return -1;
	}
	g_art_loaded = 1;
	if (push_hist && t->entry >= 0 && t->nhist < HIST_MAX)
		t->hist[t->nhist++] = t->entry;
	t->home = 0;
	t->entry = entry;
	t->scroll = 0;
	strncpy(t->title, g_art.title, WIKI_TITLE_MAX - 1);
	t->title[WIKI_TITLE_MAX - 1] = '\0';
	g_scroll_y = 0;
	g_sb.pos = 0;
	g_doc.layout_w = 0;
	g_selecting = 0;
	g_lay.valid = 0;
	build_doc();
	update_window_title();
	if (show_busy)
		ui_busy_end();
	if (g_game && !g_game_done) {
		if (!push_hist)
			; /* TOC jump */
		else
			g_game_clicks++;
		if (wiki_title_cmp(g_art.title, (int)strlen(g_art.title),
				   g_game_end, (int)strlen(g_game_end)) == 0) {
			char msg[96];
			long sec = (now_ms() - g_game_start_ms) / 1000L;
			g_game_done = 1;
			snprintf(msg, sizeof(msg), "Reached %s in %d clicks, %ld s.",
				 g_game_end, g_game_clicks, sec);
			ui_alert("Wiki Game", msg);
		}
	}
	refresh_tabs();
	return 0;
}

static int open_title(const char *title, int new_tab)
{
	struct wiki_idx idx;
	int entry;

	if (!g_pack_ok || !title || !title[0])
		return -1;
	entry = wiki_find_title(&g_pack, title, &idx);
	if (entry < 0) {
		ui_alert(WIKI_TITLE, "Article not found.");
		return -1;
	}
	if (new_tab && g_ntabs < SESSION_TAB_MAX) {
		memset(&g_tabs[g_ntabs], 0, sizeof(g_tabs[0]));
		g_tabs[g_ntabs].entry = -1;
		g_cur = g_ntabs++;
	}
	return load_entry(entry, 1);
}

static void open_home(void)
{
	tab_t *t = curtab();
	if (!t)
		return;
	t->home = 1;
	t->entry = -1;
	strcpy(t->title, "Search");
	g_art_loaded = 0;
	g_ntoc = 0;
	g_lay.valid = 0;
	refresh_toc_list();
	update_window_title();
	refresh_tabs();
}

static void new_tab(void)
{
	if (g_ntabs >= SESSION_TAB_MAX)
		return;
	memset(&g_tabs[g_ntabs], 0, sizeof(g_tabs[0]));
	g_tabs[g_ntabs].home = 1;
	g_tabs[g_ntabs].entry = -1;
	strcpy(g_tabs[g_ntabs].title, "Search");
	g_cur = g_ntabs++;
	open_home();
	if (g_prefs.start_tab == START_TAB_BOOKMARKS) {
		g_prefs.toc_open = 1;
		g_prefs.toc_tab = SIDE_TAB_BOOKMARKS;
	}
}

static void close_tab(int idx)
{
	int i;
	if (idx < 0 || idx >= g_ntabs)
		return;
	for (i = idx; i < g_ntabs - 1; i++)
		g_tabs[i] = g_tabs[i + 1];
	g_ntabs--;
	if (g_ntabs <= 0) {
		g_ntabs = 0;
		new_tab();
		return;
	}
	if (g_cur >= g_ntabs)
		g_cur = g_ntabs - 1;
	if (g_tabs[g_cur].home)
		open_home();
	else
		load_entry(g_tabs[g_cur].entry, 0);
}

static void switch_tab(int idx)
{
	tab_t *t;
	if (idx < 0 || idx >= g_ntabs)
		return;
	if (!g_tabs[g_cur].home)
		g_tabs[g_cur].scroll = (int)g_scroll_y;
	g_cur = idx;
	t = curtab();
	if (t->home)
		open_home();
	else {
		load_entry(t->entry, 0);
		g_scroll_y = t->scroll;
		g_sb.pos = t->scroll;
	}
}

static void do_search(void)
{
	g_nhits = 0;
	g_searched = 1;
	if (!g_pack_ok || !g_query_buf[0]) {
		refresh_hits();
		return;
	}
	g_nhits = wiki_search_prefix(&g_pack, g_query_buf,
				     g_hit_titles, g_hit_entry, WIKI_SEARCH_MAX);
	g_hits.selected = g_nhits > 0 ? 0 : -1;
	refresh_hits();
	set_status(g_nhits ? "Select a title" : "No matches");
}

static void do_back(void)
{
	tab_t *t = curtab();
	if (!t || t->home)
		return;
	if (t->nhist > 0) {
		int prev = t->hist[--t->nhist];
		load_entry(prev, 0);
		return;
	}
	open_home();
}

static void do_random(void)
{
	int tries, entry;
	struct wiki_idx e;
	if (!g_pack_ok)
		return;
	for (tries = 0; tries < 32; tries++) {
		entry = (int)(rnd() % (g_pack.meta.n_entries ? g_pack.meta.n_entries : 1));
		if (wiki_read_entry(&g_pack, entry, &e) != 0)
			continue;
		if (e.flags & WIKI_IDX_REDIRECT)
			continue;
		if (g_prefs.random_new_tab && g_ntabs < SESSION_TAB_MAX) {
			memset(&g_tabs[g_ntabs], 0, sizeof(g_tabs[0]));
			g_tabs[g_ntabs].entry = -1;
			g_cur = g_ntabs++;
		}
		load_entry(entry, 1);
		return;
	}
}

static void start_game(void)
{
	char start[WIKI_TITLE_MAX];
	char end[WIKI_TITLE_MAX];
	start[0] = '\0';
	end[0] = '\0';
	if (ui_prompt("Wiki Game", "Start article", start, (int)sizeof(start)) != 0)
		return;
	if (ui_prompt("Wiki Game", "Target article", end, (int)sizeof(end)) != 0)
		return;
	if (!start[0] || !end[0])
		return;
	g_game = 1;
	g_game_done = 0;
	g_game_clicks = 0;
	strncpy(g_game_end, end, WIKI_TITLE_MAX - 1);
	g_game_end[WIKI_TITLE_MAX - 1] = '\0';
	g_game_start_ms = now_ms();
	open_title(start, 0);
}

static void capture_window_geom(void)
{
	/* Window geometry is stored by ui_win_geom_watch(). */
}

static void save_session_if_needed(void)
{
	struct session_state s;
	int i;
	capture_window_geom();
	strncpy(g_prefs.body_font, g_body_font_name, sizeof(g_prefs.body_font) - 1);
	strncpy(g_prefs.head_font, g_head_font_name, sizeof(g_prefs.head_font) - 1);
	prefs_save(&g_prefs);
	if (!g_prefs.save_tabs)
		return;
	session_clear(&s);
	s.ntabs = g_ntabs;
	s.toc_open = g_prefs.toc_open;
	for (i = 0; i < g_ntabs; i++) {
		s.tab[i].entry = g_tabs[i].home ? -1 : g_tabs[i].entry;
		s.tab[i].scroll_off = (unsigned)g_tabs[i].scroll;
		strncpy(s.tab[i].title, g_tabs[i].title, WIKI_TITLE_MAX - 1);
	}
	session_save(&s);
}

static void restore_session(void)
{
	struct session_state s;
	int i;
	if (!g_prefs.save_tabs || session_load(&s) != 0) {
		new_tab();
		return;
	}
	g_ntabs = 0;
	for (i = 0; i < s.ntabs && i < SESSION_TAB_MAX; i++) {
		memset(&g_tabs[i], 0, sizeof(g_tabs[0]));
		strncpy(g_tabs[i].title, s.tab[i].title, WIKI_TITLE_MAX - 1);
		g_tabs[i].entry = s.tab[i].entry;
		g_tabs[i].scroll = (int)s.tab[i].scroll_off;
		g_tabs[i].home = (s.tab[i].entry < 0);
		g_ntabs++;
	}
	if (g_ntabs <= 0) {
		new_tab();
		return;
	}
	g_cur = 0;
	switch_tab(0);
}

static void draw(void);

static void request_redraw(void)
{
	ui_win_invalidate(g_win, 0);
}

static void apply_article_fonts(void)
{
	sync_fonts();
	if (g_art_loaded) {
		g_doc_built = 0;
		g_doc.layout_w = 0;
		build_doc();
	}
}

static void on_settings_changed(void *ctx)
{
	(void)ctx;
	if (g_scroll_speed < 0)
		g_scroll_speed = 0;
	if (g_scroll_speed > 3)
		g_scroll_speed = 3;
	g_prefs.scroll_lines = g_scroll_speed_vals[g_scroll_speed];
	strncpy(g_prefs.body_font, g_body_font_name, sizeof(g_prefs.body_font) - 1);
	g_prefs.body_font[sizeof(g_prefs.body_font) - 1] = '\0';
	strncpy(g_prefs.head_font, g_head_font_name, sizeof(g_prefs.head_font) - 1);
	g_prefs.head_font[sizeof(g_prefs.head_font) - 1] = '\0';
	apply_article_fonts();
	g_lay.valid = 0;
	prefs_save(&g_prefs);
	sync_menu_checks();
	request_redraw();
}

static void on_settings_redraw(void *ctx)
{
	(void)ctx;
	draw();
}

static void open_settings(void)
{
	ui_setting_item_t gen_items[5];
	ui_setting_item_t read_items[4];
	ui_setting_item_t look_items[7];
	ui_setting_item_t sess_items[3];
	ui_setting_page_t pages[4];
	ui_settings_desc_t d;

	sync_scroll_speed_idx();
	sync_fonts();
	snprintf(g_session_info, sizeof(g_session_info), "%d tab%s open",
		 g_ntabs, g_ntabs == 1 ? "" : "s");

	memset(gen_items, 0, sizeof(gen_items));
	gen_items[0].kind = UI_SET_HEADER;
	gen_items[0].label = "Startup";
	gen_items[1].kind = UI_SET_RADIO;
	gen_items[1].nopts = 2;
	gen_items[1].label = "Start tab";
	gen_items[1].int_val = &g_prefs.start_tab;
	gen_items[1].opts = g_start_opts;
	gen_items[2].kind = UI_SET_CHECK;
	gen_items[2].label = "Random in new tab";
	gen_items[2].int_val = &g_prefs.random_new_tab;
	gen_items[3].kind = UI_SET_CHECK;
	gen_items[3].label = "Save tabs on quit";
	gen_items[3].int_val = &g_prefs.save_tabs;

	memset(read_items, 0, sizeof(read_items));
	read_items[0].kind = UI_SET_HEADER;
	read_items[0].label = "Scrolling";
	read_items[1].kind = UI_SET_RADIO;
	read_items[1].nopts = 4;
	read_items[1].label = "Scroll speed";
	read_items[1].int_val = &g_scroll_speed;
	read_items[1].opts = g_speed_opts;
	read_items[2].kind = UI_SET_RADIO;
	read_items[2].nopts = 2;
	read_items[2].label = "Link click";
	read_items[2].int_val = &g_prefs.link_click;
	read_items[2].opts = g_click_opts;

	memset(look_items, 0, sizeof(look_items));
	look_items[0].kind = UI_SET_HEADER;
	look_items[0].label = "Fonts";
	look_items[1].kind = UI_SET_FONT;
	look_items[1].label = "Body Font:";
	look_items[1].str_val = g_body_font_name;
	look_items[1].str_cap = (int)sizeof(g_body_font_name);
	look_items[1].fallback = UI_FONT_BODY;
	look_items[2].kind = UI_SET_FONT;
	look_items[2].label = "Heading Font:";
	look_items[2].str_val = g_head_font_name;
	look_items[2].str_cap = (int)sizeof(g_head_font_name);
	look_items[2].fallback = UI_FONT_HEADER;
	look_items[3].kind = UI_SET_HEADER;
	look_items[3].label = "Sidebar";
	look_items[4].kind = UI_SET_CHECK;
	look_items[4].label = "Dark mode";
	look_items[4].int_val = &g_prefs.dark_mode;
	look_items[5].kind = UI_SET_RADIO;
	look_items[5].nopts = 2;
	look_items[5].label = "Sidebar side";
	look_items[5].int_val = &g_prefs.toc_side;
	look_items[5].opts = g_side_opts;
	look_items[6].kind = UI_SET_CHECK;
	look_items[6].label = "Show sidebar";
	look_items[6].int_val = &g_prefs.toc_open;

	memset(sess_items, 0, sizeof(sess_items));
	sess_items[0].kind = UI_SET_HEADER;
	sess_items[0].label = "Session";
	sess_items[1].kind = UI_SET_CHECK;
	sess_items[1].label = "Save tabs on quit";
	sess_items[1].int_val = &g_prefs.save_tabs;
	sess_items[2].kind = UI_SET_INFO;
	sess_items[2].label = "Open tabs";
	sess_items[2].str_val = g_session_info;
	sess_items[2].str_cap = (int)sizeof(g_session_info);

	pages[0].title = "General";
	pages[0].items = gen_items;
	pages[0].nitems = 4;
	pages[1].title = "Reading";
	pages[1].items = read_items;
	pages[1].nitems = 3;
	pages[2].title = "Appearance";
	pages[2].items = look_items;
	pages[2].nitems = 7;
	pages[3].title = "Session";
	pages[3].items = sess_items;
	pages[3].nitems = 3;

	memset(&d, 0, sizeof(d));
	d.title = "the crisp wiki settings";
	d.parent_win = g_win;
	d.pages = pages;
	d.npages = 4;
	d.on_change = on_settings_changed;
	d.redraw_parent = on_settings_redraw;
	ui_settings_run(&d);
	on_settings_changed(NULL);
	request_redraw();
}

static void follow_link(int link_id, int new_tab);
static void handle_cmd(int cmd);

static int handle_app_shortcut(const ui_event_t *ev)
{
	if (ev->type != UI_EV_KEY || !(ev->mods & UI_MOD_CMD))
		return 0;
	if (ev->key == 't' || ev->key == 'T') {
		handle_cmd(CMD_NEWTAB);
		return 1;
	}
	if (ev->key == 'w' || ev->key == 'W') {
		handle_cmd(CMD_CLOSETAB);
		return 1;
	}
	if (ev->key == 'd' || ev->key == 'D') {
		handle_cmd(CMD_BOOKMARK);
		return 1;
	}
	if (ev->key == 'c' || ev->key == 'C') {
		handle_cmd(CMD_COPY);
		return 1;
	}
	if (ev->key == 'b' || ev->key == 'B') {
		handle_cmd(CMD_SIDEBAR);
		return 1;
	}
	if (ev->key == 'l' || ev->key == 'L') {
		handle_cmd(CMD_SEARCH);
		return 1;
	}
	if (ev->key == 'r' || ev->key == 'R') {
		handle_cmd(CMD_RANDOM);
		return 1;
	}
	if (ev->key == '[') {
		handle_cmd(CMD_BACK);
		return 1;
	}
	if (ev->key == ',') {
		handle_cmd(CMD_SETTINGS);
		return 1;
	}
	return 0;
}

static void handle_cmd(int cmd)
{
	tab_t *t = curtab();
	switch (cmd) {
	case CMD_NEWTAB:
		new_tab();
		break;
	case CMD_CLOSETAB:
		close_tab(g_cur);
		break;
	case CMD_BACK:
		do_back();
		break;
	case CMD_COPY:
		if (g_art_loaded)
			rt_copy_selection(&g_doc);
		break;
	case CMD_BOOKMARK:
		if (t && !t->home && g_art_loaded) {
			int r = bm_add(g_bms, g_art.title);
			set_status(r == 0 ? "Bookmarked" : "Already bookmarked");
			refresh_bms();
		}
		break;
	case CMD_BM_DELETE:
		if (g_bm_list.selected >= 0 && g_bm_list.selected < g_bms->n) {
			bm_del(g_bms, g_bm_list.selected);
			refresh_bms();
		}
		break;
	case CMD_RANDOM:
		do_random();
		break;
	case CMD_SEARCH:
		if (g_game)
			break;
		open_home();
		break;
	case CMD_BOOKMARKS:
		if (g_game)
			break;
		g_prefs.toc_open = 1;
		g_prefs.toc_tab = SIDE_TAB_BOOKMARKS;
		g_lay.valid = 0;
		refresh_bms();
		sync_menu_checks();
		break;
	case CMD_TOC:
		g_prefs.toc_open = 1;
		g_prefs.toc_tab = SIDE_TAB_CONTENTS;
		g_lay.valid = 0;
		sync_menu_checks();
		break;
	case CMD_SIDEBAR:
		g_prefs.toc_open = !g_prefs.toc_open;
		g_lay.valid = 0;
		sync_menu_checks();
		break;
	case CMD_GAME:
		start_game();
		break;
	case CMD_GAME_END:
		g_game = 0;
		g_game_done = 0;
		break;
	case CMD_SETTINGS:
		open_settings();
		break;
	case CMD_QUIT:
		save_session_if_needed();
		ui_win_destroy(g_win);
		break;
	case CTX_OPEN:
		if (g_ctx_link > 0)
			follow_link(g_ctx_link, 0);
		break;
	case CTX_NEWTAB:
		if (g_ctx_link > 0)
			follow_link(g_ctx_link, 1);
		break;
	case CTX_COPYLINK:
		if (g_ctx_link > 0) {
			char title[WIKI_TITLE_MAX];
			if (wiki_link_title(&g_art, g_ctx_link - 1, title, (int)sizeof(title)) >= 0)
				ui_clip_set(UI_CLIP_TEXT, title, (uint16_t)strlen(title));
		}
		break;
	case CTX_BM_OPEN:
		if (g_ctx_bm >= 0 && g_ctx_bm < g_bms->n)
			open_title(g_bms->item[g_ctx_bm].title, 0);
		break;
	case CTX_BM_NEWTAB:
		if (g_ctx_bm >= 0 && g_ctx_bm < g_bms->n)
			open_title(g_bms->item[g_ctx_bm].title, 1);
		break;
	case CTX_BM_DELETE:
		if (g_ctx_bm >= 0 && g_ctx_bm < g_bms->n) {
			bm_del(g_bms, g_ctx_bm);
			refresh_bms();
		}
		break;
	default:
		break;
	}
}

static void layout_rects(const gfx_rect_t *c, gfx_rect_t *tab_r, gfx_rect_t *tool_r,
			 gfx_rect_t *side_r, gfx_rect_t *split_r, gfx_rect_t *body_r,
			 gfx_rect_t *sb_r, gfx_rect_t *st_r)
{
	gfx_rect_t rem = *c;
	int home = !curtab() || curtab()->home;
	int toc_w;

	*tab_r = gfx_rect_split_top(&rem, 18, 0);
	if (home)
		*tool_r = gfx_rect_split_top(&rem, 20, 1);
	else
		memset(tool_r, 0, sizeof(*tool_r));
	*st_r = gfx_rect_split_bottom(&rem, 14, 0);
	memset(side_r, 0, sizeof(*side_r));
	memset(split_r, 0, sizeof(*split_r));
	memset(sb_r, 0, sizeof(*sb_r));

	if (g_prefs.toc_open && rem.w > TOC_W_MIN + 80) {
		toc_w = g_prefs.toc_w;
		if (toc_w < TOC_W_MIN)
			toc_w = TOC_W_MIN;
		if (toc_w > TOC_W_MAX)
			toc_w = TOC_W_MAX;
		if (toc_w > rem.w - 80)
			toc_w = rem.w - 80;
		g_prefs.toc_w = toc_w;
		*split_r = rem;
		g_split.min_a = TOC_W_MIN;
		g_split.min_b = 80;
		if (g_prefs.toc_side == TOC_SIDE_RIGHT) {
			*side_r = gfx_rect_split_right(&rem, toc_w, 0);
			gfx_rect_split_right(&rem, 4, 0);
			g_split.pos = (int16_t)rem.w;
		} else {
			*side_r = gfx_rect_split_left(&rem, toc_w, 0);
			gfx_rect_split_left(&rem, 4, 0);
			g_split.pos = (int16_t)toc_w;
		}
		sync_sidebar_list();
		ui_w_tabsidebar_layout(side_r, &g_side);
	}
	if (!home)
		*sb_r = gfx_rect_split_right(&rem, (int)g_m.scrollbar_w, 0);
	*body_r = rem;
}

static int ensure_layout(void)
{
	if (g_lay.valid)
		return 0;
	if (ui_win_content(g_win, &g_lay.c) != 0)
		return -1;
	layout_rects(&g_lay.c, &g_lay.tab_r, &g_lay.tool_r, &g_lay.side_r,
		     &g_lay.split_r, &g_lay.body_r, &g_lay.sb_r, &g_lay.st_r);
	g_lay.valid = 1;
	return 0;
}

static void sync_article_layout(const gfx_rect_t *body_r)
{
	int32_t max_y;
	int want_w = body_r->w - 8;

	if (want_w < 24)
		want_w = 24;
	if (!g_doc_built || g_doc.layout_w != (uint16_t)want_w)
		layout_doc(want_w);
	g_sb.viewport = body_r->h;
	g_sb.content = g_doc.total_h > 0 ? g_doc.total_h : 1;
	max_y = g_doc.total_h - body_r->h;
	if (max_y < 0)
		max_y = 0;
	if (g_scroll_y > max_y)
		g_scroll_y = max_y;
	if (g_scroll_y < 0)
		g_scroll_y = 0;
	g_sb.pos = g_scroll_y;
}

static void draw_article_pane(const gfx_rect_t *body_r)
{
	if (gfx_push_clip(body_r) == 0) {
		rt_draw(&g_doc, body_r, g_scroll_y);
		if (g_prefs.dark_mode)
			gfx_invert_rect(body_r);
		gfx_pop_clip();
	}
}

/* Redraw only the visible lines containing link_a or link_b (for hover feedback). */
static void redraw_link_lines(const gfx_rect_t *body_r, uint16_t link_a, uint16_t link_b)
{
	int i;
	int32_t view_bot = g_scroll_y + (int32_t)body_r->h;

	if (g_doc.line_count == 0 || ui_win_begin_scroll(g_win) != 0)
		return;

	for (i = 0; i < (int)g_doc.line_count; i++) {
		const rt_line_t *ln = &g_doc.lines[i];
		uint16_t s;
		int hit = 0;

		if (ln->y + (int32_t)ln->h <= g_scroll_y)
			continue;
		if (ln->y >= view_bot)
			break;
		for (s = ln->start_span; s <= ln->end_span && s < g_doc.span_count; s++) {
			uint16_t lid = g_doc.spans[s].link_id;
			if (lid != 0 && (lid == link_a || lid == link_b)) {
				hit = 1;
				break;
			}
		}
		if (hit) {
			gfx_rect_t lr;
			int32_t sy = (int32_t)body_r->y + (ln->y - g_scroll_y);
			int32_t ey = sy + (int32_t)ln->h;
			if (sy < body_r->y)
				sy = body_r->y;
			if (ey > body_r->y + body_r->h)
				ey = body_r->y + body_r->h;
			if (ey > sy) {
				lr.x = body_r->x;
				lr.y = (int16_t)sy;
				lr.w = body_r->w;
				lr.h = (int16_t)(ey - sy);
				if (gfx_push_clip(&lr) == 0) {
					gfx_fill_rect(&lr, GFX_PAT_WHITE);
					rt_draw(&g_doc, &lr, g_scroll_y + (int32_t)(lr.y - body_r->y));
					if (g_prefs.dark_mode)
						gfx_invert_rect(&lr);
					gfx_pop_clip();
				}
			}
		}
	}
	ui_win_end_draw();
}

static void draw(void)
{
	tab_t *t = curtab();
	int home = !t || t->home;

	if (ui_win_begin_draw(g_win) != 0)
		return;
	g_lay.valid = 0;
	if (ensure_layout() != 0) {
		ui_win_end_draw();
		return;
	}
	if (!home) {
		ui_scroll_defer_cancel(&g_sb_defer);
		sync_article_layout(&g_lay.body_r);
		ui_scroll_defer_sync(&g_sb_defer, g_scroll_y);
	}
	do {
		gfx_fill_rect(&g_lay.c, GFX_PAT_WHITE);
		refresh_tabs();
		ui_w_tabs_draw(&g_lay.tab_r, &g_ui_tabs);
		if (home) {
			g_query.caret_on = 1;
			ui_w_textfield_draw(&g_lay.tool_r, &g_query);
			ui_w_list_draw(&g_lay.body_r, &g_hits);
		} else {
			draw_article_pane(&g_lay.body_r);
			ui_draw_scrollbar(&g_lay.sb_r, &g_sb);
		}
		if (g_lay.side_r.w > 0) {
			sync_sidebar_list();
			ui_w_tabsidebar_draw(&g_lay.side_r, &g_side);
			if (g_prefs.toc_tab == SIDE_TAB_CONTENTS && g_ntoc <= 0 &&
			    g_side.list_r.w > 0) {
				gfx_draw_text(g_side.list_r.x + 6, g_side.list_r.y + 6,
					      home ? "No contents" : "No headings");
			}
			if (g_lay.split_r.w > 0)
				ui_w_split_draw(&g_lay.split_r, &g_split);
		}
		ui_w_statusbar_draw(&g_lay.st_r, &g_st);
	} while (ui_win_more_draw(g_win));
	ui_win_end_draw();
}

static void draw_query_fast(void)
{
	if (ensure_layout() != 0)
		return;
	g_query.caret_on = 1;
	if (ui_win_begin_scroll(g_win) == 0) {
		ui_w_textfield_draw(&g_lay.tool_r, &g_query);
		ui_win_end_draw();
	} else {
		request_redraw();
	}
}

static void draw_scroll_preview(const gfx_rect_t *sb_r)
{
	if (sb_r->w <= 0 || ui_win_begin_scroll(g_win) != 0)
		return;
	ui_draw_scrollbar(sb_r, &g_sb);
	ui_win_end_draw();
}

static int32_t article_page_delta(const gfx_rect_t *body_r)
{
	int line_h = 12;
	int keep;

	if (g_doc.line_count > 0 && g_doc.lines[0].h > 0)
		line_h = (int)g_doc.lines[0].h;
	keep = line_h * 2;
	if (body_r->h > keep)
		return (int32_t)(body_r->h - keep);
	return body_r->h > 1 ? (int32_t)(body_r->h - 1) : 1;
}

static int article_scroll_delta(uint16_t key, int32_t page, int32_t *delta)
{
	if (key == ' ' || key == 'j' || key == UI_KEY_PGDN) {
		*delta = page;
		return 1;
	}
	if (key == 'k' || key == UI_KEY_PGUP) {
		*delta = -page;
		return 1;
	}
	if (key == UI_KEY_DOWN) {
		*delta = 12 * g_prefs.scroll_lines;
		return 1;
	}
	if (key == UI_KEY_UP) {
		*delta = -12 * g_prefs.scroll_lines;
		return 1;
	}
	return 0;
}

static void scroll_article_to(int32_t new_y, const gfx_rect_t *body_r,
			     const gfx_rect_t *sb_r)
{
	int32_t old_y = g_scroll_y;
	int32_t dy;

	sync_article_layout(body_r);
	if (new_y < 0)
		new_y = 0;
	if (new_y > g_doc.total_h - body_r->h)
		new_y = g_doc.total_h - body_r->h;
	if (new_y < 0)
		new_y = 0;
	g_scroll_y = new_y;
	g_sb.pos = new_y;
	ui_scroll_defer_sync(&g_sb_defer, new_y);
	if (new_y == old_y) {
		draw_scroll_preview(sb_r);
		return;
	}
	dy = new_y - old_y;
	if (ui_win_begin_scroll(g_win) == 0) {
		if (!g_prefs.dark_mode) {
			rt_scroll(&g_doc, body_r, old_y, new_y);
		} else if (dy >= (int32_t)body_r->h || dy <= -(int32_t)body_r->h) {
			gfx_fill_rect(body_r, GFX_PAT_WHITE);
			draw_article_pane(body_r);
		} else {
			gfx_rect_t strip;
			int32_t strip_scroll;
			gfx_scroll_rect(body_r, 0, (int)(-dy));
			strip.x = body_r->x;
			strip.w = body_r->w;
			if (dy > 0) {
				strip.y = (int16_t)(body_r->y + body_r->h - dy);
				strip.h = (int16_t)dy;
			} else {
				strip.y = body_r->y;
				strip.h = (int16_t)(-dy);
			}
			strip_scroll = new_y + (int32_t)(strip.y - body_r->y);
			if (gfx_push_clip(&strip) == 0) {
				gfx_fill_rect(&strip, GFX_PAT_WHITE);
				rt_draw(&g_doc, &strip, strip_scroll);
				gfx_invert_rect(&strip);
				gfx_pop_clip();
			}
		}
		ui_draw_scrollbar(sb_r, &g_sb);
		ui_win_end_draw();
	} else {
		request_redraw();
	}
}

static void defer_article_scroll(int32_t new_y, const gfx_rect_t *body_r,
				const gfx_rect_t *sb_r)
{
	int32_t max_y;
	int sres;

	sync_article_layout(body_r);
	max_y = g_doc.total_h - body_r->h;
	if (max_y < 0)
		max_y = 0;
	if (new_y < 0)
		new_y = 0;
	if (new_y > max_y)
		new_y = max_y;

	sres = ui_scroll_defer_notify(&g_sb_defer, &g_sb, new_y);
	if (sres == UI_SCROLL_DEFER)
		draw_scroll_preview(sb_r);
	else
		scroll_article_to(g_sb.pos, body_r, sb_r);
}

static void commit_article_scroll(const gfx_rect_t *body_r, const gfx_rect_t *sb_r)
{
	if (g_sb_defer.pending || g_sb.pos != g_scroll_y)
		scroll_article_to(g_sb.pos, body_r, sb_r);
}

static void activate_search(void)
{
	if (!g_searched)
		do_search();
	else if (g_hits.selected >= 0 && g_hits.selected < g_nhits)
		load_entry(g_hit_entry[g_hits.selected], 1);
	request_redraw();
}

static int handle_query_event(const gfx_rect_t *tool_r, const ui_event_t *ev)
{
	int r = ui_w_textfield_event(tool_r, &g_query, ev);

	if (r == 2) {
		activate_search();
		return 1;
	}
	if (r <= 0)
		return 0;

	if (ev->type == UI_EV_KEY)
		g_searched = 0;

	if (ev->type == UI_EV_KEY) {
		ui_event_t next;
		while (ui_poll_event(&next) > 0) {
			if (next.type == UI_EV_KEY && next.win == (uint16_t)g_win &&
			    next.key != UI_KEY_ESC && !(next.mods & UI_MOD_CMD)) {
				int r2 = ui_w_textfield_event(tool_r, &g_query, &next);
				if (r2 == 2) {
					activate_search();
					return 1;
				}
			} else {
				draw_query_fast();
				g_replay = next;
				g_replay_on = 1;
				return 1;
			}
		}
	}

	draw_query_fast();
	return 1;
}

static void follow_link(int link_id, int new_tab)
{
	char title[WIKI_TITLE_MAX];
	if (g_game && new_tab)
		return;
	if (wiki_link_title(&g_art, link_id - 1, title, (int)sizeof(title)) < 0)
		return;
	open_title(title, new_tab);
}

static void jump_toc(int idx, const gfx_rect_t *body_r, const gfx_rect_t *sb_r)
{
	int32_t jump = 0;
	int i;
	uint16_t target_blk;

	if (idx < 0 || idx >= g_ntoc)
		return;
	sync_article_layout(body_r);
	target_blk = g_toc_blk[idx];
	for (i = 0; i < (int)g_doc.line_count; i++) {
		if (g_doc.lines[i].block_idx >= target_blk) {
			jump = g_doc.lines[i].y;
			break;
		}
	}
	scroll_article_to(jump, body_r, sb_r);
}

static void apply_split_width(const gfx_rect_t *split_r)
{
	int toc_w;
	if (split_r->w <= 0)
		return;
	if (g_prefs.toc_side == TOC_SIDE_RIGHT)
		toc_w = split_r->w - g_split.pos - 4;
	else
		toc_w = g_split.pos;
	if (toc_w < TOC_W_MIN)
		toc_w = TOC_W_MIN;
	if (toc_w > TOC_W_MAX)
		toc_w = TOC_W_MAX;
	g_prefs.toc_w = toc_w;
	g_lay.valid = 0;
}

static int run_selftest(void)
{
	struct wiki_idx idx;
	char link[WIKI_TITLE_MAX];
	const char *queries[3];
	int qi, entry, i, found_link;
	int nfail = 0;

	queries[0] = "Cat";
	queries[1] = "Alpha";
	queries[2] = NULL;

	prefs_load(&g_prefs);
	bm_load(g_bms);
	wiki_article_init(&g_art);
	if (try_open_corpus() != 0) {
		puts("crisp-wiki-selftest: FAIL no corpus");
		return 1;
	}
	printf("crisp-wiki-selftest: corpus %s entries %u\n",
	       g_pack.dir, (unsigned)g_pack.meta.n_entries);

	entry = -1;
	for (qi = 0; queries[qi]; qi++) {
		int lo = wiki_prefix_lower(&g_pack, queries[qi]);
		if (wiki_read_entry(&g_pack, lo, &idx) == 0 &&
		    wiki_read_title(&g_pack, &idx, link, (int)sizeof(link)) > 0)
			printf("crisp-wiki-selftest: prefix %s -> %s\n", queries[qi], link);
		entry = wiki_find_title(&g_pack, queries[qi], &idx);
		if (entry >= 0)
			break;
	}
	if (entry < 0) {
		puts("crisp-wiki-selftest: FAIL search");
		wiki_pack_close(&g_pack);
		return 1;
	}
	if (wiki_load_article(&g_pack, entry, &g_art) != 0) {
		puts("crisp-wiki-selftest: FAIL open");
		wiki_pack_close(&g_pack);
		return 1;
	}
	printf("crisp-wiki-selftest: opened %s (%u bytes, %d links)\n",
	       g_art.title, (unsigned)g_art.len, g_art.nlinks);

	found_link = 0;
	for (i = 0; i < g_art.nlinks; i++) {
		if (wiki_link_title(&g_art, i, link, (int)sizeof(link)) < 0)
			continue;
		if (wiki_find_title(&g_pack, link, &idx) < 0)
			continue;
		found_link = 1;
		printf("crisp-wiki-selftest: follow %s\n", link);
		entry = wiki_find_title(&g_pack, link, &idx);
		wiki_article_free(&g_art);
		wiki_article_init(&g_art);
		if (entry < 0 || wiki_load_article(&g_pack, entry, &g_art) != 0) {
			puts("crisp-wiki-selftest: FAIL follow");
			nfail++;
		} else {
			printf("crisp-wiki-selftest: landed %s\n", g_art.title);
		}
		break;
	}
	if (!found_link) {
		puts("crisp-wiki-selftest: FAIL no followable link");
		nfail++;
	}

	if (bm_add(g_bms, g_art.title[0] ? g_art.title : queries[0]) != 0 &&
	    g_bms->n <= 0) {
		puts("crisp-wiki-selftest: FAIL bookmark add");
		nfail++;
	}
	bm_load(g_bms);
	if (g_bms->n <= 0) {
		puts("crisp-wiki-selftest: FAIL bookmark reopen");
		nfail++;
	} else {
		printf("crisp-wiki-selftest: bookmark %s\n", g_bms->item[0].title);
	}

	wiki_article_free(&g_art);
	wiki_pack_close(&g_pack);
	if (nfail) {
		puts("crisp-wiki-selftest: FAIL");
		return 1;
	}
	puts("crisp-wiki-selftest: PASS");
	return 0;
}

int main(int argc, char **argv)
{
	ui_win_desc_t d;
	ui_event_t ev;
	gfx_rect_t wa;
	char open_arg[WIKI_TITLE_MAX];

	/* Heap tables: avoid zeroing these large arrays in the executable BSS. */
	g_bms = (struct bookmarks *)malloc(sizeof(*g_bms));
	g_tabs = (tab_t *)malloc(sizeof(*g_tabs) * SESSION_TAB_MAX);
	g_hit_titles = (char (*)[WIKI_TITLE_MAX])malloc(sizeof(*g_hit_titles) * WIKI_SEARCH_MAX);
	g_toc_titles = (char (*)[80])malloc(sizeof(*g_toc_titles) * TOC_MAX);
	if (!g_bms || !g_tabs || !g_hit_titles || !g_toc_titles)
		return 1;

	if (crisp_maybe_help(argc, argv, WIKI_APP))
		return 0;
	if (argc > 1 && argv[1] &&
	    (strcmp(argv[1], "--selftest") == 0 || strcmp(argv[1], "-t") == 0))
		return run_selftest();
	if (ui_init() != 0)
		return 1;

	g_blks = (rt_block_t *)malloc(RT_BLK_CAP * sizeof(rt_block_t));
	g_spans = (rt_span_t *)malloc(RT_SPAN_CAP * sizeof(rt_span_t));
	g_lines = (rt_line_t *)malloc(RT_LINE_CAP * sizeof(rt_line_t));
	if (!g_blks || !g_spans || !g_lines) {
		ui_shutdown();
		return 1;
	}

	ui_get_metrics(&g_m);
	ui_get_work_area(&wa);
	prefs_load(&g_prefs);
	bm_load(g_bms);
	refresh_bms();
	sync_fonts();
	sync_scroll_speed_idx();
	wiki_article_init(&g_art);
	try_open_corpus();
	if (!g_pack_ok)
		ui_alert(WIKI_TITLE, "No corpus at /wiki.\nAttach HD30_nugwiki.hda on SCSI ID 3.");

	memset(&g_query, 0, sizeof(g_query));
	g_query.buf = g_query_buf;
	g_query.cap = sizeof(g_query_buf);
	g_query.placeholder = "Search Wikipedia";
	g_query.flags = UI_W_FOCUSED;
	g_query.caret_on = 1;
	memset(&g_hits, 0, sizeof(g_hits));
	memset(&g_bm_list, 0, sizeof(g_bm_list));
	memset(&g_toc_list, 0, sizeof(g_toc_list));
	memset(&g_side, 0, sizeof(g_side));
	memset(&g_split, 0, sizeof(g_split));
	memset(&g_sb, 0, sizeof(g_sb));
	memset(&g_st, 0, sizeof(g_st));
	g_sb.step = 16;
	g_st.text = g_status;
	g_rng = (unsigned)now_ms() | 1u;
	g_side_icons[0] = &crisp_icon_menu;
	g_side_icons[1] = &crisp_icon_bookmark;
	g_side_labels[0] = "Contents";
	g_side_labels[1] = "Bookmarks";
	g_ctx_link = -1;
	g_ctx_bm = -1;
	if (g_prefs.start_tab == START_TAB_BOOKMARKS) {
		g_prefs.toc_open = 1;
		g_prefs.toc_tab = SIDE_TAB_BOOKMARKS;
	}

	memset(&d, 0, sizeof(d));
	d.type = UI_WIN_DOCUMENT;
	d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_CLOSE_BTN |
		  UI_WF_MIN_BTN | UI_WF_MAX_BTN | UI_WF_FULLSCREEN_BTN |
		  UI_WF_SETTINGS_BTN | UI_WF_RESIZABLE | UI_WF_MOVABLE |
		  UI_WF_BORDER | UI_WF_SHADOW | UI_WF_NO_MARGIN;
	d.x = (int16_t)(wa.x + 16);
	d.y = (int16_t)(wa.y + 12);
	d.w = 460;
	d.h = 300;
	d.min_w = 280;
	d.min_h = 180;
	d.title = WIKI_TITLE;
	{
		char wpath[160];
		if (crisp_config_app_path(WIKI_APP, "window", wpath, sizeof(wpath)) == 0 &&
		    crisp_config_get_int(wpath, "w", 0, 0, 4096) < 64 &&
		    g_prefs.art_w >= 280 && g_prefs.art_h >= 180) {
			char body[128];
			int ax = g_prefs.art_x != PREFS_POS_AUTO ? g_prefs.art_x : d.x;
			int ay = g_prefs.art_y != PREFS_POS_AUTO ? g_prefs.art_y : d.y;
			snprintf(body, sizeof(body),
				 "x=%d\ny=%d\nw=%d\nh=%d\nmaximized=%d\nfullscreen=0\n",
				 ax, ay, g_prefs.art_w, g_prefs.art_h, g_prefs.art_max ? 1 : 0);
			crisp_config_write(wpath, body);
		}
	}
	ui_win_geom_restore(&d, WIKI_APP);
	g_win = ui_win_create(&d);
	if (g_win < 0) {
		ui_shutdown();
		return 1;
	}
	ui_win_set_icon(g_win, crisp_app_icon(WIKI_APP));
	ui_win_geom_watch(g_win, WIKI_APP);
	ui_win_geom_apply(g_win, WIKI_APP);
	ui_win_set_overflow(g_win, UI_OVERFLOW_CLIP);
	ui_win_set_menu(g_win, g_menus, 5, 0);
	sync_menu_checks();
	ui_win_menu_show(g_win, 1);
	ui_scroll_defer_init(&g_sb_defer, g_win, SCROLL_TIMER, &g_sb);

	open_arg[0] = '\0';
	if (argc > 1 && argv[1] && argv[1][0]) {
		new_tab();
		open_title(argv[1], 0);
	} else if (ui_app_open_arg(open_arg, (int)sizeof(open_arg)) > 0 && open_arg[0]) {
		new_tab();
		open_title(open_arg, 0);
	} else {
		restore_session();
	}
	request_redraw();

	for (;;) {
		tab_t *t;
		int home;
		if (g_replay_on) {
			ev = g_replay;
			g_replay_on = 0;
		} else if (ui_wait_event(&ev) <= 0)
			continue;
	handle_ev:
		if (ev.type == UI_EV_CLOSE)
			break;
		if (ev.type == UI_EV_SETTINGS) {
			open_settings();
			draw();
			continue;
		}
		if (ev.type == UI_EV_OPEN) {
			if (ui_app_open_arg(open_arg, (int)sizeof(open_arg)) > 0 && open_arg[0])
				open_title(open_arg, 0);
			draw();
			continue;
		}
		if (ev.type == UI_EV_MENU) {
			handle_cmd(ev.key);
			if (ev.key == CMD_QUIT)
				break;
			request_redraw();
			continue;
		}
		if (ev.type == UI_EV_REDRAW || ev.type == UI_EV_RESIZE) {
			ui_event_t next;
			if (ev.type == UI_EV_RESIZE)
				g_lay.valid = 0;
			while (ui_poll_event(&next) > 0) {
				if (next.type == UI_EV_RESIZE) {
					g_lay.valid = 0;
				} else if (next.type != UI_EV_REDRAW) {
					draw();
					ev = next;
					goto handle_ev;
				}
			}
			draw();
			continue;
		}
		if (ensure_layout() != 0)
			continue;
		t = curtab();
		home = !t || t->home;

		/* Fast path: focused search-bar typing skips tab/sidebar TRAP #1 calls */
		if (home && ev.type == UI_EV_KEY && !(ev.mods & UI_MOD_CMD) &&
		    !((ev.mods & UI_MOD_CTRL) && ev.key == UI_KEY_TAB)) {
			if (handle_query_event(&g_lay.tool_r, &ev))
				continue;
			if (ev.key == UI_KEY_UP || ev.key == UI_KEY_DOWN) {
				ui_w_list_event(&g_lay.body_r, &g_hits, &ev);
				continue;
			}
		}

		{
			int tr = ui_w_tabs_event(&g_lay.tab_r, &g_ui_tabs, &ev);
			if (tr == UI_TABS_EV_SELECT) {
				switch_tab(g_ui_tabs.selected);
				request_redraw();
				continue;
			}
			if (tr == UI_TABS_EV_CLOSE) {
				close_tab(g_ui_tabs.selected);
				request_redraw();
				continue;
			}
			if (tr == UI_TABS_EV_ADD) {
				handle_cmd(CMD_NEWTAB);
				request_redraw();
				continue;
			}
		}

		if (ev.type == UI_EV_CONTEXT) {
			static const ui_menu_item_t link_ctx[] = {
				{ CTX_OPEN, 0, "Open", 0, 0, 0, 0 },
				{ CTX_NEWTAB, 0, "Open in New Tab", 0, 0, 0, 0 },
				{ CTX_COPYLINK, 0, "Copy Link", 0, 0, 0, 0 }
			};
			static const ui_menu_item_t bm_ctx[] = {
				{ CTX_BM_OPEN, 0, "Open", 0, 0, 0, 0 },
				{ CTX_BM_NEWTAB, 0, "Open in New Tab", 0, 0, 0, 0 },
				{ CTX_BM_DELETE, 0, "Delete", 0, 0, 0, 0 }
			};
			g_ctx_link = -1;
			g_ctx_bm = -1;
			if (!home && gfx_rect_contains(&g_lay.body_r, ev.x, ev.y)) {
				rt_hit_t hit;
				sync_article_layout(&g_lay.body_r);
				if (rt_hit_test(&g_doc, &g_lay.body_r, g_scroll_y, ev.x, ev.y, &hit) == 0 &&
				    hit.link_id > 0) {
					g_ctx_link = hit.link_id;
					ui_win_set_context_menu(g_win, link_ctx, 3);
				}
			} else if (g_lay.side_r.w > 0 && g_prefs.toc_tab == SIDE_TAB_BOOKMARKS &&
				   gfx_rect_contains(&g_side.list_r, ev.x, ev.y)) {
				sync_sidebar_list();
				ui_w_tabsidebar_event(&g_lay.side_r, &g_side, &ev);
				if (g_bm_list.selected >= 0 && g_bm_list.selected < g_bms->n) {
					g_ctx_bm = g_bm_list.selected;
					ui_win_set_context_menu(g_win, bm_ctx, 3);
				}
			}
			continue;
		}

		if (g_lay.side_r.w > 0) {
			if (g_lay.split_r.w > 0 && ui_w_split_event(&g_lay.split_r, &g_split, &ev) > 0) {
				apply_split_width(&g_lay.split_r);
				request_redraw();
				continue;
			}
			{
				int sres;
				sync_sidebar_list();
				sres = ui_w_tabsidebar_event(&g_lay.side_r, &g_side, &ev);
				if (sres == UI_TABSIDE_EV_TAB) {
					g_prefs.toc_tab = g_side.selected;
					request_redraw();
					continue;
				}
				if (sres == UI_TABSIDE_EV_LIST) {
					request_redraw();
					continue;
				}
				if (sres == UI_TABSIDE_EV_ACTIVATE) {
					if (g_prefs.toc_tab == SIDE_TAB_BOOKMARKS &&
					    g_bm_list.selected >= 0 &&
					    g_bm_list.selected < g_bms->n)
						open_title(g_bms->item[g_bm_list.selected].title, 0);
					else if (!home)
						jump_toc(g_toc_list.selected, &g_lay.body_r, &g_lay.sb_r);
					request_redraw();
					continue;
				}
			}
		}

		if (ev.type == UI_EV_KEY && (ev.mods & UI_MOD_CMD)) {
			if (!home)
				commit_article_scroll(&g_lay.body_r, &g_lay.sb_r);
			if (handle_app_shortcut(&ev)) {
				request_redraw();
				continue;
			}
		}

		if (home) {
			if (handle_query_event(&g_lay.tool_r, &ev))
				continue;
			{
				int16_t old_sel = g_hits.selected;
				if (ui_w_list_event(&g_lay.body_r, &g_hits, &ev)) {
					if (ev.type == UI_EV_DOUBLE_CLICK &&
					    g_hits.selected >= 0 && g_hits.selected < g_nhits)
						load_entry(g_hit_entry[g_hits.selected], 1);
					else if (g_hits.selected != old_sel)
						request_redraw();
				} else if (ev.type == UI_EV_KEY &&
					   (ev.key == UI_KEY_UP || ev.key == UI_KEY_DOWN)) {
					ui_w_list_event(&g_lay.body_r, &g_hits, &ev);
				}
			}
			continue;
		}

		{
			int sres = ui_scroll_defer_event(&g_sb_defer, &g_lay.sb_r, &g_sb, &ev);
			if (sres == UI_SCROLL_DEFER) {
				draw_scroll_preview(&g_lay.sb_r);
				continue;
			}
			if (sres == UI_SCROLL_RENDER || sres == UI_SCROLL_COMMIT) {
				scroll_article_to(g_sb.pos, &g_lay.body_r, &g_lay.sb_r);
				continue;
			}
		}

		if (ev.type == UI_EV_MOUSE_MOVE) {
			if (g_selecting) {
				rt_hit_t hit;
				if (rt_hit_test(&g_doc, &g_lay.body_r, g_scroll_y, ev.x, ev.y, &hit) == 0) {
					int32_t a = g_sel_anchor < hit.char_index ? g_sel_anchor : hit.char_index;
					int32_t b = g_sel_anchor > hit.char_index ? g_sel_anchor : hit.char_index;
					if (g_prefs.dark_mode) {
						rt_select_update(&g_doc, &g_lay.body_r, g_scroll_y, a, b);
						request_redraw();
					} else if (ui_win_begin_scroll(g_win) == 0) {
						rt_select_update(&g_doc, &g_lay.body_r, g_scroll_y, a, b);
						ui_win_end_draw();
					}
				}
				continue;
			}
			if (gfx_rect_contains(&g_lay.body_r, ev.x, ev.y)) {
				rt_hit_t hit;
				uint16_t old = g_doc.hover_link;
				sync_article_layout(&g_lay.body_r);
				if (rt_hit_test(&g_doc, &g_lay.body_r, g_scroll_y, ev.x, ev.y, &hit) == 0 &&
				    hit.link_id > 0) {
					g_doc.hover_link = hit.link_id;
					set_cursor_fast(UI_CURSOR_HAND);
				} else {
					g_doc.hover_link = 0;
					set_cursor_fast(UI_CURSOR_ARROW);
				}
				if (g_doc.hover_link != old)
					redraw_link_lines(&g_lay.body_r, old, g_doc.hover_link);
			} else if (g_doc.hover_link) {
				uint16_t old = g_doc.hover_link;
				g_doc.hover_link = 0;
				set_cursor_fast(UI_CURSOR_ARROW);
				redraw_link_lines(&g_lay.body_r, old, 0);
			}
			continue;
		}

		if (ev.type == UI_EV_MOUSE_UP && g_selecting) {
			g_selecting = 0;
			continue;
		}

		if (ev.type == UI_EV_KEY) {
			int32_t next_y;
			int32_t delta = 0;
			int32_t page;
			sync_article_layout(&g_lay.body_r);
			page = article_page_delta(&g_lay.body_r);
			if (!article_scroll_delta(ev.key, page, &delta))
				continue;
			next_y = (g_sb_defer.pending ? g_sb.pos : g_scroll_y) + delta;
			{
				ui_event_t next;
				while (ui_poll_event(&next) > 0) {
					int32_t d2 = 0;
					if (next.type == UI_EV_KEY &&
					    next.win == (uint16_t)g_win &&
					    article_scroll_delta(next.key, page, &d2)) {
						next_y += d2;
					} else {
						defer_article_scroll(next_y, &g_lay.body_r, &g_lay.sb_r);
						g_replay = next;
						g_replay_on = 1;
						goto scrolled;
					}
				}
			}
			defer_article_scroll(next_y, &g_lay.body_r, &g_lay.sb_r);
scrolled:
			continue;
		}

		if ((ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_DOUBLE_CLICK) &&
		    gfx_rect_contains(&g_lay.body_r, ev.x, ev.y)) {
			rt_hit_t hit;
			commit_article_scroll(&g_lay.body_r, &g_lay.sb_r);
			sync_article_layout(&g_lay.body_r);
			if (rt_hit_test(&g_doc, &g_lay.body_r, g_scroll_y, ev.x, ev.y, &hit) == 0) {
				if (hit.link_id > 0) {
					int dbl = (ev.type == UI_EV_DOUBLE_CLICK);
					if (g_prefs.link_click == LINK_CLICK_DOUBLE && !dbl)
						continue;
					follow_link(hit.link_id,
						    (ev.mods & (UI_MOD_CMD | UI_MOD_OPT)) ? 1 : 0);
					request_redraw();
				} else if (ev.type == UI_EV_MOUSE_DOWN) {
					g_selecting = 1;
					g_sel_anchor = hit.char_index;
					if (g_prefs.dark_mode) {
						rt_select_update(&g_doc, &g_lay.body_r, g_scroll_y,
								 hit.char_index, hit.char_index);
						request_redraw();
					} else if (ui_win_begin_scroll(g_win) == 0) {
						rt_select_update(&g_doc, &g_lay.body_r, g_scroll_y,
								 hit.char_index, hit.char_index);
						ui_win_end_draw();
					}
				}
			}
		}
	}

	save_session_if_needed();
	wiki_article_free(&g_art);
	wiki_pack_close(&g_pack);
	free(g_blks);
	free(g_spans);
	free(g_lines);
	ui_shutdown();
	return 0;
}
