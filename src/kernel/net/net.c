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
#include "netif/ethernet.h"

static netif_hw_t   g_hw;
static struct netif g_lwip_if;
static int          g_stack_ready;
static uint32_t     g_dns_saved;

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

static err_t crisp_linkoutput(struct netif *nif, struct pbuf *p)
{
    uint8_t frame[NETIF_FRAME_MAX];
    uint32_t len = 0;
    (void)nif;
    for (struct pbuf *q = p; q; q = q->next) {
        if (len + q->len > sizeof(frame))
            return ERR_BUF;
        kmemcpy(frame + len, q->payload, q->len);
        len += q->len;
    }
    if (!g_hw.present || !g_hw.tx_packet)
        return ERR_IF;
    return g_hw.tx_packet(frame, len) == 0 ? ERR_OK : ERR_IF;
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
    if (!g_stack_ready || !g_hw.present || !g_hw.link_up)
        return;

    uint8_t frame[NETIF_FRAME_MAX];
    for (int i = 0; i < 8; i++) {
        uint32_t n = 0;
        int r = g_hw.rx_poll(frame, sizeof(frame), &n);
        if (r <= 0)
            break;
        struct pbuf *p = pbuf_alloc(PBUF_RAW, (u16_t)n, PBUF_POOL);
        if (!p)
            break;
        pbuf_take(p, frame, (u16_t)n);
        if (g_lwip_if.input(p, &g_lwip_if) != ERR_OK)
            pbuf_free(p);
    }
    sys_check_timeouts();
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
    out->present = 1;
    out->up = g_hw.link_up ? 1 : 0;
    out->link = g_hw.link_up ? 1 : 0;
    out->wifi = g_hw.wifi ? 1 : 0;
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
    dayna_wifi_ap_t tmp[DAYNA_WIFI_SCAN_MAX];
    int n = daynaport_wifi_scan(tmp, (int)((max < DAYNA_WIFI_SCAN_MAX) ? max : DAYNA_WIFI_SCAN_MAX));
    if (n < 0)
        return -1;
    for (int i = 0; i < n; i++) {
        kmemset(&out[i], 0, sizeof(out[i]));
        kstrncpy(out[i].ssid, tmp[i].ssid, sizeof(out[i].ssid) - 1);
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
    return daynaport_wifi_join(req->ssid, req->key);
}

int32_t sys_wifi_info(sys_wifi_ap_t *out)
{
    if (!out)
        return -1;
    kmemset(out, 0, sizeof(*out));
    int rssi = 0;
    if (daynaport_wifi_info(out->ssid, sizeof(out->ssid), &rssi) != 0)
        return -1;
    out->rssi = (int8_t)rssi;
    return 0;
}
