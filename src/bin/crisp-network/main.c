/*
 * /bin/crisp-network — lightweight DaynaPORT / Wi-Fi configuration
 *
 * Clean, borderless terminal UI designed to work smoothly in both small GUI
 * terminal windows and fullscreen TTY. Saved networks live in
 * ~/.config/network/networks; the active join is written to
 * ~/.config/network/wifi and boot auto-connect is stored in
 * ~/.config/network/interfaces (auto=up / auto=off).
 */
#include <crisp_user.h>
#include <sys/ioctl.h>

#define NET_MAX 8

typedef struct {
    char ssid[64];
    char key[64];
} saved_net_t;

typedef struct {
    const char *label;
    const char *detail;
    int         enabled;
} menu_opt_t;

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

static int get_boot_auto(void)
{
    static char path[512];
    char autov[16];
    path_join(path, sizeof(path), "network/interfaces");
    autov[0] = '\0';
    if (crisp_config_get(path, "auto", autov, sizeof(autov)) == 0 && autov[0])
        return strcmp(autov, "up") == 0;
    return 1;
}

static void set_boot_auto(int on)
{
    static char ipath[512], wpath[512];
    char tmp[16];
    path_join(ipath, sizeof(ipath), "network/interfaces");
    path_join(wpath, sizeof(wpath), "network/wifi");
    crisp_config_set(ipath, "auto", on ? "up" : "off");
    if (crisp_config_get(wpath, "ssid", tmp, sizeof(tmp)) == 0)
        crisp_config_set(wpath, "auto", on ? "join" : "off");
    g_auto_join = on ? 1 : 0;
}

static void write_active_wifi(const char *ssid, const char *key)
{
    static char path[512], body[192];
    path_join(path, sizeof(path), "network/wifi");
    snprintf(body, sizeof(body),
             "# BlueSCSI Wi-Fi (active network)\nssid=%s\nkey=%s\nauto=%s\n",
             ssid ? ssid : "", key ? key : "",
             g_auto_join ? "join" : "off");
    crisp_config_write(path, body);
}

static void save_networks(void)
{
    static char path[512];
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
    g_auto_join = get_boot_auto();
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
    }
    import_legacy_wifi();
    if (g_active < 0 || g_active >= g_nnets)
        g_active = g_nnets ? 0 : -1;
}

/* ---- Clean, borderless lightweight terminal UI ---- */

static int term_cols(void)
{
    struct winsize ws;
    memset(&ws, 0, sizeof(ws));
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col >= 24)
        return (int)ws.ws_col;
    return 64;
}

static void ui_cls(void)
{
    fputs("\x1b[0m\x1b[2J\x1b[H", stdout);
}

static void ui_rule(void)
{
    int w = term_cols() - 2;
    if (w > 56) w = 56;
    if (w < 20) w = 20;
    while (w-- > 0)
        putchar('-');
    putchar('\n');
}

static void ui_banner(const char *title, const char *sub)
{
    ui_cls();
    if (sub && sub[0])
        printf("%s  |  %s\n", title, sub);
    else
        printf("%s\n", title);
    ui_rule();
    fflush(stdout);
}

static void ui_status_line(const char *msg)
{
    printf("\r  %s\x1b[K", msg ? msg : "");
    fflush(stdout);
}

static void ui_wait_key(const char *hint)
{
    printf("\n%s", hint ? hint : "Press any key...");
    fflush(stdout);
    tui_getkey();
}

static void ui_notice(const char *title, const char *msg)
{
    ui_banner(title, NULL);
    printf("  %s\n", msg ? msg : "");
    ui_wait_key("Press any key...");
}

static int ui_yesno(const char *title, const char *prompt)
{
    ui_banner(title, NULL);
    printf("  %s [y/N]: ", prompt ? prompt : "Confirm?");
    fflush(stdout);
    for (;;) {
        int k = tui_getkey();
        if (k == 'y' || k == 'Y')
            return 1;
        if (k == 'n' || k == 'N' || k == TUI_KEY_ESC || k == TUI_KEY_ENTER || k == 'q')
            return 0;
    }
}

static void opt_set(menu_opt_t *o, const char *label, const char *detail, int en)
{
    o->label = label;
    o->detail = detail;
    o->enabled = en;
}

static int simple_menu(const char *title, const char *sub,
                       const menu_opt_t *opts, int n, int sel)
{
    if (n <= 0)
        return -1;
    if (sel < 0 || sel >= n)
        sel = 0;
    for (int tries = 0; !opts[sel].enabled && tries < n; tries++)
        sel = (sel + 1) % n;

    for (;;) {
        ui_banner(title, sub);
        for (int i = 0; i < n; i++) {
            int active = (i == sel);
            if (active)
                fputs("\x1b[7m", stdout);
            printf("%s%d. %-20s", active ? "> " : "  ", i + 1,
                   opts[i].label ? opts[i].label : "");
            if (opts[i].detail && opts[i].detail[0])
                printf(" %s", opts[i].detail);
            if (!opts[i].enabled)
                fputs(" (n/a)", stdout);
            if (active)
                fputs("\x1b[0m", stdout);
            putchar('\n');
        }
        printf("\nUp/Down or 1-%d, Enter select, q back\n", n > 9 ? 9 : n);
        fflush(stdout);

        int k = tui_getkey();
        if (k == TUI_KEY_UP || k == 'k') {
            int tries = 0;
            do {
                sel = (sel + n - 1) % n;
            } while (!opts[sel].enabled && ++tries < n);
        } else if (k == TUI_KEY_DOWN || k == 'j') {
            int tries = 0;
            do {
                sel = (sel + 1) % n;
            } while (!opts[sel].enabled && ++tries < n);
        } else if (k == TUI_KEY_ENTER) {
            if (opts[sel].enabled)
                return sel;
        } else if (k >= '1' && k <= '9') {
            int idx = k - '1';
            if (idx < n && opts[idx].enabled)
                return idx;
        } else if (k == TUI_KEY_ESC || k == 'q' || k == 'Q') {
            return -1;
        }
    }
}

static int simple_input(const char *title, const char *prompt,
                        char *buf, int cap, int password)
{
    if (!buf || cap <= 1)
        return -1;
    int len = (int)strlen(buf);
    if (len >= cap)
        len = cap - 1;
    int hide = password ? 1 : 0;

    ui_banner(title, prompt);
    if (password)
        puts("Type password, Tab show/hide, Enter save, Esc cancel\n");
    else
        puts("Type value, Enter save, Esc cancel\n");

    fputs("\x1b[?25h", stdout);
    for (;;) {
        fputs("\r> ", stdout);
        for (int i = 0; i < len; i++)
            putchar(hide ? '*' : buf[i]);
        fputs("\x1b[K", stdout);
        fflush(stdout);

        int k = tui_getkey();
        if (k == TUI_KEY_ENTER) {
            buf[len] = '\0';
            fputs("\x1b[?25l", stdout);
            return len;
        }
        if (k == TUI_KEY_ESC) {
            fputs("\x1b[?25l", stdout);
            return -1;
        }
        if (k == '\t' && password) {
            hide = !hide;
            continue;
        }
        if (k == TUI_KEY_BACK) {
            if (len > 0)
                buf[--len] = '\0';
        } else if (k >= 32 && k < 127 && len + 1 < cap) {
            buf[len++] = (char)k;
            buf[len] = '\0';
        }
    }
}

/* ---- Network helpers & diagnostic log ---- */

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
        snprintf(out, cap, "no DaynaPORT");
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
        ui_status_line("Requesting IP via DHCP...");
        if (net_dhcp_start() != 0 || net_dhcp_wait(600) != 0) {
            sys_netif_cfg_t down;
            memset(&down, 0, sizeof(down));
            down.up = 0;
            net_cfg(&down);
            return -1;
        }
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

static uint16_t join_req_bsd16(const char *ssid, const char *key, uint8_t ch)
{
    uint8_t req[130];
    memset(req, 0, sizeof(req));
    if (ssid)
        strncpy((char *)req, ssid, 63);
    if (key)
        strncpy((char *)(req + 64), key, 63);
    req[128] = ch;
    uint16_t c = 0;
    for (int i = 0; i < 130; i++) {
        c = (uint16_t)((c >> 1) + ((c & 1) << 15));
        c = (uint16_t)(c + req[i]);
    }
    return c;
}

static void save_connect_log(const sys_netif_info_t *inf, const char *ssid,
                             size_t key_len, uint8_t ch, uint16_t bsd,
                             int attempts, int joined, int dhcp_ok)
{
    static char path[512];
    static sys_netstats_t s;
    const char *home = getenv("HOME");
    if (home && home[0])
        snprintf(path, sizeof(path), "%s/crisp-network.log", home);
    else
        snprintf(path, sizeof(path), "/tmp/crisp-network.log");
    FILE *fp = fopen(path, "w");
    if (!fp)
        return;
    memset(&s, 0, sizeof(s));
    net_stats(&s, 0);
    fprintf(fp, "=== crisp-network log ===\n");
    fprintf(fp, "adapter: present=%u scsi_id=%u wifi=%u mac=%02x:%02x:%02x:%02x:%02x:%02x\n",
            inf->present, inf->scsi_id, inf->wifi,
            inf->mac[0], inf->mac[1], inf->mac[2], inf->mac[3], inf->mac[4], inf->mac[5]);
    fprintf(fp, "target: ssid=\"%s\" key_len=%u ch=%u bsd16=%u\n",
            ssid ? ssid : "", (unsigned)key_len, (unsigned)ch, (unsigned)bsd);
    fprintf(fp, "result: attempts=%d joined=%d dhcp_ok=%d\n", attempts, joined, dhcp_ok);
    fprintf(fp, "scsi: xfer=%u in=%uB out=%uB sel_fail=%u to=%u rst=%u max=%ut\n",
            s.scsi_xfer_calls, s.scsi_bytes_in, s.scsi_bytes_out,
            s.scsi_select_fails, s.scsi_phase_timeouts, s.scsi_bus_resets,
            s.scsi_xfer_ticks_max);
    fprintf(fp, "dp: rd6=%u(empty=%u multi=%u) rx=%u(%uB) tx=%u(%uB) tx_err=%u last_st=0x%x\n",
            s.dp_read6_calls, s.dp_read6_empty, s.dp_read6_multi,
            s.dp_rx_frames, s.dp_rx_bytes, s.dp_tx_frames, s.dp_tx_bytes,
            s.dp_tx_errors, s.dp_last_scsi_status);
    fclose(fp);
}

/* Undisturbed 6s handshake window, then check at 6s and 10s */
static int wait_wifi_assoc(int attempt, int max_attempts)
{
    sys_wifi_ap_t w;
    char msg[64];

    for (int sec = 1; sec <= 6; sec++) {
        snprintf(msg, sizeof(msg), "Attempt %d/%d: joining... (%ds)",
                 attempt, max_attempts, sec);
        ui_status_line(msg);
        sleep_ticks(60);
    }

    for (int step = 0; step < 2; step++) {
        if (step > 0) {
            for (int s = 1; s <= 4; s++) {
                snprintf(msg, sizeof(msg), "Attempt %d/%d: checking... (%ds)",
                         attempt, max_attempts, 6 + s);
                ui_status_line(msg);
                sleep_ticks(60);
            }
        }
        memset(&w, 0, sizeof(w));
        if (net_wifi_info(&w) == 0 && w.ssid[0])
            return 0;
    }
    return -1;
}

static int connect_saved_ch(int idx, uint8_t init_ch)
{
    if (idx < 0 || idx >= g_nnets)
        return -1;
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);

    ui_banner("Connecting", g_nets[idx].ssid);

    uint8_t ch = init_ch;
    uint16_t bsd = 0;
    int attempts = 0;
    int joined = inf.wifi ? 0 : 1;

    if (inf.wifi) {
        enum { MAX_TRIES = 5 };
        for (int attempt = 1; attempt <= MAX_TRIES; attempt++) {
            attempts = attempt;
            if (attempt > 1) {
                ui_status_line("Scanning before retry...");
                static sys_wifi_ap_t raps[10];
                memset(raps, 0, sizeof(raps));
                int rn = net_wifi_scan(raps, 10);
                for (int i = 0; i < rn; i++) {
                    if (strcmp(raps[i].ssid, g_nets[idx].ssid) == 0) {
                        ch = raps[i].channel;
                        break;
                    }
                }
            }

            bsd = join_req_bsd16(g_nets[idx].ssid, g_nets[idx].key, ch);
            ui_status_line("Sending join command...");
            if (net_wifi_join_ch(g_nets[idx].ssid, g_nets[idx].key, ch) != 0) {
                save_connect_log(&inf, g_nets[idx].ssid, strlen(g_nets[idx].key),
                                 ch, bsd, attempts, 0, 0);
                printf("\n\n  Join command failed (log: ~/crisp-network.log)\n");
                ui_wait_key("Press any key...");
                return -1;
            }
            if (wait_wifi_assoc(attempt, MAX_TRIES) == 0) {
                joined = 1;
                break;
            }
        }

        if (!joined) {
            static sys_netstats_t s;
            memset(&s, 0, sizeof(s));
            net_stats(&s, 0);
            save_connect_log(&inf, g_nets[idx].ssid, strlen(g_nets[idx].key),
                             ch, bsd, attempts, 0, 0);
            printf("\n\n  Could not associate after %d attempts.\n", attempts);
            printf("  SCSI: xf=%u out=%uB to=%u rst=%u st=0x%x\n",
                   s.scsi_xfer_calls, s.scsi_bytes_out,
                   s.scsi_phase_timeouts, s.scsi_bus_resets,
                   s.dp_last_scsi_status);
            puts("  Check password (Tab reveals it) or router channel.");
            puts("  Log saved: ~/crisp-network.log");
            ui_wait_key("Press any key...");
            return -1;
        }
    }

    g_active = idx;
    save_networks();
    if (bring_up() != 0) {
        static sys_netstats_t s;
        memset(&s, 0, sizeof(s));
        net_stats(&s, 0);
        save_connect_log(&inf, g_nets[idx].ssid, strlen(g_nets[idx].key),
                         ch, bsd, attempts, 1, 0);
        printf("\n\n  DHCP failed (tx=%u/%u rx=%u to=%u rst=%u)\n",
               s.dp_tx_frames, s.dp_tx_errors, s.dp_rx_frames,
               s.scsi_phase_timeouts, s.scsi_bus_resets);
        ui_wait_key("Press any key...");
        return -1;
    }

    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    save_connect_log(&inf, g_nets[idx].ssid, strlen(g_nets[idx].key),
                     ch, bsd, attempts, 1, 1);
    char ip[16], gw[16];
    net_format_ip(inf.ip, ip, sizeof(ip));
    net_format_ip(inf.gateway, gw, sizeof(gw));
    printf("\n\n  Connected!  IP %s  GW %s\n", ip, gw);
    ui_wait_key("Press any key...");
    return 0;
}

static int connect_saved(int idx)
{
    return connect_saved_ch(idx, 0);
}

static void add_or_update(const char *ssid, const char *key)
{
    int i = find_ssid(ssid);
    if (i < 0) {
        if (g_nnets >= NET_MAX) {
            ui_notice("Saved networks", "Saved list is full");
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

static __attribute__((noinline)) void menu_scan(void)
{
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    if (!inf.present) {
        ui_notice("Scan", "No DaynaPORT adapter");
        return;
    }
    if (!inf.wifi) {
        ui_notice("Scan", "No Wi-Fi radio (Snow Ethernet)");
        return;
    }

    ui_banner("Scan Wi-Fi", NULL);
    ui_status_line("Scanning for Wi-Fi networks...");
    static sys_wifi_ap_t aps[10];
    memset(aps, 0, sizeof(aps));
    int n = net_wifi_scan(aps, 10);
    if (n < 0) {
        ui_notice("Scan", "Scan failed");
        return;
    }
    if (n == 0) {
        ui_notice("Scan", "No networks found");
        return;
    }

    static menu_opt_t opts[10];
    static char details[10][32];
    for (int i = 0; i < n; i++) {
        snprintf(details[i], sizeof(details[i]), "ch%-2u %ddBm%s",
                 aps[i].channel, (int)aps[i].rssi,
                 (aps[i].flags & 1) ? " WPA" : "");
        opt_set(&opts[i], aps[i].ssid, details[i], 1);
    }
    int sel = simple_menu("Scan results", "select to join", opts, n, 0);
    if (sel < 0)
        return;

    char key[64];
    key[0] = '\0';
    int saved = find_ssid(aps[sel].ssid);
    if (saved >= 0)
        strncpy(key, g_nets[saved].key, sizeof(key) - 1);
    if (aps[sel].flags & 1) {
        if (simple_input("Wi-Fi password", aps[sel].ssid, key, (int)sizeof(key), 1) < 0)
            return;
    }
    add_or_update(aps[sel].ssid, key);
    connect_saved_ch(g_active, aps[sel].channel);
}

static void menu_saved(void)
{
    for (;;) {
        static menu_opt_t opts[NET_MAX + 2];
        static char details[NET_MAX][24];
        int n = 0;
        for (int i = 0; i < g_nnets; i++) {
            snprintf(details[i], sizeof(details[i]), "%s%s",
                     i == g_active ? "active" : "",
                     g_nets[i].key[0] ? "  key" : "");
            opt_set(&opts[n++], g_nets[i].ssid, details[i], 1);
        }
        opt_set(&opts[n++], "Add network", "SSID & key", 1);
        opt_set(&opts[n++], "Back", NULL, 1);
        int sel = simple_menu("Saved networks", NULL, opts, n,
                              g_active >= 0 ? g_active : 0);
        if (sel < 0 || sel == n - 1)
            return;
        if (sel == n - 2) {
            char ssid[64], key[64];
            ssid[0] = key[0] = '\0';
            if (simple_input("Add network", "SSID", ssid, (int)sizeof(ssid), 0) < 0 || !ssid[0])
                continue;
            simple_input("Add network", "Password (optional)", key, (int)sizeof(key), 1);
            add_or_update(ssid, key);
            continue;
        }
        menu_opt_t act[4];
        opt_set(&act[0], "Connect", g_nets[sel].ssid, 1);
        opt_set(&act[1], "Edit password", "Tab reveals", 1);
        opt_set(&act[2], "Delete", NULL, 1);
        opt_set(&act[3], "Back", NULL, 1);
        int a = simple_menu(g_nets[sel].ssid, "Saved network", act, 4, 0);
        if (a == 0) {
            connect_saved(sel);
        } else if (a == 1) {
            char key[64];
            memset(key, 0, sizeof(key));
            strncpy(key, g_nets[sel].key, sizeof(key) - 1);
            if (simple_input("Wi-Fi password", g_nets[sel].ssid, key, (int)sizeof(key), 1) >= 0) {
                add_or_update(g_nets[sel].ssid, key);
                ui_notice("Saved networks", "Password updated");
            }
        } else if (a == 2) {
            if (ui_yesno("Delete", "Remove this saved network?")) {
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
    set_boot_auto(auto_up);
}

static void menu_iface(void)
{
    char path[512];
    char method[16], address[32], netmask[32], gateway[32], dns[32];
    path_join(path, sizeof(path), "network/interfaces");
    strcpy(method, "dhcp");
    strcpy(address, "10.0.0.2");
    strcpy(netmask, "255.0.0.0");
    strcpy(gateway, "10.0.0.1");
    strcpy(dns, "10.0.0.1");
    int auto_up = get_boot_auto();
    crisp_config_get(path, "method", method, sizeof(method));
    crisp_config_get(path, "address", address, sizeof(address));
    crisp_config_get(path, "netmask", netmask, sizeof(netmask));
    crisp_config_get(path, "gateway", gateway, sizeof(gateway));
    crisp_config_get(path, "dns", dns, sizeof(dns));

    int sel = 0;
    for (;;) {
        menu_opt_t opts[8];
        opt_set(&opts[0], "Method", method, 1);
        opt_set(&opts[1], "Address", address, 1);
        opt_set(&opts[2], "Netmask", netmask, 1);
        opt_set(&opts[3], "Gateway", gateway, 1);
        opt_set(&opts[4], "DNS", dns, 1);
        opt_set(&opts[5], "Auto-connect", auto_up ? "on" : "off", 1);
        opt_set(&opts[6], "Save & apply", NULL, 1);
        opt_set(&opts[7], "Back", NULL, 1);
        sel = simple_menu("Interface", "~/.config/network/interfaces", opts, 8, sel);
        if (sel < 0 || sel == 7)
            return;
        if (sel == 0) {
            strcpy(method, strcmp(method, "static") == 0 ? "dhcp" : "static");
        } else if (sel == 1) {
            simple_input("Static address", "IPv4", address, (int)sizeof(address), 0);
        } else if (sel == 2) {
            simple_input("Netmask", "IPv4", netmask, (int)sizeof(netmask), 0);
        } else if (sel == 3) {
            simple_input("Gateway", "IPv4", gateway, (int)sizeof(gateway), 0);
        } else if (sel == 4) {
            simple_input("DNS", "IPv4", dns, (int)sizeof(dns), 0);
        } else if (sel == 5) {
            auto_up = !auto_up;
        } else if (sel == 6) {
            write_iface_kv(method, address, netmask, gateway, dns, auto_up);
            ui_banner("Interface", "Applying...");
            if (bring_up() == 0)
                ui_notice("Interface", "Saved and applied");
            else
                ui_notice("Interface", "Saved, apply failed");
        }
    }
}

static void menu_status(void)
{
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    ui_banner("Network Status", NULL);
    if (!inf.present) {
        puts("  No DaynaPORT adapter detected.");
        ui_wait_key("Press any key...");
        return;
    }
    char ip[16], mask[16], gw[16], dns[16];
    net_format_ip(inf.ip, ip, sizeof(ip));
    net_format_ip(inf.netmask, mask, sizeof(mask));
    net_format_ip(inf.gateway, gw, sizeof(gw));
    net_format_ip(inf.dns, dns, sizeof(dns));
    printf("  Adapter : %s (SCSI ID %u, %s)\n",
           inf.name, inf.scsi_id, inf.wifi ? "Wi-Fi" : "Ethernet");
    printf("  MAC     : %02x:%02x:%02x:%02x:%02x:%02x\n",
           inf.mac[0], inf.mac[1], inf.mac[2],
           inf.mac[3], inf.mac[4], inf.mac[5]);
    printf("  State   : %s  (DHCP: %s)\n",
           inf.up ? "UP" : "DOWN", inf.dhcp ? "bound" : "no");
    printf("  IP      : %s  mask %s\n", ip, mask);
    printf("  Gateway : %s  DNS %s\n", gw, dns);
    printf("  Boot    : auto-connect %s\n", get_boot_auto() ? "ON" : "OFF");
    if (inf.wifi) {
        sys_wifi_ap_t w;
        memset(&w, 0, sizeof(w));
        if (net_wifi_info(&w) == 0 && w.ssid[0])
            printf("  Wi-Fi   : %s (%d dBm)\n", w.ssid, (int)w.rssi);
        else
            puts("  Wi-Fi   : not associated");
    }
    ui_wait_key("Press any key...");
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    ensure_dirs();
    load_networks();

    ioctl(STDIN_FILENO, CRISP_TTY_RAW, 0);
    fputs("\x1b[?25l", stdout);

    int sel = 0;
    for (;;) {
        sys_netif_info_t inf;
        int connected = iface_connected(&inf);
        int boot_auto = get_boot_auto();
        char sub[64];
        status_line(sub, sizeof(sub));

        menu_opt_t opts[8];
        int n = 0;
        if (!connected && inf.wifi)
            opt_set(&opts[n++], "Scan Wi-Fi", "find & join", inf.wifi);
        opt_set(&opts[n++], "Saved networks",
                (g_active >= 0 && g_active < g_nnets) ? g_nets[g_active].ssid : NULL, 1);
        if (connected || !inf.wifi)
            opt_set(&opts[n++], "Scan Wi-Fi", inf.wifi ? NULL : "no radio", inf.wifi);
        opt_set(&opts[n++], "Connect / bring up", NULL, inf.present);
        opt_set(&opts[n++], "Disconnect", NULL, inf.present && inf.up);
        opt_set(&opts[n++], "Auto-connect on boot", boot_auto ? "[ON]" : "[OFF]", 1);
        opt_set(&opts[n++], "Interface settings", NULL, 1);
        opt_set(&opts[n++], "Status", NULL, 1);
        opt_set(&opts[n++], "Quit", NULL, 1);

        sel = simple_menu("crisp-network", sub, opts, n, sel);
        if (sel < 0 || strcmp(opts[sel].label, "Quit") == 0)
            break;
        if (strcmp(opts[sel].label, "Status") == 0)
            menu_status();
        else if (strcmp(opts[sel].label, "Scan Wi-Fi") == 0)
            menu_scan();
        else if (strcmp(opts[sel].label, "Saved networks") == 0)
            menu_saved();
        else if (strcmp(opts[sel].label, "Connect / bring up") == 0) {
            if (g_active >= 0 && inf.wifi)
                connect_saved(g_active);
            else {
                ui_banner("Network", "Bringing interface up...");
                if (bring_up() == 0)
                    ui_notice("Network", "Interface is up");
                else
                    ui_notice("Network", "Bring-up failed");
            }
        } else if (strcmp(opts[sel].label, "Disconnect") == 0) {
            sys_netif_cfg_t cfg;
            memset(&cfg, 0, sizeof(cfg));
            net_cfg(&cfg);
            ui_notice("Network", "Disconnected");
        } else if (strcmp(opts[sel].label, "Auto-connect on boot") == 0) {
            set_boot_auto(!boot_auto);
        } else if (strcmp(opts[sel].label, "Interface settings") == 0)
            menu_iface();
    }

    fputs("\x1b[0m\x1b[?25h\n", stdout);
    fflush(stdout);
    ioctl(STDIN_FILENO, CRISP_TTY_COOKED, 0);
    return 0;
}
