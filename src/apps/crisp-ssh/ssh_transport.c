/*
 * SSH-2 transport layer:
 *   - Banner exchange
 *   - KEX: curve25519-sha256
 *   - Host key: ssh-ed25519
 *   - AEAD cipher: chacha20-poly1305@openssh.com
 */
#include "ssh_transport.h"
#include "ssh_buf.h"
#include "ssh_keys.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"
#include "sha256.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>

#ifdef __m68k__
#include <crisp_net.h>
#else
#include <sys/select.h>
#endif

static int tcp_send_all(int fd, const uint8_t *buf, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        int n = (int)send(fd, buf + sent, len - sent, 0);
        if (n <= 0)
            return -1;
        sent += (size_t)n;
    }
    return 0;
}

static int tcp_recv_exact(int fd, uint8_t *buf, size_t len)
{
    size_t got = 0;
    while (got < len) {
        int n = (int)recv(fd, buf + got, len - got, 0);
        if (n <= 0)
            return -1;
        got += (size_t)n;
    }
    return 0;
}

int ssh_poll_readable(ssh_conn_t *c, int timeout_ms)
{
    if (!c || c->fd < 0)
        return -1;
#ifdef __m68k__
    {
        int ticks = (timeout_ms <= 0) ? 0 : ((timeout_ms + 15) / 16);
        return sock_poll(c->fd, ticks);
    }
#else
    {
        fd_set rfds;
        struct timeval tv;
        FD_ZERO(&rfds);
        FD_SET(c->fd, &rfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        return select(c->fd + 1, &rfds, NULL, NULL, &tv);
    }
#endif
}

int ssh_conn_init(ssh_conn_t *c, int fd, int is_server)
{
    memset(c, 0, sizeof(*c));
    c->fd = fd;
    c->is_server = is_server;
    c->tx_buf = (uint8_t *)malloc(SSH_MAX_PACKET + 128);
    c->rx_buf = (uint8_t *)malloc(SSH_MAX_PACKET + 128);
    if (!c->tx_buf || !c->rx_buf) {
        ssh_conn_free(c);
        return -1;
    }
    return 0;
}

void ssh_conn_free(ssh_conn_t *c)
{
    if (!c)
        return;
    crypto_wipe(c->tx_key, sizeof(c->tx_key));
    crypto_wipe(c->rx_key, sizeof(c->rx_key));
    if (c->tx_buf) {
        free(c->tx_buf);
        c->tx_buf = NULL;
    }
    if (c->rx_buf) {
        free(c->rx_buf);
        c->rx_buf = NULL;
    }
}

static void seq_nonce(uint32_t seq, uint8_t nonce[8])
{
    nonce[0] = 0;
    nonce[1] = 0;
    nonce[2] = 0;
    nonce[3] = 0;
    ssh_put_be32(nonce + 4, seq);
}

int ssh_send_packet(ssh_conn_t *c, const uint8_t *payload, size_t len)
{
    size_t pad_len, pkt_len, total;
    uint8_t *buf = c->tx_buf;

    if (len + 32 > SSH_MAX_PACKET)
        return -1;

    if (!c->encrypted) {
        size_t block = 8;
        size_t unpadded = 4 + 1 + len;
        pad_len = block - (unpadded % block);
        if (pad_len < 4)
            pad_len += block;
        pkt_len = 1 + len + pad_len;
        ssh_put_be32(buf, (uint32_t)pkt_len);
        buf[4] = (uint8_t)pad_len;
        if (len > 0)
            memcpy(buf + 5, payload, len);
        ssh_rand(buf + 5 + len, pad_len);
        total = 4 + pkt_len;
    } else {
        /* OpenSSH chacha20-poly1305@openssh.com:
         * AAD (4-byte length) is NOT included in pad alignment! */
        size_t block = 8;
        size_t unpadded = 1 + len;
        uint8_t nonce[8];
        uint8_t poly_block[64];
        uint8_t hdr_plain[4];
        uint8_t mac[16];

        pad_len = block - (unpadded % block);
        if (pad_len < 4)
            pad_len += block;
        pkt_len = 1 + len + pad_len;

        ssh_put_be32(hdr_plain, (uint32_t)pkt_len);
        seq_nonce(c->tx_seq, nonce);

        /* Encrypt 4-byte packet length with K_header (tx_key[32..63]), ctr=0 */
        crypto_chacha20_djb(buf, hdr_plain, 4, c->tx_key + 32, nonce, 0);

        /* Prepare plaintext body in buf[4..4+pkt_len) */
        buf[4] = (uint8_t)pad_len;
        if (len > 0)
            memcpy(buf + 5, payload, len);
        ssh_rand(buf + 5 + len, pad_len);

        /* Generate Poly1305 key using K_main (tx_key[0..31]), ctr=0 */
        memset(poly_block, 0, sizeof(poly_block));
        crypto_chacha20_djb(poly_block, poly_block, 64, c->tx_key, nonce, 0);

        /* Encrypt body in-place using K_main, ctr=1 */
        crypto_chacha20_djb(buf + 4, buf + 4, pkt_len, c->tx_key, nonce, 1);

        /* Poly1305 MAC over encrypted_len[4] || encrypted_body[pkt_len] */
        crypto_poly1305(mac, buf, 4 + pkt_len, poly_block);
        memcpy(buf + 4 + pkt_len, mac, 16);
        crypto_wipe(poly_block, sizeof(poly_block));
        total = 4 + pkt_len + 16;
    }

    c->tx_seq++;
    return tcp_send_all(c->fd, buf, total);
}

int ssh_recv_packet(ssh_conn_t *c, uint8_t *out, size_t cap, size_t *out_len)
{
    uint8_t *buf = c->rx_buf;

    for (;;) {
        uint32_t pkt_len;
        uint8_t pad_len;
        size_t pay_len;

        if (!c->encrypted) {
            if (tcp_recv_exact(c->fd, buf, 4) != 0)
                return -1;
            pkt_len = ssh_get_be32(buf);
            if (pkt_len < 2 || pkt_len > SSH_MAX_PACKET)
                return -1;
            if (tcp_recv_exact(c->fd, buf + 4, pkt_len) != 0)
                return -1;
            pad_len = buf[4];
            if (pad_len >= pkt_len)
                return -1;
            pay_len = pkt_len - 1 - pad_len;
        } else {
            uint8_t nonce[8];
            uint8_t hdr_plain[4];
            uint8_t poly_block[64];
            uint8_t mac_calc[16];

            if (tcp_recv_exact(c->fd, buf, 4) != 0)
                return -1;
            seq_nonce(c->rx_seq, nonce);
            crypto_chacha20_djb(hdr_plain, buf, 4, c->rx_key + 32, nonce, 0);
            pkt_len = ssh_get_be32(hdr_plain);
            if (pkt_len < 2 || pkt_len > SSH_MAX_PACKET)
                return -1;
            if (tcp_recv_exact(c->fd, buf + 4, pkt_len + 16) != 0)
                return -1;

            memset(poly_block, 0, sizeof(poly_block));
            crypto_chacha20_djb(poly_block, poly_block, 64, c->rx_key, nonce, 0);
            crypto_poly1305(mac_calc, buf, 4 + pkt_len, poly_block);
            crypto_wipe(poly_block, sizeof(poly_block));
            if (crypto_verify16(mac_calc, buf + 4 + pkt_len) != 0)
                return -1;

            crypto_chacha20_djb(buf + 4, buf + 4, pkt_len, c->rx_key, nonce, 1);
            pad_len = buf[4];
            if (pad_len >= pkt_len)
                return -1;
            pay_len = pkt_len - 1 - pad_len;
        }

        c->rx_seq++;
        if (pay_len == 0)
            continue;
        /* Transparently skip IGNORE and DEBUG packets */
        if (buf[5] == SSH_MSG_IGNORE || buf[5] == SSH_MSG_DEBUG)
            continue;
        if (pay_len > cap)
            return -1;
        memcpy(out, buf + 5, pay_len);
        if (out_len)
            *out_len = pay_len;
        return 0;
    }
}

static int exchange_banners(ssh_conn_t *c)
{
    char tx[64];
    int n = snprintf(tx, sizeof(tx), "%s\r\n", SSH_BANNER);
    size_t pos = 0;

    if (tcp_send_all(c->fd, (const uint8_t *)tx, (size_t)n) != 0)
        return -1;

    for (;;) {
        uint8_t ch;
        pos = 0;
        while (pos + 1 < sizeof(c->peer_banner)) {
            if (tcp_recv_exact(c->fd, &ch, 1) != 0)
                return -1;
            if (ch == '\n')
                break;
            if (ch != '\r')
                c->peer_banner[pos++] = (char)ch;
        }
        c->peer_banner[pos] = '\0';
        if (strncmp(c->peer_banner, "SSH-2.0-", 8) == 0)
            return 0;
        /* Ignore pre-banner lines (RFC 4253 section 4.2) */
        if (strncmp(c->peer_banner, "SSH-", 4) == 0)
            return -1;
    }
}

static size_t build_kexinit(uint8_t *out, size_t cap)
{
    ssh_wbuf_t wb;
    uint8_t cookie[16];

    ssh_rand(cookie, sizeof(cookie));
    ssh_wb_init(&wb, out, cap);
    ssh_wb_u8(&wb, SSH_MSG_KEXINIT);
    ssh_wb_raw(&wb, cookie, 16);
    ssh_wb_cstr(&wb, "curve25519-sha256,curve25519-sha256@libssh.org");
    ssh_wb_cstr(&wb, "ssh-ed25519");
    ssh_wb_cstr(&wb, "chacha20-poly1305@openssh.com");
    ssh_wb_cstr(&wb, "chacha20-poly1305@openssh.com");
    ssh_wb_cstr(&wb, "hmac-sha2-256"); /* unused with AEAD, required non-empty by RFC */
    ssh_wb_cstr(&wb, "hmac-sha2-256");
    ssh_wb_cstr(&wb, "none");
    ssh_wb_cstr(&wb, "none");
    ssh_wb_cstr(&wb, "");
    ssh_wb_cstr(&wb, "");
    ssh_wb_bool(&wb, 0);
    ssh_wb_u32(&wb, 0);
    return wb.err ? 0 : wb.len;
}

static void sha256_update_str(SHA256_CTX *ctx, const uint8_t *p, size_t len)
{
    uint8_t hdr[4];
    ssh_put_be32(hdr, (uint32_t)len);
    sha256_update(ctx, hdr, 4);
    if (len > 0)
        sha256_update(ctx, p, len);
}

static void compute_exchange_hash(const char *v_c, const char *v_s,
                                  const uint8_t *i_c, size_t i_c_len,
                                  const uint8_t *i_s, size_t i_s_len,
                                  const uint8_t *k_s, size_t k_s_len,
                                  const uint8_t q_c[32], const uint8_t q_s[32],
                                  const uint8_t *k_mpint, size_t k_mpint_len,
                                  uint8_t h_out[32])
{
    SHA256_CTX ctx;
    sha256_init(&ctx);
    sha256_update_str(&ctx, (const uint8_t *)v_c, strlen(v_c));
    sha256_update_str(&ctx, (const uint8_t *)v_s, strlen(v_s));
    sha256_update_str(&ctx, i_c, i_c_len);
    sha256_update_str(&ctx, i_s, i_s_len);
    sha256_update_str(&ctx, k_s, k_s_len);
    sha256_update_str(&ctx, q_c, 32);
    sha256_update_str(&ctx, q_s, 32);
    sha256_update(&ctx, k_mpint, k_mpint_len);
    sha256_final(&ctx, h_out);
}

static void derive_key64(const uint8_t *k_mpint, size_t k_mpint_len,
                         const uint8_t h[32], char letter,
                         const uint8_t session_id[32], uint8_t out[64])
{
    SHA256_CTX ctx;
    uint8_t ch = (uint8_t)letter;

    sha256_init(&ctx);
    sha256_update(&ctx, k_mpint, k_mpint_len);
    sha256_update(&ctx, h, 32);
    sha256_update(&ctx, &ch, 1);
    sha256_update(&ctx, session_id, 32);
    sha256_final(&ctx, out);

    sha256_init(&ctx);
    sha256_update(&ctx, k_mpint, k_mpint_len);
    sha256_update(&ctx, h, 32);
    sha256_update(&ctx, out, 32);
    sha256_final(&ctx, out + 32);
}

int ssh_handshake_client(ssh_conn_t *c)
{
    uint8_t my_kex[512], peer_kex[2048], pkt[1024];
    size_t my_kex_len, peer_kex_len, plen;
    uint8_t eph_sk[32], eph_pk[32], shared[32];
    uint8_t k_mpint[40], h[32];
    ssh_wbuf_t wb;
    ssh_rbuf_t rb, sb;
    const uint8_t *k_s, *q_s, *sig_blob, *sig_raw;
    size_t k_s_len, q_s_len, sig_blob_len, sig_raw_len;
    char sig_algo[32];
    uint8_t newkeys = SSH_MSG_NEWKEYS;

    if (exchange_banners(c) != 0)
        return -1;

    my_kex_len = build_kexinit(my_kex, sizeof(my_kex));
    if (my_kex_len == 0 || ssh_send_packet(c, my_kex, my_kex_len) != 0)
        return -1;
    if (ssh_recv_packet(c, peer_kex, sizeof(peer_kex), &peer_kex_len) != 0 ||
        peer_kex[0] != SSH_MSG_KEXINIT)
        return -1;

    ssh_rand(eph_sk, 32);
    crypto_x25519_public_key(eph_pk, eph_sk);

    ssh_wb_init(&wb, pkt, sizeof(pkt));
    ssh_wb_u8(&wb, SSH_MSG_KEX_ECDH_INIT);
    ssh_wb_str(&wb, eph_pk, 32);
    if (ssh_send_packet(c, pkt, wb.len) != 0)
        return -1;

    if (ssh_recv_packet(c, pkt, sizeof(pkt), &plen) != 0 || pkt[0] != SSH_MSG_KEX_ECDH_REPLY)
        return -1;

    ssh_rb_init(&rb, pkt + 1, plen - 1);
    if (ssh_rb_str(&rb, &k_s, &k_s_len) != 0 ||
        ssh_rb_str(&rb, &q_s, &q_s_len) != 0 || q_s_len != 32 ||
        ssh_rb_str(&rb, &sig_blob, &sig_blob_len) != 0)
        return -1;
    if (ssh_pubkey_decode(k_s, k_s_len, c->peer_host_pk) != 0)
        return -1;

    crypto_x25519(shared, eph_sk, q_s);
    crypto_wipe(eph_sk, sizeof(eph_sk));
    {
        uint8_t z = 0;
        int i;
        for (i = 0; i < 32; i++) z |= shared[i];
        if (z == 0)
            return -1;
    }

    ssh_wb_init(&wb, k_mpint, sizeof(k_mpint));
    ssh_wb_mpint(&wb, shared, 32);
    crypto_wipe(shared, sizeof(shared));

    compute_exchange_hash(SSH_BANNER, c->peer_banner,
                          my_kex, my_kex_len,
                          peer_kex, peer_kex_len,
                          k_s, k_s_len, eph_pk, q_s,
                          k_mpint, wb.len, h);

    /* Verify server Ed25519 signature over H */
    ssh_rb_init(&sb, sig_blob, sig_blob_len);
    if (ssh_rb_cstr(&sb, sig_algo, sizeof(sig_algo)) != 0 ||
        strcmp(sig_algo, "ssh-ed25519") != 0 ||
        ssh_rb_str(&sb, &sig_raw, &sig_raw_len) != 0 || sig_raw_len != 64)
        return -1;
    if (crypto_ed25519_check(sig_raw, c->peer_host_pk, h, 32) != 0)
        return -1;

    if (!c->has_session_id) {
        memcpy(c->session_id, h, 32);
        c->has_session_id = 1;
    }

    derive_key64(k_mpint, wb.len, h, 'C', c->session_id, c->tx_key);
    derive_key64(k_mpint, wb.len, h, 'D', c->session_id, c->rx_key);
    crypto_wipe(k_mpint, sizeof(k_mpint));

    if (ssh_send_packet(c, &newkeys, 1) != 0)
        return -1;
    if (ssh_recv_packet(c, pkt, sizeof(pkt), &plen) != 0 || pkt[0] != SSH_MSG_NEWKEYS)
        return -1;

    c->encrypted = 1;
    return 0;
}

int ssh_handshake_server(ssh_conn_t *c, const uint8_t host_sk[64], const uint8_t host_pk[32])
{
    uint8_t my_kex[512], peer_kex[2048], pkt[1024];
    size_t my_kex_len, peer_kex_len, plen;
    uint8_t eph_sk[32], eph_pk[32], shared[32];
    uint8_t k_s[64], k_mpint[40], h[32], sig[64], sig_blob[128];
    size_t k_s_len;
    ssh_wbuf_t wb, sb;
    ssh_rbuf_t rb;
    const uint8_t *q_c;
    size_t q_c_len;
    uint8_t newkeys = SSH_MSG_NEWKEYS;

    if (exchange_banners(c) != 0)
        return -1;

    my_kex_len = build_kexinit(my_kex, sizeof(my_kex));
    if (my_kex_len == 0 || ssh_send_packet(c, my_kex, my_kex_len) != 0)
        return -1;
    if (ssh_recv_packet(c, peer_kex, sizeof(peer_kex), &peer_kex_len) != 0 ||
        peer_kex[0] != SSH_MSG_KEXINIT)
        return -1;

    if (ssh_recv_packet(c, pkt, sizeof(pkt), &plen) != 0 || pkt[0] != SSH_MSG_KEX_ECDH_INIT)
        return -1;
    ssh_rb_init(&rb, pkt + 1, plen - 1);
    if (ssh_rb_str(&rb, &q_c, &q_c_len) != 0 || q_c_len != 32)
        return -1;

    ssh_rand(eph_sk, 32);
    crypto_x25519_public_key(eph_pk, eph_sk);
    crypto_x25519(shared, eph_sk, q_c);
    crypto_wipe(eph_sk, sizeof(eph_sk));
    {
        uint8_t z = 0;
        int i;
        for (i = 0; i < 32; i++) z |= shared[i];
        if (z == 0)
            return -1;
    }

    k_s_len = ssh_pubkey_encode(host_pk, k_s);
    ssh_wb_init(&wb, k_mpint, sizeof(k_mpint));
    ssh_wb_mpint(&wb, shared, 32);
    crypto_wipe(shared, sizeof(shared));

    compute_exchange_hash(c->peer_banner, SSH_BANNER,
                          peer_kex, peer_kex_len,
                          my_kex, my_kex_len,
                          k_s, k_s_len, q_c, eph_pk,
                          k_mpint, wb.len, h);

    crypto_ed25519_sign(sig, host_sk, h, 32);
    ssh_wb_init(&sb, sig_blob, sizeof(sig_blob));
    ssh_wb_cstr(&sb, "ssh-ed25519");
    ssh_wb_str(&sb, sig, 64);

    ssh_wb_init(&wb, pkt, sizeof(pkt));
    ssh_wb_u8(&wb, SSH_MSG_KEX_ECDH_REPLY);
    ssh_wb_str(&wb, k_s, k_s_len);
    ssh_wb_str(&wb, eph_pk, 32);
    ssh_wb_str(&wb, sig_blob, sb.len);
    if (ssh_send_packet(c, pkt, wb.len) != 0)
        return -1;

    if (!c->has_session_id) {
        memcpy(c->session_id, h, 32);
        c->has_session_id = 1;
    }

    /* Server TX = 'D', Server RX = 'C' */
    {
        ssh_wbuf_t kw;
        ssh_wb_init(&kw, k_mpint, sizeof(k_mpint));
        /* k_mpint already holds encoded shared secret; recalc length */
        uint32_t mlen = ssh_get_be32(k_mpint) + 4;
        derive_key64(k_mpint, mlen, h, 'D', c->session_id, c->tx_key);
        derive_key64(k_mpint, mlen, h, 'C', c->session_id, c->rx_key);
        crypto_wipe(k_mpint, sizeof(k_mpint));
        (void)kw;
    }

    if (ssh_send_packet(c, &newkeys, 1) != 0)
        return -1;
    if (ssh_recv_packet(c, pkt, sizeof(pkt), &plen) != 0 || pkt[0] != SSH_MSG_NEWKEYS)
        return -1;

    c->encrypted = 1;
    return 0;
}
