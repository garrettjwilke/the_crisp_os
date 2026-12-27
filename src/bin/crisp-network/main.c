/*
 * /bin/crisp-network — interactive DaynaPORT / Wi-Fi configuration
 *
 * Uses the shared TUI so menus match the rest of the CLI. Saved networks
 * live in ~/.config/network/networks; the active join is also written to
 * ~/.config/network/wifi so `net up --auto` keeps working.
 */
#include <crisp_user.h>

#define NET_MAX 8

typedef struct {
    char ssid[64];
    char key[64];
} saved_net_t;

static saved_net_t g_nets[NET_MAX];
static int g_nnets;
static int g_active;
static int g_auto_join;

static void path_join(char *out, size_t cap, const char *rel)
{
    crisp_config_path(rel, out, cap);
}

static void ensure_dirs(void)
{
    char dir[512];
    path_join(dir, sizeof(dir), "network");
    crisp_config_mkdirs(dir);
}

static void write_active_wifi(const char *ssid, const char *key)
{
    char path[512], body[192];
    path_join(path, sizeof(path), "network/wifi");
    snprintf(body, sizeof(body),
             "# BlueSCSI Wi-Fi (active network)\nssid=%s\nkey=%s\nauto=%s\n",
             ssid ? ssid : "", key ? key : "",
             g_auto_join ? "join" : "off");
    crisp_config_write(path, body);
}

static void save_networks(void)
{
    char path[512];
    path_join(path, sizeof(path), "network/networks");
    FILE *fp = fopen(path, "w");
    if (!fp)
        return;
    fprintf(fp, "# saved Wi-Fi networks\ncount=%d\nactive=%d\nauto=%s\n",
            g_nnets, g_active, g_auto_join ? "join" : "off");
    for (int i = 0; i < g_nnets; i++) {
        fprintf(fp, "ssid%d=%s\n", i, g_nets[i].ssid);
        fprintf(fp, "key%d=%s\n", i, g_nets[i].key);
    }
    fclose(fp);
    if (g_active >= 0 && g_active < g_nnets)
        write_active_wifi(g_nets[g_active].ssid, g_nets[g_active].key);
    else
        write_active_wifi("", "");
}

static int find_ssid(const char *ssid)
{
    for (int i = 0; i < g_nnets; i++) {
        if (strcmp(g_nets[i].ssid, ssid) == 0)
            return i;
    }
    return -1;
}

static void import_legacy_wifi(void)
{
    char path[512], ssid[64], key[64], autov[16];
    path_join(path, sizeof(path), "network/wifi");
    if (crisp_config_get(path, "ssid", ssid, sizeof(ssid)) != 0 || !ssid[0])
        return;
    crisp_config_get(path, "key", key, sizeof(key));
    if (crisp_config_get(path, "auto", autov, sizeof(autov)) == 0)
        g_auto_join = (strcmp(autov, "join") == 0);
    if (find_ssid(ssid) < 0 && g_nnets < NET_MAX) {
        strncpy(g_nets[g_nnets].ssid, ssid, sizeof(g_nets[0].ssid) - 1);
        strncpy(g_nets[g_nnets].key, key, sizeof(g_nets[0].key) - 1);
        g_active = g_nnets;
        g_nnets++;
    }
}

static void load_networks(void)
{
    char path[512], tmp[16];
    memset(g_nets, 0, sizeof(g_nets));
    g_nnets = 0;
    g_active = -1;
    g_auto_join = 1;
    path_join(path, sizeof(path), "network/networks");
    if (crisp_config_get(path, "count", tmp, sizeof(tmp)) == 0) {
        int n = atoi(tmp);
        if (n > NET_MAX)
            n = NET_MAX;
        for (int i = 0; i < n; i++) {
            char ks[12], kk[12];
            snprintf(ks, sizeof(ks), "ssid%d", i);
            snprintf(kk, sizeof(kk), "key%d", i);
            if (crisp_config_get(path, ks, g_nets[g_nnets].ssid,
                                 sizeof(g_nets[0].ssid)) == 0 &&
                g_nets[g_nnets].ssid[0]) {
                crisp_config_get(path, kk, g_nets[g_nnets].key,
                                 sizeof(g_nets[0].key));
                g_nnets++;
            }
        }
        if (crisp_config_get(path, "active", tmp, sizeof(tmp)) == 0)
            g_active = atoi(tmp);
        if (crisp_config_get(path, "auto", tmp, sizeof(tmp)) == 0)
            g_auto_join = (strcmp(tmp, "join") == 0);
    }
    import_legacy_wifi();
    if (g_active < 0 || g_active >= g_nnets)
        g_active = g_nnets ? 0 : -1;
}

static int iface_connected(sys_netif_info_t *inf)
{
    memset(inf, 0, sizeof(*inf));
    net_info(inf);
    return inf->present && inf->ip != 0;
}

static void status_line(char *out, size_t cap)
{
    sys_netif_info_t inf;
    sys_wifi_ap_t w;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    if (!inf.present) {
        snprintf(out, cap, "no DaynaPORT adapter");
        return;
    }
    char ip[16];
    net_format_ip(inf.ip, ip, sizeof(ip));
    if (inf.wifi) {
        memset(&w, 0, sizeof(w));
        if (net_wifi_info(&w) == 0 && w.ssid[0])
            snprintf(out, cap, "Wi-Fi %s  %s", w.ssid, inf.ip ? ip : "no IP");
        else
            snprintf(out, cap, "Wi-Fi idle  %s", inf.ip ? ip : "disconnected");
    } else {
        snprintf(out, cap, "Ethernet  %s", inf.ip ? ip : "disconnected");
    }
}

static int bring_up(void)
{
    char iface[128], method[16];
    char address[32], netmask[32], gateway[32], dns[32];
    path_join(iface, sizeof(iface), "network/interfaces");
    method[0] = '\0';
    crisp_config_get(iface, "method", method, sizeof(method));
    if (!method[0] || strcmp(method, "dhcp") == 0) {
        if (net_dhcp_start() != 0 || net_dhcp_wait(300) != 0)
            return -1;
        return 0;
    }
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
    return net_cfg(&cfg);
}

static int connect_saved(int idx)
{
    if (idx < 0 || idx >= g_nnets)
        return -1;
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    if (inf.wifi) {
        tui_busy("Wi-Fi", "Joining network...");
        if (net_wifi_join(g_nets[idx].ssid, g_nets[idx].key) != 0) {
            tui_message("Wi-Fi", "Join failed");
            return -1;
        }
        sleep_ticks(120);
    }
    g_active = idx;
    save_networks();
    if (bring_up() != 0) {
        tui_message("Network", "Joined, but IP bring-up failed");
        return -1;
    }
    tui_message("Network", "Connected");
    return 0;
}

static void add_or_update(const char *ssid, const char *key)
{
    int i = find_ssid(ssid);
    if (i < 0) {
        if (g_nnets >= NET_MAX) {
            tui_message("Saved networks", "Saved list is full");
            return;
        }
        i = g_nnets++;
    }
    memset(&g_nets[i], 0, sizeof(g_nets[i]));
    strncpy(g_nets[i].ssid, ssid, sizeof(g_nets[i].ssid) - 1);
    if (key)
        strncpy(g_nets[i].key, key, sizeof(g_nets[i].key) - 1);
    g_active = i;
    save_networks();
}

static void menu_scan(void)
{
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    if (!inf.present) {
        tui_message("Scan", "No DaynaPORT adapter");
        return;
    }
    if (!inf.wifi) {
        tui_message("Scan", "No Wi-Fi radio (Snow Ethernet)");
        return;
    }

    tui_busy("Scan", "Scanning for Wi-Fi networks...");
    sys_wifi_ap_t aps[10];
    memset(aps, 0, sizeof(aps));
    int n = net_wifi_scan(aps, 10);
    if (n < 0) {
        tui_message("Scan", "Scan failed");
        return;
    }
    if (n == 0) {
        tui_message("Scan", "No networks found");
        return;
    }

    tui_item_t items[10];
    for (int i = 0; i < n; i++) {
        char detail[48];
        snprintf(detail, sizeof(detail), "ch %u  rssi %d%s",
                 aps[i].channel, aps[i].rssi,
                 (aps[i].flags & 1) ? "  WPA" : "");
        tui_item_set(&items[i], aps[i].ssid, detail, 1);
    }
    int sel = tui_menu("Scan results", "Select a network", items, n, 0);
    if (sel < 0)
        return;

    char key[64];
    key[0] = '\0';
    int saved = find_ssid(aps[sel].ssid);
    if (saved >= 0)
        strncpy(key, g_nets[saved].key, sizeof(key) - 1);
    if (aps[sel].flags & 1) {
        if (tui_input("Wi-Fi password", aps[sel].ssid, key, (int)sizeof(key), 1) < 0)
            return;
    }
    add_or_update(aps[sel].ssid, key);
    connect_saved(g_active);
}

static void menu_saved(void)
{
    for (;;) {
        tui_item_t items[NET_MAX + 2];
        int n = 0;
        for (int i = 0; i < g_nnets; i++) {
            char detail[48];
            snprintf(detail, sizeof(detail), "%s%s",
                     i == g_active ? "active" : "",
                     g_nets[i].key[0] ? "  key saved" : "");
            tui_item_set(&items[n++], g_nets[i].ssid, detail, 1);
        }
        tui_item_set(&items[n++], "Add network", "enter SSID and key", 1);
        tui_item_set(&items[n++], "Back", NULL, 1);
        int sel = tui_menu("Saved networks", "Enter connect   d delete", items, n,
                           g_active >= 0 ? g_active : 0);
        if (sel < 0 || sel == n - 1)
            return;
        if (sel == n - 2) {
            char ssid[64], key[64];
            ssid[0] = key[0] = '\0';
            if (tui_input("Add network", "SSID", ssid, (int)sizeof(ssid), 0) < 0 || !ssid[0])
                continue;
            tui_input("Add network", "Password (optional)", key, (int)sizeof(key), 1);
            add_or_update(ssid, key);
            continue;
        }
        tui_item_t act[3];
        tui_item_set(&act[0], "Connect", g_nets[sel].ssid, 1);
        tui_item_set(&act[1], "Delete", NULL, 1);
        tui_item_set(&act[2], "Back", NULL, 1);
        int a = tui_menu(g_nets[sel].ssid, "Saved network", act, 3, 0);
        if (a == 0) {
            connect_saved(sel);
        } else if (a == 1) {
            if (tui_confirm("Delete", "Remove this saved network?")) {
                for (int i = sel; i + 1 < g_nnets; i++)
                    g_nets[i] = g_nets[i + 1];
                g_nnets--;
                if (g_active == sel)
                    g_active = g_nnets ? 0 : -1;
                else if (g_active > sel)
                    g_active--;
                save_networks();
            }
        }
    }
}

static void write_iface_kv(const char *method, const char *address,
                           const char *netmask, const char *gateway,
                           const char *dns, int auto_up)
{
    char path[512], body[256];
    path_join(path, sizeof(path), "network/interfaces");
    snprintf(body, sizeof(body),
             "# the crisp network interface config\n"
             "iface=dp0\n"
             "method=%s\n"
             "address=%s\n"
             "netmask=%s\n"
             "gateway=%s\n"
             "dns=%s\n"
             "auto=%s\n",
             method, address, netmask, gateway, dns, auto_up ? "up" : "off");
    crisp_config_write(path, body);
}

static void menu_iface(void)
{
    char path[512];
    char method[16], address[32], netmask[32], gateway[32], dns[32], autov[16];
    path_join(path, sizeof(path), "network/interfaces");
    strcpy(method, "dhcp");
    strcpy(address, "10.0.0.2");
    strcpy(netmask, "255.0.0.0");
    strcpy(gateway, "10.0.0.1");
    strcpy(dns, "10.0.0.1");
    int auto_up = 1;
    crisp_config_get(path, "method", method, sizeof(method));
    crisp_config_get(path, "address", address, sizeof(address));
    crisp_config_get(path, "netmask", netmask, sizeof(netmask));
    crisp_config_get(path, "gateway", gateway, sizeof(gateway));
    crisp_config_get(path, "dns", dns, sizeof(dns));
    if (crisp_config_get(path, "auto", autov, sizeof(autov)) == 0)
        auto_up = (strcmp(autov, "up") == 0);

    int sel = 0;
    for (;;) {
        tui_item_t items[8];
        tui_item_set(&items[0], "Method", method, 1);
        tui_item_set(&items[1], "Address", address, 1);
        tui_item_set(&items[2], "Netmask", netmask, 1);
        tui_item_set(&items[3], "Gateway", gateway, 1);
        tui_item_set(&items[4], "DNS", dns, 1);
        tui_item_set(&items[5], "Auto bring-up", auto_up ? "on" : "off", 1);
        tui_item_set(&items[6], "Save and apply", NULL, 1);
        tui_item_set(&items[7], "Back", NULL, 1);
        sel = tui_menu("Interface", "~/.config/network/interfaces", items, 8, sel);
        if (sel < 0 || sel == 7)
            return;
        if (sel == 0) {
            tui_item_t m[2];
            tui_item_set(&m[0], "dhcp", NULL, 1);
            tui_item_set(&m[1], "static", NULL, 1);
            int c = tui_menu("Address method", NULL, m, 2,
                             strcmp(method, "static") == 0 ? 1 : 0);
            if (c == 0) strcpy(method, "dhcp");
            if (c == 1) strcpy(method, "static");
        } else if (sel == 1) {
            tui_input("Static address", "IPv4", address, (int)sizeof(address), 0);
        } else if (sel == 2) {
            tui_input("Netmask", "IPv4", netmask, (int)sizeof(netmask), 0);
        } else if (sel == 3) {
            tui_input("Gateway", "IPv4", gateway, (int)sizeof(gateway), 0);
        } else if (sel == 4) {
            tui_input("DNS", "IPv4", dns, (int)sizeof(dns), 0);
        } else if (sel == 5) {
            tui_checkbox("Login", "Bring network up automatically", &auto_up);
        } else if (sel == 6) {
            write_iface_kv(method, address, netmask, gateway, dns, auto_up);
            if (bring_up() == 0)
                tui_message("Interface", "Saved and applied");
            else
                tui_message("Interface", "Saved, apply failed");
        }
    }
}

static void menu_status(void)
{
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    char msg[96];
    if (!inf.present) {
        tui_message("Status", "No DaynaPORT adapter");
        return;
    }
    char ip[16], gw[16];
    net_format_ip(inf.ip, ip, sizeof(ip));
    net_format_ip(inf.gateway, gw, sizeof(gw));
    snprintf(msg, sizeof(msg), "%s  inet %s  gw %s",
             inf.wifi ? "Wi-Fi" : "Ethernet", ip, gw);
    tui_message("Status", msg);
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    ensure_dirs();
    load_networks();
    tui_init();

    for (;;) {
        sys_netif_info_t inf;
        int connected = iface_connected(&inf);
        char sub[64];
        status_line(sub, sizeof(sub));

        tui_item_t items[8];
        int n = 0;
        int scan_at = -1;
        tui_item_set(&items[n++], "Status", sub, 1);
        if (!connected && inf.wifi) {
            scan_at = n;
            tui_item_set(&items[n++], "Scan Wi-Fi", "find and join a network", inf.wifi);
        }
        tui_item_set(&items[n++], "Saved networks", NULL, 1);
        if (connected || !inf.wifi)
            tui_item_set(&items[n++], "Scan Wi-Fi", inf.wifi ? NULL : "no radio", inf.wifi);
        tui_item_set(&items[n++], "Connect / bring up", NULL, inf.present);
        tui_item_set(&items[n++], "Disconnect", NULL, inf.present && inf.up);
        tui_item_set(&items[n++], "Interface settings", NULL, 1);
        tui_item_set(&items[n++], "Quit", NULL, 1);

        int sel = tui_menu("crisp-network", sub, items, n, scan_at >= 0 ? scan_at : 0);
        if (sel < 0 || strcmp(items[sel].label, "Quit") == 0)
            break;
        if (strcmp(items[sel].label, "Status") == 0)
            menu_status();
        else if (strcmp(items[sel].label, "Scan Wi-Fi") == 0)
            menu_scan();
        else if (strcmp(items[sel].label, "Saved networks") == 0)
            menu_saved();
        else if (strcmp(items[sel].label, "Connect / bring up") == 0) {
            if (g_active >= 0 && inf.wifi)
                connect_saved(g_active);
            else if (bring_up() == 0)
                tui_message("Network", "Interface is up");
            else
                tui_message("Network", "Bring-up failed");
        } else if (strcmp(items[sel].label, "Disconnect") == 0) {
            sys_netif_cfg_t cfg;
            memset(&cfg, 0, sizeof(cfg));
            net_cfg(&cfg);
            tui_message("Network", "Disconnected");
        } else if (strcmp(items[sel].label, "Interface settings") == 0)
            menu_iface();
    }

    tui_shutdown();
    return 0;
}
