/*
 * Shared DaynaPORT / Wi-Fi configuration helpers.
 * Saved networks live in ~/.config/network/networks; the active join is
 * written to ~/.config/network/wifi. Boot auto-connect is interfaces auto=.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "crisp_user.h"
#include "crisp_netcfg.h"

extern int32_t sys_call1(uint32_t num, uint32_t a1);

static crisp_netcfg_progress_fn g_progress;
static crisp_netcfg_yield_fn g_yield;
static crisp_netcfg_cancel_fn g_cancel;

void crisp_netcfg_set_progress(crisp_netcfg_progress_fn fn)
{
    g_progress = fn;
}

void crisp_netcfg_set_yield(crisp_netcfg_yield_fn fn)
{
    g_yield = fn;
}

void crisp_netcfg_set_cancel(crisp_netcfg_cancel_fn fn)
{
    g_cancel = fn;
}

static int cancel_requested(void)
{
    return g_cancel && g_cancel();
}

static void progress(const char *msg)
{
    if (g_progress)
        g_progress(msg);
}

/* Returns 0 if cancelled before the delay elapsed. */
static int wait_ticks(uint32_t ticks)
{
    uint32_t end = get_ticks() + ticks;

    if (!g_yield) {
        while ((int32_t)(get_ticks() - end) < 0) {
            if (cancel_requested())
                return 0;
            sleep_ticks(2);
        }
        return 1;
    }
    while ((int32_t)(get_ticks() - end) < 0) {
        if (cancel_requested())
            return 0;
        g_yield();
        sleep_ticks(6);
    }
    return 1;
}

static void path_join(char *out, size_t cap, const char *rel)
{
    crisp_config_path(rel, out, cap);
}

void crisp_netcfg_ensure(void)
{
    char dir[512];
    path_join(dir, sizeof(dir), "network");
    crisp_config_mkdirs(dir);
}

int crisp_netcfg_get_auto(void)
{
    char path[512], autov[16];
    path_join(path, sizeof(path), "network/interfaces");
    autov[0] = '\0';
    if (crisp_config_get(path, "auto", autov, sizeof(autov)) == 0 && autov[0])
        return strcmp(autov, "up") == 0;
    return 1;
}

void crisp_netcfg_set_auto(int on)
{
    char ipath[512], wpath[512], tmp[16];
    path_join(ipath, sizeof(ipath), "network/interfaces");
    path_join(wpath, sizeof(wpath), "network/wifi");
    crisp_config_set(ipath, "auto", on ? "up" : "off");
    if (crisp_config_get(wpath, "ssid", tmp, sizeof(tmp)) == 0)
        crisp_config_set(wpath, "auto", on ? "join" : "off");
}

/* Wait for the kernel's deferred BlueSCSI Wi-Fi capability probe to settle.
 * Returns 1 if the adapter is Wi-Fi, 0 for plain Ethernet/absent. */
int crisp_netcfg_wifi_ready(void)
{
    sys_netif_info_t inf;
    uint32_t t0 = get_ticks();

    for (;;) {
        memset(&inf, 0, sizeof(inf));
        net_info(&inf);
        if (!inf.present)
            return 0;
        if (inf.wifi_known)
            return inf.wifi ? 1 : 0;
        if ((int32_t)(get_ticks() - t0) >= 600)
            return inf.wifi ? 1 : 0;
        if (!wait_ticks(6))
            return inf.wifi ? 1 : 0;
    }
}

/* BlueSCSI firmware (through at least 2026.04) leaves WIFI INFO's BSSID as
 * all-zero TODO data, so SSID presence is the only portable association
 * indicator. The caller still gives the radio an undisturbed settle window. */
int crisp_netcfg_wifi_associated(const sys_wifi_ap_t *w)
{
    return (w && w->ssid[0]) ? 1 : 0;
}

int crisp_netcfg_get_mode(void)
{
    char ipath[512], mode[24];
    sys_netif_info_t inf;
    sys_wifi_ap_t w;

    path_join(ipath, sizeof(ipath), "network/interfaces");
    mode[0] = '\0';
    if (crisp_config_get(ipath, "mode", mode, sizeof(mode)) == 0 && mode[0]) {
        if (strcmp(mode, "bluescsi_ini") == 0)
            return CRISP_NETMODE_BLUESCSI_INI;
        return CRISP_NETMODE_DHCP_WIFI;
    }

    /* Already associated at boot means bluescsi.ini joined before the OS. */
    crisp_netcfg_wifi_ready();
    memset(&inf, 0, sizeof(inf));
    if (net_info(&inf) == 0 && inf.present && inf.wifi) {
        memset(&w, 0, sizeof(w));
        if (net_wifi_info(&w) == 0 && crisp_netcfg_wifi_associated(&w))
            return CRISP_NETMODE_BLUESCSI_INI;
    }
    return CRISP_NETMODE_DHCP_WIFI;
}

void crisp_netcfg_set_mode(int mode)
{
    char ipath[512], method[16];

    crisp_netcfg_ensure();
    path_join(ipath, sizeof(ipath), "network/interfaces");
    if (mode == CRISP_NETMODE_BLUESCSI_INI) {
        crisp_config_set(ipath, "mode", "bluescsi_ini");
        method[0] = '\0';
        if (crisp_config_get(ipath, "method", method, sizeof(method)) != 0 ||
            strcmp(method, "static") != 0)
            crisp_config_set(ipath, "method", "dhcp");
    } else {
        crisp_config_set(ipath, "mode", "dhcp_wifi");
        crisp_config_set(ipath, "method", "dhcp");
    }
}

int crisp_netcfg_bring_up_static(const char *ip, const char *netmask,
                                 const char *router, const char *dns)
{
    char ipath[512], body[300];
    const char *a = (ip && ip[0]) ? ip : "10.0.0.2";
    const char *m = (netmask && netmask[0]) ? netmask : "255.255.255.0";
    const char *g = (router && router[0]) ? router : "10.0.0.1";
    const char *d = (dns && dns[0]) ? dns : g;
    sys_netif_cfg_t cfg;

    crisp_netcfg_ensure();
    path_join(ipath, sizeof(ipath), "network/interfaces");
    snprintf(body, sizeof(body),
             "# the crisp network interface config\n"
             "iface=dp0\nmode=bluescsi_ini\nmethod=static\n"
             "address=%s\nnetmask=%s\ngateway=%s\ndns=%s\nauto=%s\n",
             a, m, g, d, crisp_netcfg_get_auto() ? "up" : "off");
    crisp_config_write(ipath, body);

    memset(&cfg, 0, sizeof(cfg));
    cfg.up = 1;
    cfg.use_dhcp = 0;
    if (net_parse_ip(a, &cfg.ip) != 0)
        return -1;
    if (net_parse_ip(m, &cfg.netmask) != 0)
        net_parse_ip("255.255.255.0", &cfg.netmask);
    net_parse_ip(g, &cfg.gateway);
    net_parse_ip(d, &cfg.dns);
    progress("Applying static address...");
    return net_cfg(&cfg);
}

static int is_stock_static(const char *address, const char *gateway)
{
    int stock_addr = !address || !address[0] ||
                     strcmp(address, "10.0.0.2") == 0;
    int stock_gw = !gateway || !gateway[0] ||
                   strcmp(gateway, "10.0.0.1") == 0;
    return stock_addr && stock_gw;
}

int crisp_netcfg_suggest_static(char *address, char *netmask,
                                char *gateway, char *dns, int cap)
{
    sys_netif_info_t ni;
    char ipbuf[20], maskbuf[20], gwbuf[20], dnsbuf[20];
    uint32_t gw = 0, cur = 0, sug;

    if (!address || !netmask || !gateway || !dns || cap < 16)
        return -1;

    memset(&ni, 0, sizeof(ni));
    net_info(&ni);
    if (!ni.gateway) {
        uint32_t t0;
        progress("Detecting LAN...");
        if (net_dhcp_start() == 0) {
            t0 = get_ticks();
            for (;;) {
                int st = (int)sys_call1(SYS_NETDHCP, 1);
                if (st == 1)
                    break;
                if (st < 0)
                    break;
                if ((int32_t)(get_ticks() - t0) >= 600)
                    break;
                if (!wait_ticks(6))
                    break;
            }
            memset(&ni, 0, sizeof(ni));
            net_info(&ni);
        }
        if (!ni.gateway) {
            sys_netif_cfg_t down;
            memset(&down, 0, sizeof(down));
            net_cfg(&down);
        }
    }
    if (!ni.gateway) {
        if (!address[0])
            strncpy(address, "10.0.0.2", (size_t)cap - 1);
        if (!netmask[0])
            strncpy(netmask, "255.255.255.0", (size_t)cap - 1);
        if (!gateway[0])
            strncpy(gateway, "10.0.0.1", (size_t)cap - 1);
        if (!dns[0])
            strncpy(dns, gateway, (size_t)cap - 1);
        address[cap - 1] = netmask[cap - 1] = gateway[cap - 1] = dns[cap - 1] = '\0';
        return -1;
    }

    gw = ni.gateway;
    cur = ni.ip;
    sug = (gw & 0xFFFFFF00u) | 250u;
    if (sug == gw || (cur && sug == cur))
        sug = (gw & 0xFFFFFF00u) | 249u;

    net_format_ip(sug, ipbuf, sizeof(ipbuf));
    net_format_ip(ni.netmask ? ni.netmask : 0xFFFFFF00u, maskbuf, sizeof(maskbuf));
    net_format_ip(gw, gwbuf, sizeof(gwbuf));
    net_format_ip(ni.dns ? ni.dns : gw, dnsbuf, sizeof(dnsbuf));

    if (is_stock_static(address, gateway) || !address[0]) {
        strncpy(address, ipbuf, (size_t)cap - 1);
        address[cap - 1] = '\0';
    }
    strncpy(netmask, maskbuf, (size_t)cap - 1);
    netmask[cap - 1] = '\0';
    strncpy(gateway, gwbuf, (size_t)cap - 1);
    gateway[cap - 1] = '\0';
    strncpy(dns, dnsbuf, (size_t)cap - 1);
    dns[cap - 1] = '\0';
    return 0;
}

static void write_active_wifi(const char *ssid, const char *key)
{
    char path[512], body[192];
    path_join(path, sizeof(path), "network/wifi");
    snprintf(body, sizeof(body),
             "# BlueSCSI Wi-Fi (active network)\nssid=%s\nkey=%s\nauto=%s\n",
             ssid ? ssid : "", key ? key : "",
             crisp_netcfg_get_auto() ? "join" : "off");
    crisp_config_write(path, body);
}

void crisp_netcfg_save(const crisp_netcfg_net_t *nets, int nnets, int active)
{
    char path[512];
    FILE *fp;
    int i;

    path_join(path, sizeof(path), "network/networks");
    fp = fopen(path, "w");
    if (!fp)
        return;
    fprintf(fp, "# saved Wi-Fi networks\ncount=%d\nactive=%d\nauto=%s\n",
            nnets, active, crisp_netcfg_get_auto() ? "join" : "off");
    for (i = 0; i < nnets; i++) {
        fprintf(fp, "ssid%d=%s\n", i, nets[i].ssid);
        fprintf(fp, "key%d=%s\n", i, nets[i].key);
    }
    fclose(fp);
    if (active >= 0 && active < nnets)
        write_active_wifi(nets[active].ssid, nets[active].key);
    else
        write_active_wifi("", "");
}

int crisp_netcfg_find(const crisp_netcfg_net_t *nets, int nnets, const char *ssid)
{
    int i;
    if (!ssid)
        return -1;
    for (i = 0; i < nnets; i++) {
        if (strcmp(nets[i].ssid, ssid) == 0)
            return i;
    }
    return -1;
}

static void import_legacy_wifi(crisp_netcfg_net_t *nets, int *nnets, int *active)
{
    char path[512], ssid[64], key[64];
    path_join(path, sizeof(path), "network/wifi");
    ssid[0] = key[0] = '\0';
    if (crisp_config_get(path, "ssid", ssid, sizeof(ssid)) != 0 || !ssid[0])
        return;
    crisp_config_get(path, "key", key, sizeof(key));
    if (crisp_netcfg_find(nets, *nnets, ssid) < 0 && *nnets < CRISP_NETCFG_MAX) {
        memset(&nets[*nnets], 0, sizeof(nets[0]));
        strncpy(nets[*nnets].ssid, ssid, sizeof(nets[0].ssid) - 1);
        strncpy(nets[*nnets].key, key, sizeof(nets[0].key) - 1);
        *active = *nnets;
        (*nnets)++;
    }
}

void crisp_netcfg_load(crisp_netcfg_net_t *nets, int *nnets, int *active)
{
    char path[512], tmp[16];
    int n, i;

    memset(nets, 0, sizeof(nets[0]) * CRISP_NETCFG_MAX);
    *nnets = 0;
    *active = -1;
    path_join(path, sizeof(path), "network/networks");
    if (crisp_config_get(path, "count", tmp, sizeof(tmp)) == 0) {
        n = atoi(tmp);
        if (n > CRISP_NETCFG_MAX)
            n = CRISP_NETCFG_MAX;
        for (i = 0; i < n; i++) {
            char ks[12], kk[12];
            snprintf(ks, sizeof(ks), "ssid%d", i);
            snprintf(kk, sizeof(kk), "key%d", i);
            if (crisp_config_get(path, ks, nets[*nnets].ssid,
                                 sizeof(nets[0].ssid)) == 0 &&
                nets[*nnets].ssid[0]) {
                crisp_config_get(path, kk, nets[*nnets].key,
                                 sizeof(nets[0].key));
                (*nnets)++;
            }
        }
        if (crisp_config_get(path, "active", tmp, sizeof(tmp)) == 0)
            *active = atoi(tmp);
    }
    import_legacy_wifi(nets, nnets, active);
    if (*active < 0 || *active >= *nnets)
        *active = *nnets ? 0 : -1;
}

int crisp_netcfg_add(crisp_netcfg_net_t *nets, int *nnets, int *active,
                     const char *ssid, const char *key)
{
    int i;
    if (!ssid || !ssid[0])
        return -1;
    i = crisp_netcfg_find(nets, *nnets, ssid);
    if (i < 0) {
        if (*nnets >= CRISP_NETCFG_MAX)
            return -1;
        i = (*nnets)++;
    }
    memset(&nets[i], 0, sizeof(nets[i]));
    strncpy(nets[i].ssid, ssid, sizeof(nets[i].ssid) - 1);
    if (key)
        strncpy(nets[i].key, key, sizeof(nets[i].key) - 1);
    *active = i;
    crisp_netcfg_save(nets, *nnets, *active);
    return i;
}

int crisp_netcfg_connected(sys_netif_info_t *inf)
{
    memset(inf, 0, sizeof(*inf));
    net_info(inf);
    return inf->present && inf->ip != 0;
}

void crisp_netcfg_status_line(char *out, int cap)
{
    sys_netif_info_t inf;
    sys_wifi_ap_t w;
    char ip[16];

    if (!out || cap <= 0)
        return;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    if (!inf.present) {
        snprintf(out, (size_t)cap, "no DaynaPORT");
        return;
    }
    net_format_ip(inf.ip, ip, sizeof(ip));
    if (inf.wifi) {
        memset(&w, 0, sizeof(w));
        if (net_wifi_info(&w) == 0 && w.ssid[0])
            snprintf(out, (size_t)cap, "Wi-Fi %s  %s", w.ssid, inf.ip ? ip : "no IP");
        else
            snprintf(out, (size_t)cap, "Wi-Fi idle  %s", inf.ip ? ip : "disconnected");
    } else {
        snprintf(out, (size_t)cap, "Ethernet  %s", inf.ip ? ip : "disconnected");
    }
}

int crisp_netcfg_bring_up(void)
{
    char iface[512], method[16];
    char address[32], netmask[32], gateway[32], dns[32];

    path_join(iface, sizeof(iface), "network/interfaces");
    method[0] = '\0';
    crisp_config_get(iface, "method", method, sizeof(method));
    if (!method[0] || strcmp(method, "dhcp") == 0) {
        uint32_t t0;
        progress("Requesting IP via DHCP...");
        if (net_dhcp_start() != 0) {
            sys_netif_cfg_t down;
            memset(&down, 0, sizeof(down));
            net_cfg(&down);
            return -1;
        }
        t0 = get_ticks();
        for (;;) {
            int st = (int)sys_call1(SYS_NETDHCP, 1);
            if (st == 1)
                return 0;
            if (st < 0)
                break;
            if ((int32_t)(get_ticks() - t0) >= 600)
                break;
            if (!wait_ticks(6))
                break;
        }
        {
            sys_netif_cfg_t down;
            memset(&down, 0, sizeof(down));
            net_cfg(&down);
            return -1;
        }
    }
    {
        sys_netif_cfg_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.up = 1;
        crisp_config_get(iface, "address", address, sizeof(address));
        crisp_config_get(iface, "netmask", netmask, sizeof(netmask));
        crisp_config_get(iface, "gateway", gateway, sizeof(gateway));
        crisp_config_get(iface, "dns", dns, sizeof(dns));
        net_parse_ip(address, &cfg.ip);
        net_parse_ip(netmask[0] ? netmask : "255.255.255.0", &cfg.netmask);
        net_parse_ip(gateway, &cfg.gateway);
        net_parse_ip(dns[0] ? dns : gateway, &cfg.dns);
        progress("Applying static address...");
        return net_cfg(&cfg);
    }
}

int crisp_netcfg_disconnect(void)
{
    sys_netif_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    return net_cfg(&cfg);
}

static int wait_wifi_assoc(int attempt, int max_attempts)
{
    sys_wifi_ap_t w;
    char msg[64];
    int sec, step, s;

    for (sec = 1; sec <= 6; sec++) {
        if (cancel_requested())
            return -1;
        snprintf(msg, sizeof(msg), "Attempt %d/%d: joining... (%ds)",
                 attempt, max_attempts, sec);
        progress(msg);
        if (!wait_ticks(60))
            return -1;
    }
    for (step = 0; step < 2; step++) {
        if (step > 0) {
            for (s = 1; s <= 4; s++) {
                if (cancel_requested())
                    return -1;
                snprintf(msg, sizeof(msg), "Attempt %d/%d: checking... (%ds)",
                         attempt, max_attempts, 6 + s);
                progress(msg);
                if (!wait_ticks(60))
                    return -1;
            }
        }
        memset(&w, 0, sizeof(w));
        if (net_wifi_info(&w) == 0 && crisp_netcfg_wifi_associated(&w))
            return 0;
    }
    return -1;
}

int crisp_netcfg_connect(const crisp_netcfg_net_t *nets, int idx, uint8_t channel)
{
    sys_netif_info_t inf;
    uint8_t ch = channel;
    int joined;
    int attempt;

    if (!nets || idx < 0)
        return -1;
    crisp_netcfg_wifi_ready();
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    joined = inf.wifi ? 0 : 1;

    if (inf.wifi) {
        for (attempt = 1; attempt <= 5; attempt++) {
            if (cancel_requested()) {
                crisp_netcfg_disconnect();
                return -1;
            }
            if (attempt > 1) {
                sys_wifi_ap_t raps[10];
                int rn, i;
                progress("Scanning before retry...");
                memset(raps, 0, sizeof(raps));
                rn = net_wifi_scan(raps, 10);
                for (i = 0; i < rn; i++) {
                    if (strcmp(raps[i].ssid, nets[idx].ssid) == 0) {
                        ch = raps[i].channel;
                        break;
                    }
                }
            }
            if (cancel_requested()) {
                crisp_netcfg_disconnect();
                return -1;
            }
            progress("Sending join command...");
            if (net_wifi_join_ch(nets[idx].ssid, nets[idx].key, ch) != 0)
                return -1;
            if (wait_wifi_assoc(attempt, 5) == 0) {
                joined = 1;
                break;
            }
            if (cancel_requested()) {
                crisp_netcfg_disconnect();
                return -1;
            }
        }
        if (!joined)
            return -1;
        if (!wait_ticks(30)) {
            crisp_netcfg_disconnect();
            return -1;
        }
    }
    if (cancel_requested()) {
        crisp_netcfg_disconnect();
        return -1;
    }
    return crisp_netcfg_bring_up();
}

int crisp_netcfg_scan(sys_wifi_ap_t *aps, int max)
{
    if (!aps || max <= 0)
        return -1;
    memset(aps, 0, sizeof(*aps) * (size_t)max);
    progress("Scanning for Wi-Fi networks...");
    return net_wifi_scan(aps, max);
}

int crisp_netcfg_auto_up(void)
{
    sys_netif_info_t inf;
    sys_wifi_ap_t w;
    crisp_netcfg_net_t nets[CRISP_NETCFG_MAX];
    int nnets = 0, active = -1;

    crisp_netcfg_ensure();
    crisp_netcfg_wifi_ready();
    memset(&inf, 0, sizeof(inf));
    if (net_info(&inf) != 0 || !inf.present)
        return 0;
    if (!crisp_netcfg_get_auto())
        return 0;
    if (inf.up && inf.ip)
        return 0;
    if (crisp_netcfg_get_mode() == CRISP_NETMODE_BLUESCSI_INI) {
        crisp_netcfg_load(nets, &nnets, &active);
        if (inf.wifi && active >= 0) {
            memset(&w, 0, sizeof(w));
            if (!(net_wifi_info(&w) == 0 && crisp_netcfg_wifi_associated(&w)))
                return crisp_netcfg_connect(nets, active, 0);
        }
        return crisp_netcfg_bring_up();
    }
    crisp_netcfg_load(nets, &nnets, &active);
    if (inf.wifi && active >= 0) {
        memset(&w, 0, sizeof(w));
        if (net_wifi_info(&w) == 0 && crisp_netcfg_wifi_associated(&w))
            return crisp_netcfg_bring_up();
        return crisp_netcfg_connect(nets, active, 0);
    }
    return crisp_netcfg_bring_up();
}
