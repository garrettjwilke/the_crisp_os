/*
 * SSH-2 server daemon (modern Mac -> 68k Mac)
 * Supports interactive PTY shell (/bin/sh) and remote exec,
 * with Ed25519 authorized_keys and salted password auth.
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
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <netinet/in.h>

#ifdef __m68k__
#include <crisp_user.h>
#include <crisp_net.h>
#include <crisp_xdg.h>
#include <crisp_config.h>
#else
#include <sys/select.h>
#endif

static int g_allow_pw = 1;
static char g_cfg_dir[160];
static char g_host_key_path[220];
static char g_passwd_path[220];
static char g_auth_keys_path[220];

static void init_paths(int *port_out)
{
    const char *home = getenv("HOME");
    if (!home || !home[0])
        home = "/home";
#ifdef __m68k__
    {
        char base[128];
        crisp_xdg_config(base, sizeof(base));
        snprintf(g_cfg_dir, sizeof(g_cfg_dir), "%s/ssh", base);
    }
    crisp_config_mkdirs(g_cfg_dir);
#else
    snprintf(g_cfg_dir, sizeof(g_cfg_dir), "/tmp/crisp_sshd_test");
    mkdir(g_cfg_dir, 0700);
#endif
    snprintf(g_host_key_path, sizeof(g_host_key_path), "%s/ssh_host_ed25519_key", g_cfg_dir);
    snprintf(g_passwd_path, sizeof(g_passwd_path), "%s/passwd", g_cfg_dir);
    snprintf(g_auth_keys_path, sizeof(g_auth_keys_path), "%s/.ssh/authorized_keys", home);

#ifdef __m68k__
    {
        char cpath[220], val[32];
        snprintf(cpath, sizeof(cpath), "%s/config", g_cfg_dir);
        if (crisp_config_get(cpath, "port", val, sizeof(val)) == 0) {
            int p = atoi(val);
            if (p > 0 && p < 65536)
                *port_out = p;
        }
        if (crisp_config_get(cpath, "password_auth", val, sizeof(val)) == 0)
            g_allow_pw = atoi(val) ? 1 : 0;
    }
#else
    (void)port_out;
#endif
}

static int ensure_host_key(uint8_t sk[64], uint8_t pk[32])
{
    if (ssh_key_load_openssh(g_host_key_path, sk, pk) == 0)
        return 0;
    ssh_key_generate(sk, pk);
    return ssh_key_save_openssh(g_host_key_path, sk, pk, "crisp-sshd");
}

static int recv_packet_wait(ssh_conn_t *c, uint8_t *out, size_t cap,
                            size_t *out_len, int max_ms)
{
    int elapsed = 0;
    while (elapsed < max_ms) {
        int r = ssh_poll_readable(c, 250);
        if (r > 0)
            return ssh_recv_packet(c, out, cap, out_len);
        if (r < 0)
            return -1;
        elapsed += 250;
    }
    return -1;
}

static int server_authenticate(ssh_conn_t *c, uint8_t *pkt)
{
    size_t plen;
    ssh_wbuf_t wb;
    ssh_rbuf_t rb;
    int tries = 0;

    /* Expect SSH_MSG_SERVICE_REQUEST("ssh-userauth") */
    if (recv_packet_wait(c, pkt, SSH_MAX_PACKET, &plen, 15000) != 0 ||
        pkt[0] != SSH_MSG_SERVICE_REQUEST)
        return -1;
    ssh_wb_init(&wb, pkt, 64);
    ssh_wb_u8(&wb, SSH_MSG_SERVICE_ACCEPT);
    ssh_wb_cstr(&wb, "ssh-userauth");
    if (ssh_send_packet(c, pkt, wb.len) != 0)
        return -1;

    while (tries < 8) {
        char user[64], svc[32], method[32];
        if (recv_packet_wait(c, pkt, SSH_MAX_PACKET, &plen, 60000) != 0)
            return -1;
        if (pkt[0] != SSH_MSG_USERAUTH_REQUEST)
            continue;
        tries++;
        ssh_rb_init(&rb, pkt + 1, plen - 1);
        if (ssh_rb_cstr(&rb, user, sizeof(user)) != 0 ||
            ssh_rb_cstr(&rb, svc, sizeof(svc)) != 0 ||
            ssh_rb_cstr(&rb, method, sizeof(method)) != 0)
            return -1;

        if (strcmp(method, "publickey") == 0) {
            uint8_t has_sig = ssh_rb_u8(&rb);
            char algo[32];
            const uint8_t *kblob, *sblob, *sraw;
            size_t klen, slen, srlen;
            uint8_t pk[32];

            if (ssh_rb_cstr(&rb, algo, sizeof(algo)) == 0 &&
                strcmp(algo, "ssh-ed25519") == 0 &&
                ssh_rb_str(&rb, &kblob, &klen) == 0 &&
                ssh_pubkey_decode(kblob, klen, pk) == 0 &&
                ssh_authorized_keys_has(g_auth_keys_path, pk)) {
                if (!has_sig) {
                    /* Probe: tell client this key is acceptable */
                    ssh_wb_init(&wb, pkt, 256);
                    ssh_wb_u8(&wb, SSH_MSG_USERAUTH_PK_OK);
                    ssh_wb_cstr(&wb, "ssh-ed25519");
                    ssh_wb_str(&wb, kblob, klen);
                    if (ssh_send_packet(c, pkt, wb.len) != 0)
                        return -1;
                    continue;
                }
                if (ssh_rb_str(&rb, &sblob, &slen) == 0) {
                    ssh_rbuf_t sb;
                    char salgo[32];
                    uint8_t to_sign[512];
                    ssh_wbuf_t tb;
                    ssh_rb_init(&sb, sblob, slen);
                    if (ssh_rb_cstr(&sb, salgo, sizeof(salgo)) == 0 &&
                        strcmp(salgo, "ssh-ed25519") == 0 &&
                        ssh_rb_str(&sb, &sraw, &srlen) == 0 && srlen == 64) {
                        ssh_wb_init(&tb, to_sign, sizeof(to_sign));
                        ssh_wb_str(&tb, c->session_id, 32);
                        ssh_wb_u8(&tb, SSH_MSG_USERAUTH_REQUEST);
                        ssh_wb_cstr(&tb, user);
                        ssh_wb_cstr(&tb, svc);
                        ssh_wb_cstr(&tb, "publickey");
                        ssh_wb_bool(&tb, 1);
                        ssh_wb_cstr(&tb, "ssh-ed25519");
                        ssh_wb_str(&tb, kblob, klen);
                        if (crypto_ed25519_check(sraw, pk, to_sign, tb.len) == 0) {
                            uint8_t ok = SSH_MSG_USERAUTH_SUCCESS;
                            ssh_send_packet(c, &ok, 1);
                            return 0;
                        }
                    }
                }
            }
        } else if (strcmp(method, "password") == 0 && g_allow_pw) {
            uint8_t chg = ssh_rb_u8(&rb);
            char pw[128];
            if (!chg && ssh_rb_cstr(&rb, pw, sizeof(pw)) == 0) {
                int ok = ssh_passwd_verify(g_passwd_path, pw);
                crypto_wipe(pw, sizeof(pw));
                if (ok) {
                    uint8_t msg = SSH_MSG_USERAUTH_SUCCESS;
                    ssh_send_packet(c, &msg, 1);
                    return 0;
                }
            }
        }

        ssh_wb_init(&wb, pkt, 128);
        ssh_wb_u8(&wb, SSH_MSG_USERAUTH_FAILURE);
        ssh_wb_cstr(&wb, g_allow_pw ? "publickey,password" : "publickey");
        ssh_wb_bool(&wb, 0);
        if (ssh_send_packet(c, pkt, wb.len) != 0)
            return -1;
    }
    return -1;
}

static void send_channel_reply(ssh_conn_t *c, uint32_t remote_chan, int ok)
{
    uint8_t buf[8];
    ssh_wbuf_t wb;
    ssh_wb_init(&wb, buf, sizeof(buf));
    ssh_wb_u8(&wb, ok ? SSH_MSG_CHANNEL_SUCCESS : SSH_MSG_CHANNEL_FAILURE);
    ssh_wb_u32(&wb, remote_chan);
    ssh_send_packet(c, buf, wb.len);
}

static void send_exit_and_close(ssh_conn_t *c, uint32_t remote_chan, int code)
{
    uint8_t buf[64];
    ssh_wbuf_t wb;

    ssh_wb_init(&wb, buf, sizeof(buf));
    ssh_wb_u8(&wb, SSH_MSG_CHANNEL_REQUEST);
    ssh_wb_u32(&wb, remote_chan);
    ssh_wb_cstr(&wb, "exit-status");
    ssh_wb_bool(&wb, 0);
    ssh_wb_u32(&wb, (uint32_t)code);
    ssh_send_packet(c, buf, wb.len);

    ssh_wb_init(&wb, buf, sizeof(buf));
    ssh_wb_u8(&wb, SSH_MSG_CHANNEL_EOF);
    ssh_wb_u32(&wb, remote_chan);
    ssh_send_packet(c, buf, wb.len);

    ssh_wb_init(&wb, buf, sizeof(buf));
    ssh_wb_u8(&wb, SSH_MSG_CHANNEL_CLOSE);
    ssh_wb_u32(&wb, remote_chan);
    ssh_send_packet(c, buf, wb.len);
}

static void handle_session(int cfd, const uint8_t host_sk[64], const uint8_t host_pk[32])
{
    ssh_conn_t conn;
    uint8_t *pkt = (uint8_t *)malloc(SSH_MAX_PACKET);
    size_t plen;
    ssh_wbuf_t wb;
    ssh_rbuf_t rb;
    uint32_t remote_chan = 0;
    int chan_open = 0;
    int pty_master = -1;
    int pipe_out = -1;
    int child_pid = -1;
    uint16_t pty_cols = 80, pty_rows = 24;
    int want_pty = 0;

    if (!pkt || ssh_conn_init(&conn, cfd, 1) != 0) {
        free(pkt);
        return;
    }

    if (ssh_handshake_server(&conn, host_sk, host_pk) != 0)
        goto done;
    if (server_authenticate(&conn, pkt) != 0)
        goto done;

    /* Wait for channel open + shell/exec request, then pump */
    for (;;) {
        int did_io = 0;

        if (ssh_poll_readable(&conn, (child_pid > 0) ? 16 : 200) > 0) {
            if (ssh_recv_packet(&conn, pkt, SSH_MAX_PACKET, &plen) != 0)
                break;
            did_io = 1;

            if (pkt[0] == SSH_MSG_CHANNEL_OPEN && !chan_open) {
                char ctype[32];
                ssh_rb_init(&rb, pkt + 1, plen - 1);
                if (ssh_rb_cstr(&rb, ctype, sizeof(ctype)) == 0 &&
                    strcmp(ctype, "session") == 0) {
                    remote_chan = ssh_rb_u32(&rb);
                    chan_open = 1;
                    ssh_wb_init(&wb, pkt, 32);
                    ssh_wb_u8(&wb, SSH_MSG_CHANNEL_OPEN_CONF);
                    ssh_wb_u32(&wb, remote_chan);
                    ssh_wb_u32(&wb, 0);
                    ssh_wb_u32(&wb, 65536);
                    ssh_wb_u32(&wb, 8192);
                    ssh_send_packet(&conn, pkt, wb.len);
                }
            } else if (pkt[0] == SSH_MSG_CHANNEL_REQUEST && chan_open) {
                char rtype[32];
                uint8_t want_reply;
                ssh_rb_init(&rb, pkt + 1, plen - 1);
                (void)ssh_rb_u32(&rb);
                if (ssh_rb_cstr(&rb, rtype, sizeof(rtype)) != 0)
                    continue;
                want_reply = ssh_rb_u8(&rb);

                if (strcmp(rtype, "pty-req") == 0) {
                    char term[32];
                    (void)ssh_rb_cstr(&rb, term, sizeof(term));
                    pty_cols = (uint16_t)ssh_rb_u32(&rb);
                    pty_rows = (uint16_t)ssh_rb_u32(&rb);
                    want_pty = 1;
                    if (want_reply)
                        send_channel_reply(&conn, remote_chan, 1);
                } else if (strcmp(rtype, "window-change") == 0) {
                    pty_cols = (uint16_t)ssh_rb_u32(&rb);
                    pty_rows = (uint16_t)ssh_rb_u32(&rb);
                    if (pty_master >= 0) {
                        struct winsize ws;
                        memset(&ws, 0, sizeof(ws));
                        ws.ws_col = pty_cols;
                        ws.ws_row = pty_rows;
                        ioctl(pty_master, TIOCSWINSZ, &ws);
                    }
                } else if (strcmp(rtype, "shell") == 0 && child_pid < 0) {
#ifdef __m68k__
                    int idx = -1, slave = -1;
                    char pts[16];
                    char *sargv[2] = { "/bin/sh", 0 };
                    pty_master = open("/dev/ptmx", O_RDWR);
                    if (pty_master >= 0 &&
                        ioctl(pty_master, CRISP_PTY_INDEX, &idx) == 0 && idx >= 0) {
                        struct winsize ws;
                        memset(&ws, 0, sizeof(ws));
                        ws.ws_col = pty_cols;
                        ws.ws_row = pty_rows;
                        ioctl(pty_master, TIOCSWINSZ, &ws);
                        snprintf(pts, sizeof(pts), "/dev/pts/%d", idx);
                        slave = open(pts, O_RDWR);
                        if (slave >= 0) {
                            setenv("CRISP_SUBSHELL", "1", 1);
                            child_pid = crisp_spawn_stdio("/bin/sh", 1, sargv, 0,
                                                          slave, slave, slave);
                            unsetenv("CRISP_SUBSHELL");
                            close(slave);
                        }
                    }
                    if (child_pid < 0 && pty_master >= 0) {
                        close(pty_master);
                        pty_master = -1;
                    }
                    if (want_reply)
                        send_channel_reply(&conn, remote_chan, child_pid > 0);
                    if (child_pid < 0)
                        break;
#else
                    if (want_reply)
                        send_channel_reply(&conn, remote_chan, 0);
                    break;
#endif
                } else if (strcmp(rtype, "exec") == 0 && child_pid < 0) {
                    char cmd[512];
                    int pfd[2];
                    if (ssh_rb_cstr(&rb, cmd, sizeof(cmd)) == 0 && pipe(pfd) == 0) {
#ifdef __m68k__
                        char *eargv[4] = { "/bin/sh", "-c", cmd, 0 };
                        int devnull = open("/dev/null", O_RDONLY);
                        child_pid = crisp_spawn_stdio("/bin/sh", 3, eargv, 0,
                                                      devnull >= 0 ? devnull : 0,
                                                      pfd[1], pfd[1]);
                        if (devnull >= 0) close(devnull);
                        close(pfd[1]);
                        if (child_pid > 0)
                            pipe_out = pfd[0];
                        else
                            close(pfd[0]);
#else
                        pid_t f = fork();
                        if (f == 0) {
                            close(pfd[0]);
                            dup2(pfd[1], 1);
                            dup2(pfd[1], 2);
                            close(pfd[1]);
                            execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
                            _exit(127);
                        }
                        close(pfd[1]);
                        if (f > 0) {
                            child_pid = (int)f;
                            pipe_out = pfd[0];
                            fcntl(pipe_out, F_SETFL, O_NONBLOCK);
                        } else {
                            close(pfd[0]);
                        }
#endif
                    }
                    if (want_reply)
                        send_channel_reply(&conn, remote_chan, child_pid > 0);
                    if (child_pid < 0)
                        break;
                } else if (want_reply) {
                    send_channel_reply(&conn, remote_chan, 0);
                }
            } else if (pkt[0] == SSH_MSG_CHANNEL_DATA && pty_master >= 0) {
                const uint8_t *dp;
                size_t dlen;
                ssh_rb_init(&rb, pkt + 1, plen - 1);
                (void)ssh_rb_u32(&rb);
                if (ssh_rb_str(&rb, &dp, &dlen) == 0 && dlen > 0)
                    (void)write(pty_master, dp, dlen);
            } else if (pkt[0] == SSH_MSG_CHANNEL_CLOSE || pkt[0] == SSH_MSG_DISCONNECT) {
                break;
            }
        }

        /* Pump child output (PTY or exec pipe) -> SSH channel */
        if (pty_master >= 0) {
            uint8_t obuf[512];
            uint8_t crlf[1024];
            ssize_t nr = read(pty_master, obuf, sizeof(obuf));
            if (nr > 0) {
                size_t k, outn = 0;
                for (k = 0; k < (size_t)nr; k++) {
                    if (obuf[k] == '\n' && (k == 0 || obuf[k - 1] != '\r'))
                        crlf[outn++] = '\r';
                    crlf[outn++] = obuf[k];
                }
                ssh_wb_init(&wb, pkt, SSH_MAX_PACKET);
                ssh_wb_u8(&wb, SSH_MSG_CHANNEL_DATA);
                ssh_wb_u32(&wb, remote_chan);
                ssh_wb_str(&wb, crlf, outn);
                if (ssh_send_packet(&conn, pkt, wb.len) != 0)
                    break;
                did_io = 1;
            }
        } else if (pipe_out >= 0) {
            uint8_t obuf[1024];
            ssize_t nr = read(pipe_out, obuf, sizeof(obuf));
            if (nr > 0) {
                ssh_wb_init(&wb, pkt, SSH_MAX_PACKET);
                ssh_wb_u8(&wb, SSH_MSG_CHANNEL_DATA);
                ssh_wb_u32(&wb, remote_chan);
                ssh_wb_str(&wb, obuf, (size_t)nr);
                if (ssh_send_packet(&conn, pkt, wb.len) != 0)
                    break;
                did_io = 1;
            }
        }

        if (child_pid > 0) {
            int st = 0;
            if (waitpid(child_pid, &st, WNOHANG) == child_pid) {
                /* Drain remaining output */
                int rfd = (pty_master >= 0) ? pty_master : pipe_out;
                if (rfd >= 0) {
                    uint8_t obuf[1024];
                    for (;;) {
                        ssize_t nr = read(rfd, obuf, sizeof(obuf));
                        if (nr <= 0)
                            break;
                        ssh_wb_init(&wb, pkt, SSH_MAX_PACKET);
                        ssh_wb_u8(&wb, SSH_MSG_CHANNEL_DATA);
                        ssh_wb_u32(&wb, remote_chan);
                        ssh_wb_str(&wb, obuf, (size_t)nr);
                        ssh_send_packet(&conn, pkt, wb.len);
                    }
                }
                child_pid = -1;
                send_exit_and_close(&conn, remote_chan, (st >> 8) & 0xFF);
                break;
            }
        }

        if (!did_io)
            usleep(10000);
    }

done:
    (void)want_pty;
    if (child_pid > 0)
        kill(child_pid, SIGTERM);
    if (pty_master >= 0)
        close(pty_master);
    if (pipe_out >= 0)
        close(pipe_out);
    ssh_conn_free(&conn);
    free(pkt);
}

int cmd_sshd(int argc, char **argv)
{
    int port = 22;
    int once = 0;
    int i, lfd;
    struct sockaddr_in sa;
    uint8_t host_sk[64], host_pk[32];

    init_paths(&port);

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-p") == 0 && i + 1 < argc) {
            port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--once") == 0) {
            once = 1;
        } else if (strcmp(argv[i], "--set-password") == 0) {
            char pw[128];
            if (i + 1 < argc) {
                strncpy(pw, argv[++i], sizeof(pw) - 1);
                pw[sizeof(pw) - 1] = '\0';
            } else {
                fputs("New SSH password: ", stderr);
                fflush(stderr);
                if (!fgets(pw, (int)sizeof(pw), stdin))
                    return 1;
                size_t pl = strlen(pw);
                while (pl > 0 && (pw[pl - 1] == '\r' || pw[pl - 1] == '\n'))
                    pw[--pl] = '\0';
            }
            if (ssh_passwd_set(g_passwd_path, pw) != 0) {
                fprintf(stderr, "sshd: failed to save password\n");
                return 1;
            }
            crypto_wipe(pw, sizeof(pw));
            puts("sshd: password updated.");
            return 0;
        }
    }

    if (ensure_host_key(host_sk, host_pk) != 0) {
        fprintf(stderr, "sshd: failed to load or generate host key\n");
        return 1;
    }

    lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) {
        fprintf(stderr, "sshd: socket failed\n");
        return 1;
    }
#ifndef __m68k__
    {
        int on = 1;
        setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    }
#endif
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
#ifdef __m68k__
    sa.sin_port = (uint16_t)port;
#else
    sa.sin_port = htons((uint16_t)port);
#endif
    sa.sin_addr.s_addr = 0;

    if (bind(lfd, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(lfd, 2) != 0) {
        fprintf(stderr, "sshd: bind/listen on port %d failed\n", port);
        close(lfd);
        return 1;
    }

    for (;;) {
#ifdef __m68k__
        if (sock_poll(lfd, 12) <= 0)
            continue;
#endif
        int cfd = accept(lfd, NULL, NULL);
        if (cfd >= 0) {
            handle_session(cfd, host_sk, host_pk);
            close(cfd);
            if (once)
                break;
        }
    }

    crypto_wipe(host_sk, sizeof(host_sk));
    close(lfd);
    return 0;
}
