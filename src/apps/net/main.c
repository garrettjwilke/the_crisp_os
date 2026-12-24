/*
 * /bin/net — bring the DaynaPORT interface up, DHCP, and BlueSCSI Wi-Fi
 */
#include <crisp_user.h>
#include <crisp_tty.h>

static void cfg_paths(char *iface, char *wifi, size_t cap)
{
    crisp_config_path("network/interfaces", iface, cap);
    crisp_config_path("network/wifi", wifi, cap);
}

static void ensure_defaults(void)
{
    char iface[128], wifi[128], dir[128];
    cfg_paths(iface, wifi, sizeof(iface));
    crisp_config_path("network", dir, sizeof(dir));
    crisp_config_mkdirs(dir);

    char tmp[16];
    if (crisp_config_get(iface, "iface", tmp, sizeof(tmp)) != 0) {
        crisp_config_write(iface,
            "# the crisp network interface config\n"
            "iface=dp0\n"
            "method=dhcp\n"
            "address=10.0.0.2\n"
            "netmask=255.0.0.0\n"
            "gateway=10.0.0.1\n"
            "dns=10.0.0.1\n"
            "auto=up\n");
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

static int wifi_auto_join(void)
{
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    if (!inf.wifi)
        return 0;
    char wifi[128], ssid[64], key[64], autov[16];
    crisp_config_path("network/wifi", wifi, sizeof(wifi));
    if (crisp_config_get(wifi, "auto", autov, sizeof(autov)) == 0 &&
        strcmp(autov, "join") != 0)
        return 0;
    if (crisp_config_get(wifi, "ssid", ssid, sizeof(ssid)) != 0 || !ssid[0])
        return 0;
    crisp_config_get(wifi, "key", key, sizeof(key));
    printf("net: joining Wi-Fi '%s'...\n", ssid);
    if (net_wifi_join(ssid, key) != 0) {
        puts("net: Wi-Fi join failed");
        return -1;
    }
    sleep_ticks(120);
    return 0;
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

    char iface[128], method[16], autov[16];
    char address[32], netmask[32], gateway[32], dns[32];
    crisp_config_path("network/interfaces", iface, sizeof(iface));
    crisp_config_get(iface, "auto", autov, sizeof(autov));
    if (auto_only && autov[0] && strcmp(autov, "up") != 0)
        return 0;

    wifi_auto_join();

    crisp_config_get(iface, "method", method, sizeof(method));
    if (!method[0] || strcmp(method, "dhcp") == 0) {
        puts("net: DHCP...");
        if (net_dhcp_start() != 0) {
            puts("net: DHCP start failed");
            return 1;
        }
        if (net_dhcp_wait(300) != 0) {
            puts("net: DHCP timeout");
            return 1;
        }
        print_status();
        return 0;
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
    char wifi[128], body[192];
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
    puts("usage: net [status|up|down|dhcp|wifi scan|wifi join <ssid> [key]]");
    return 1;
}
