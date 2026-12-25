/*
 * the crisp kernel — typed system clipboard and drag-and-drop payload
 */
#include "gui.h"
#include "kstring.h"

static uint8_t  g_clip_text[UI_CLIP_TEXT_MAX];
static uint16_t g_clip_text_len;
static uint8_t  g_clip_uri[UI_CLIP_URI_MAX];
static uint16_t g_clip_uri_len;

static uint8_t  g_dnd_buf[UI_CLIP_TEXT_MAX];
static uint16_t g_dnd_len;
static uint16_t g_dnd_mime;
static char     g_dnd_mime_str[UI_MIME_MAX_LEN];
static int      g_dnd_active;

static uint16_t clip_cap(int mime)
{
    return (mime == UI_CLIP_URI) ? UI_CLIP_URI_MAX : UI_CLIP_TEXT_MAX;
}

static uint8_t *clip_buf(int mime)
{
    return (mime == UI_CLIP_URI) ? g_clip_uri : g_clip_text;
}

static uint16_t *clip_len(int mime)
{
    return (mime == UI_CLIP_URI) ? &g_clip_uri_len : &g_clip_text_len;
}

int ui_clip_set(const ui_clip_req_t *req)
{
    uint16_t cap;
    uint16_t n;
    uint8_t *dst;

    if (!req || (req->mime != UI_CLIP_TEXT && req->mime != UI_CLIP_URI))
        return -1;
    cap = clip_cap(req->mime);
    dst = clip_buf(req->mime);
    n = req->len;
    if (n > cap)
        n = cap;
    if (n && !req->data)
        return -1;
    if (n)
        kmemcpy(dst, req->data, n);
    *clip_len(req->mime) = n;
    return (int)n;
}

int ui_clip_get(ui_clip_req_t *req)
{
    uint16_t n;
    const uint8_t *src;

    if (!req || !req->out || req->cap == 0)
        return -1;
    if (req->mime != UI_CLIP_TEXT && req->mime != UI_CLIP_URI)
        return -1;
    n = *clip_len(req->mime);
    src = clip_buf(req->mime);
    if (n > req->cap)
        n = req->cap;
    if (n)
        kmemcpy(req->out, src, n);
    req->len = n;
    return (int)n;
}

int ui_clip_has(int mime)
{
    if (mime != UI_CLIP_TEXT && mime != UI_CLIP_URI)
        return 0;
    return *clip_len(mime) > 0;
}

int ui_dnd_begin(const ui_dnd_req_t *req)
{
    uint16_t n;

    if (!req || (req->mime != UI_CLIP_TEXT && req->mime != UI_CLIP_URI))
        return -1;
    n = req->len;
    if (n > UI_CLIP_TEXT_MAX)
        n = UI_CLIP_TEXT_MAX;
    if (n && !req->data)
        return -1;
    if (n)
        kmemcpy(g_dnd_buf, req->data, n);
    g_dnd_len = n;
    g_dnd_mime = req->mime;
    kstrncpy(g_dnd_mime_str,
             (req->mime == UI_CLIP_URI) ? "text/uri-list" : "text/plain",
             UI_MIME_MAX_LEN - 1);
    g_dnd_mime_str[UI_MIME_MAX_LEN - 1] = '\0';
    g_dnd_active = 1;
    return 0;
}

int ui_dnd_begin_ex(const ui_dnd_ex_req_t *req)
{
    uint16_t n;

    if (!req || !req->mime || !req->mime[0])
        return -1;
    n = req->len;
    if (n > UI_CLIP_TEXT_MAX)
        n = UI_CLIP_TEXT_MAX;
    if (n && !req->data)
        return -1;
    if (n)
        kmemcpy(g_dnd_buf, req->data, n);
    g_dnd_len = n;
    kstrncpy(g_dnd_mime_str, req->mime, UI_MIME_MAX_LEN - 1);
    g_dnd_mime_str[UI_MIME_MAX_LEN - 1] = '\0';
    g_dnd_mime = (kstrcmp(g_dnd_mime_str, "text/uri-list") == 0) ? UI_CLIP_URI : UI_CLIP_TEXT;
    g_dnd_active = 1;
    return 0;
}

int ui_dnd_get(ui_clip_req_t *req)
{
    uint16_t n;

    if (!req || !req->out || req->cap == 0 || !g_dnd_active)
        return -1;
    n = g_dnd_len;
    if (n > req->cap)
        n = req->cap;
    if (n)
        kmemcpy(req->out, g_dnd_buf, n);
    req->mime = g_dnd_mime;
    req->len = n;
    return (int)n;
}

int ui_dnd_get_ex(ui_dnd_data_t *out)
{
    uint16_t n;

    if (!out || !out->out || out->cap == 0 || !g_dnd_active)
        return -1;
    n = g_dnd_len;
    if (n > out->cap)
        n = out->cap;
    if (n)
        kmemcpy(out->out, g_dnd_buf, n);
    out->len = n;
    kstrncpy(out->mime, g_dnd_mime_str, UI_MIME_MAX_LEN - 1);
    out->mime[UI_MIME_MAX_LEN - 1] = '\0';
    return (int)n;
}

int ui_dnd_active(void)
{
    return g_dnd_active;
}

uint16_t ui_dnd_mime(void)
{
    return g_dnd_mime;
}

const char *ui_dnd_mime_str(void)
{
    return g_dnd_active ? g_dnd_mime_str : "";
}

void ui_dnd_end(void)
{
    g_dnd_active = 0;
    g_dnd_mime_str[0] = '\0';
}
