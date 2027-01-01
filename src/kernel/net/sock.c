/*
 * the crisp kernel — BSD socket layer on lwIP raw API
 */
#include "crisp.h"
#include "net.h"
#include "netif.h"
#include "proc.h"
#include "kstring.h"
#include "kalloc.h"

#include "lwip/udp.h"
#include "lwip/tcp.h"
#include "lwip/raw.h"
#include "lwip/pbuf.h"
#include "lwip/ip_addr.h"
#include "lwip/prot/ip.h"
#include "lwip/inet_chksum.h"
#include "lwip/prot/icmp.h"

#define SOCK_TCP_RX_MAX   24576
#define SOCK_DGRAM_RX_MAX 4096

#define SOCK_STREAM 1
#define SOCK_DGRAM  2
#define SOCK_RAW    3

typedef struct {
    uint16_t family;
    uint16_t port;
    uint32_t addr;
    uint8_t  zero[8];
} k_sockaddr_in_t;

typedef struct {
    bool     used;
    uint16_t refs;
    uint16_t pid;
    uint8_t  type;
    uint8_t  proto;
    uint8_t  connected;
    uint8_t  listening;
    uint8_t  eof;
    uint8_t  err;
    uint16_t rx_len;
    uint16_t rx_off;
    uint16_t rx_cap;
    uint8_t *rx;
    uint32_t peer_ip;
    uint16_t peer_port;
    uint16_t local_port;
    struct udp_pcb *udp;
    struct tcp_pcb *tcp;
    struct raw_pcb *raw;
    int16_t         accept_fd;
} ksock_t;

typedef struct {
    uint16_t len;
    uint16_t port;
    uint32_t ip;
} ksock_dgram_hdr_t;

static ksock_t g_socks[SOCK_FD_COUNT];

static ksock_t *sock_get(int fd)
{
    int i = fd - SOCK_FD_BASE;
    if (i < 0 || i >= SOCK_FD_COUNT || !g_socks[i].used)
        return NULL;
    return &g_socks[i];
}

int sock_is_fd(int fd)
{
    return fd >= SOCK_FD_BASE && fd < SOCK_FD_BASE + SOCK_FD_COUNT;
}

static void sock_dgram_push_pbuf(ksock_t *s, struct pbuf *p, uint16_t off,
                                 uint32_t ip, uint16_t port)
{
    if (!s || !p || !s->rx)
        return;
    uint16_t len = (p->tot_len > off) ? (uint16_t)(p->tot_len - off) : 0;
    uint32_t need = (uint32_t)sizeof(ksock_dgram_hdr_t) + (uint32_t)len;
    if (need > (uint32_t)(s->rx_cap - s->rx_len)) {
        /* Drop whole datagram cleanly rather than corrupting framing */
        g_net_stats.net_input_drops++;
        return;
    }
    if (s->rx_off && (uint32_t)s->rx_off + s->rx_len + need > s->rx_cap) {
        kmemmove(s->rx, s->rx + s->rx_off, s->rx_len);
        s->rx_off = 0;
    }
    if ((uint32_t)s->rx_off + s->rx_len + need > s->rx_cap) {
        g_net_stats.net_input_drops++;
        return;
    }
    ksock_dgram_hdr_t hdr;
    hdr.len  = len;
    hdr.port = port;
    hdr.ip   = ip;
    uint8_t *dst = s->rx + s->rx_off + s->rx_len;
    kmemcpy(dst, &hdr, sizeof(hdr));
    if (len)
        pbuf_copy_partial(p, dst + sizeof(hdr), len, off);
    s->rx_len = (uint16_t)(s->rx_len + need);
}

static void udp_recv_cb(void *arg, struct udp_pcb *pcb, struct pbuf *p,
                        const ip_addr_t *addr, u16_t port)
{
    ksock_t *s = (ksock_t *)arg;
    (void)pcb;
    if (!s || !p) {
        if (p) pbuf_free(p);
        return;
    }
    uint32_t ip = addr ? ip_addr_get_ip4_u32(addr) : 0;
    sock_dgram_push_pbuf(s, p, 0, ip, port);
    pbuf_free(p);
}

static u8_t raw_recv_cb(void *arg, struct raw_pcb *pcb, struct pbuf *p,
                        const ip_addr_t *addr)
{
    ksock_t *s = (ksock_t *)arg;
    (void)pcb;
    if (!s || !p)
        return 0;
    /* Skip IPv4 header if present */
    uint16_t off = 0;
    if (p->tot_len >= 20) {
        uint8_t v = ((uint8_t *)p->payload)[0];
        if ((v >> 4) == 4)
            off = (uint16_t)((v & 0x0F) * 4);
    }
    uint32_t ip = addr ? ip_addr_get_ip4_u32(addr) : 0;
    sock_dgram_push_pbuf(s, p, off, ip, 0);
    pbuf_free(p);
    return 1;
}

static err_t tcp_recv_cb(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err)
{
    ksock_t *s = (ksock_t *)arg;
    (void)err;
    if (!p) {
        if (s)
            s->eof = 1;
        return ERR_OK;
    }
    if (!s || !s->rx) {
        tcp_recved(tpcb, p->tot_len);
        pbuf_free(p);
        return ERR_OK;
    }
    /* Apply TCP backpressure instead of silently dropping bytes when rx is full. */
    if (p->tot_len > (uint16_t)(s->rx_cap - s->rx_len)) {
        g_net_stats.sock_tcp_backpressure++;
        net_dbg_event(NET_EV_TCP_BACKPRESSURE, 0, p->tot_len);
        return ERR_MEM;
    }
    if (s->rx_off && (uint32_t)s->rx_off + s->rx_len + p->tot_len > s->rx_cap) {
        kmemmove(s->rx, s->rx + s->rx_off, s->rx_len);
        s->rx_off = 0;
    }
    pbuf_copy_partial(p, s->rx + s->rx_off + s->rx_len, p->tot_len, 0);
    s->rx_len = (uint16_t)(s->rx_len + p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static err_t tcp_connected_cb(void *arg, struct tcp_pcb *tpcb, err_t err)
{
    ksock_t *s = (ksock_t *)arg;
    (void)tpcb;
    if (s) {
        if (err == ERR_OK)
            s->connected = 1;
        else
            s->err = 1;
    }
    return ERR_OK;
}

static void tcp_err_cb(void *arg, err_t err)
{
    ksock_t *s = (ksock_t *)arg;
    g_net_stats.sock_tcp_err_resets++;
    net_dbg_event(NET_EV_TCP_ERR, (uint8_t)(int8_t)err, 0);
    if (s) {
        s->tcp = NULL;
        s->err = 1;
        s->eof = 1;
        s->connected = 0;
    }
}

static int sock_alloc_slot(uint16_t pid, uint8_t type, uint8_t proto)
{
    for (int i = 0; i < SOCK_FD_COUNT; i++) {
        if (!g_socks[i].used) {
            ksock_t *s = &g_socks[i];
            uint16_t rx_cap = (type == SOCK_STREAM) ? SOCK_TCP_RX_MAX : SOCK_DGRAM_RX_MAX;
            uint8_t *rx = (uint8_t *)kmalloc_pid(rx_cap, pid);
            if (!rx)
                return -1;
            kmemset(s, 0, sizeof(*s));
            s->used = true;
            s->refs = 1;
            s->pid = pid;
            s->type = type;
            s->proto = proto;
            s->accept_fd = -1;
            s->rx_cap = rx_cap;
            s->rx = rx;
            return SOCK_FD_BASE + i;
        }
    }
    return -1;
}

static err_t tcp_accept_cb(void *arg, struct tcp_pcb *newpcb, err_t err)
{
    ksock_t *s = (ksock_t *)arg;
    if (!s || err != ERR_OK || !newpcb)
        return ERR_VAL;
    /* Pre-bind accepted ksock_t immediately so tcp_recv_cb is registered
     * before any piggybacked/immediate PSH data segment arrives from peer. */
    if (s->accept_fd >= 0) {
        tcp_abort(newpcb);
        return ERR_ABRT;
    }
    int nfd = sock_alloc_slot(s->pid, SOCK_STREAM, 0);
    if (nfd < 0) {
        tcp_abort(newpcb);
        return ERR_ABRT;
    }
    ksock_t *ns = sock_get(nfd);
    ns->tcp = newpcb;
    ns->connected = 1;
    tcp_arg(newpcb, ns);
    tcp_recv(newpcb, tcp_recv_cb);
    tcp_err(newpcb, tcp_err_cb);
    s->accept_fd = (int16_t)nfd;
    return ERR_OK;
}

static void sock_free(ksock_t *s)
{
    if (!s || !s->used)
        return;
    if (s->accept_fd >= 0) {
        int afd = s->accept_fd;
        s->accept_fd = -1;
        ksock_t *as = sock_get(afd);
        if (as)
            sock_free(as);
    }
    if (s->udp) {
        udp_remove(s->udp);
        s->udp = NULL;
    }
    if (s->tcp) {
        tcp_arg(s->tcp, NULL);
        tcp_recv(s->tcp, NULL);
        tcp_err(s->tcp, NULL);
        tcp_close(s->tcp);
        s->tcp = NULL;
    }
    if (s->raw) {
        raw_remove(s->raw);
        s->raw = NULL;
    }
    if (s->rx) {
        kfree(s->rx);
        s->rx = NULL;
    }
    kmemset(s, 0, sizeof(*s));
    s->accept_fd = -1;
}

void sock_ref(int fd)
{
    ksock_t *s = sock_get(fd);
    if (s)
        s->refs++;
}

int sock_close_fd(int fd)
{
    ksock_t *s = sock_get(fd);
    if (!s)
        return -1;
    if (s->refs > 1) {
        s->refs--;
        return 0;
    }
    sock_free(s);
    return 0;
}

void sock_close_pid(uint16_t pid)
{
    for (int i = 0; i < SOCK_FD_COUNT; i++) {
        if (g_socks[i].used && g_socks[i].pid == pid)
            sock_free(&g_socks[i]);
    }
}

int sock_read_fd(int fd, void *buf, uint32_t len)
{
    return (int)sys_recvfrom((uint32_t)fd, (uint32_t)(uintptr_t)buf, len, 0);
}

int sock_write_fd(int fd, const void *buf, uint32_t len)
{
    return (int)sys_sendto((uint32_t)fd, (uint32_t)(uintptr_t)buf, len, 0);
}

int32_t sys_socket(uint32_t domain, uint32_t type, uint32_t proto)
{
    (void)domain;
    net_poll();
    uint16_t pid = proc_current() ? proc_current()->pid : 0;
    int fd = sock_alloc_slot(pid, (uint8_t)type, (uint8_t)proto);
    if (fd < 0)
        return -1;
    ksock_t *s = sock_get(fd);

    if (type == SOCK_DGRAM) {
        s->udp = udp_new();
        if (!s->udp) {
            sock_free(s);
            return -1;
        }
        udp_recv(s->udp, udp_recv_cb, s);
    } else if (type == SOCK_STREAM) {
        s->tcp = tcp_new();
        if (!s->tcp) {
            sock_free(s);
            return -1;
        }
        tcp_arg(s->tcp, s);
        tcp_recv(s->tcp, tcp_recv_cb);
        tcp_err(s->tcp, tcp_err_cb);
    } else if (type == SOCK_RAW) {
        s->raw = raw_new(proto ? (u8_t)proto : IP_PROTO_ICMP);
        if (!s->raw) {
            sock_free(s);
            return -1;
        }
        raw_recv(s->raw, raw_recv_cb, s);
    } else {
        sock_free(s);
        return -1;
    }
    return fd;
}

int32_t sys_bind(uint32_t fd, uint32_t addr, uint32_t addrlen)
{
    ksock_t *s = sock_get((int)fd);
    k_sockaddr_in_t *sa = (k_sockaddr_in_t *)(uintptr_t)addr;
    (void)addrlen;
    if (!s || !sa)
        return -1;
    s->local_port = sa->port;
    ip_addr_t ip;
    ip_addr_set_ip4_u32(&ip, sa->addr);
    if (s->udp)
        return udp_bind(s->udp, &ip, sa->port) == ERR_OK ? 0 : -1;
    if (s->tcp)
        return tcp_bind(s->tcp, &ip, sa->port) == ERR_OK ? 0 : -1;
    if (s->raw)
        return raw_bind(s->raw, &ip) == ERR_OK ? 0 : -1;
    return -1;
}

int32_t sys_connect(uint32_t fd, uint32_t addr, uint32_t addrlen)
{
    ksock_t *s = sock_get((int)fd);
    k_sockaddr_in_t *sa = (k_sockaddr_in_t *)(uintptr_t)addr;
    (void)addrlen;
    if (!s || !sa)
        return -1;
    ip_addr_t ip;
    ip_addr_set_ip4_u32(&ip, sa->addr);
    s->peer_ip = sa->addr;
    s->peer_port = sa->port;

    if (s->udp) {
        s->connected = 1;
        return udp_connect(s->udp, &ip, sa->port) == ERR_OK ? 0 : -1;
    }
    if (s->raw) {
        s->connected = 1;
        return raw_connect(s->raw, &ip) == ERR_OK ? 0 : -1;
    }
    if (!s->tcp)
        return -1;
    if (tcp_connect(s->tcp, &ip, sa->port, tcp_connected_cb) != ERR_OK)
        return -1;
    uint32_t t0 = via_get_ticks();
    while (!s->connected && !s->err && (via_get_ticks() - t0) < 300) {
        net_poll();
        proc_sleep_ticks(1);
    }
    return s->connected ? 0 : -1;
}

int32_t sys_listen(uint32_t fd, uint32_t backlog)
{
    ksock_t *s = sock_get((int)fd);
    if (!s || !s->tcp)
        return -1;
    struct tcp_pcb *l = tcp_listen_with_backlog(s->tcp, (u8_t)(backlog ? backlog : 1));
    if (!l)
        return -1;
    s->tcp = l;
    s->listening = 1;
    tcp_arg(s->tcp, s);
    tcp_accept(s->tcp, tcp_accept_cb);
    return 0;
}

int32_t sys_accept(uint32_t fd, uint32_t addr, uint32_t addrlen_ptr)
{
    ksock_t *s = sock_get((int)fd);
    (void)addrlen_ptr;
    if (!s || !s->listening)
        return -1;
    uint32_t t0 = via_get_ticks();
    while (s->accept_fd < 0 && (via_get_ticks() - t0) < 600) {
        net_poll();
        proc_sleep_ticks(1);
    }
    if (s->accept_fd < 0)
        return -1;

    int nfd = s->accept_fd;
    s->accept_fd = -1;
    ksock_t *ns = sock_get(nfd);
    if (!ns)
        return -1;
    ns->pid = proc_current() ? proc_current()->pid : ns->pid;
    if (addr && ns->tcp) {
        k_sockaddr_in_t *sa = (k_sockaddr_in_t *)(uintptr_t)addr;
        kmemset(sa, 0, sizeof(*sa));
        sa->family = 2;
        sa->port = ns->tcp->remote_port;
        sa->addr = ip_addr_get_ip4_u32(&ns->tcp->remote_ip);
    }
    return nfd;
}

int32_t sys_sendto(uint32_t fd, uint32_t buf, uint32_t len, uint32_t addr)
{
    ksock_t *s = sock_get((int)fd);
    const uint8_t *p = (const uint8_t *)(uintptr_t)buf;
    k_sockaddr_in_t *sa = (k_sockaddr_in_t *)(uintptr_t)addr;
    if (!s || !p)
        return -1;

    if (s->udp) {
        struct pbuf *pb = pbuf_alloc(PBUF_TRANSPORT, (u16_t)len, PBUF_RAM);
        if (!pb)
            return -1;
        pbuf_take(pb, p, (u16_t)len);
        err_t e;
        if (sa) {
            ip_addr_t ip;
            ip_addr_set_ip4_u32(&ip, sa->addr);
            e = udp_sendto(s->udp, pb, &ip, sa->port);
        } else {
            e = udp_send(s->udp, pb);
        }
        pbuf_free(pb);
        return e == ERR_OK ? (int32_t)len : -1;
    }
    if (s->raw) {
        struct pbuf *pb = pbuf_alloc(PBUF_IP, (u16_t)len, PBUF_RAM);
        if (!pb)
            return -1;
        pbuf_take(pb, p, (u16_t)len);
        err_t e;
        if (sa) {
            ip_addr_t ip;
            ip_addr_set_ip4_u32(&ip, sa->addr);
            e = raw_sendto(s->raw, pb, &ip);
        } else {
            e = raw_send(s->raw, pb);
        }
        pbuf_free(pb);
        return e == ERR_OK ? (int32_t)len : -1;
    }
    if (s->tcp && s->connected) {
        uint32_t sent = 0;
        int retries = 0;
        while (sent < len) {
            uint32_t rem = len - sent;
            uint16_t avail = tcp_sndbuf(s->tcp);
            uint16_t chunk = (rem > (uint32_t)(TCP_MSS * 2)) ? (uint16_t)(TCP_MSS * 2) : (uint16_t)rem;
            if (avail > 0 && chunk > avail)
                chunk = avail;
            err_t e = (avail > 0)
                          ? tcp_write(s->tcp, p + sent, chunk, TCP_WRITE_FLAG_COPY)
                          : ERR_MEM;
            if (e != ERR_OK) {
                g_net_stats.sock_tcp_tx_retries++;
                net_tx_batch_begin();
                tcp_output(s->tcp);
                net_tx_batch_flush();
                net_poll();
                if (!s->connected || s->err)
                    return sent ? (int32_t)sent : -1;
                if (retries < 4) {
                    retries++;
                    via_delay_us(500);
                } else {
                    retries = 0;
                    proc_sleep_ticks(1);
                }
                continue;
            }
            retries = 0;
            sent += chunk;
        }
        net_tx_batch_begin();
        tcp_output(s->tcp);
        net_tx_batch_flush();
        if (tcp_sndbuf(s->tcp) < (TCP_SND_BUF / 2))
            net_poll();
        return (int32_t)len;
    }
    return -1;
}

int32_t sys_recvfrom(uint32_t fd, uint32_t buf, uint32_t len, uint32_t addr)
{
    ksock_t *s = sock_get((int)fd);
    uint8_t *out = (uint8_t *)(uintptr_t)buf;
    if (!s || !out || !s->rx)
        return -1;

    uint32_t t0 = via_get_ticks();
    int fast_polls = 0;
    while (s->rx_len == 0 && !s->eof && !s->err) {
        net_poll();
        if (s->rx_len)
            break;
        if ((via_get_ticks() - t0) > 300) {
            g_net_stats.sock_recv_timeouts++;
            net_dbg_event(NET_EV_SOCK_TIMEOUT, s->type, s->local_port);
            return -1;
        }
        /* Short microsecond backoff on active TCP streams catches the next
         * Wi-Fi frame (~1-3 ms) without burning empty READ(6)s or stalling
         * for a full 16.7 ms VBL tick. */
        if (s->type == SOCK_STREAM && s->connected && fast_polls < 6) {
            fast_polls++;
            via_delay_us(500);
            continue;
        }
        fast_polls = 0;
        proc_sleep_ticks(1);
    }
    if (s->rx_len == 0)
        return s->eof ? 0 : -1;

    if (s->type == SOCK_DGRAM || s->type == SOCK_RAW) {
        if (s->rx_len < sizeof(ksock_dgram_hdr_t)) {
            s->rx_len = 0;
            s->rx_off = 0;
            return -1;
        }
        ksock_dgram_hdr_t hdr;
        kmemcpy(&hdr, s->rx + s->rx_off, sizeof(hdr));
        uint32_t total = (uint32_t)sizeof(hdr) + (uint32_t)hdr.len;
        if (total > s->rx_len) {
            s->rx_len = 0;
            s->rx_off = 0;
            return -1;
        }
        uint32_t n = hdr.len;
        if (n > len)
            n = len;
        if (n)
            kmemcpy(out, s->rx + s->rx_off + sizeof(hdr), n);
        s->rx_off = (uint16_t)(s->rx_off + total);
        s->rx_len = (uint16_t)(s->rx_len - total);
        if (s->rx_len == 0)
            s->rx_off = 0;
        if (addr) {
            k_sockaddr_in_t *sa = (k_sockaddr_in_t *)(uintptr_t)addr;
            kmemset(sa, 0, sizeof(*sa));
            sa->family = 2;
            sa->port = hdr.port;
            sa->addr = hdr.ip;
        }
        return (int32_t)n;
    }

    uint32_t n = s->rx_len;
    if (n > len)
        n = len;
    kmemcpy(out, s->rx + s->rx_off, n);
    s->rx_off = (uint16_t)(s->rx_off + n);
    s->rx_len = (uint16_t)(s->rx_len - n);
    if (s->rx_len == 0)
        s->rx_off = 0;

    if (s->type == SOCK_STREAM && s->tcp) {
        /* Let lwIP's delayed-ACK and TCP_WND_UPDATE_THRESHOLD drive ACKs
         * instead of forcing a ~4 ms SCSI WRITE(6) ACK on every recv(). */
        tcp_recved(s->tcp, (u16_t)n);
    }

    if (addr) {
        k_sockaddr_in_t *sa = (k_sockaddr_in_t *)(uintptr_t)addr;
        kmemset(sa, 0, sizeof(*sa));
        sa->family = 2;
        sa->port = s->peer_port;
        sa->addr = s->peer_ip;
    }
    return (int32_t)n;
}

int32_t sys_setsockopt(uint32_t fd, uint32_t level, uint32_t opt, uint32_t val)
{
    ksock_t *s = sock_get((int)fd);
    if (!s)
        return -1;
    /* SOL_SOCKET (1), SO_REUSEADDR (2) */
    if (level == 1U && opt == 2U) {
        if (s->tcp) {
            if (val)
                ip_set_option(s->tcp, SOF_REUSEADDR);
            else
                ip_reset_option(s->tcp, SOF_REUSEADDR);
        }
        if (s->udp) {
            if (val)
                ip_set_option(s->udp, SOF_REUSEADDR);
            else
                ip_reset_option(s->udp, SOF_REUSEADDR);
        }
    }
    /* IPPROTO_TCP (6), TCP_NODELAY (1) */
    if (level == 6U && opt == 1U && s->tcp) {
        if (val)
            tcp_nagle_disable(s->tcp);
        else
            tcp_nagle_enable(s->tcp);
    }
    return 0;
}

int32_t sys_pollsock(uint32_t fd, uint32_t events, uint32_t timeout_ticks)
{
    ksock_t *s = sock_get((int)fd);
    (void)events;
    if (!s)
        return -1;
    uint32_t t0 = via_get_ticks();
    for (;;) {
        net_poll();
        if (s->rx_len || s->eof || s->err || s->accept_fd >= 0)
            return 1;
        if ((via_get_ticks() - t0) >= timeout_ticks)
            return 0;
        proc_sleep_ticks(1);
    }
}
