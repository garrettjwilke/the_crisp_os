/*
 * /apps/bin/crisp-share — Exclusive-mode Web File Share for the crisp OS
 *
 * Takes exclusive system-critical control of the desktop so transfers never
 * fight other apps on 68000/68020 hardware, and serves a built-in HTML/JS
 * file manager over HTTP (TCP 8080) with UDP LAN discovery (UDP 4713).
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_net.h>
#include <crisp_help.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>

#define SHARE_HTTP_PORT   8080
#define SHARE_DISC_PORT   4713
#define SHARE_IO_CHUNK    8192
#define SHARE_HDR_MAX     4096
#define SHARE_PATH_MAX    256
#define SHARE_HIDDEN_MAX  8

static uint8_t  g_io_buf[SHARE_IO_CHUNK];
static char     g_hdr_buf[SHARE_HDR_MAX + 1];

static int      g_win = -1;
static int      g_stop = 0;
static int      g_hidden[SHARE_HIDDEN_MAX];
static int      g_hidden_n = 0;
static char     g_ip_str[32];
static char     g_url_str[64];
static char     g_status[96];
static int32_t  g_prog_val = 0;
static int32_t  g_prog_max = 1;
static ui_button_t g_stop_btn;

/* ---- Embedded single-page Web File Manager ---- */
static const char g_index_html[] =
"<!doctype html><html><head><meta charset=utf-8>"
"<meta name=viewport content='width=device-width,initial-scale=1'>"
"<title>Crisp File Share</title><style>"
"*{box-sizing:border-box}body{font:14px -apple-system,BlinkMacSystemFont,sans-serif;"
"margin:0;background:#f3f4f6;color:#111;padding:18px}"
".card{max-width:860px;margin:0 auto;background:#fff;border:1px solid #d1d5db;"
"border-radius:10px;box-shadow:0 2px 10px rgba(0,0,0,.06);overflow:hidden}"
".top{background:#111;color:#fff;padding:14px 18px;display:flex;align-items:center;"
"justify-content:space-between;flex-wrap:wrap;gap:10px}"
".top h1{margin:0;font-size:17px;letter-spacing:.2px}"
".roots button,.bar button,.act button,.act a.btn{border:1px solid #d1d5db;background:#fff;"
"color:#111;border-radius:6px;padding:5px 10px;cursor:pointer;font-size:13px;text-decoration:none;display:inline-block}"
".top .roots button{background:#222;color:#fff;border-color:#444}"
".top .roots button:hover{background:#333}"
".bar{padding:12px 18px;border-bottom:1px solid #e5e7eb;display:flex;gap:8px;"
"align-items:center;flex-wrap:wrap;background:#fafafa}"
".crumb{flex:1;min-width:180px;font-family:ui-monospace,monospace;font-size:13px;"
"word-break:break-all}.crumb a{color:#111;text-decoration:none;font-weight:600}"
".crumb a:hover{text-decoration:underline}"
".bar button.pri,.act a.btn.pri{background:#111;color:#fff;border-color:#111}"
".bar button.warn{background:#fef2f2;color:#991b1b;border-color:#fca5a5}"
".act button.del{color:#991b1b;border-color:#fca5a5}"
".drop{margin:12px 18px;padding:14px;border:2px dashed #cbd5e1;border-radius:8px;"
"text-align:center;color:#475569;font-size:13px;transition:.15s}"
".drop.over{border-color:#111;background:#f1f5f9;color:#111}"
"#msg{margin:0 18px 8px;font-size:13px;color:#374151;min-height:18px}"
"table{width:100%;border-collapse:collapse}th,td{padding:9px 18px;text-align:left;"
"border-bottom:1px solid #f1f5f9}th{font-size:12px;color:#6b7280;text-transform:uppercase}"
"tr:hover td{background:#f9fafb}td.sz{width:100px;font-family:ui-monospace,monospace;font-size:12px;color:#4b5563}"
"td.act{width:230px;text-align:right;white-space:nowrap}td.act button,td.act a.btn{padding:4px 9px;font-size:12px;margin-left:5px}"
"a.item{color:#111;text-decoration:none;font-weight:500}a.item:hover{text-decoration:underline}"
".ico{display:inline-block;width:20px}"
"</style></head><body><div class=card>"
"<div class=top><h1>Crisp File Share</h1><div class=roots>"
"<button onclick=\"go('/home')\">/home</button> "
"<button onclick=\"go('/apps')\">/apps</button> "
"<button onclick=\"go('/tmp')\">/tmp</button> "
"<button onclick=\"go('/')\">/</button></div></div>"
"<div class=bar><div class=crumb id=crumb></div>"
"<input type=file id=fi multiple hidden>"
"<button class=pri onclick=\"document.getElementById('fi').click()\">Upload</button>"
"<button onclick='mk()'>New Folder</button>"
"<button onclick='load()'>Refresh</button>"
"<button id=emBtn onclick='toggleEdit()'>Edit: Off</button></div>"
"<div class=drop id=drop>Drop files here to upload to <b id=dpath>/home</b></div>"
"<div id=msg></div>"
"<table><thead><tr><th>Name</th><th class=sz>Size</th><th class=act>Actions</th></tr></thead>"
"<tbody id=tb></tbody></table></div>"
"<script>"
"let cur='/home',editMode=false,lastData=null;const $=id=>document.getElementById(id);"
"function fmt(n){if(n<1024)return n+' B';if(n<1048576)return (n/1024).toFixed(1)+' KB';"
"return (n/1048576).toFixed(2)+' MB';}"
"function esc(s){return s.replace(/[&<>\"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','\"':'&quot;',\"'\":'&#39;'}[c]));}"
"function join(a,b){return (a==='/'?'':a)+'/'+b;}"
"function status(t){$('msg').textContent=t||'';}"
"function toggleEdit(){editMode=!editMode;const b=$('emBtn');"
"b.textContent=editMode?'Edit: On':'Edit: Off';b.className=editMode?'warn':'';if(lastData)render(lastData);}"
"function renderCrumb(){"
"let parts=cur.split('/').filter(Boolean),h='<a href=# onclick=\"go(\\'/\\');return false\">/</a>',p='';"
"for(let s of parts){p+='/'+s;h+=' <a href=# onclick=\"go(\\''+esc(p)+'\\');return false\">'+esc(s)+'</a> /';}"
"$('crumb').innerHTML=h;$('dpath').textContent=cur;}"
"function render(d){cur=d.path;renderCrumb();"
"let es=d.entries.slice().sort((a,b)=>(b.dir-a.dir)||a.name.localeCompare(b.name));"
"let h='';if(cur!=='/'){let up=cur.slice(0,cur.lastIndexOf('/'))||'/';"
"h+='<tr><td><span class=ico>&#x1F4C2;</span><a class=item href=# onclick=\"go(\\''+esc(up)+'\\');return false\">..</a></td><td class=sz>-</td><td class=act><a class=btn href=# onclick=\"go(\\''+esc(up)+'\\');return false\">Up</a></td></tr>';}"
"for(let e of es){let fp=join(cur,e.name);"
"let dl='/api/download?path='+encodeURIComponent(fp);"
"let lk=e.dir?'href=# onclick=\"go(\\''+esc(fp)+'\\');return false\"':'href=\"'+dl+'\"';"
"let act=e.dir?'<a class=btn href=# onclick=\"go(\\''+esc(fp)+'\\');return false\">Open</a>':'<a class=\"btn pri\" href=\"'+dl+'\">Download</a>';"
"if(editMode){act+='<button onclick=\"ren(\\''+esc(e.name)+'\\')\">Rename</button><button class=del onclick=\"del(\\''+esc(e.name)+'\\')\">Delete</button>';}"
"h+='<tr><td><span class=ico>'+(e.dir?'&#x1F4C1;':'&#x1F4C4;')+'</span><a class=item '+lk+'>'+esc(e.name)+'</a></td>'"
"+'<td class=sz>'+(e.dir?'-':fmt(e.size))+'</td><td class=act>'+act+'</td></tr>';}"
"$('tb').innerHTML=h||'<tr><td colspan=3 style=color:#888>(empty folder)</td></tr>';}"
"async function load(){renderCrumb();status('Loading...');"
"try{let r=await fetch('/api/list?path='+encodeURIComponent(cur));"
"if(!r.ok)throw new Error(await r.text());lastData=await r.json();render(lastData);status('');"
"}catch(e){status('Error: '+e.message);}}"
"function go(p){cur=p||'/';load();}"
"async function uploadFiles(files){for(let f of files){"
"let dst=join(cur,f.name);status('Uploading '+f.name+' ('+fmt(f.size)+')...');"
"let r=await fetch('/api/upload?path='+encodeURIComponent(dst),{method:'POST',body:f});"
"if(!r.ok){status('Upload failed: '+await r.text());return;}}"
"status('Upload complete.');load();}"
"$('fi').onchange=e=>{if(e.target.files.length)uploadFiles(e.target.files);e.target.value='';};"
"const dz=$('drop');['dragenter','dragover'].forEach(ev=>dz.addEventListener(ev,e=>{e.preventDefault();dz.classList.add('over');}));"
"['dragleave','drop'].forEach(ev=>dz.addEventListener(ev,e=>{e.preventDefault();dz.classList.remove('over');}));"
"dz.addEventListener('drop',e=>{if(e.dataTransfer.files.length)uploadFiles(e.dataTransfer.files);});"
"async function mk(){let n=prompt('New folder name:');if(!n)return;"
"let r=await fetch('/api/mkdir?path='+encodeURIComponent(join(cur,n)),{method:'POST'});"
"if(!r.ok)status('Error: '+await r.text());else load();}"
"async function del(n){if(!confirm('Permanently delete '+n+'?'))return;"
"let r=await fetch('/api/delete?path='+encodeURIComponent(join(cur,n)),{method:'POST'});"
"if(!r.ok)status('Error: '+await r.text());else load();}"
"async function ren(n){let nn=prompt('Rename '+n+' to:',n);if(!nn||nn===n)return;"
"let r=await fetch('/api/rename?from='+encodeURIComponent(join(cur,n))+'&to='+encodeURIComponent(join(cur,nn)),{method:'POST'});"
"if(!r.ok)status('Error: '+await r.text());else load();}"
"load();</script></body></html>";

/* ---- Exclusive System-Critical UI ---- */

static void share_layout(const gfx_rect_t *c, gfx_rect_t *bar, gfx_rect_t *btn)
{
    bar->x = 12;
    bar->y = 76;
    bar->w = (int16_t)(c->w - 24);
    bar->h = 14;

    btn->w = 104;
    btn->h = 20;
    btn->x = (int16_t)(c->w - btn->w - 12);
    btn->y = (int16_t)(c->h - btn->h - 10);
}

static void share_draw(void)
{
    gfx_rect_t c, bar, btn;
    ui_progress_t pb;

    if (g_win <= 0)
        return;
    if (ui_win_begin_draw(g_win) != 0)
        return;
    if (ui_win_content(g_win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    share_layout(&c, &bar, &btn);
    memset(&pb, 0, sizeof(pb));
    pb.value = g_prog_val;
    pb.max = g_prog_max > 0 ? g_prog_max : 1;

    do {
        gfx_rect_t fill = { 0, 0, c.w, c.h };
        gfx_fill_rect(&fill, GFX_PAT_WHITE);
        gfx_draw_bold(12, 10, "Crisp File Share (Exclusive Mode)");
        gfx_draw_text(12, 30, g_url_str);
        gfx_hline(12, 48, c.w - 24);
        gfx_draw_text(12, 56, g_status);
        ui_w_progress_draw(&bar, &pb);
        gfx_draw_text(12, btn.y + 4, "Other apps paused while sharing.");
        ui_w_button_draw(&btn, &g_stop_btn);
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
}

static void share_set_status(const char *msg, int32_t val, int32_t max)
{
    if (msg) {
        strncpy(g_status, msg, sizeof(g_status) - 1);
        g_status[sizeof(g_status) - 1] = '\0';
    }
    g_prog_val = val;
    g_prog_max = max > 0 ? max : 1;
    share_draw();
}

static int share_poll_ui(void)
{
    ui_event_t ev;
    gfx_rect_t c, bar, btn;

    if (g_stop)
        return 1;
    while (ui_poll_event(&ev) > 0) {
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)g_win) {
            g_stop = 1;
            break;
        }
        if (ev.type == UI_EV_KEY && ev.key == UI_KEY_ESC) {
            g_stop = 1;
            break;
        }
        if ((ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_UP) &&
            ev.win == (uint16_t)g_win && ui_win_content(g_win, &c) == 0) {
            share_layout(&c, &bar, &btn);
            if (ui_w_button_event(&btn, &g_stop_btn, &ev) == 2) {
                g_stop = 1;
                break;
            }
            share_draw();
        } else if (ev.type == UI_EV_REDRAW && ev.win == (uint16_t)g_win) {
            share_draw();
        }
    }
    return g_stop;
}

static int share_ui_begin(void)
{
    ui_win_desc_t d;
    int ids[SHARE_HIDDEN_MAX];
    int n, i;

    g_hidden_n = 0;
    n = ui_win_order(ids, SHARE_HIDDEN_MAX);
    if (n < 0)
        n = 0;
    for (i = 0; i < n; i++) {
        if (ui_win_minimize(ids[i], 1) == 0)
            g_hidden[g_hidden_n++] = ids[i];
    }

    memset(&g_stop_btn, 0, sizeof(g_stop_btn));
    g_stop_btn.label = "Stop Sharing";
    g_stop_btn.flags = UI_W_CANCEL;

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_SYS_MODAL;
    d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_BORDER | UI_WF_DOUBLE_BORDER |
              UI_WF_SHADOW | UI_WF_MODAL | UI_WF_SYS_CRITICAL | UI_WF_CONFINED;
    d.title = "Crisp File Share";
    ui_win_center(&d, 384, 176);
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        for (i = 0; i < g_hidden_n; i++)
            ui_win_minimize(g_hidden[i], 0);
        g_hidden_n = 0;
        return -1;
    }
    ui_win_set_overflow(g_win, UI_OVERFLOW_CLIP);
    share_set_status("Waiting for browser connection...", 0, 1);
    share_poll_ui();
    share_draw();
    return 0;
}

static void share_ui_end(void)
{
    int i;
    if (g_win > 0) {
        ui_win_destroy(g_win);
        g_win = -1;
    }
    for (i = 0; i < g_hidden_n; i++)
        ui_win_minimize(g_hidden[i], 0);
    g_hidden_n = 0;
}

/* ---- String / URL / Path Helpers ---- */

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_decode(const char *src, char *dst, size_t cap)
{
    size_t out = 0;
    while (*src && out + 1 < cap) {
        if (*src == '%' && src[1] && src[2]) {
            int h = hex_val(src[1]);
            int l = hex_val(src[2]);
            if (h >= 0 && l >= 0) {
                dst[out++] = (char)((h << 4) | l);
                src += 3;
                continue;
            }
        }
        dst[out++] = (*src == '+') ? ' ' : *src;
        src++;
    }
    dst[out] = '\0';
}

static int query_get(const char *query, const char *key, char *out, size_t cap)
{
    size_t klen = strlen(key);
    const char *p = query;

    out[0] = '\0';
    if (!p)
        return 0;
    while (*p) {
        const char *amp = strchr(p, '&');
        size_t len = amp ? (size_t)(amp - p) : strlen(p);
        if (len > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
            char raw[SHARE_PATH_MAX * 2];
            size_t vlen = len - klen - 1;
            if (vlen >= sizeof(raw))
                vlen = sizeof(raw) - 1;
            memcpy(raw, p + klen + 1, vlen);
            raw[vlen] = '\0';
            url_decode(raw, out, cap);
            return 1;
        }
        if (!amp)
            break;
        p = amp + 1;
    }
    return 0;
}

static int sanitize_path(const char *in, char *out, size_t cap)
{
    size_t i = 0, o = 0;
    if (!in || !in[0]) {
        strncpy(out, "/", cap - 1);
        out[cap - 1] = '\0';
        return 0;
    }
    if (in[0] != '/')
        return -1;
    while (in[i] && o + 1 < cap) {
        if (in[i] == '/') {
            if (o == 0 || out[o - 1] != '/')
                out[o++] = '/';
            i++;
            /* Reject ".." segment */
            if (in[i] == '.' && in[i + 1] == '.' &&
                (in[i + 2] == '/' || in[i + 2] == '\0'))
                return -1;
            continue;
        }
        out[o++] = in[i++];
    }
    while (o > 1 && out[o - 1] == '/')
        o--;
    out[o] = '\0';
    return 0;
}

static int send_all(int fd, const void *buf, size_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    while (sent < len) {
        int n = send(fd, p + sent, len - sent, 0);
        if (n <= 0)
            return -1;
        sent += (size_t)n;
    }
    return 0;
}

static void send_simple(int fd, int code, const char *status_text,
                        const char *ctype, const char *body, size_t blen)
{
    char hdr[256];
    int n = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 %d %s\r\n"
                     "Content-Type: %s\r\n"
                     "Content-Length: %u\r\n"
                     "Cache-Control: no-cache\r\n"
                     "Connection: close\r\n\r\n",
                     code, status_text, ctype, (unsigned)blen);
    if (n > 0)
        send_all(fd, hdr, (size_t)n);
    if (body && blen > 0)
        send_all(fd, body, blen);
}

static void send_err(int fd, int code, const char *msg)
{
    send_simple(fd, code, code == 404 ? "Not Found" :
                          code == 400 ? "Bad Request" : "Error",
                "text/plain", msg, strlen(msg));
}

static void json_escape(const char *s, char *out, size_t cap)
{
    size_t o = 0;
    while (*s && o + 2 < cap) {
        unsigned char c = (unsigned char)*s++;
        if (c == '"' || c == '\\') {
            out[o++] = '\\';
            out[o++] = (char)c;
        } else if (c < 0x20) {
            out[o++] = ' ';
        } else {
            out[o++] = (char)c;
        }
    }
    out[o] = '\0';
}

/* ---- HTTP Route Handlers ---- */

static void handle_list(int cfd, const char *path)
{
    DIR *d;
    struct dirent *de;
    char *json;
    size_t cap = 16384;
    size_t len = 0;
    char esc[SHARE_PATH_MAX * 2];
    int first = 1;

    d = opendir(path);
    if (!d) {
        send_err(cfd, 404, "Directory not found");
        return;
    }
    json = (char *)malloc(cap);
    if (!json) {
        closedir(d);
        send_err(cfd, 500, "Out of memory");
        return;
    }
    json_escape(path, esc, sizeof(esc));
    len += (size_t)snprintf(json + len, cap - len, "{\"path\":\"%s\",\"entries\":[", esc);

    while ((de = readdir(d)) != NULL) {
        char item[600];
        int ilen;
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        json_escape(de->d_name, esc, sizeof(esc));
        ilen = snprintf(item, sizeof(item), "%s{\"name\":\"%s\",\"dir\":%s,\"size\":%u,\"mtime\":%u}",
                        first ? "" : ",", esc, S_ISDIR(de->d_mode) ? "true" : "false",
                        (unsigned)de->d_size, (unsigned)de->d_mtime);
        if (ilen <= 0)
            continue;
        if (len + (size_t)ilen + 16 >= cap) {
            size_t ncap = cap * 2;
            char *nj = (char *)realloc(json, ncap);
            if (!nj)
                break;
            json = nj;
            cap = ncap;
        }
        memcpy(json + len, item, (size_t)ilen);
        len += (size_t)ilen;
        first = 0;
    }
    closedir(d);

    memcpy(json + len, "]}", 2);
    len += 2;
    send_simple(cfd, 200, "OK", "application/json", json, len);
    free(json);
}

static void handle_download(int cfd, const char *path)
{
    struct stat st;
    int fd;
    const char *bn;
    char hdr[384];
    char msg[96];
    uint32_t sent = 0, total;
    int n;

    if (stat(path, &st) != 0 || S_ISDIR(st.st_mode)) {
        send_err(cfd, 404, "File not found");
        return;
    }
    fd = open(path, O_RDONLY);
    if (fd < 0) {
        send_err(cfd, 500, "Cannot open file");
        return;
    }
    total = st.st_size;
    bn = strrchr(path, '/');
    bn = bn ? (bn + 1) : path;

    n = snprintf(hdr, sizeof(hdr),
                 "HTTP/1.1 200 OK\r\n"
                 "Content-Type: application/octet-stream\r\n"
                 "Content-Length: %u\r\n"
                 "Content-Disposition: attachment; filename=\"%s\"\r\n"
                 "Connection: close\r\n\r\n",
                 (unsigned)total, bn);
    if (n <= 0 || send_all(cfd, hdr, (size_t)n) != 0) {
        close(fd);
        return;
    }

    snprintf(msg, sizeof(msg), "Sending %s (%u KB)...", bn, (unsigned)((total + 1023) / 1024));
    share_set_status(msg, 0, (int32_t)(total > 0 ? total : 1));

    while (sent < total) {
        ssize_t r = read(fd, g_io_buf, sizeof(g_io_buf));
        if (r <= 0)
            break;
        if (send_all(cfd, g_io_buf, (size_t)r) != 0)
            break;
        sent += (uint32_t)r;
        share_set_status(NULL, (int32_t)sent, (int32_t)(total > 0 ? total : 1));
        if (share_poll_ui())
            break;
    }
    close(fd);
    snprintf(msg, sizeof(msg), "Sent %s (%u bytes).", bn, (unsigned)sent);
    share_set_status(msg, 1, 1);
}

static void handle_upload(int cfd, const char *path, uint32_t content_len,
                          const char *pre, size_t pre_len)
{
    char tmp_path[SHARE_PATH_MAX + 8];
    char msg[96];
    const char *bn;
    int fd;
    uint32_t got = 0;

    snprintf(tmp_path, sizeof(tmp_path), "%s.part", path);
    fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) {
        send_err(cfd, 500, "Cannot create destination file");
        return;
    }
    bn = strrchr(path, '/');
    bn = bn ? (bn + 1) : path;
    snprintf(msg, sizeof(msg), "Receiving %s (%u KB)...", bn, (unsigned)((content_len + 1023) / 1024));
    share_set_status(msg, 0, (int32_t)(content_len > 0 ? content_len : 1));

    if (pre && pre_len > 0) {
        size_t take = pre_len;
        if (take > content_len)
            take = content_len;
        if (write(fd, pre, take) != (ssize_t)take) {
            close(fd);
            unlink(tmp_path);
            send_err(cfd, 500, "Write failed");
            return;
        }
        got += (uint32_t)take;
    }

    while (got < content_len) {
        size_t want = content_len - got;
        int r;
        if (want > sizeof(g_io_buf))
            want = sizeof(g_io_buf);
        r = recv(cfd, g_io_buf, want, 0);
        if (r <= 0)
            break;
        if (write(fd, g_io_buf, (size_t)r) != (ssize_t)r) {
            close(fd);
            unlink(tmp_path);
            send_err(cfd, 500, "Disk write failed");
            return;
        }
        got += (uint32_t)r;
        share_set_status(NULL, (int32_t)got, (int32_t)(content_len > 0 ? content_len : 1));
        if (share_poll_ui())
            break;
    }
    close(fd);

    if (got != content_len) {
        unlink(tmp_path);
        send_err(cfd, 400, "Incomplete upload");
        share_set_status("Upload cancelled/incomplete.", 0, 1);
        return;
    }
    unlink(path);
    if (rename(tmp_path, path) != 0) {
        unlink(tmp_path);
        send_err(cfd, 500, "Rename failed");
        return;
    }
    send_simple(cfd, 200, "OK", "text/plain", "OK", 2);
    snprintf(msg, sizeof(msg), "Received %s (%u bytes).", bn, (unsigned)got);
    share_set_status(msg, 1, 1);
}

static uint32_t parse_content_length(const char *hdr)
{
    const char *p = hdr;
    while (*p) {
        if ((p[0] == 'C' || p[0] == 'c') &&
            strncmp(p + 1, "ontent-", 7) == 0 &&
            (p[8] == 'L' || p[8] == 'l') &&
            strncmp(p + 9, "ength:", 6) == 0) {
            p += 15;
            while (*p == ' ' || *p == '\t')
                p++;
            return (uint32_t)strtoul(p, NULL, 10);
        }
        p = strchr(p, '\n');
        if (!p)
            break;
        p++;
    }
    return 0;
}

static void handle_client(int cfd)
{
    size_t hlen = 0;
    char *hend = NULL;
    char method[12], url[SHARE_PATH_MAX * 2];
    char *q, *sp1, *sp2, *eol;
    char raw_path[SHARE_PATH_MAX], path[SHARE_PATH_MAX];
    char raw_to[SHARE_PATH_MAX], to_path[SHARE_PATH_MAX];
    uint32_t content_len = 0;
    const char *pre = NULL;
    size_t pre_len = 0;

    while (hlen < SHARE_HDR_MAX) {
        int r = recv(cfd, g_hdr_buf + hlen, SHARE_HDR_MAX - hlen, 0);
        if (r <= 0)
            break;
        hlen += (size_t)r;
        g_hdr_buf[hlen] = '\0';
        hend = strstr(g_hdr_buf, "\r\n\r\n");
        if (hend)
            break;
    }
    if (!hend)
        return;

    *hend = '\0';
    pre = hend + 4;
    pre_len = hlen - (size_t)(pre - g_hdr_buf);

    eol = strstr(g_hdr_buf, "\r\n");
    if (eol)
        *eol = '\0';
    sp1 = strchr(g_hdr_buf, ' ');
    if (!sp1) {
        send_err(cfd, 400, "Malformed request");
        return;
    }
    *sp1++ = '\0';
    sp2 = strchr(sp1, ' ');
    if (sp2)
        *sp2 = '\0';
    strncpy(method, g_hdr_buf, sizeof(method) - 1);
    method[sizeof(method) - 1] = '\0';
    strncpy(url, sp1, sizeof(url) - 1);
    url[sizeof(url) - 1] = '\0';

    if (eol)
        content_len = parse_content_length(eol + 2);

    q = strchr(url, '?');
    if (q)
        *q++ = '\0';

    if (strcmp(method, "GET") == 0 && (strcmp(url, "/") == 0 || strcmp(url, "/index.html") == 0)) {
        send_simple(cfd, 200, "OK", "text/html; charset=utf-8",
                    g_index_html, sizeof(g_index_html) - 1);
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(url, "/api/list") == 0) {
        if (!query_get(q, "path", raw_path, sizeof(raw_path)))
            strcpy(raw_path, "/home");
        if (sanitize_path(raw_path, path, sizeof(path)) != 0) {
            send_err(cfd, 400, "Invalid path");
            return;
        }
        handle_list(cfd, path);
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(url, "/api/download") == 0) {
        if (!query_get(q, "path", raw_path, sizeof(raw_path)) ||
            sanitize_path(raw_path, path, sizeof(path)) != 0) {
            send_err(cfd, 400, "Invalid path");
            return;
        }
        handle_download(cfd, path);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(url, "/api/upload") == 0) {
        if (!query_get(q, "path", raw_path, sizeof(raw_path)) ||
            sanitize_path(raw_path, path, sizeof(path)) != 0 ||
            strcmp(path, "/") == 0) {
            send_err(cfd, 400, "Invalid path");
            return;
        }
        handle_upload(cfd, path, content_len, pre, pre_len);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(url, "/api/mkdir") == 0) {
        if (!query_get(q, "path", raw_path, sizeof(raw_path)) ||
            sanitize_path(raw_path, path, sizeof(path)) != 0) {
            send_err(cfd, 400, "Invalid path");
            return;
        }
        if (mkdir(path, 0755) != 0) {
            send_err(cfd, 500, "mkdir failed");
            return;
        }
        send_simple(cfd, 200, "OK", "text/plain", "OK", 2);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(url, "/api/delete") == 0) {
        struct stat st;
        if (!query_get(q, "path", raw_path, sizeof(raw_path)) ||
            sanitize_path(raw_path, path, sizeof(path)) != 0 ||
            strcmp(path, "/") == 0) {
            send_err(cfd, 400, "Invalid path");
            return;
        }
        if (stat(path, &st) != 0) {
            send_err(cfd, 404, "Not found");
            return;
        }
        if (S_ISDIR(st.st_mode) ? rmdir(path) : unlink(path)) {
            send_err(cfd, 500, "Delete failed (folder must be empty)");
            return;
        }
        send_simple(cfd, 200, "OK", "text/plain", "OK", 2);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(url, "/api/rename") == 0) {
        if (!query_get(q, "from", raw_path, sizeof(raw_path)) ||
            !query_get(q, "to", raw_to, sizeof(raw_to)) ||
            sanitize_path(raw_path, path, sizeof(path)) != 0 ||
            sanitize_path(raw_to, to_path, sizeof(to_path)) != 0) {
            send_err(cfd, 400, "Invalid path");
            return;
        }
        if (rename(path, to_path) != 0) {
            send_err(cfd, 500, "Rename failed");
            return;
        }
        send_simple(cfd, 200, "OK", "text/plain", "OK", 2);
        return;
    }

    send_err(cfd, 404, "Not Found");
}

static void handle_udp_discovery(int ufd)
{
    char buf[64];
    struct sockaddr_in from;
    uint32_t flen = sizeof(from);
    int n = recvfrom(ufd, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&from, &flen);
    if (n >= 4 && memcmp(buf, "SHR?", 4) == 0) {
        char rep[64];
        int rlen = snprintf(rep, sizeof(rep), "SHR! %s %d\n", g_ip_str, SHARE_HTTP_PORT);
        if (rlen > 0)
            sendto(ufd, rep, (size_t)rlen, 0, (struct sockaddr *)&from, sizeof(from));
    }
}

int main(int argc, char **argv)
{
    sys_netif_info_t ni;
    struct sockaddr_in sa;
    int lfd = -1, ufd = -1;

    if (crisp_maybe_help(argc, argv, "crisp-share"))
        return 0;
    if (ui_init() != 0)
        return 1;

    memset(&ni, 0, sizeof(ni));
    if (net_info(&ni) != 0 || !ni.present || ni.ip == 0) {
        ui_alert("Crisp File Share", "Network is not connected. Connect to Wi-Fi/Ethernet first.");
        ui_shutdown();
        return 1;
    }
    net_format_ip(ni.ip, g_ip_str, (int)sizeof(g_ip_str));
    snprintf(g_url_str, sizeof(g_url_str), "Visit:  http://%s:%d", g_ip_str, SHARE_HTTP_PORT);

    lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) {
        ui_alert("Crisp File Share", "Could not create TCP socket.");
        ui_shutdown();
        return 1;
    }
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = SHARE_HTTP_PORT;
    sa.sin_addr.s_addr = 0;
    if (bind(lfd, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(lfd, 2) != 0) {
        close(lfd);
        ui_alert("Crisp File Share", "Could not listen on TCP port 8080.");
        ui_shutdown();
        return 1;
    }

    ufd = socket(AF_INET, SOCK_DGRAM, 0);
    if (ufd >= 0) {
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = SHARE_DISC_PORT;
        sa.sin_addr.s_addr = 0;
        if (bind(ufd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
            close(ufd);
            ufd = -1;
        }
    }

    if (share_ui_begin() != 0) {
        if (ufd >= 0) close(ufd);
        close(lfd);
        ui_shutdown();
        return 1;
    }

    while (!g_stop) {
        int active = 0;
        if (share_poll_ui())
            break;
        if (ufd >= 0) {
            int burst;
            for (burst = 0; burst < 8 && sock_poll(ufd, 0) > 0; burst++) {
                handle_udp_discovery(ufd);
                active = 1;
            }
        }
        if (sock_poll(lfd, 0) > 0) {
            int cfd = accept(lfd, NULL, NULL);
            if (cfd >= 0) {
                handle_client(cfd);
                close(cfd);
                active = 1;
            }
        }
        if (!active)
            usleep(20000);
    }

    share_ui_end();
    if (ufd >= 0)
        close(ufd);
    close(lfd);
    ui_shutdown();
    return 0;
}
