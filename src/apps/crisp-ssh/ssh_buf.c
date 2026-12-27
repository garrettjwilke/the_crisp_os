/* SSH-2 binary wire buffer & base64 helpers */
#include "ssh_buf.h"
#include <string.h>

void ssh_put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v & 0xFFU);
}

uint32_t ssh_get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |
           (uint32_t)p[3];
}

void ssh_wb_init(ssh_wbuf_t *b, uint8_t *buf, size_t cap)
{
    b->data = buf;
    b->len = 0;
    b->cap = cap;
    b->err = 0;
}

void ssh_wb_u8(ssh_wbuf_t *b, uint8_t v)
{
    if (b->err || b->len + 1 > b->cap) {
        b->err = 1;
        return;
    }
    b->data[b->len++] = v;
}

void ssh_wb_bool(ssh_wbuf_t *b, int v)
{
    ssh_wb_u8(b, v ? 1 : 0);
}

void ssh_wb_u32(ssh_wbuf_t *b, uint32_t v)
{
    if (b->err || b->len + 4 > b->cap) {
        b->err = 1;
        return;
    }
    ssh_put_be32(b->data + b->len, v);
    b->len += 4;
}

void ssh_wb_raw(ssh_wbuf_t *b, const void *src, size_t n)
{
    if (b->err || b->len + n > b->cap) {
        b->err = 1;
        return;
    }
    if (n > 0)
        memcpy(b->data + b->len, src, n);
    b->len += n;
}

void ssh_wb_str(ssh_wbuf_t *b, const void *src, size_t n)
{
    ssh_wb_u32(b, (uint32_t)n);
    ssh_wb_raw(b, src, n);
}

void ssh_wb_cstr(ssh_wbuf_t *b, const char *s)
{
    ssh_wb_str(b, s, s ? strlen(s) : 0);
}

void ssh_wb_mpint(ssh_wbuf_t *b, const uint8_t *be_bytes, size_t n)
{
    size_t i = 0;
    while (i < n && be_bytes[i] == 0)
        i++;
    if (i == n) {
        ssh_wb_u32(b, 0);
        return;
    }
    if (be_bytes[i] & 0x80U) {
        ssh_wb_u32(b, (uint32_t)(n - i + 1));
        ssh_wb_u8(b, 0);
        ssh_wb_raw(b, be_bytes + i, n - i);
    } else {
        ssh_wb_u32(b, (uint32_t)(n - i));
        ssh_wb_raw(b, be_bytes + i, n - i);
    }
}

void ssh_rb_init(ssh_rbuf_t *b, const uint8_t *buf, size_t len)
{
    b->data = buf;
    b->len = len;
    b->pos = 0;
    b->err = 0;
}

uint8_t ssh_rb_u8(ssh_rbuf_t *b)
{
    if (b->err || b->pos + 1 > b->len) {
        b->err = 1;
        return 0;
    }
    return b->data[b->pos++];
}

uint32_t ssh_rb_u32(ssh_rbuf_t *b)
{
    uint32_t v;
    if (b->err || b->pos + 4 > b->len) {
        b->err = 1;
        return 0;
    }
    v = ssh_get_be32(b->data + b->pos);
    b->pos += 4;
    return v;
}

int ssh_rb_raw(ssh_rbuf_t *b, uint8_t *dst, size_t n)
{
    if (b->err || b->pos + n > b->len) {
        b->err = 1;
        return -1;
    }
    if (dst && n > 0)
        memcpy(dst, b->data + b->pos, n);
    b->pos += n;
    return 0;
}

int ssh_rb_str(ssh_rbuf_t *b, const uint8_t **ptr, size_t *len)
{
    uint32_t n = ssh_rb_u32(b);
    if (b->err || b->pos + n > b->len) {
        b->err = 1;
        return -1;
    }
    if (ptr)
        *ptr = b->data + b->pos;
    if (len)
        *len = n;
    b->pos += n;
    return 0;
}

int ssh_rb_cstr(ssh_rbuf_t *b, char *dst, size_t cap)
{
    const uint8_t *p = NULL;
    size_t n = 0;
    if (ssh_rb_str(b, &p, &n) != 0)
        return -1;
    if (dst && cap > 0) {
        size_t take = n < cap - 1 ? n : cap - 1;
        if (take > 0)
            memcpy(dst, p, take);
        dst[take] = '\0';
    }
    return 0;
}

size_t ssh_rb_rem(const ssh_rbuf_t *b)
{
    return (b->pos <= b->len) ? (b->len - b->pos) : 0;
}

static const char g_b64_tab[65] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

size_t ssh_b64_encode(const uint8_t *src, size_t len, char *dst, size_t cap)
{
    size_t i = 0, o = 0;
    while (i < len && o + 4 < cap) {
        size_t rem = len - i;
        uint32_t a = src[i++];
        uint32_t b = (rem > 1) ? src[i++] : 0;
        uint32_t c = (rem > 2) ? src[i++] : 0;
        uint32_t v = (a << 16) | (b << 8) | c;
        dst[o++] = g_b64_tab[(v >> 18) & 63U];
        dst[o++] = g_b64_tab[(v >> 12) & 63U];
        dst[o++] = (rem > 1) ? g_b64_tab[(v >> 6) & 63U] : '=';
        dst[o++] = (rem > 2) ? g_b64_tab[v & 63U] : '=';
    }
    if (o < cap)
        dst[o] = '\0';
    return o;
}

static int b64_val(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

int ssh_b64_decode(const char *src, size_t slen, uint8_t *dst, size_t cap)
{
    size_t i = 0, o = 0;
    uint32_t acc = 0;
    int bits = 0;

    for (i = 0; i < slen; i++) {
        char c = src[i];
        int v;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
            continue;
        if (c == '=')
            break;
        v = b64_val(c);
        if (v < 0)
            return -1;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (o >= cap)
                return -1;
            dst[o++] = (uint8_t)((acc >> bits) & 0xFFU);
        }
    }
    return (int)o;
}
