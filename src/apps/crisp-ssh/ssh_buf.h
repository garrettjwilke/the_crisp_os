/* SSH-2 binary wire buffer helpers (RFC 4251) */
#ifndef CRISP_SSH_BUF_H
#define CRISP_SSH_BUF_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint8_t *data;
    size_t   len;
    size_t   cap;
    int      err;
} ssh_wbuf_t;

typedef struct {
    const uint8_t *data;
    size_t         len;
    size_t         pos;
    int            err;
} ssh_rbuf_t;

void     ssh_put_be32(uint8_t *p, uint32_t v);
uint32_t ssh_get_be32(const uint8_t *p);

void ssh_wb_init(ssh_wbuf_t *b, uint8_t *buf, size_t cap);
void ssh_wb_u8(ssh_wbuf_t *b, uint8_t v);
void ssh_wb_bool(ssh_wbuf_t *b, int v);
void ssh_wb_u32(ssh_wbuf_t *b, uint32_t v);
void ssh_wb_raw(ssh_wbuf_t *b, const void *src, size_t n);
void ssh_wb_str(ssh_wbuf_t *b, const void *src, size_t n);
void ssh_wb_cstr(ssh_wbuf_t *b, const char *s);
void ssh_wb_mpint(ssh_wbuf_t *b, const uint8_t *be_bytes, size_t n);

void     ssh_rb_init(ssh_rbuf_t *b, const uint8_t *buf, size_t len);
uint8_t  ssh_rb_u8(ssh_rbuf_t *b);
uint32_t ssh_rb_u32(ssh_rbuf_t *b);
int      ssh_rb_raw(ssh_rbuf_t *b, uint8_t *dst, size_t n);
int      ssh_rb_str(ssh_rbuf_t *b, const uint8_t **ptr, size_t *len);
int      ssh_rb_cstr(ssh_rbuf_t *b, char *dst, size_t cap);
size_t   ssh_rb_rem(const ssh_rbuf_t *b);

/* Base64 helpers for OpenSSH keys */
size_t ssh_b64_encode(const uint8_t *src, size_t len, char *dst, size_t cap);
int    ssh_b64_decode(const char *src, size_t slen, uint8_t *dst, size_t cap);

#endif
