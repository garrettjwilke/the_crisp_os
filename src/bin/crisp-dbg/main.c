/*
 * /bin/crisp-dbg — Remote hardware & network debug agent for the crisp OS
 *
 * Listens on UDP 9999 (discovery, telemetry, ping, remote exec, file read,
 * UDP burst benchmarks) and TCP 9998 (sink/source/echo throughput benchmarks).
 * Designed so the host CLI (scripts/crisp-dbg.py) can inspect kernel SCSI,
 * DaynaPORT, and lwIP counters even when TCP itself is stalling or dropping.
 */
#include <crisp_user.h>
#include <sys/wait.h>

extern int32_t sys_call1(uint32_t num, uint32_t a1);

#define CDBG_UDP_PORT     9999
#define CDBG_TCP_PORT     9998
#define CDBG_PROTO_VER    1

#define CDBG_HDR_LEN      12
#define CDBG_FLAG_RESET   0x01
#define CDBG_FLAG_RESP    0x80
#define CDBG_FLAG_ERR     0x40

#define OP_DISCOVER       0x01
#define OP_PING           0x02
#define OP_STATS          0x03
#define OP_EXEC           0x04
#define OP_READFILE       0x05
#define OP_UDP_BENCH      0x06

#define EXEC_RUN          0x00
#define EXEC_FETCH        0x01

#define BENCH_START_RX    0x01
#define BENCH_DATA        0x02
#define BENCH_REPORT_RX   0x03
#define BENCH_RUN_TX      0x04
#define BENCH_REPORT_TX   0x05

#define TCP_MODE_SINK     1
#define TCP_MODE_SOURCE   2
#define TCP_MODE_ECHO     3

#define EXEC_BUF_CAP      16384
#define CHUNK_MAX         512
#define RX_BUF_CAP        2048

static uint8_t  g_exec_buf[EXEC_BUF_CAP];
static uint32_t g_exec_len;
static int32_t  g_exec_rc;

static uint8_t  g_tx_pkt[1400];
static uint8_t  g_rx_stream[RX_BUF_CAP];
static uint32_t g_rx_stream_len;

/* Active UDP RX benchmark state */
static uint32_t g_ub_rx_cnt;
static uint32_t g_ub_rx_bytes;
static uint32_t g_ub_rx_ooo;
static uint32_t g_ub_rx_max_idx;
static uint32_t g_ub_rx_t0;
static uint32_t g_ub_rx_t1;
static int      g_ub_rx_have_first;

static uint32_t g_req_count;

static void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)((v >> 16) & 0xFF);
    p[2] = (uint8_t)((v >> 8) & 0xFF);
    p[3] = (uint8_t)(v & 0xFF);
}

static uint16_t get_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static void send_udp_frame(int ufd, const struct sockaddr_in *peer,
                           uint8_t op, uint8_t flags, uint16_t seq,
                           const void *payload, uint32_t plen)
{
    if (CDBG_HDR_LEN + plen > sizeof(g_tx_pkt))
        plen = sizeof(g_tx_pkt) - CDBG_HDR_LEN;
    g_tx_pkt[0] = 'C';
    g_tx_pkt[1] = 'D';
    g_tx_pkt[2] = 'B';
    g_tx_pkt[3] = 'G';
    g_tx_pkt[4] = op;
    g_tx_pkt[5] = flags;
    put_be16(g_tx_pkt + 6, seq);
    put_be32(g_tx_pkt + 8, plen);
    if (plen && payload)
        memcpy(g_tx_pkt + CDBG_HDR_LEN, payload, plen);
    sendto(ufd, g_tx_pkt, CDBG_HDR_LEN + plen, 0,
           (const struct sockaddr *)peer, sizeof(*peer));
}

static void send_udp_err(int ufd, const struct sockaddr_in *peer,
                         uint8_t op, uint16_t seq, const char *msg)
{
    uint32_t n = msg ? (uint32_t)strlen(msg) : 0;
    send_udp_frame(ufd, peer, op, CDBG_FLAG_RESP | CDBG_FLAG_ERR, seq, msg, n);
}

static void handle_discover(int ufd, const struct sockaddr_in *peer, uint16_t seq)
{
    uint8_t resp[144];
    memset(resp, 0, sizeof(resp));

    sys_netif_info_t inf;
    sys_hwinfo_t hw;
    sys_meminfo_t mi;
    sys_wifi_ap_t wap;
    memset(&inf, 0, sizeof(inf));
    memset(&hw, 0, sizeof(hw));
    memset(&mi, 0, sizeof(mi));
    memset(&wap, 0, sizeof(wap));

    net_info(&inf);
    sys_call1(SYS_HWINFO, (uint32_t)(uintptr_t)&hw);
    meminfo(&mi);
    if (inf.wifi)
        net_wifi_info(&wap);

    put_be32(resp + 0,  CDBG_PROTO_VER);
    put_be32(resp + 4,  get_ticks());
    put_be32(resp + 8,  inf.ip);
    put_be32(resp + 12, inf.netmask);
    put_be32(resp + 16, inf.gateway);
    put_be32(resp + 20, inf.dns);
    memcpy(resp + 24, inf.mac, 6);
    resp[30] = inf.wifi;
    resp[31] = inf.scsi_id;
    resp[32] = hw.is_68020;
    resp[33] = hw.radius_present;
    resp[34] = hw.has_fpu;
    resp[35] = (uint8_t)wap.rssi;
    put_be32(resp + 36, mi.total_bytes);
    put_be32(resp + 40, mi.free_bytes);
    strncpy((char *)(resp + 44), wap.ssid, 63);
    strncpy((char *)(resp + 108), hw.board_name, 35);

    send_udp_frame(ufd, peer, OP_DISCOVER, CDBG_FLAG_RESP, seq, resp, sizeof(resp));
}

static void handle_ping(int ufd, const struct sockaddr_in *peer, uint16_t seq,
                        const uint8_t *payload, uint32_t plen)
{
    uint8_t resp[1028];
    if (plen > 1024)
        plen = 1024;
    put_be32(resp, get_ticks());
    if (plen)
        memcpy(resp + 4, payload, plen);
    send_udp_frame(ufd, peer, OP_PING, CDBG_FLAG_RESP, seq, resp, 4 + plen);
}

static void handle_stats(int ufd, const struct sockaddr_in *peer,
                         uint8_t flags, uint16_t seq)
{
    sys_netstats_t st;
    memset(&st, 0, sizeof(st));
    if (net_stats(&st, (flags & CDBG_FLAG_RESET) ? 1 : 0) != 0) {
        send_udp_err(ufd, peer, OP_STATS, seq, "SYS_NETSTATS failed");
        return;
    }
    send_udp_frame(ufd, peer, OP_STATS, CDBG_FLAG_RESP, seq, &st, sizeof(st));
}

static int run_captured_cmd(const char *cmd, uint32_t *elapsed_out)
{
    int p[2];
    if (pipe(p) != 0)
        return -1;

    int saved_out = dup(STDOUT_FILENO);
    int saved_err = dup(STDERR_FILENO);
    dup2(p[1], STDOUT_FILENO);
    dup2(p[1], STDERR_FILENO);
    close(p[1]);

    char *argv[4];
    argv[0] = "sh";
    argv[1] = "-c";
    argv[2] = (char *)cmd;
    argv[3] = NULL;

    uint32_t t0 = get_ticks();
    int pid = crisp_spawn("/bin/sh", 3, argv, 0);

    dup2(saved_out, STDOUT_FILENO);
    dup2(saved_err, STDERR_FILENO);
    close(saved_out);
    close(saved_err);

    g_exec_len = 0;
    if (pid > 0) {
        char tmp[128];
        for (;;) {
            int n = read(p[0], tmp, sizeof(tmp));
            if (n <= 0)
                break;
            if (g_exec_len < EXEC_BUF_CAP) {
                uint32_t take = (uint32_t)n;
                if (g_exec_len + take > EXEC_BUF_CAP)
                    take = EXEC_BUF_CAP - g_exec_len;
                memcpy(g_exec_buf + g_exec_len, tmp, take);
                g_exec_len += take;
            }
        }
    }
    close(p[0]);

    int st = -1;
    if (pid > 0)
        waitpid(pid, &st, 0);
    if (elapsed_out)
        *elapsed_out = get_ticks() - t0;
    g_exec_rc = st;
    return 0;
}

static void handle_exec(int ufd, const struct sockaddr_in *peer,
                        uint8_t flags, uint16_t seq,
                        const uint8_t *payload, uint32_t plen)
{
    uint8_t resp[12 + CHUNK_MAX];

    if (flags == EXEC_FETCH) {
        if (plen < 8) {
            send_udp_err(ufd, peer, OP_EXEC, seq, "bad fetch args");
            return;
        }
        uint32_t off = get_be32(payload);
        uint32_t req = get_be32(payload + 4);
        if (req > CHUNK_MAX)
            req = CHUNK_MAX;
        uint32_t take = 0;
        if (off < g_exec_len) {
            take = g_exec_len - off;
            if (take > req)
                take = req;
        }
        put_be32(resp + 0, off);
        put_be32(resp + 4, g_exec_len);
        if (take)
            memcpy(resp + 8, g_exec_buf + off, take);
        send_udp_frame(ufd, peer, OP_EXEC, CDBG_FLAG_RESP | EXEC_FETCH, seq,
                       resp, 8 + take);
        return;
    }

    char cmd[256];
    uint32_t clen = plen < sizeof(cmd) - 1 ? plen : sizeof(cmd) - 1;
    memcpy(cmd, payload, clen);
    cmd[clen] = '\0';

    printf("  exec: %s\n", cmd);
    uint32_t elapsed = 0;
    if (run_captured_cmd(cmd, &elapsed) != 0) {
        send_udp_err(ufd, peer, OP_EXEC, seq, "spawn/pipe failed");
        return;
    }

    uint32_t first = g_exec_len < CHUNK_MAX ? g_exec_len : CHUNK_MAX;
    put_be32(resp + 0, (uint32_t)g_exec_rc);
    put_be32(resp + 4, g_exec_len);
    put_be32(resp + 8, elapsed);
    if (first)
        memcpy(resp + 12, g_exec_buf, first);
    send_udp_frame(ufd, peer, OP_EXEC, CDBG_FLAG_RESP, seq, resp, 12 + first);
}

static void handle_readfile(int ufd, const struct sockaddr_in *peer, uint16_t seq,
                            const uint8_t *payload, uint32_t plen)
{
    if (plen < 9) {
        send_udp_err(ufd, peer, OP_READFILE, seq, "bad readfile args");
        return;
    }
    uint32_t off = get_be32(payload);
    uint32_t req = get_be32(payload + 4);
    if (req > CHUNK_MAX)
        req = CHUNK_MAX;

    char path[256];
    uint32_t nlen = plen - 8;
    if (nlen >= sizeof(path))
        nlen = sizeof(path) - 1;
    memcpy(path, payload + 8, nlen);
    path[nlen] = '\0';

    /* Expand leading ~/ using HOME */
    char resolved[384];
    if (path[0] == '~' && (path[1] == '/' || path[1] == '\0')) {
        const char *home = getenv("HOME");
        if (home && home[0])
            snprintf(resolved, sizeof(resolved), "%s%s", home, path + 1);
        else
            strncpy(resolved, path, sizeof(resolved) - 1);
        resolved[sizeof(resolved) - 1] = '\0';
    } else {
        strncpy(resolved, path, sizeof(resolved) - 1);
        resolved[sizeof(resolved) - 1] = '\0';
    }

    int fd = open(resolved, O_RDONLY, 0);
    if (fd < 0) {
        send_udp_err(ufd, peer, OP_READFILE, seq, "open failed");
        return;
    }

    uint32_t fsize = (uint32_t)lseek(fd, 0, SEEK_END);
    lseek(fd, (off_t)off, SEEK_SET);

    uint8_t resp[8 + CHUNK_MAX];
    int got = 0;
    if (off < fsize && req > 0)
        got = read(fd, resp + 8, req);
    close(fd);
    if (got < 0)
        got = 0;

    put_be32(resp + 0, off);
    put_be32(resp + 4, fsize);
    send_udp_frame(ufd, peer, OP_READFILE, CDBG_FLAG_RESP, seq, resp, 8 + (uint32_t)got);
}

static void handle_udp_bench(int ufd, const struct sockaddr_in *peer,
                             uint8_t flags, uint16_t seq,
                             const uint8_t *payload, uint32_t plen)
{
    if (flags == BENCH_START_RX) {
        g_ub_rx_cnt = 0;
        g_ub_rx_bytes = 0;
        g_ub_rx_ooo = 0;
        g_ub_rx_max_idx = 0;
        g_ub_rx_have_first = 0;
        g_ub_rx_t0 = get_ticks();
        g_ub_rx_t1 = g_ub_rx_t0;
        send_udp_frame(ufd, peer, OP_UDP_BENCH, CDBG_FLAG_RESP | BENCH_START_RX,
                       seq, NULL, 0);
        return;
    }
    if (flags == BENCH_DATA) {
        uint32_t now = get_ticks();
        if (!g_ub_rx_have_first) {
            g_ub_rx_t0 = now;
            g_ub_rx_have_first = 1;
        }
        g_ub_rx_t1 = now;
        g_ub_rx_cnt++;
        g_ub_rx_bytes += plen;
        if (plen >= 4) {
            uint32_t idx = get_be32(payload);
            if (g_ub_rx_cnt > 1 && idx <= g_ub_rx_max_idx)
                g_ub_rx_ooo++;
            if (idx > g_ub_rx_max_idx)
                g_ub_rx_max_idx = idx;
        }
        return;
    }
    if (flags == BENCH_REPORT_RX) {
        uint8_t resp[20];
        uint32_t dt = g_ub_rx_have_first ? (g_ub_rx_t1 - g_ub_rx_t0) : 0;
        put_be32(resp + 0,  g_ub_rx_cnt);
        put_be32(resp + 4,  g_ub_rx_bytes);
        put_be32(resp + 8,  g_ub_rx_ooo);
        put_be32(resp + 12, dt);
        put_be32(resp + 16, g_ub_rx_max_idx);
        send_udp_frame(ufd, peer, OP_UDP_BENCH, CDBG_FLAG_RESP | BENCH_REPORT_RX,
                       seq, resp, sizeof(resp));
        return;
    }
    if (flags == BENCH_RUN_TX) {
        if (plen < 12) {
            send_udp_err(ufd, peer, OP_UDP_BENCH, seq, "bad tx bench args");
            return;
        }
        uint32_t count = get_be32(payload + 0);
        uint32_t psize = get_be32(payload + 4);
        uint32_t pace  = get_be32(payload + 8);
        if (count > 5000)
            count = 5000;
        if (psize < 4)
            psize = 4;
        if (psize > 1200)
            psize = 1200;

        static uint8_t pat[1200];
        for (uint32_t i = 4; i < psize; i++)
            pat[i] = (uint8_t)(i & 0xFF);

        uint32_t t0 = get_ticks();
        uint32_t sent = 0, sbytes = 0;
        for (uint32_t i = 0; i < count; i++) {
            put_be32(pat, i);
            send_udp_frame(ufd, peer, OP_UDP_BENCH, CDBG_FLAG_RESP | BENCH_DATA,
                           (uint16_t)(i & 0xFFFF), pat, psize);
            sent++;
            sbytes += psize;
            if (pace > 0)
                sleep_ticks(pace);
        }
        uint32_t dt = get_ticks() - t0;

        uint8_t resp[12];
        put_be32(resp + 0, sent);
        put_be32(resp + 4, sbytes);
        put_be32(resp + 8, dt);
        /* Send summary twice to guard against single-packet drop at burst end */
        send_udp_frame(ufd, peer, OP_UDP_BENCH, CDBG_FLAG_RESP | BENCH_REPORT_TX,
                       seq, resp, sizeof(resp));
        sleep_ticks(2);
        send_udp_frame(ufd, peer, OP_UDP_BENCH, CDBG_FLAG_RESP | BENCH_REPORT_TX,
                       seq, resp, sizeof(resp));
        return;
    }
}

static void dispatch_udp_packet(int ufd, const struct sockaddr_in *peer,
                                uint8_t op, uint8_t flags, uint16_t seq,
                                const uint8_t *payload, uint32_t plen)
{
    if (!(op == OP_UDP_BENCH && flags == BENCH_DATA))
        g_req_count++;

    switch (op) {
    case OP_DISCOVER:
        handle_discover(ufd, peer, seq);
        break;
    case OP_PING:
        handle_ping(ufd, peer, seq, payload, plen);
        break;
    case OP_STATS:
        handle_stats(ufd, peer, flags, seq);
        break;
    case OP_EXEC:
        handle_exec(ufd, peer, flags, seq, payload, plen);
        break;
    case OP_READFILE:
        handle_readfile(ufd, peer, seq, payload, plen);
        break;
    case OP_UDP_BENCH:
        handle_udp_bench(ufd, peer, flags, seq, payload, plen);
        break;
    default:
        send_udp_err(ufd, peer, op, seq, "unknown op");
        break;
    }
}

static void poll_udp(int ufd)
{
    if (sock_poll(ufd, 0) <= 0)
        return;

    struct sockaddr_in peer;
    memset(&peer, 0, sizeof(peer));
    uint8_t tmp[1500];
    int n = recvfrom(ufd, tmp, sizeof(tmp), 0, (struct sockaddr *)&peer, NULL);
    if (n <= 0)
        return;

    if (g_rx_stream_len + (uint32_t)n > sizeof(g_rx_stream))
        g_rx_stream_len = 0; /* resync on overflow */
    memcpy(g_rx_stream + g_rx_stream_len, tmp, (uint32_t)n);
    g_rx_stream_len += (uint32_t)n;

    uint32_t pos = 0;
    while (pos + CDBG_HDR_LEN <= g_rx_stream_len) {
        if (g_rx_stream[pos] != 'C' || g_rx_stream[pos + 1] != 'D' ||
            g_rx_stream[pos + 2] != 'B' || g_rx_stream[pos + 3] != 'G') {
            pos++;
            continue;
        }
        uint8_t  op    = g_rx_stream[pos + 4];
        uint8_t  flags = g_rx_stream[pos + 5];
        uint16_t seq   = get_be16(g_rx_stream + pos + 6);
        uint32_t plen  = get_be32(g_rx_stream + pos + 8);
        if (plen > 1400) {
            pos += 4;
            continue;
        }
        if (pos + CDBG_HDR_LEN + plen > g_rx_stream_len)
            break; /* wait for rest */

        dispatch_udp_packet(ufd, &peer, op, flags, seq,
                            g_rx_stream + pos + CDBG_HDR_LEN, plen);
        pos += CDBG_HDR_LEN + plen;
    }

    if (pos > 0) {
        uint32_t rem = g_rx_stream_len - pos;
        if (rem)
            memmove(g_rx_stream, g_rx_stream + pos, rem);
        g_rx_stream_len = rem;
    }
}

static int tcp_read_exact(int cfd, uint8_t *buf, uint32_t len)
{
    uint32_t got = 0;
    while (got < len) {
        int n = recv(cfd, buf + got, len - got, 0);
        if (n <= 0)
            return -1;
        got += (uint32_t)n;
    }
    return 0;
}

static void handle_tcp_bench(int lfd)
{
    if (sock_poll(lfd, 0) <= 0)
        return;

    struct sockaddr_in peer;
    memset(&peer, 0, sizeof(peer));
    int cfd = accept(lfd, (struct sockaddr *)&peer, NULL);
    if (cfd < 0)
        return;

    uint8_t hdr[12];
    if (tcp_read_exact(cfd, hdr, 12) != 0) {
        close(cfd);
        return;
    }
    uint32_t mode  = get_be32(hdr + 0);
    uint32_t total = get_be32(hdr + 4);
    uint32_t chunk = get_be32(hdr + 8);
    if (chunk < 64)
        chunk = 64;
    if (chunk > 1024)
        chunk = 1024;

    static uint8_t buf[1024];
    for (uint32_t i = 0; i < sizeof(buf); i++)
        buf[i] = (uint8_t)(0xA5 ^ (i & 0xFF));

    uint32_t t0 = get_ticks();
    uint32_t done = 0;
    uint32_t err  = 0;

    if (mode == TCP_MODE_SINK) {
        while (done < total) {
            uint32_t want = total - done;
            if (want > chunk)
                want = chunk;
            int n = recv(cfd, buf, want, 0);
            if (n <= 0) {
                err = 1;
                break;
            }
            done += (uint32_t)n;
        }
    } else if (mode == TCP_MODE_SOURCE) {
        while (done < total) {
            uint32_t want = total - done;
            if (want > chunk)
                want = chunk;
            int n = send(cfd, buf, want, 0);
            if (n <= 0) {
                err = 2;
                break;
            }
            done += (uint32_t)n;
        }
    } else if (mode == TCP_MODE_ECHO) {
        while (done < total) {
            uint32_t want = total - done;
            if (want > chunk)
                want = chunk;
            int n = recv(cfd, buf, want, 0);
            if (n <= 0) {
                err = 3;
                break;
            }
            if (send(cfd, buf, (uint32_t)n, 0) <= 0) {
                err = 4;
                break;
            }
            done += (uint32_t)n;
        }
    } else {
        err = 99;
    }

    uint32_t dt = get_ticks() - t0;
    uint8_t res[16];
    put_be32(res + 0,  0x54435031UL); /* "TCP1" */
    put_be32(res + 4,  done);
    put_be32(res + 8,  dt);
    put_be32(res + 12, err);
    send(cfd, res, sizeof(res), 0);
    sleep_ticks(3);
    close(cfd);
    g_req_count++;
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    if (net_info(&inf) != 0 || !inf.present) {
        puts("crisp-dbg: no DaynaPORT adapter detected.");
        return 1;
    }

    if (inf.ip == 0) {
        puts("crisp-dbg: interface has no IP, running 'net up'...");
        char *nargv[3] = { "net", "up", NULL };
        crisp_spawnp("net", 2, nargv, 1);
        memset(&inf, 0, sizeof(inf));
        net_info(&inf);
        if (inf.ip == 0) {
            puts("crisp-dbg: still no IP address. Configure Wi-Fi/network first (net).");
            return 1;
        }
    }

    int ufd = socket(AF_INET, SOCK_DGRAM, 0);
    if (ufd < 0) {
        puts("crisp-dbg: failed to create UDP socket");
        return 1;
    }
    struct sockaddr_in usa;
    memset(&usa, 0, sizeof(usa));
    usa.sin_family = AF_INET;
    usa.sin_port = CDBG_UDP_PORT;
    usa.sin_addr.s_addr = 0;
    if (bind(ufd, (struct sockaddr *)&usa, sizeof(usa)) != 0) {
        puts("crisp-dbg: failed to bind UDP 9999");
        close(ufd);
        return 1;
    }

    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd >= 0) {
        struct sockaddr_in tsa;
        memset(&tsa, 0, sizeof(tsa));
        tsa.sin_family = AF_INET;
        tsa.sin_port = CDBG_TCP_PORT;
        tsa.sin_addr.s_addr = 0;
        if (bind(lfd, (struct sockaddr *)&tsa, sizeof(tsa)) != 0 ||
            listen(lfd, 2) != 0) {
            close(lfd);
            lfd = -1;
        }
    }

    char ip[16];
    net_format_ip(inf.ip, ip, sizeof(ip));
    sys_wifi_ap_t wap;
    memset(&wap, 0, sizeof(wap));
    if (inf.wifi)
        net_wifi_info(&wap);

    puts("=== crisp-dbg: remote hardware debugger ===");
    printf("  IP   : %s  (UDP %d control, TCP %d bench)\n",
           ip, CDBG_UDP_PORT, lfd >= 0 ? CDBG_TCP_PORT : 0);
    printf("  MAC  : %02x:%02x:%02x:%02x:%02x:%02x  SCSI ID %u\n",
           inf.mac[0], inf.mac[1], inf.mac[2],
           inf.mac[3], inf.mac[4], inf.mac[5], inf.scsi_id);
    if (inf.wifi)
        printf("  Wi-Fi: '%s' (RSSI %d dBm)\n", wap.ssid[0] ? wap.ssid : "(none)", wap.rssi);
    puts("  Host : python3 scripts/crisp-dbg.py diagnose");
    puts("  Press Ctrl-C to stop.");

    for (;;) {
        for (int burst = 0; burst < 16 && sock_poll(ufd, 0) > 0; burst++)
            poll_udp(ufd);
        if (lfd >= 0)
            handle_tcp_bench(lfd);
        sleep_ticks(1);
    }

    if (lfd >= 0)
        close(lfd);
    close(ufd);
    return 0;
}
