/*
 * /bin/net — bring the DaynaPORT interface up, DHCP, and BlueSCSI Wi-Fi
 */
#include <crisp_user.h>
#include <crisp_tty.h>
#include <crisp_netcfg.h>

static void cfg_paths(char *iface, char *wifi, size_t cap)
{
    crisp_config_path("network/interfaces", iface, cap);
    crisp_config_path("network/wifi", wifi, cap);
}

static void ensure_defaults(void)
{
    char iface[512], wifi[512], dir[512];
    cfg_paths(iface, wifi, sizeof(iface));
    crisp_config_path("network", dir, sizeof(dir));
    crisp_config_mkdirs(dir);

    char tmp[16], modev[24], method[16];
    if (crisp_config_get(iface, "iface", tmp, sizeof(tmp)) != 0) {
        int mode = crisp_netcfg_get_mode();
        char body[256];
        snprintf(body, sizeof(body),
            "# the crisp network interface config\n"
            "iface=dp0\n"
            "mode=%s\n"
            "method=dhcp\n"
            "address=10.0.0.2\n"
            "netmask=255.0.0.0\n"
            "gateway=10.0.0.1\n"
            "dns=10.0.0.1\n"
            "auto=up\n",
            mode == CRISP_NETMODE_BLUESCSI_INI ? "bluescsi_ini" : "dhcp_wifi");
        crisp_config_write(iface, body);
    } else {
        modev[0] = '\0';
        if (crisp_config_get(iface, "mode", modev, sizeof(modev)) != 0 || !modev[0]) {
            int mode = crisp_netcfg_get_mode();
            crisp_config_set(iface, "mode",
                mode == CRISP_NETMODE_BLUESCSI_INI ? "bluescsi_ini" : "dhcp_wifi");
            method[0] = '\0';
            if (crisp_config_get(iface, "method", method, sizeof(method)) != 0 ||
                strcmp(method, "static") != 0)
                crisp_config_set(iface, "method", "dhcp");
        }
    }
    if (crisp_config_get(wifi, "ssid", tmp, sizeof(tmp)) != 0) {
        crisp_config_write(wifi,
            "# BlueSCSI Wi-Fi (ignored in Snow)\n"
            "ssid=\n"
            "key=\n"
            "auto=join\n");
    }
}

static void print_status(void)
{
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    if (net_info(&inf) != 0 || !inf.present) {
        puts("net: no DaynaPORT adapter");
        return;
    }
    char ip[16], mask[16], gw[16], dns[16];
    net_format_ip(inf.ip, ip, sizeof(ip));
    net_format_ip(inf.netmask, mask, sizeof(mask));
    net_format_ip(inf.gateway, gw, sizeof(gw));
    net_format_ip(inf.dns, dns, sizeof(dns));
    printf("%s: SCSI ID %u  %s  %s\n", inf.name, inf.scsi_id,
           inf.up ? "UP" : "DOWN", inf.wifi ? "Wi-Fi" : "Ethernet");
    printf("  MAC %02x:%02x:%02x:%02x:%02x:%02x\n",
           inf.mac[0], inf.mac[1], inf.mac[2], inf.mac[3], inf.mac[4], inf.mac[5]);
    printf("  inet %s  netmask %s\n", ip, mask);
    printf("  gateway %s  dns %s  dhcp %s\n", gw, dns, inf.dhcp ? "bound" : "no");
}

static int wifi_auto_join(int force_join)
{
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    if (!inf.wifi)
        return 0;
    char wifi[512], ssid[64], key[64], autov[16];
    crisp_config_path("network/wifi", wifi, sizeof(wifi));
    if (crisp_config_get(wifi, "auto", autov, sizeof(autov)) == 0 &&
        strcmp(autov, "join") != 0)
        return 0;
    if (crisp_config_get(wifi, "ssid", ssid, sizeof(ssid)) != 0 || !ssid[0])
        return 0;
    crisp_config_get(wifi, "key", key, sizeof(key));
    /* If BlueSCSI is already associated, don't disrupt it. */
    sys_wifi_ap_t w;
    memset(&w, 0, sizeof(w));
    if (!force_join && net_wifi_info(&w) == 0 && crisp_netcfg_wifi_associated(&w)) {
        printf("net: already associated '%s' (rssi %d)\n", w.ssid, w.rssi);
        return 0;
    }
    printf("net: joining Wi-Fi '%s'...\n", ssid);
    uint8_t ch = 0;
    for (int attempt = 1; attempt <= 3; attempt++) {
        if (attempt > 1) {
            printf("net: retry %d/3...\n", attempt);
            sys_wifi_ap_t aps[10];
            memset(aps, 0, sizeof(aps));
            int n = net_wifi_scan(aps, 10);
            for (int i = 0; i < n; i++) {
                if (strcmp(aps[i].ssid, ssid) == 0) {
                    ch = aps[i].channel;
                    break;
                }
            }
        }
        if (net_wifi_join_ch(ssid, key, ch) != 0) {
            puts("net: Wi-Fi join failed");
            return -1;
        }
        /* Wait 6s undisturbed, then check at 6s and 10s */
        sleep_ticks(360);
        for (int step = 0; step < 2; step++) {
            if (step > 0)
                sleep_ticks(240);
            memset(&w, 0, sizeof(w));
            if (net_wifi_info(&w) == 0 && crisp_netcfg_wifi_associated(&w)) {
                printf("net: associated '%s' (rssi %d)\n", w.ssid, w.rssi);
                sleep_ticks(30);
                return 0;
            }
        }
    }
    puts("net: Wi-Fi association timed out");
    return -1;
}

static int net_up(int auto_only)
{
    ensure_defaults();
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    if (net_info(&inf) != 0 || !inf.present) {
        if (!auto_only)
            puts("net: no DaynaPORT adapter");
        return auto_only ? 0 : 1;
    }

    char iface[512], method[16], autov[16];
    char address[32], netmask[32], gateway[32], dns[32];
    int bluescsi_mode;
    crisp_config_path("network/interfaces", iface, sizeof(iface));
    autov[0] = '\0';
    crisp_config_get(iface, "auto", autov, sizeof(autov));
    if (auto_only && autov[0] && strcmp(autov, "up") != 0)
        return 0;

    crisp_netcfg_wifi_ready();
    bluescsi_mode = (crisp_netcfg_get_mode() == CRISP_NETMODE_BLUESCSI_INI);
    method[0] = '\0';
    crisp_config_get(iface, "method", method, sizeof(method));

    int passes = auto_only ? 2 : 1;
    for (int pass = 0; pass < passes; pass++) {
        int force_join = (pass > 0);
        if (force_join) {
            puts("net: retrying connection after disconnect...");
            sys_netif_cfg_t down;
            memset(&down, 0, sizeof(down));
            down.up = 0;
            net_cfg(&down);
        }

        if (!bluescsi_mode) {
            if (wifi_auto_join(force_join) != 0) {
                if (force_join)
                    return auto_only ? 0 : 1;
                continue;
            }
        } else {
            /* bluescsi.ini mode: BlueSCSI normally associates on power-on. If
             * its join has not finished (or failed), fall back to Crisp's saved
             * credentials instead of starting DHCP on a dead link. */
            sys_netif_info_t inf2;
            sys_wifi_ap_t w;
            memset(&inf2, 0, sizeof(inf2));
            net_info(&inf2);
            if (inf2.wifi) {
                memset(&w, 0, sizeof(w));
                if (force_join ||
                    !(net_wifi_info(&w) == 0 && crisp_netcfg_wifi_associated(&w))) {
                    if (wifi_auto_join(force_join) != 0 && force_join)
                        return auto_only ? 0 : 1;
                }
            }
        }

        if (!method[0] || strcmp(method, "dhcp") == 0) {
            puts("net: DHCP...");
            if (net_dhcp_start() == 0 && net_dhcp_wait(600) == 0) {
                print_status();
                return 0;
            }
            {
                sys_netif_cfg_t down;
                memset(&down, 0, sizeof(down));
                down.up = 0;
                net_cfg(&down);
            }
            puts("net: DHCP timeout (interface brought down)");
            if (!force_join)
                continue;
            return auto_only ? 0 : 1;
        }

        sys_netif_cfg_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.up = 1;
        cfg.use_dhcp = 0;
        crisp_config_get(iface, "address", address, sizeof(address));
        crisp_config_get(iface, "netmask", netmask, sizeof(netmask));
        crisp_config_get(iface, "gateway", gateway, sizeof(gateway));
        crisp_config_get(iface, "dns", dns, sizeof(dns));
        net_parse_ip(address, &cfg.ip);
        net_parse_ip(netmask[0] ? netmask : "255.255.255.0", &cfg.netmask);
        net_parse_ip(gateway, &cfg.gateway);
        net_parse_ip(dns[0] ? dns : gateway, &cfg.dns);
        if (net_cfg(&cfg) != 0) {
            puts("net: static config failed");
            return 1;
        }
        print_status();
        return 0;
    }
    return auto_only ? 0 : 1;
}

static int net_down(void)
{
    sys_netif_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.up = 0;
    return net_cfg(&cfg) == 0 ? 0 : 1;
}

static int wifi_scan(void)
{
    sys_wifi_ap_t aps[10];
    memset(aps, 0, sizeof(aps));
    int n = net_wifi_scan(aps, 10);
    if (n < 0) {
        puts("net: Wi-Fi scan not available (Snow has no radio)");
        return 1;
    }
    if (n == 0) {
        puts("net: no Wi-Fi networks found");
        return 0;
    }
    for (int i = 0; i < n; i++)
        printf("  %-32s  ch %-2u  rssi %d%s\n",
               aps[i].ssid, aps[i].channel, aps[i].rssi,
               (aps[i].flags & 1) ? "  WPA" : "");
    return 0;
}

static int wifi_join_cmd(int argc, char **argv)
{
    if (argc < 4) {
        puts("usage: net wifi join <ssid> [key]");
        return 1;
    }
    ensure_defaults();
    const char *ssid = argv[3];
    const char *key = (argc >= 5) ? argv[4] : "";
    char wifi[512], body[192];
    crisp_config_path("network/wifi", wifi, sizeof(wifi));
    snprintf(body, sizeof(body),
             "# BlueSCSI Wi-Fi\nssid=%s\nkey=%s\nauto=join\n", ssid, key);
    crisp_config_write(wifi, body);
    if (net_wifi_join(ssid, key) != 0) {
        puts("net: join failed");
        return 1;
    }
    printf("net: joined '%s' (saved in ~/.config/network/wifi)\n", ssid);
    return 0;
}

static const char *ev_name(uint8_t k)
{
    switch (k) {
    case NET_EV_SCSI_RESET:       return "SCSI_RESET";
    case NET_EV_SCSI_TIMEOUT:     return "SCSI_TIMEOUT";
    case NET_EV_SCSI_SEL_FAIL:    return "SCSI_SEL_FAIL";
    case NET_EV_DP_RX_DROP:       return "DP_RX_DROP";
    case NET_EV_DP_TRUNC:         return "DP_TRUNC";
    case NET_EV_DP_TX_ERR:        return "DP_TX_ERR";
    case NET_EV_LWIP_PBUF_FAIL:   return "LWIP_PBUF_FAIL";
    case NET_EV_TCP_BACKPRESSURE: return "TCP_BACKPRESSURE";
    case NET_EV_TCP_ERR:          return "TCP_ERR";
    case NET_EV_SOCK_TIMEOUT:     return "SOCK_TIMEOUT";
    default:                      return "EVENT";
    }
}

static int print_stats(int reset)
{
    sys_netstats_t s;
    memset(&s, 0, sizeof(s));
    if (net_stats(&s, reset) != 0) {
        puts("net: SYS_NETSTATS failed");
        return 1;
    }
    printf("SCSI : xfer=%u in=%uB out=%uB sel_fail=%u to=%u rst=%u max=%ut\n",
           s.scsi_xfer_calls, s.scsi_bytes_in, s.scsi_bytes_out,
           s.scsi_select_fails, s.scsi_phase_timeouts, s.scsi_bus_resets,
           s.scsi_xfer_ticks_max);
    printf("DP   : rd6=%u (empty=%u multi=%u) rx=%u(%uB) qdrop=%u bad=%u\n",
           s.dp_read6_calls, s.dp_read6_empty, s.dp_read6_multi,
           s.dp_rx_frames, s.dp_rx_bytes, s.dp_rx_queue_drops, s.dp_rx_malformed);
    printf("       tx=%u(%uB) tx_err=%u last_st=0x%x\n",
           s.dp_tx_frames, s.dp_tx_bytes, s.dp_tx_errors, s.dp_last_scsi_status);
    printf("lwIP : link=%u/%u/%u ip=%u/%u/%u udp=%u/%u/%u tcp=%u/%u/%u\n",
           s.lwip_link_xmit, s.lwip_link_recv, s.lwip_link_drop,
           s.lwip_ip_xmit, s.lwip_ip_recv, s.lwip_ip_drop,
           s.lwip_udp_xmit, s.lwip_udp_recv, s.lwip_udp_drop,
           s.lwip_tcp_xmit, s.lwip_tcp_recv, s.lwip_tcp_drop);
    printf("Mem  : polls=%u pbuf_fail=%u heap=%u/%u(err=%u) pbuf=%u/%u(err=%u)\n",
           s.net_poll_calls, s.net_pbuf_alloc_fails,
           s.lwip_mem_used, s.lwip_mem_max, s.lwip_mem_err,
           s.lwip_pbuf_used, s.lwip_pbuf_max, s.lwip_pbuf_err);
    if (s.event_count) {
        printf("Events (total %u, last %u):\n", s.event_total, s.event_count);
        uint32_t start = s.event_count > 8 ? s.event_count - 8 : 0;
        for (uint32_t i = start; i < s.event_count; i++) {
            printf("  t=%u %s code=%u val=%u\n",
                   s.events[i].tick, ev_name(s.events[i].kind),
                   s.events[i].code, s.events[i].val);
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        print_status();
        return 0;
    }
    if (strcmp(argv[1], "status") == 0) {
        print_status();
        return 0;
    }
    if (strcmp(argv[1], "stats") == 0) {
        int reset = (argc >= 3 && strcmp(argv[2], "--reset") == 0);
        return print_stats(reset);
    }
    if (strcmp(argv[1], "up") == 0) {
        int auto_only = (argc >= 3 && strcmp(argv[2], "--auto") == 0);
        return net_up(auto_only);
    }
    if (strcmp(argv[1], "down") == 0)
        return net_down();
    if (strcmp(argv[1], "dhcp") == 0)
        return net_up(0);
    if (strcmp(argv[1], "wifi") == 0) {
        if (argc >= 3 && strcmp(argv[2], "scan") == 0)
            return wifi_scan();
        if (argc >= 3 && strcmp(argv[2], "join") == 0)
            return wifi_join_cmd(argc, argv);
        sys_wifi_ap_t info;
        memset(&info, 0, sizeof(info));
        if (net_wifi_info(&info) != 0) {
            puts("net: Wi-Fi info not available");
            return 1;
        }
        printf("ssid %s  rssi %d\n", info.ssid, info.rssi);
        return 0;
    }
    puts("usage: net [status|stats|up|down|dhcp|wifi scan|wifi join <ssid> [key]]");
    return 1;
}
