/*
 * the crisp browser — Crisp-native storage for prefs, bookmarks, sessions,
 * offline cache, and POSIX string compat (strcasecmp/strncasecmp).
 *
 * Uses crisp_config_app_path("crisp-browser", ...) and CrispFS-safe (<=28 char)
 * filenames. No Nugget HFS/nug_disk dependencies.
 */
#include "browser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>

#define APP_CFG_NAME "crisp-browser"
#define LIVE_DIR     "/tmp/cb-live"

/* ---- Case-insensitive string helpers ---- */

int strcasecmp(const char *a, const char *b)
{
    unsigned char ca, cb;
    for (;;) {
        ca = (unsigned char)tolower((unsigned char)*a++);
        cb = (unsigned char)tolower((unsigned char)*b++);
        if (ca != cb || ca == 0)
            return (int)ca - (int)cb;
    }
}

int strncasecmp(const char *a, const char *b, size_t n)
{
    unsigned char ca, cb;
    while (n--) {
        ca = (unsigned char)tolower((unsigned char)*a++);
        cb = (unsigned char)tolower((unsigned char)*b++);
        if (ca != cb || ca == 0)
            return (int)ca - (int)cb;
    }
    return 0;
}

char *strpbrk(const char *s, const char *accept)
{
    for (; *s; s++) {
        const char *a;
        for (a = accept; *a; a++) {
            if (*s == *a)
                return (char *)s;
        }
    }
    return NULL;
}

static int str_contains_ci(const char *hay, const char *needle)
{
    size_t nlen;
    if (!needle || !needle[0])
        return 1;
    if (!hay || !hay[0])
        return 0;
    nlen = strlen(needle);
    for (; *hay; hay++) {
        if (strncasecmp(hay, needle, nlen) == 0)
            return 1;
    }
    return 0;
}

/* ---- Path helpers ---- */

static int cfg_path(const char *rel, char *out, int cap)
{
    if (crisp_config_app_path(APP_CFG_NAME, rel, out, (size_t)cap) == 0)
        return 0;
    snprintf(out, (size_t)cap, "/tmp/cb-%s", rel);
    return 0;
}

static void ensure_cfg_dir(const char *sub)
{
    char dir[160];
    if (sub && sub[0])
        cfg_path(sub, dir, sizeof(dir));
    else
        cfg_path("", dir, sizeof(dir));
    if (dir[0]) {
        size_t len = strlen(dir);
        while (len > 1 && dir[len - 1] == '/')
            dir[--len] = '\0';
        crisp_config_mkdirs(dir);
    }
}

void browser_home_dir(char *out, int cap)
{
    cfg_path("home", out, cap);
}

void browser_downloads_dir(char *out, int cap)
{
    const char *home = getenv("HOME");
    if (home && home[0]) {
        snprintf(out, (size_t)cap, "%s/Downloads", home);
        crisp_config_mkdirs(out);
    } else {
        snprintf(out, (size_t)cap, "/tmp");
    }
}

/* ---- Prefs ---- */

void prefs_init(struct nugsurf_prefs *p)
{
    memset(p, 0, sizeof(*p));
    p->scroll_lines = SCROLL_LINES_DEF;
    p->https_frogfind = 1;
    p->underline_links = 1;
    p->open_tabs_bg = 0;
    p->simple_render = 0;

    p->inline_imgs = 1;
    p->img_placeholders = 1;
    p->img_max_h = 260;

    p->restore_tabs = 1;
    p->save_tabs_on_quit = 0;
    p->session_save_all = 0;
    p->prompt_save_sess = 1;
    p->prompt_restore_tabs = 1;

    p->remember_win = 1;
    p->remember_sb = 1;
    p->bm_open = 0;
    p->bm_w = BM_SIDEBAR_W_DEF;
    p->sb_mode = SB_BOOKMARKS;
    p->maximized = 0;
    p->win_x = -1;
    p->win_y = -1;
    p->win_w = 0;
    p->win_h = 0;
}

static void clamp_prefs(struct nugsurf_prefs *p)
{
    if (p->scroll_lines < SCROLL_LINES_MIN) p->scroll_lines = SCROLL_LINES_MIN;
    if (p->scroll_lines > SCROLL_LINES_MAX) p->scroll_lines = SCROLL_LINES_MAX;
    if (p->bm_w < BM_SIDEBAR_W_MIN) p->bm_w = BM_SIDEBAR_W_MIN;
    if (p->bm_w > BM_SIDEBAR_W_MAX) p->bm_w = BM_SIDEBAR_W_MAX;
    if (p->sb_mode < 0 || p->sb_mode > 2) p->sb_mode = 0;
    if (p->img_max_h < 120) p->img_max_h = 160;
    if (p->img_max_h > 400) p->img_max_h = 360;
}

void prefs_load(struct nugsurf_prefs *p)
{
    char path[160];
    FILE *fp;
    char line[128];

    prefs_init(p);
    g_br.show_alt_text = 0;
    g_br.max_mode = 1;
    g_br.proxy_mode = PROXY_NONE;
    g_br.proxy_last_mode = PROXY_PROTOWEB_US1;
    snprintf(g_br.proxy_host, sizeof(g_br.proxy_host), "wayback.protoweb.org");
    g_br.proxy_port = 7851;
    g_br.proxy_bypass_local = 1;
    cfg_path("prefs", path, sizeof(path));
    fp = fopen(path, "r");
    if (!fp)
        return;

    while (fgets(line, sizeof(line), fp)) {
        char *eq = strchr(line, '=');
        int v;
        if (!eq)
            continue;
        *eq++ = '\0';
        {
            size_t elen = strlen(eq);
            while (elen > 0 && (eq[elen - 1] == '\n' || eq[elen - 1] == '\r'))
                eq[--elen] = '\0';
        }
        v = atoi(eq);
        if (strcmp(line, "scroll_lines") == 0) p->scroll_lines = v;
        else if (strcmp(line, "https_frogfind") == 0) p->https_frogfind = v ? 1 : 0;
        else if (strcmp(line, "underline_links") == 0) p->underline_links = v ? 1 : 0;
        else if (strcmp(line, "open_tabs_bg") == 0) p->open_tabs_bg = v ? 1 : 0;
        else if (strcmp(line, "simple_render") == 0) p->simple_render = v ? 1 : 0;
        else if (strcmp(line, "inline_imgs") == 0) p->inline_imgs = v ? 1 : 0;
        else if (strcmp(line, "img_placeholders") == 0) p->img_placeholders = v ? 1 : 0;
        else if (strcmp(line, "img_max_h") == 0) p->img_max_h = v;
        else if (strcmp(line, "restore_tabs") == 0) p->restore_tabs = v ? 1 : 0;
        else if (strcmp(line, "save_tabs_on_quit") == 0) p->save_tabs_on_quit = v ? 1 : 0;
        else if (strcmp(line, "session_save_all") == 0) p->session_save_all = v ? 1 : 0;
        else if (strcmp(line, "prompt_save_sess") == 0) p->prompt_save_sess = v ? 1 : 0;
        else if (strcmp(line, "prompt_restore_tabs") == 0) p->prompt_restore_tabs = v ? 1 : 0;
        else if (strcmp(line, "remember_win") == 0) p->remember_win = v ? 1 : 0;
        else if (strcmp(line, "remember_sb") == 0) p->remember_sb = v ? 1 : 0;
        else if (strcmp(line, "bm_open") == 0) p->bm_open = v ? 1 : 0;
        else if (strcmp(line, "bm_w") == 0) p->bm_w = v;
        else if (strcmp(line, "sb_mode") == 0) p->sb_mode = v;
        else if (strcmp(line, "maximized") == 0) p->maximized = v ? 1 : 0;
        else if (strcmp(line, "win_x") == 0) p->win_x = v;
        else if (strcmp(line, "win_y") == 0) p->win_y = v;
        else if (strcmp(line, "win_w") == 0) p->win_w = v;
        else if (strcmp(line, "win_h") == 0) p->win_h = v;
        else if (strcmp(line, "show_alt_text") == 0) g_br.show_alt_text = v ? 1 : 0;
        else if (strcmp(line, "max_mode") == 0) g_br.max_mode = v ? 1 : 0;
        else if (strcmp(line, "proxy_mode") == 0) {
            if (v >= PROXY_NONE && v <= PROXY_CUSTOM)
                g_br.proxy_mode = v;
        } else if (strcmp(line, "proxy_last_mode") == 0) {
            if (v >= PROXY_PROTOWEB_US1 && v <= PROXY_CUSTOM)
                g_br.proxy_last_mode = v;
        } else if (strcmp(line, "proxy_host") == 0) {
            if (eq[0])
                snprintf(g_br.proxy_host, sizeof(g_br.proxy_host), "%s", eq);
        } else if (strcmp(line, "proxy_port") == 0) {
            if (v > 0 && v <= 65535)
                g_br.proxy_port = v;
        } else if (strcmp(line, "proxy_bypass_local") == 0) {
            g_br.proxy_bypass_local = v ? 1 : 0;
        }
    }
    fclose(fp);
    clamp_prefs(p);
}

int prefs_save(const struct nugsurf_prefs *p)
{
    char path[160];
    char buf[1024];

    ensure_cfg_dir("");
    cfg_path("prefs", path, sizeof(path));
    snprintf(buf, sizeof(buf),
             "scroll_lines=%d\n"
             "https_frogfind=%d\n"
             "underline_links=%d\n"
             "open_tabs_bg=%d\n"
             "simple_render=%d\n"
             "inline_imgs=%d\n"
             "img_placeholders=%d\n"
             "img_max_h=%d\n"
             "restore_tabs=%d\n"
             "save_tabs_on_quit=%d\n"
             "session_save_all=%d\n"
             "prompt_save_sess=%d\n"
             "prompt_restore_tabs=%d\n"
             "remember_win=%d\n"
             "remember_sb=%d\n"
             "bm_open=%d\n"
             "bm_w=%d\n"
             "sb_mode=%d\n"
             "maximized=%d\n"
             "win_x=%d\n"
             "win_y=%d\n"
             "win_w=%d\n"
             "win_h=%d\n"
             "show_alt_text=%d\n"
             "max_mode=%d\n"
             "proxy_mode=%d\n"
             "proxy_last_mode=%d\n"
             "proxy_host=%s\n"
             "proxy_port=%d\n"
             "proxy_bypass_local=%d\n",
             p->scroll_lines, p->https_frogfind, p->underline_links,
             p->open_tabs_bg, p->simple_render, p->inline_imgs,
             p->img_placeholders, p->img_max_h, p->restore_tabs,
             p->save_tabs_on_quit, p->session_save_all, p->prompt_save_sess,
             p->prompt_restore_tabs, p->remember_win, p->remember_sb,
             p->bm_open, p->bm_w, p->sb_mode, p->maximized,
             p->win_x, p->win_y, p->win_w, p->win_h,
             g_br.show_alt_text ? 1 : 0,
             g_br.max_mode ? 1 : 0,
             g_br.proxy_mode, g_br.proxy_last_mode,
             g_br.proxy_host, g_br.proxy_port,
             g_br.proxy_bypass_local ? 1 : 0);
    return crisp_config_write(path, buf);
}

/* ---- Last-session persistence ---- */

static void strip_eol(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r'))
        s[--n] = '\0';
}

int surf_session_load(struct surf_session *s)
{
    char path[160];
    FILE *fp;
    char line[640];

    memset(s, 0, sizeof(*s));
    cfg_path("session", path, sizeof(path));
    fp = fopen(path, "r");
    if (!fp)
        return 0;

    while (fgets(line, sizeof(line), fp)) {
        strip_eol(line);
        if (strncmp(line, "active=", 7) == 0) {
            s->active = atoi(line + 7);
        } else if (strncmp(line, "tab=", 4) == 0 && s->ntabs < SURF_TAB_MAX) {
            char *t1 = strchr(line + 4, '\t');
            char *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
            if (t1 && t2) {
                *t1 = '\0';
                *t2 = '\0';
                s->tab[s->ntabs].top_line = atoi(line + 4);
                snprintf(s->tab[s->ntabs].title, sizeof(s->tab[0].title), "%s", t1 + 1);
                snprintf(s->tab[s->ntabs].url, sizeof(s->tab[0].url), "%s", t2 + 1);
                s->ntabs++;
            }
        }
    }
    fclose(fp);
    if (s->active < 0 || s->active >= s->ntabs)
        s->active = 0;
    return s->ntabs > 0 ? 1 : 0;
}

int surf_session_save(const struct surf_session *s)
{
    char path[160];
    FILE *fp;
    int i;

    ensure_cfg_dir("");
    cfg_path("session", path, sizeof(path));
    fp = fopen(path, "w");
    if (!fp)
        return -1;
    fprintf(fp, "active=%d\n", s->active);
    for (i = 0; i < s->ntabs && i < SURF_TAB_MAX; i++) {
        char clean[64];
        char *p;
        snprintf(clean, sizeof(clean), "%s", s->tab[i].title[0] ? s->tab[i].title : BROWSER_TITLE);
        for (p = clean; *p; p++)
            if (*p == '\t' || *p == '\n' || *p == '\r') *p = ' ';
        fprintf(fp, "tab=%d\t%s\t%s\n", s->tab[i].top_line, clean, s->tab[i].url);
    }
    fclose(fp);
    return 0;
}

void surf_session_clear(void)
{
    char path[160];
    cfg_path("session", path, sizeof(path));
    unlink(path);
}

/* ---- Bookmarks ---- */

void bm_load(struct bookmarks *b)
{
    char path[160];
    FILE *fp;
    char line[384];

    memset(b, 0, sizeof(*b));
    cfg_path("bookmarks", path, sizeof(path));
    fp = fopen(path, "r");
    if (!fp)
        return;

    while (fgets(line, sizeof(line), fp) && b->n < BM_MAX) {
        char *tab;
        strip_eol(line);
        if (!line[0] || line[0] == '#')
            continue;
        tab = strchr(line, '\t');
        if (!tab)
            continue;
        *tab++ = '\0';
        if (!tab[0])
            continue;
        snprintf(b->item[b->n].title, sizeof(b->item[0].title), "%s", line[0] ? line : tab);
        snprintf(b->item[b->n].url, sizeof(b->item[0].url), "%s", tab);
        b->n++;
    }
    fclose(fp);
}

int bm_save(struct bookmarks *b)
{
    char path[160];
    FILE *fp;
    int i;

    ensure_cfg_dir("");
    cfg_path("bookmarks", path, sizeof(path));
    fp = fopen(path, "w");
    if (!fp)
        return -1;
    for (i = 0; i < b->n; i++)
        fprintf(fp, "%s\t%s\n", b->item[i].title, b->item[i].url);
    fclose(fp);
    return 0;
}

int bm_add(struct bookmarks *b, const char *title, const char *url)
{
    int i;
    if (!b || !url || !url[0] || b->n >= BM_MAX)
        return -1;
    for (i = 0; i < b->n; i++) {
        if (strcmp(b->item[i].url, url) == 0)
            return -1;
    }
    snprintf(b->item[b->n].title, sizeof(b->item[0].title), "%s",
             (title && title[0]) ? title : url);
    snprintf(b->item[b->n].url, sizeof(b->item[0].url), "%s", url);
    b->n++;
    return bm_save(b);
}

int bm_del(struct bookmarks *b, int idx)
{
    int i;
    if (!b || idx < 0 || idx >= b->n)
        return -1;
    for (i = idx; i + 1 < b->n; i++)
        b->item[i] = b->item[i + 1];
    b->n--;
    return bm_save(b);
}

/* ---- Named Sessions ---- */

static void sess_make_filename(const char *name, char *out, int cap)
{
    int o = 0;
    const char *p = name ? name : "session";
    while (*p && o < cap - 6 && o < 20) {
        unsigned char c = (unsigned char)*p++;
        if (isalnum(c))
            out[o++] = (char)tolower(c);
        else if (c == ' ' || c == '-' || c == '_')
            out[o++] = '_';
    }
    if (o == 0) {
        snprintf(out, (size_t)cap, "session.ses");
        return;
    }
    out[o] = '\0';
    snprintf(out + o, (size_t)(cap - o), ".ses");
}

static int sess_cmp(const void *a, const void *b)
{
    const struct saved_session *sa = (const struct saved_session *)a;
    const struct saved_session *sb = (const struct saved_session *)b;
    return strcasecmp(sa->name, sb->name);
}

static int sess_load_one(const char *full, const char *fname, struct saved_session *s)
{
    FILE *fp = fopen(full, "r");
    char line[640];
    if (!fp)
        return -1;
    memset(s, 0, sizeof(*s));
    snprintf(s->filename, sizeof(s->filename), "%s", fname);
    while (fgets(line, sizeof(line), fp)) {
        strip_eol(line);
        if (strncmp(line, "name=", 5) == 0)
            snprintf(s->name, sizeof(s->name), "%s", line + 5);
        else if (strncmp(line, "save_all=", 9) == 0)
            s->save_all = atoi(line + 9) ? 1 : 0;
        else if (strncmp(line, "active=", 7) == 0)
            s->active = atoi(line + 7);
        else if (strncmp(line, "tab=", 4) == 0 && s->ntabs < SURF_TAB_MAX) {
            char *t1 = strchr(line + 4, '\t');
            char *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
            if (t1 && t2) {
                *t1 = '\0';
                *t2 = '\0';
                s->tab[s->ntabs].top_line = atoi(line + 4);
                snprintf(s->tab[s->ntabs].title, sizeof(s->tab[0].title), "%s", t1 + 1);
                snprintf(s->tab[s->ntabs].url, sizeof(s->tab[0].url), "%s", t2 + 1);
                s->ntabs++;
            }
        }
    }
    fclose(fp);
    if (!s->name[0])
        snprintf(s->name, sizeof(s->name), "%s", fname);
    if (s->active < 0 || s->active >= s->ntabs)
        s->active = 0;
    return s->ntabs > 0 ? 0 : -1;
}

void sessions_load_all(struct session_list *sl)
{
    char dir[160];
    DIR *d;
    struct dirent *de;

    memset(sl, 0, sizeof(*sl));
    cfg_path("sessions", dir, sizeof(dir));
    d = opendir(dir);
    if (!d)
        return;
    while ((de = readdir(d)) != NULL && sl->n < SESS_LIST_MAX) {
        char full[224];
        if (de->d_name[0] == '.')
            continue;
        snprintf(full, sizeof(full), "%s/%s", dir, de->d_name);
        if (sess_load_one(full, de->d_name, &sl->item[sl->n]) == 0)
            sl->n++;
    }
    closedir(d);
    if (sl->n > 1)
        qsort(sl->item, (size_t)sl->n, sizeof(sl->item[0]), sess_cmp);
}

int sessions_find_name(const struct session_list *sl, const char *name)
{
    int i;
    if (!sl || !name)
        return -1;
    for (i = 0; i < sl->n; i++) {
        if (strcasecmp(sl->item[i].name, name) == 0)
            return i;
    }
    return -1;
}

int sessions_save(struct session_list *sl, const struct saved_session *in)
{
    struct saved_session s;
    char dir[160], full[224];
    FILE *fp;
    int idx, i;

    if (!sl || !in || !in->name[0] || in->ntabs <= 0)
        return -1;
    ensure_cfg_dir("sessions");
    cfg_path("sessions", dir, sizeof(dir));

    s = *in;
    idx = sessions_find_name(sl, s.name);
    if (idx >= 0)
        snprintf(s.filename, sizeof(s.filename), "%s", sl->item[idx].filename);
    else if (!s.filename[0])
        sess_make_filename(s.name, s.filename, sizeof(s.filename));

    snprintf(full, sizeof(full), "%s/%s", dir, s.filename);
    fp = fopen(full, "w");
    if (!fp)
        return -1;
    fprintf(fp, "name=%s\nsave_all=%d\nactive=%d\n", s.name, s.save_all, s.active);
    for (i = 0; i < s.ntabs && i < SURF_TAB_MAX; i++)
        fprintf(fp, "tab=%d\t%s\t%s\n", s.tab[i].top_line, s.tab[i].title, s.tab[i].url);
    fclose(fp);

    if (idx >= 0) {
        sl->item[idx] = s;
    } else if (sl->n < SESS_LIST_MAX) {
        sl->item[sl->n++] = s;
        if (sl->n > 1)
            qsort(sl->item, (size_t)sl->n, sizeof(sl->item[0]), sess_cmp);
    }
    return 0;
}

int sessions_del(struct session_list *sl, int idx)
{
    char dir[160], full[224];
    int i;
    if (!sl || idx < 0 || idx >= sl->n)
        return -1;
    cfg_path("sessions", dir, sizeof(dir));
    snprintf(full, sizeof(full), "%s/%s", dir, sl->item[idx].filename);
    unlink(full);
    for (i = idx; i + 1 < sl->n; i++)
        sl->item[i] = sl->item[i + 1];
    sl->n--;
    return 0;
}

/* ---- Offline Cache (Saved Sites) ---- */

static uint32_t fnv1a_hash(const char *s)
{
    uint32_t h = 2166136261UL;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619UL;
    }
    return h;
}

static void cache_save_index(const struct cache_index *ci)
{
    char path[160];
    FILE *fp;
    int i;

    ensure_cfg_dir("cache");
    cfg_path("cache/index", path, sizeof(path));
    fp = fopen(path, "w");
    if (!fp)
        return;
    for (i = 0; i < ci->n; i++) {
        const struct cache_entry *e = &ci->item[i];
        fprintf(fp, "%s\t%d\t%lu\t%s\t%s\t%s\n",
                e->id, e->size, e->ts, e->tag, e->title, e->url);
    }
    fclose(fp);
}

void cache_load_index(struct cache_index *ci)
{
    char path[160];
    FILE *fp;
    char line[512];

    memset(ci, 0, sizeof(*ci));
    cfg_path("cache/index", path, sizeof(path));
    fp = fopen(path, "r");
    if (!fp)
        return;

    while (fgets(line, sizeof(line), fp) && ci->n < CACHE_MAX) {
        char *f[6];
        int k = 0;
        char *p = line;
        struct cache_entry *e;
        strip_eol(line);
        while (k < 5) {
            char *t = strchr(p, '\t');
            if (!t) break;
            *t = '\0';
            f[k++] = p;
            p = t + 1;
        }
        if (k < 5)
            continue;
        f[5] = p;
        e = &ci->item[ci->n++];
        snprintf(e->id, sizeof(e->id), "%s", f[0]);
        e->size = atoi(f[1]);
        e->ts = (unsigned long)strtol(f[2], NULL, 10);
        snprintf(e->tag, sizeof(e->tag), "%s", f[3]);
        snprintf(e->title, sizeof(e->title), "%s", f[4]);
        snprintf(e->url, sizeof(e->url), "%s", f[5]);
    }
    fclose(fp);
}

int cache_find_url(const struct cache_index *ci, const char *url)
{
    int i;
    if (!ci || !url)
        return -1;
    for (i = 0; i < ci->n; i++) {
        if (strcmp(ci->item[i].url, url) == 0)
            return i;
    }
    return -1;
}

int cache_put(struct cache_index *ci, const char *req_url, const char *final_url,
              const char *title, const char *mime, const char *tag,
              const unsigned char *body, int blen)
{
    char dir[160], full[224];
    char id[12];
    FILE *fp;
    int idx;
    const char *u = (req_url && req_url[0]) ? req_url : final_url;

    if (!ci || !u || !u[0] || !body || blen <= 0 || blen > CACHE_MAX_BODY)
        return -1;
    ensure_cfg_dir("cache");
    cfg_path("cache", dir, sizeof(dir));
    snprintf(id, sizeof(id), "%08lx", (unsigned long)fnv1a_hash(u));
    snprintf(full, sizeof(full), "%s/%s.pag", dir, id);

    fp = fopen(full, "wb");
    if (!fp)
        return -1;
    fprintf(fp, "%s\n%s\n", (final_url && final_url[0]) ? final_url : u,
            (mime && mime[0]) ? mime : "text/html");
    fwrite(body, 1, (size_t)blen, fp);
    fclose(fp);

    idx = cache_find_url(ci, u);
    if (idx < 0) {
        if (ci->n >= CACHE_MAX)
            return -1;
        idx = ci->n++;
    }
    snprintf(ci->item[idx].id, sizeof(ci->item[0].id), "%s", id);
    snprintf(ci->item[idx].url, sizeof(ci->item[0].url), "%s", u);
    snprintf(ci->item[idx].title, sizeof(ci->item[0].title), "%s",
             (title && title[0]) ? title : u);
    snprintf(ci->item[idx].tag, sizeof(ci->item[0].tag), "%s",
             (tag && tag[0]) ? tag : "Saved");
    ci->item[idx].size = blen;
    ci->item[idx].ts = (unsigned long)time(NULL);
    cache_save_index(ci);
    return 0;
}

static unsigned char *read_rest_fp(FILE *fp, int *len_out)
{
    int cap = 4096;
    int len = 0;
    unsigned char *buf = (unsigned char *)malloc((size_t)cap + 1);
    if (!buf)
        return NULL;
    for (;;) {
        size_t got;
        if (len + 2048 > cap) {
            int ncap = cap * 2;
            unsigned char *nb;
            if (ncap > CACHE_MAX_BODY) ncap = CACHE_MAX_BODY;
            if (ncap <= cap) break;
            nb = (unsigned char *)realloc(buf, (size_t)ncap + 1);
            if (!nb) {
                free(buf);
                return NULL;
            }
            buf = nb;
            cap = ncap;
        }
        got = fread(buf + len, 1, (size_t)(cap - len), fp);
        if (got == 0)
            break;
        len += (int)got;
        if (len >= CACHE_MAX_BODY)
            break;
    }
    if (len <= 0) {
        free(buf);
        return NULL;
    }
    buf[len] = 0;
    *len_out = len;
    return buf;
}

int cache_get(const struct cache_index *ci, const char *url,
              char *final_url, int furl_max, char *mime, int mime_max,
              unsigned char **body_out, int *blen_out)
{
    char dir[160], full[224];
    char l1[512], l2[96];
    FILE *fp;
    int idx, blen = 0;
    unsigned char *buf;

    idx = cache_find_url(ci, url);
    if (idx < 0)
        return -1;
    cfg_path("cache", dir, sizeof(dir));
    snprintf(full, sizeof(full), "%s/%s.pag", dir, ci->item[idx].id);
    fp = fopen(full, "rb");
    if (!fp)
        return -1;
    if (!fgets(l1, sizeof(l1), fp) || !fgets(l2, sizeof(l2), fp)) {
        fclose(fp);
        return -1;
    }
    strip_eol(l1);
    strip_eol(l2);
    buf = read_rest_fp(fp, &blen);
    fclose(fp);
    if (!buf)
        return -1;

    if (final_url && furl_max > 0)
        snprintf(final_url, (size_t)furl_max, "%s", l1);
    if (mime && mime_max > 0)
        snprintf(mime, (size_t)mime_max, "%s", l2);
    *body_out = buf;
    *blen_out = blen;
    return 0;
}

int cache_del(struct cache_index *ci, int idx)
{
    char dir[160], full[224];
    int i;
    if (!ci || idx < 0 || idx >= ci->n)
        return -1;
    cfg_path("cache", dir, sizeof(dir));
    snprintf(full, sizeof(full), "%s/%s.pag", dir, ci->item[idx].id);
    unlink(full);
    for (i = idx; i + 1 < ci->n; i++)
        ci->item[i] = ci->item[i + 1];
    ci->n--;
    cache_save_index(ci);
    return 0;
}

void cache_clear(struct cache_index *ci)
{
    while (ci && ci->n > 0)
        cache_del(ci, ci->n - 1);
}

int cache_filter(const struct cache_index *ci, const char *query,
                 int *out_idx, int max_out)
{
    int i, n = 0;
    if (!ci || !out_idx || max_out <= 0)
        return 0;
    for (i = 0; i < ci->n && n < max_out; i++) {
        if (!query || !query[0] ||
            str_contains_ci(ci->item[i].title, query) ||
            str_contains_ci(ci->item[i].url, query) ||
            str_contains_ci(ci->item[i].tag, query)) {
            out_idx[n++] = i;
        }
    }
    return n;
}

/* ---- Live-tab staging in /tmp/cb-live/ ---- */

static void stage_path(int tab_idx, char *out, int cap)
{
    snprintf(out, (size_t)cap, "%s/tab%d.stg", LIVE_DIR, tab_idx);
}

void cache_stage_put(int tab_idx, const char *req_url, const char *final_url,
                     const char *title, const char *mime,
                     const unsigned char *body, int blen)
{
    char full[96];
    FILE *fp;
    if (tab_idx < 0 || tab_idx >= SURF_TAB_MAX || !body || blen <= 0 || blen > CACHE_MAX_BODY)
        return;
    crisp_config_mkdirs(LIVE_DIR);
    stage_path(tab_idx, full, sizeof(full));
    fp = fopen(full, "wb");
    if (!fp)
        return;
    fprintf(fp, "%s\n%s\n%s\n%s\n",
            req_url ? req_url : "",
            final_url ? final_url : "",
            title ? title : "",
            mime ? mime : "text/html");
    fwrite(body, 1, (size_t)blen, fp);
    fclose(fp);
}

int cache_stage_commit(struct cache_index *ci, int tab_idx, const char *tag)
{
    char full[96];
    char rurl[512], furl[512], title[120], mime[64];
    FILE *fp;
    int blen = 0;
    unsigned char *buf;
    int rc;

    stage_path(tab_idx, full, sizeof(full));
    fp = fopen(full, "rb");
    if (!fp)
        return -1;
    if (!fgets(rurl, sizeof(rurl), fp) ||
        !fgets(furl, sizeof(furl), fp) ||
        !fgets(title, sizeof(title), fp) ||
        !fgets(mime, sizeof(mime), fp)) {
        fclose(fp);
        return -1;
    }
    strip_eol(rurl);
    strip_eol(furl);
    strip_eol(title);
    strip_eol(mime);
    buf = read_rest_fp(fp, &blen);
    fclose(fp);
    if (!buf)
        return -1;
    rc = cache_put(ci, rurl, furl, title, mime, tag, buf, blen);
    free(buf);
    return rc;
}

void cache_stage_remove(int tab_idx)
{
    char full[96];
    stage_path(tab_idx, full, sizeof(full));
    unlink(full);
}

void cache_stage_shift(int removed_idx, int old_ntabs)
{
    int i;
    char src[96], dst[96];
    cache_stage_remove(removed_idx);
    for (i = removed_idx + 1; i < old_ntabs; i++) {
        stage_path(i, src, sizeof(src));
        stage_path(i - 1, dst, sizeof(dst));
        rename(src, dst);
    }
}

void cache_stage_clear_all(void)
{
    int i;
    for (i = 0; i < SURF_TAB_MAX; i++)
        cache_stage_remove(i);
}
