/*
 * SSH-2 client (68k Mac -> OpenSSH / Linux / macOS)
 * Usage: ssh [-p port] [-i keyfile] [user@]host [command...]
 */
#include "ssh_transport.h"
#include "ssh_buf.h"
#include "ssh_keys.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <netinet/in.h>

#ifdef __m68k__
#include <crisp_user.h>
#include <crisp_net.h>
#else
#include <netdb.h>
#include <arpa/inet.h>
#endif

static int connect_tcp(const char *host, int port)
{
    int fd;
    struct sockaddr_in sa;

#ifdef __m68k__
    uint32_t ip = 0;
    if (net_parse_ip(host, &ip) != 0 && net_dns(host, &ip) != 0) {
        fprintf(stderr, "ssh: cannot resolve %s\n", host);
        return -1;
    }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = (uint16_t)port;
    sa.sin_addr.s_addr = ip;
#else
    struct hostent *he = gethostbyname(host);
    if (!he) {
        fprintf(stderr, "ssh: cannot resolve %s\n", host);
        return -1;
    }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    memcpy(&sa.sin_addr, he->h_addr_list[0], 4);
#endif
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        fprintf(stderr, "ssh: connect to %s:%d failed\n", host, port);
        close(fd);
        return -1;
    }
    return fd;
}

static void read_password_prompt(const char *prompt, char *out, size_t cap)
{
    struct termios oldt, newt;
    int has_tty = (tcgetattr(0, &oldt) == 0);
    size_t n = 0;

    fputs(prompt, stderr);
    fflush(stderr);
    if (has_tty) {
        newt = oldt;
        newt.c_lflag &= ~(uint32_t)ECHO;
        tcsetattr(0, TCSANOW, &newt);
    }
    while (n + 1 < cap) {
        char ch;
        if (read(0, &ch, 1) <= 0)
            break;
        if (ch == '\r' || ch == '\n')
            break;
        if ((ch == 0x7f || ch == 0x08)) {
            if (n > 0) n--;
            continue;
        }
        out[n++] = ch;
    }
    out[n] = '\0';
    if (has_tty)
        tcsetattr(0, TCSANOW, &oldt);
    fputc('\n', stderr);
}

static int client_auth_pubkey(ssh_conn_t *c, const char *user,
                              const uint8_t sk[64], const uint8_t pk[32])
{
    uint8_t pub_blob[64], to_sign[512], sig[64], sig_blob[128], pkt[768];
    size_t pub_len = ssh_pubkey_encode(pk, pub_blob);
    ssh_wbuf_t tb, sb, wb;
    size_t plen;

    ssh_wb_init(&tb, to_sign, sizeof(to_sign));
    ssh_wb_str(&tb, c->session_id, 32);
    ssh_wb_u8(&tb, SSH_MSG_USERAUTH_REQUEST);
    ssh_wb_cstr(&tb, user);
    ssh_wb_cstr(&tb, "ssh-connection");
    ssh_wb_cstr(&tb, "publickey");
    ssh_wb_bool(&tb, 1);
    ssh_wb_cstr(&tb, "ssh-ed25519");
    ssh_wb_str(&tb, pub_blob, pub_len);

    crypto_ed25519_sign(sig, sk, to_sign, tb.len);
    ssh_wb_init(&sb, sig_blob, sizeof(sig_blob));
    ssh_wb_cstr(&sb, "ssh-ed25519");
    ssh_wb_str(&sb, sig, 64);

    ssh_wb_init(&wb, pkt, sizeof(pkt));
    ssh_wb_u8(&wb, SSH_MSG_USERAUTH_REQUEST);
    ssh_wb_cstr(&wb, user);
    ssh_wb_cstr(&wb, "ssh-connection");
    ssh_wb_cstr(&wb, "publickey");
    ssh_wb_bool(&wb, 1);
    ssh_wb_cstr(&wb, "ssh-ed25519");
    ssh_wb_str(&wb, pub_blob, pub_len);
    ssh_wb_str(&wb, sig_blob, sb.len);
    if (ssh_send_packet(c, pkt, wb.len) != 0)
        return -1;

    for (;;) {
        if (ssh_recv_packet(c, pkt, sizeof(pkt), &plen) != 0)
            return -1;
        if (pkt[0] == SSH_MSG_USERAUTH_BANNER)
            continue;
        if (pkt[0] == SSH_MSG_USERAUTH_SUCCESS)
            return 0;
        if (pkt[0] == SSH_MSG_USERAUTH_FAILURE)
            return 1;
    }
}

static int client_auth_password(ssh_conn_t *c, const char *user, const char *host)
{
    char prompt[128], pw[128];
    uint8_t pkt[512];
    ssh_wbuf_t wb;
    size_t plen;
    int tries;

    for (tries = 0; tries < 3; tries++) {
        snprintf(prompt, sizeof(prompt), "%s@%s's password: ", user, host);
        read_password_prompt(prompt, pw, sizeof(pw));

        ssh_wb_init(&wb, pkt, sizeof(pkt));
        ssh_wb_u8(&wb, SSH_MSG_USERAUTH_REQUEST);
        ssh_wb_cstr(&wb, user);
        ssh_wb_cstr(&wb, "ssh-connection");
        ssh_wb_cstr(&wb, "password");
        ssh_wb_bool(&wb, 0);
        ssh_wb_cstr(&wb, pw);
        crypto_wipe(pw, sizeof(pw));
        if (ssh_send_packet(c, pkt, wb.len) != 0)
            return -1;

        for (;;) {
            if (ssh_recv_packet(c, pkt, sizeof(pkt), &plen) != 0)
                return -1;
            if (pkt[0] == SSH_MSG_USERAUTH_BANNER)
                continue;
            if (pkt[0] == SSH_MSG_USERAUTH_SUCCESS)
                return 0;
            if (pkt[0] == SSH_MSG_USERAUTH_FAILURE) {
                fprintf(stderr, "Permission denied, please try again.\n");
                break;
            }
        }
    }
    return -1;
}

int cmd_ssh(int argc, char **argv)
{
    int port = 22;
    const char *key_path = NULL;
    const char *target = NULL;
    char user[64], host[128], def_key[256];
    char remote_cmd[512];
    int has_cmd = 0;
    int i, fd;
    ssh_conn_t conn;
    uint8_t *pkt;
    size_t plen;
    ssh_wbuf_t wb;
    ssh_rbuf_t rb;
    uint32_t remote_chan = 0;
    uint32_t local_win = 65536;
    struct termios orig_term;
    int raw_active = 0;
    int exit_code = 0;

    memset(&orig_term, 0, sizeof(orig_term));

    remote_cmd[0] = '\0';
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-p") == 0 && i + 1 < argc) {
            port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-i") == 0 && i + 1 < argc) {
            key_path = argv[++i];
        } else if (!target && argv[i][0] != '-') {
            target = argv[i];
        } else if (target) {
            size_t clen = strlen(remote_cmd);
            if (has_cmd && clen + 1 < sizeof(remote_cmd))
                remote_cmd[clen++] = ' ';
            snprintf(remote_cmd + clen, sizeof(remote_cmd) - clen, "%s", argv[i]);
            has_cmd = 1;
        }
    }

    if (!target) {
        fprintf(stderr, "usage: ssh [-p port] [-i keyfile] [user@]host [command...]\n");
        return 1;
    }

    {
        const char *at = strchr(target, '@');
        if (at) {
            size_t ulen = (size_t)(at - target);
            if (ulen >= sizeof(user)) ulen = sizeof(user) - 1;
            memcpy(user, target, ulen);
            user[ulen] = '\0';
            strncpy(host, at + 1, sizeof(host) - 1);
            host[sizeof(host) - 1] = '\0';
        } else {
            const char *envu = getenv("USER");
            strncpy(user, (envu && envu[0]) ? envu : "crisp", sizeof(user) - 1);
            user[sizeof(user) - 1] = '\0';
            strncpy(host, target, sizeof(host) - 1);
            host[sizeof(host) - 1] = '\0';
        }
    }

    if (!key_path) {
        const char *home = getenv("HOME");
        snprintf(def_key, sizeof(def_key), "%s/.ssh/id_ed25519",
                 (home && home[0]) ? home : "/home");
        key_path = def_key;
    }

    pkt = (uint8_t *)malloc(SSH_MAX_PACKET);
    if (!pkt)
        return 1;

    fprintf(stderr, "Connecting to %s:%d...\n", host, port);
    fd = connect_tcp(host, port);
    if (fd < 0) {
        free(pkt);
        return 1;
    }
    if (ssh_conn_init(&conn, fd, 0) != 0) {
        close(fd);
        free(pkt);
        return 1;
    }

    fprintf(stderr, "Key exchange...\n");
    if (ssh_handshake_client(&conn) != 0) {
        fprintf(stderr, "ssh: handshake failed\n");
        goto fail;
    }

    /* Request ssh-userauth service */
    ssh_wb_init(&wb, pkt, SSH_MAX_PACKET);
    ssh_wb_u8(&wb, SSH_MSG_SERVICE_REQUEST);
    ssh_wb_cstr(&wb, "ssh-userauth");
    if (ssh_send_packet(&conn, pkt, wb.len) != 0)
        goto fail;
    if (ssh_recv_packet(&conn, pkt, SSH_MAX_PACKET, &plen) != 0 ||
        pkt[0] != SSH_MSG_SERVICE_ACCEPT)
        goto fail;

    /* Try publickey auth first if key exists, then password auth */
    {
        uint8_t sk[64], pk[32];
        int authed = 0;
        if (ssh_key_load_openssh(key_path, sk, pk) == 0) {
            if (client_auth_pubkey(&conn, user, sk, pk) == 0)
                authed = 1;
            crypto_wipe(sk, sizeof(sk));
        }
        if (!authed && client_auth_password(&conn, user, host) != 0) {
            fprintf(stderr, "ssh: authentication failed\n");
            goto fail;
        }
    }

    /* Open session channel */
    ssh_wb_init(&wb, pkt, SSH_MAX_PACKET);
    ssh_wb_u8(&wb, SSH_MSG_CHANNEL_OPEN);
    ssh_wb_cstr(&wb, "session");
    ssh_wb_u32(&wb, 0);          /* sender channel 0 */
    ssh_wb_u32(&wb, local_win);  /* initial window */
    ssh_wb_u32(&wb, 8192);       /* max packet size */
    if (ssh_send_packet(&conn, pkt, wb.len) != 0)
        goto fail;

    for (;;) {
        if (ssh_recv_packet(&conn, pkt, SSH_MAX_PACKET, &plen) != 0)
            goto fail;
        if (pkt[0] == SSH_MSG_GLOBAL_REQUEST)
            continue;
        if (pkt[0] == SSH_MSG_CHANNEL_OPEN_CONF) {
            ssh_rb_init(&rb, pkt + 1, plen - 1);
            (void)ssh_rb_u32(&rb); /* recipient */
            remote_chan = ssh_rb_u32(&rb);
            break;
        }
        if (pkt[0] == SSH_MSG_CHANNEL_OPEN_FAIL) {
            fprintf(stderr, "ssh: channel open failed\n");
            goto fail;
        }
    }

    if (!has_cmd) {
        /* Request PTY + shell */
        struct winsize ws;
        uint32_t cols = 80, rows = 24;
        if (ioctl(0, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
            cols = ws.ws_col;
            rows = ws.ws_row;
        }
        ssh_wb_init(&wb, pkt, SSH_MAX_PACKET);
        ssh_wb_u8(&wb, SSH_MSG_CHANNEL_REQUEST);
        ssh_wb_u32(&wb, remote_chan);
        ssh_wb_cstr(&wb, "pty-req");
        ssh_wb_bool(&wb, 0);
        ssh_wb_cstr(&wb, "vt100");
        ssh_wb_u32(&wb, cols);
        ssh_wb_u32(&wb, rows);
        ssh_wb_u32(&wb, 0);
        ssh_wb_u32(&wb, 0);
        ssh_wb_str(&wb, "", 0);
        if (ssh_send_packet(&conn, pkt, wb.len) != 0)
            goto fail;

        ssh_wb_init(&wb, pkt, SSH_MAX_PACKET);
        ssh_wb_u8(&wb, SSH_MSG_CHANNEL_REQUEST);
        ssh_wb_u32(&wb, remote_chan);
        ssh_wb_cstr(&wb, "shell");
        ssh_wb_bool(&wb, 0);
        if (ssh_send_packet(&conn, pkt, wb.len) != 0)
            goto fail;

        if (tcgetattr(0, &orig_term) == 0) {
            struct termios raw = orig_term;
            cfmakeraw(&raw);
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 0;
            if (tcsetattr(0, TCSANOW, &raw) == 0)
                raw_active = 1;
        }
    } else {
        ssh_wb_init(&wb, pkt, SSH_MAX_PACKET);
        ssh_wb_u8(&wb, SSH_MSG_CHANNEL_REQUEST);
        ssh_wb_u32(&wb, remote_chan);
        ssh_wb_cstr(&wb, "exec");
        ssh_wb_bool(&wb, 0);
        ssh_wb_cstr(&wb, remote_cmd);
        if (ssh_send_packet(&conn, pkt, wb.len) != 0)
            goto fail;
    }

    /* Main I/O loop */
    {
        int esc_state = 1; /* 1 = at start of line, 2 = saw '~' */
        uint32_t consumed = 0;
        for (;;) {
            int did_io = 0;

            /* Poll incoming SSH packets */
            if (ssh_poll_readable(&conn, has_cmd ? 50 : 16) > 0) {
                if (ssh_recv_packet(&conn, pkt, SSH_MAX_PACKET, &plen) != 0)
                    break;
                did_io = 1;
                if (pkt[0] == SSH_MSG_CHANNEL_DATA) {
                    const uint8_t *dp;
                    size_t dlen;
                    ssh_rb_init(&rb, pkt + 1, plen - 1);
                    (void)ssh_rb_u32(&rb);
                    if (ssh_rb_str(&rb, &dp, &dlen) == 0 && dlen > 0) {
                        (void)write(1, dp, dlen);
                        consumed += (uint32_t)dlen;
                    }
                } else if (pkt[0] == SSH_MSG_CHANNEL_EXTENDED_DATA) {
                    const uint8_t *dp;
                    size_t dlen;
                    ssh_rb_init(&rb, pkt + 1, plen - 1);
                    (void)ssh_rb_u32(&rb);
                    (void)ssh_rb_u32(&rb);
                    if (ssh_rb_str(&rb, &dp, &dlen) == 0 && dlen > 0) {
                        (void)write(2, dp, dlen);
                        consumed += (uint32_t)dlen;
                    }
                } else if (pkt[0] == SSH_MSG_CHANNEL_REQUEST) {
                    char rtype[32];
                    ssh_rb_init(&rb, pkt + 1, plen - 1);
                    (void)ssh_rb_u32(&rb);
                    if (ssh_rb_cstr(&rb, rtype, sizeof(rtype)) == 0 &&
                        strcmp(rtype, "exit-status") == 0) {
                        (void)ssh_rb_u8(&rb);
                        exit_code = (int)ssh_rb_u32(&rb);
                    }
                } else if (pkt[0] == SSH_MSG_CHANNEL_EOF || pkt[0] == SSH_MSG_CHANNEL_CLOSE ||
                           pkt[0] == SSH_MSG_DISCONNECT) {
                    break;
                }
                if (consumed >= 16384) {
                    ssh_wb_init(&wb, pkt, 32);
                    ssh_wb_u8(&wb, SSH_MSG_CHANNEL_WINDOW_ADJUST);
                    ssh_wb_u32(&wb, remote_chan);
                    ssh_wb_u32(&wb, consumed);
                    ssh_send_packet(&conn, pkt, wb.len);
                    consumed = 0;
                }
            }

            /* Poll local keyboard in interactive mode */
            if (!has_cmd && raw_active) {
                uint8_t ibuf[64];
                ssize_t nr = read(0, ibuf, sizeof(ibuf));
                if (nr > 0) {
                    size_t k;
                    int disconnect = 0;
                    for (k = 0; k < (size_t)nr; k++) {
                        if (esc_state == 1 && ibuf[k] == '~') {
                            esc_state = 2;
                        } else if (esc_state == 2 && ibuf[k] == '.') {
                            disconnect = 1;
                            break;
                        } else {
                            esc_state = (ibuf[k] == '\r' || ibuf[k] == '\n') ? 1 : 0;
                        }
                    }
                    if (disconnect)
                        break;
                    ssh_wb_init(&wb, pkt, SSH_MAX_PACKET);
                    ssh_wb_u8(&wb, SSH_MSG_CHANNEL_DATA);
                    ssh_wb_u32(&wb, remote_chan);
                    ssh_wb_str(&wb, ibuf, (size_t)nr);
                    if (ssh_send_packet(&conn, pkt, wb.len) != 0)
                        break;
                    did_io = 1;
                }
            }

            if (!did_io)
                usleep(10000);
        }
    }

    if (raw_active)
        tcsetattr(0, TCSANOW, &orig_term);
    ssh_conn_free(&conn);
    close(fd);
    free(pkt);
    return exit_code;

fail:
    if (raw_active)
        tcsetattr(0, TCSANOW, &orig_term);
    ssh_conn_free(&conn);
    close(fd);
    free(pkt);
    return 1;
}
