/* SSH-2 transport layer (RFC 4253 + curve25519-sha256 + chacha20-poly1305@openssh.com) */
#ifndef CRISP_SSH_TRANSPORT_H
#define CRISP_SSH_TRANSPORT_H

#include <stdint.h>
#include <stddef.h>

#define SSH_BANNER           "SSH-2.0-CrispSSH_1.0"
#define SSH_MAX_PACKET       16384

/* Standard SSH-2 message numbers */
#define SSH_MSG_DISCONNECT              1
#define SSH_MSG_IGNORE                  2
#define SSH_MSG_UNIMPLEMENTED           3
#define SSH_MSG_DEBUG                   4
#define SSH_MSG_SERVICE_REQUEST         5
#define SSH_MSG_SERVICE_ACCEPT          6
#define SSH_MSG_KEXINIT                 20
#define SSH_MSG_NEWKEYS                 21
#define SSH_MSG_KEX_ECDH_INIT           30
#define SSH_MSG_KEX_ECDH_REPLY          31
#define SSH_MSG_USERAUTH_REQUEST        50
#define SSH_MSG_USERAUTH_FAILURE        51
#define SSH_MSG_USERAUTH_SUCCESS        52
#define SSH_MSG_USERAUTH_BANNER         53
#define SSH_MSG_USERAUTH_PK_OK          60
#define SSH_MSG_GLOBAL_REQUEST          80
#define SSH_MSG_REQUEST_SUCCESS         81
#define SSH_MSG_REQUEST_FAILURE         82
#define SSH_MSG_CHANNEL_OPEN            90
#define SSH_MSG_CHANNEL_OPEN_CONF       91
#define SSH_MSG_CHANNEL_OPEN_FAIL       92
#define SSH_MSG_CHANNEL_WINDOW_ADJUST   93
#define SSH_MSG_CHANNEL_DATA            94
#define SSH_MSG_CHANNEL_EXTENDED_DATA   95
#define SSH_MSG_CHANNEL_EOF             96
#define SSH_MSG_CHANNEL_CLOSE           97
#define SSH_MSG_CHANNEL_REQUEST         98
#define SSH_MSG_CHANNEL_SUCCESS         99
#define SSH_MSG_CHANNEL_FAILURE         100

typedef struct {
    int      fd;
    int      is_server;
    int      encrypted;
    uint32_t tx_seq;
    uint32_t rx_seq;
    uint8_t  tx_key[64]; /* [0..31] = K_main, [32..63] = K_header */
    uint8_t  rx_key[64];
    uint8_t  session_id[32];
    int      has_session_id;
    char     peer_banner[256];
    uint8_t  peer_host_pk[32];
    /* Packet I/O staging buffers (allocated on heap to keep stack tiny) */
    uint8_t *tx_buf;
    uint8_t *rx_buf;
} ssh_conn_t;

int  ssh_conn_init(ssh_conn_t *c, int fd, int is_server);
void ssh_conn_free(ssh_conn_t *c);

int  ssh_send_packet(ssh_conn_t *c, const uint8_t *payload, size_t len);
int  ssh_recv_packet(ssh_conn_t *c, uint8_t *out, size_t cap, size_t *out_len);
int  ssh_poll_readable(ssh_conn_t *c, int timeout_ms);

/* Full banner + KEXINIT + curve25519-sha256 + NEWKEYS handshake */
int  ssh_handshake_client(ssh_conn_t *c);
int  ssh_handshake_server(ssh_conn_t *c, const uint8_t host_sk[64], const uint8_t host_pk[32]);

#endif
