/*
 * the crisp kernel — DaynaPORT netif + lwIP stack bring-up
 */
#include "crisp.h"
#include "netif.h"
#include "daynaport.h"
#include "net.h"
#include "kstring.h"
#include "proc.h"
#include "stdlib.h"

#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/etharp.h"
#include "lwip/dhcp.h"
#include "lwip/dns.h"
#include "lwip/timeouts.h"
#include "lwip/ip4_addr.h"
#include "lwip/stats.h"
#include "netif/ethernet.h"

sys_netstats_t      g_net_stats;
static sys_netevent_t g_net_ev[NET_DBG_EVENTS_MAX];
static uint32_t     g_net_ev_w;
static uint32_t     g_net_ev_total;

void net_dbg_event(uint8_t kind, uint8_t code, uint16_t val)
{
    uint32_t idx = g_net_ev_w & (NET_DBG_EVENTS_MAX - 1U);
    g_net_ev[idx].tick = via_get_ticks();
    g_net_ev[idx].kind = kind;
    g_net_ev[idx].code = code;
    g_net_ev[idx].val  = val;
    g_net_ev_w++;
    g_net_ev_total++;
}

static netif_hw_t   g_hw;
static struct netif g_lwip_if;
static int          g_stack_ready;
static uint32_t     g_dns_saved;

/* Wait before probing BlueSCSI Wi-Fi capability: on a cold power-on the
 * BlueSCSI firmware may still be associating from bluescsi.ini, and any SCSI
 * command to its network ID during the CYW43 handshake disrupts association. */
#define NET_WIFI_PROBE_DELAY_TICKS 300U /* ~5 s */

static void net_wifi_probe_if_ready(void)
{
    if (!g_hw.present || g_hw.wifi_known)
        return;
    if (via_get_ticks() < NET_WIFI_PROBE_DELAY_TICKS)
        return;
    daynaport_wifi_probe();
}

uint32_t sys_now(void)
{
    return via_get_ticks() * 17U; /* ~60 Hz -> milliseconds */
}

unsigned int crisp_lwip_rand(void)
{
    return via_get_ticks() * 1103515245U + 12345U;
}

netif_hw_t *netif_hw_get(void)
{
    return g_hw.present ? &g_hw : NULL;
}

static uint8_t          g_tx_frame[NETIF_FRAME_MAX];
static volatile uint8_t g_in_net_poll;

void net_tx_batch_begin(void)
{
    daynaport_tx_batch_begin();
}

void net_tx_batch_flush(void)
{
    daynaport_tx_batch_flush();
}

static err_t crisp_linkoutput(struct netif *nif, struct pbuf *p)
{
    (void)nif;
    if (!g_hw.present || !g_hw.tx_packet)
        return ERR_IF;
    /* Zero-copy fast path for single-pbuf frames */
    if (!p->next && p->len <= NETIF_FRAME_MAX)
        return g_hw.tx_packet((const uint8_t *)p->payload, p->len) == 0 ? ERR_OK : ERR_IF;
    uint16_t t0 = via_t1_count();
    uint32_t len = 0;
    for (struct pbuf *q = p; q; q = q->next) {
        if (len + q->len > sizeof(g_tx_frame))
            return ERR_BUF;
        kmemcpy(g_tx_frame + len, q->payload, q->len);
        len += q->len;
    }
    g_net_stats.net_tx_cpu_us += via_t1_elapsed_us(t0);
    return g_hw.tx_packet(g_tx_frame, len) == 0 ? ERR_OK : ERR_IF;
}

static err_t crisp_if_init(struct netif *nif)
{
    nif->name[0] = 'd';
    nif->name[1] = 'p';
    nif->output = etharp_output;
    nif->linkoutput = crisp_linkoutput;
    nif->mtu = 1500;
    nif->hwaddr_len = 6;
    kmemcpy(nif->hwaddr, g_hw.mac, 6);
    nif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
    return ERR_OK;
}

void net_poll(void)
{
    if (!g_stack_ready || !g_hw.present || !g_hw.link_up || g_in_net_poll)
        return;

    g_in_net_poll = 1;
    g_net_stats.net_poll_calls++;
    for (int i = 0; i < 16; i++) {
        const uint8_t *frame = NULL;
        uint32_t n = 0;
        int r = g_hw.rx_poll(&frame, &n);
        if (r <= 0)
            break;
        uint16_t t_rx = via_t1_count();
        struct pbuf *p = pbuf_alloc(PBUF_RAW, (u16_t)n, PBUF_POOL);
        if (!p) {
            g_net_stats.net_pbuf_alloc_fails++;
            net_dbg_event(NET_EV_LWIP_PBUF_FAIL, 0, (uint16_t)n);
            break;
        }
        pbuf_take(p, frame, (u16_t)n);
        if (g_lwip_if.input(p, &g_lwip_if) != ERR_OK) {
            g_net_stats.net_input_drops++;
            pbuf_free(p);
        }
        g_net_stats.net_rx_cpu_us += via_t1_elapsed_us(t_rx);
        if (r == 2)
            break; /* adapter signaled queue empty; avoid wasted trailing READ6 */
    }
    sys_check_timeouts();
    g_in_net_poll = 0;
}

void net_timer(void)
{
    static uint32_t last;
    uint32_t now = via_get_ticks();
    if (now == last)
        return;
    last = now;
    net_poll();
}

void net_init(void)
{
    kmemset(&g_hw, 0, sizeof(g_hw));
    if (daynaport_probe(&g_hw) != 0) {
        kputs("net:    no DaynaPORT SCSI/Link adapter found\n");
        return;
    }
    net_stack_init();
}

void net_stack_init(void)
{
    if (!g_hw.present || g_stack_ready)
        return;

    lwip_init();

    ip4_addr_t zero;
    ip4_addr_set_zero(&zero);
    netif_add(&g_lwip_if, &zero, &zero, &zero, NULL, crisp_if_init, ethernet_input);
    netif_set_default(&g_lwip_if);
    g_stack_ready = 1;
}

static uint32_t ip4_u32(const ip4_addr_t *a)
{
    return a ? ip4_addr_get_u32(a) : 0;
}

int32_t sys_netinfo(sys_netif_info_t *out)
{
    if (!out)
        return -1;
    kmemset(out, 0, sizeof(*out));
    if (!g_hw.present)
        return 0;
    net_wifi_probe_if_ready();
    out->present = 1;
    out->up = g_hw.link_up ? 1 : 0;
    out->link = g_hw.link_up ? 1 : 0;
    out->wifi = g_hw.wifi ? 1 : 0;
    out->wifi_known = g_hw.wifi_known ? 1 : 0;
    out->scsi_id = g_hw.scsi_id;
    kmemcpy(out->mac, g_hw.mac, 6);
    kstrncpy(out->name, g_hw.name, sizeof(out->name) - 1);
    if (g_stack_ready) {
        out->ip = ip4_u32(netif_ip4_addr(&g_lwip_if));
        out->netmask = ip4_u32(netif_ip4_netmask(&g_lwip_if));
        out->gateway = ip4_u32(netif_ip4_gw(&g_lwip_if));
        out->dhcp = dhcp_supplied_address(&g_lwip_if) ? 1 : 0;
        const ip_addr_t *d = dns_getserver(0);
        if (d)
            out->dns = ip_addr_get_ip4_u32(d);
        else
            out->dns = g_dns_saved;
    }
    return 0;
}

int32_t sys_netcfg(const sys_netif_cfg_t *cfg)
{
    if (!cfg || !g_hw.present)
        return -1;
    if (!g_stack_ready)
        net_stack_init();

    if (cfg->up) {
        if (g_hw.set_up)
            g_hw.set_up(true);
        netif_set_up(&g_lwip_if);
        netif_set_link_up(&g_lwip_if);
    } else {
        dhcp_stop(&g_lwip_if);
        netif_set_link_down(&g_lwip_if);
        netif_set_down(&g_lwip_if);
        if (g_hw.set_up)
            g_hw.set_up(false);
        return 0;
    }

    if (cfg->use_dhcp) {
        dhcp_start(&g_lwip_if);
        return 0;
    }

    dhcp_stop(&g_lwip_if);
    ip4_addr_t ip, mask, gw;
    ip4_addr_set_u32(&ip, cfg->ip);
    ip4_addr_set_u32(&mask, cfg->netmask);
    ip4_addr_set_u32(&gw, cfg->gateway);
    netif_set_addr(&g_lwip_if, &ip, &mask, &gw);
    if (cfg->dns) {
        ip_addr_t dns;
        ip_addr_set_ip4_u32(&dns, cfg->dns);
        dns_setserver(0, &dns);
        g_dns_saved = cfg->dns;
    }
    return 0;
}

int32_t sys_netdhcp(uint32_t op)
{
    if (!g_hw.present)
        return -1;
    if (!g_stack_ready)
        net_stack_init();
    if (op == 0) {
        dhcp_stop(&g_lwip_if);
        if (g_hw.set_up)
            g_hw.set_up(true);
        netif_set_up(&g_lwip_if);
        netif_set_link_up(&g_lwip_if);
        return dhcp_start(&g_lwip_if) == ERR_OK ? 0 : -1;
    }
    net_poll();
    if (!dhcp_supplied_address(&g_lwip_if))
        return 0;
    /* After DHCP, prefer gateway as DNS if none set */
    const ip_addr_t *d = dns_getserver(0);
    if (!d || ip_addr_get_ip4_u32(d) == 0) {
        ip_addr_t dns;
        ip_addr_copy(dns, *netif_ip_gw4(&g_lwip_if));
        dns_setserver(0, &dns);
    }
    return 1;
}

static volatile int g_dns_done;
static ip_addr_t    g_dns_result;

static void dns_found_cb(const char *name, const ip_addr_t *ipaddr, void *arg)
{
    (void)name;
    (void)arg;
    if (ipaddr) {
        ip_addr_copy(g_dns_result, *ipaddr);
        g_dns_done = 1;
    } else {
        g_dns_done = -1;
    }
}

int32_t sys_netdns(const char *name, uint32_t *ip_out)
{
    if (!name || !ip_out || !g_stack_ready)
        return -1;

    /* Dotted IPv4 */
    uint32_t a = 0, b = 0, c = 0, d = 0, dots = 0;
    const char *p = name;
    int numeric = 1;
    while (*p) {
        if (*p == '.')
            dots++;
        else if (*p < '0' || *p > '9')
            numeric = 0;
        p++;
    }
    if (numeric && dots == 3) {
        p = name;
        a = (uint32_t)atoi(p);
        while (*p && *p != '.') p++;
        if (*p) p++;
        b = (uint32_t)atoi(p);
        while (*p && *p != '.') p++;
        if (*p) p++;
        c = (uint32_t)atoi(p);
        while (*p && *p != '.') p++;
        if (*p) p++;
        d = (uint32_t)atoi(p);
        *ip_out = (a << 24) | (b << 16) | (c << 8) | d;
        /* store as lwIP/network order on big-endian: same bits */
        return 0;
    }

    g_dns_done = 0;
    err_t e = dns_gethostbyname(name, &g_dns_result, dns_found_cb, NULL);
    if (e == ERR_OK) {
        *ip_out = ip_addr_get_ip4_u32(&g_dns_result);
        return 0;
    }
    if (e != ERR_INPROGRESS)
        return -1;

    uint32_t t0 = via_get_ticks();
    while (g_dns_done == 0 && (via_get_ticks() - t0) < 300) {
        net_poll();
        proc_sleep_ticks(1);
    }
    if (g_dns_done == 1) {
        *ip_out = ip_addr_get_ip4_u32(&g_dns_result);
        return 0;
    }
    return -1;
}

int32_t sys_wifi_scan(sys_wifi_ap_t *out, uint32_t max)
{
    net_wifi_probe_if_ready();
    if (!out || !g_hw.wifi_known || !g_hw.wifi)
        return -1;
    dayna_wifi_ap_t tmp[DAYNA_WIFI_SCAN_MAX];
    int n = daynaport_wifi_scan(tmp, (int)((max < DAYNA_WIFI_SCAN_MAX) ? max : DAYNA_WIFI_SCAN_MAX));
    if (n < 0)
        return -1;
    for (int i = 0; i < n; i++) {
        kmemset(&out[i], 0, sizeof(out[i]));
        kstrncpy(out[i].ssid, tmp[i].ssid, sizeof(out[i].ssid) - 1);
        kmemcpy(out[i].bssid, tmp[i].bssid, 6);
        out[i].rssi = tmp[i].rssi;
        out[i].channel = tmp[i].channel;
        out[i].flags = tmp[i].flags;
    }
    return n;
}

int32_t sys_wifi_join(const sys_wifi_join_t *req)
{
    if (!req)
        return -1;
    net_wifi_probe_if_ready();
    if (!g_hw.wifi_known || !g_hw.wifi)
        return -1;
    /* Quiet DaynaPORT RX polling while BlueSCSI's CYW43 performs the
     * WPA2 handshake — sending SCSI commands to ID 6 during association
     * disrupts CYW43 and causes CYW43_LINK_FAIL / CYW43_LINK_NONET.
     * Always disable the interface first, matching a manual disconnect. */
    if (g_hw.present && g_hw.set_up)
        g_hw.set_up(false);
    return daynaport_wifi_join(req->ssid, req->key, req->channel);
}

int32_t sys_wifi_info(sys_wifi_ap_t *out)
{
    if (!out)
        return -1;
    kmemset(out, 0, sizeof(*out));
    net_wifi_probe_if_ready();
    if (!g_hw.wifi_known || !g_hw.wifi)
        return -1;
    dayna_wifi_ap_t w;
    kmemset(&w, 0, sizeof(w));
    if (daynaport_wifi_info(&w) != 0)
        return -1;
    kstrncpy(out->ssid, w.ssid, sizeof(out->ssid) - 1);
    kmemcpy(out->bssid, w.bssid, 6);
    out->rssi = w.rssi;
    out->channel = w.channel;
    out->flags = w.flags;
    return 0;
}

int32_t sys_netstats(sys_netstats_t *out, uint32_t reset)
{
    if (out) {
        kmemcpy(out, &g_net_stats, sizeof(*out));
        out->uptime_ticks = via_get_ticks();

#if LWIP_STATS
        out->lwip_link_xmit  = lwip_stats.link.xmit;
        out->lwip_link_recv  = lwip_stats.link.recv;
        out->lwip_link_drop  = lwip_stats.link.drop;
        out->lwip_ip_xmit    = lwip_stats.ip.xmit;
        out->lwip_ip_recv    = lwip_stats.ip.recv;
        out->lwip_ip_drop    = lwip_stats.ip.drop;
        out->lwip_ip_chkerr  = lwip_stats.ip.chkerr;
        out->lwip_tcp_xmit   = lwip_stats.tcp.xmit;
        out->lwip_tcp_recv   = lwip_stats.tcp.recv;
        out->lwip_tcp_drop   = lwip_stats.tcp.drop;
        out->lwip_tcp_chkerr = lwip_stats.tcp.chkerr;
        out->lwip_tcp_rterr  = lwip_stats.tcp.rterr;
        out->lwip_tcp_memerr = lwip_stats.tcp.memerr;
        out->lwip_tcp_err    = lwip_stats.tcp.err;
        out->lwip_udp_xmit   = lwip_stats.udp.xmit;
        out->lwip_udp_recv   = lwip_stats.udp.recv;
        out->lwip_udp_drop   = lwip_stats.udp.drop;
        out->lwip_udp_chkerr = lwip_stats.udp.chkerr;
#if MEM_STATS
        out->lwip_mem_used   = (uint32_t)lwip_stats.mem.used;
        out->lwip_mem_max    = (uint32_t)lwip_stats.mem.max;
        out->lwip_mem_err    = lwip_stats.mem.err;
#endif
#if MEMP_STATS
        if (lwip_stats.memp[MEMP_PBUF_POOL]) {
            out->lwip_pbuf_used = (uint32_t)lwip_stats.memp[MEMP_PBUF_POOL]->used;
            out->lwip_pbuf_max  = (uint32_t)lwip_stats.memp[MEMP_PBUF_POOL]->max;
            out->lwip_pbuf_err  = lwip_stats.memp[MEMP_PBUF_POOL]->err;
        }
#endif
#endif

        uint32_t cnt = (g_net_ev_total < NET_DBG_EVENTS_MAX)
                           ? g_net_ev_total : NET_DBG_EVENTS_MAX;
        uint32_t start = (g_net_ev_total < NET_DBG_EVENTS_MAX)
                             ? 0 : (g_net_ev_w & (NET_DBG_EVENTS_MAX - 1U));
        out->event_total = g_net_ev_total;
        out->event_count = cnt;
        kmemset(out->events, 0, sizeof(out->events));
        for (uint32_t i = 0; i < cnt; i++) {
            out->events[i] = g_net_ev[(start + i) & (NET_DBG_EVENTS_MAX - 1U)];
        }
    }

    if (reset) {
        kmemset(&g_net_stats, 0, sizeof(g_net_stats));
        g_net_stats.reset_ticks = via_get_ticks();
        g_net_ev_w = 0;
        g_net_ev_total = 0;
        kmemset(g_net_ev, 0, sizeof(g_net_ev));
#if LWIP_STATS
        kmemset(&lwip_stats.link, 0, sizeof(lwip_stats.link));
        kmemset(&lwip_stats.ip,   0, sizeof(lwip_stats.ip));
        kmemset(&lwip_stats.tcp,  0, sizeof(lwip_stats.tcp));
        kmemset(&lwip_stats.udp,  0, sizeof(lwip_stats.udp));
#if MEM_STATS
        lwip_stats.mem.err = 0;
        lwip_stats.mem.max = lwip_stats.mem.used;
#endif
#if MEMP_STATS
        if (lwip_stats.memp[MEMP_PBUF_POOL]) {
            lwip_stats.memp[MEMP_PBUF_POOL]->err = 0;
            lwip_stats.memp[MEMP_PBUF_POOL]->max = lwip_stats.memp[MEMP_PBUF_POOL]->used;
        }
#endif
#endif
    }
    return 0;
}
