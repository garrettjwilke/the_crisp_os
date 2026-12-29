/* Settings Network page: DHCP Wi-Fi mode and bluescsi.ini manual IP mode. */
#include "net_page.h"
#include "pat_editor.h"
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_netcfg.h>
#include <stdio.h>
#include <string.h>

enum {
    NV_MAIN = 0,
    NV_SCAN,
    NV_IFACE
};

typedef struct {
    gfx_rect_t rb_dhcp, rb_bs;
    gfx_rect_t rb_bs_dhcp, rb_bs_manual;
    gfx_rect_t scan, conn, disc;
    gfx_rect_t list;
    gfx_rect_t add, edit, del, iface, back;
    gfx_rect_t auto_cb;
    gfx_rect_t method, addr, mask, gw, dns, apply, iface_back;
    gfx_rect_t bs_ip, bs_gw, bs_dns, bs_auto, bs_conn, bs_disc;
    int16_t status_y;
    int16_t bs_status_y;
} net_lay_t;

static crisp_netcfg_net_t g_nets[CRISP_NETCFG_MAX];
static int g_nnets;
static int g_active;
static sys_wifi_ap_t g_aps[10];
static int g_naps;
static int g_mode;
static int g_view;
static ui_list_t g_list;
static const char *g_items[10];
static char g_labels[10][40];
static char g_method[16];
static char g_address[32];
static char g_netmask[32];
static char g_gateway[32];
static char g_dns[32];

static ui_textfield_t g_tf_ip;
static ui_textfield_t g_tf_gw;
static ui_textfield_t g_tf_dns;
static int g_bs_focus; /* 0=ip, 1=router, 2=dns */

static void progress(const char *msg)
{
    ui_busy_update(msg);
}

static int net_cancel_requested(void)
{
    return ui_busy_cancelled();
}

static void yield_ui(void)
{
    ui_event_t ev;
    while (ui_poll_event(&ev) > 0) {
        if (ev.type == UI_EV_REDRAW)
            settings_redraw_parent();
    }
}

static int hit(const gfx_rect_t *r, int x, int y)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static void net_toast(const char *msg)
{
    ui_toast_desc_t td;

    memset(&td, 0, sizeof(td));
    td.title = "Network";
    td.msg = msg;
    td.action = UI_TOAST_ACT_LAUNCH;
    td.app_path = "/bin/crisp-settings";
    td.app_arg = "network";
    ui_toast_ex(&td);
}

static void sync_bs_focus(void)
{
    g_tf_ip.flags  = (g_bs_focus == 0) ? UI_W_FOCUSED : 0;
    g_tf_gw.flags  = (g_bs_focus == 1) ? UI_W_FOCUSED : 0;
    g_tf_dns.flags = (g_bs_focus == 2) ? UI_W_FOCUSED : 0;
    g_tf_ip.caret_on  = (g_bs_focus == 0) ? 1 : 0;
    g_tf_gw.caret_on  = (g_bs_focus == 1) ? 1 : 0;
    g_tf_dns.caret_on = (g_bs_focus == 2) ? 1 : 0;
}

static void init_tf(ui_textfield_t *tf, char *buf, size_t cap)
{
    memset(tf, 0, sizeof(*tf));
    tf->buf = buf;
    tf->cap = (uint16_t)cap;
    tf->len = (uint16_t)strlen(buf);
    tf->cursor = tf->len;
    tf->sel = tf->cursor;
}

static void net_layout(const gfx_rect_t *page, net_lay_t *L)
{
    int y = page->y + 24;
    int bw;

    memset(L, 0, sizeof(*L));

    /* Mode radio row */
    L->rb_dhcp.x = page->x;
    L->rb_dhcp.y = (int16_t)y;
    L->rb_dhcp.w = 104;
    L->rb_dhcp.h = 14;
    L->rb_bs.x = (int16_t)(page->x + 112);
    L->rb_bs.y = (int16_t)y;
    L->rb_bs.w = 110;
    L->rb_bs.h = 14;
    y += 20;

    /* bluescsi.ini layout (DHCP vs Manual IP) */
    {
        int bs_manual = (strcmp(g_method, "static") == 0);
        int by = y;
        int fx = page->x + 76;
        int fw = page->w - 84;
        if (fw < 120)
            fw = 120;
        L->rb_bs_dhcp.x = page->x;
        L->rb_bs_dhcp.y = (int16_t)by;
        L->rb_bs_dhcp.w = 80;
        L->rb_bs_dhcp.h = 14;
        L->rb_bs_manual.x = (int16_t)(page->x + 88);
        L->rb_bs_manual.y = (int16_t)by;
        L->rb_bs_manual.w = 104;
        L->rb_bs_manual.h = 14;
        by += 22;

        L->bs_ip.x = (int16_t)fx;
        L->bs_ip.y = (int16_t)by;
        L->bs_ip.w = (int16_t)fw;
        L->bs_ip.h = 18;
        L->bs_gw = L->bs_ip;
        L->bs_gw.y = (int16_t)(by + 24);
        L->bs_dns = L->bs_ip;
        L->bs_dns.y = (int16_t)(by + 48);

        if (bs_manual)
            by += 74;
        else
            by += 32;

        L->bs_auto.x = page->x;
        L->bs_auto.y = (int16_t)by;
        L->bs_auto.w = 12;
        L->bs_auto.h = 12;
        by += 22;
        L->bs_conn.x = page->x;
        L->bs_conn.y = (int16_t)by;
        L->bs_conn.w = 96;
        L->bs_conn.h = 18;
        L->bs_disc.x = (int16_t)(page->x + 106);
        L->bs_disc.y = (int16_t)by;
        L->bs_disc.w = 96;
        L->bs_disc.h = 18;
        by += 28;
        L->bs_status_y = (int16_t)by;
    }

    /* DHCP Wi-Fi layout */
    L->status_y = (int16_t)y;
    y += 42;

    L->scan.x = page->x;
    L->scan.y = (int16_t)y;
    L->scan.w = 44;
    L->scan.h = 16;
    L->conn.x = (int16_t)(page->x + 48);
    L->conn.y = (int16_t)y;
    L->conn.w = 70;
    L->conn.h = 16;
    L->disc.x = (int16_t)(page->x + 122);
    L->disc.y = (int16_t)y;
    L->disc.w = 72;
    L->disc.h = 16;
    y += 20;

    L->list.x = page->x;
    L->list.y = (int16_t)y;
    L->list.w = (int16_t)(page->w - 4);
    L->list.h = 70;
    y += 74;

    bw = 44;
    L->add.x = page->x;
    L->add.y = (int16_t)y;
    L->add.w = (int16_t)bw;
    L->add.h = 16;
    L->edit.x = (int16_t)(page->x + 48);
    L->edit.y = (int16_t)y;
    L->edit.w = (int16_t)bw;
    L->edit.h = 16;
    L->del.x = (int16_t)(page->x + 96);
    L->del.y = (int16_t)y;
    L->del.w = 52;
    L->del.h = 16;
    L->iface.x = (int16_t)(page->x + 152);
    L->iface.y = (int16_t)y;
    L->iface.w = 70;
    L->iface.h = 16;
    L->back.x = page->x;
    L->back.y = (int16_t)y;
    L->back.w = 52;
    L->back.h = 16;
    y += 20;

    L->auto_cb.x = page->x;
    L->auto_cb.y = (int16_t)y;
    L->auto_cb.w = 12;
    L->auto_cb.h = 12;

    /* Interface sub-view (DHCP Wi-Fi mode) */
    y = L->status_y + 42;
    L->method.x = page->x;
    L->method.y = (int16_t)y;
    L->method.w = (int16_t)(page->w - 8);
    L->method.h = 14;
    y += 16;
    L->addr = L->method;
    L->addr.y = (int16_t)y;
    y += 16;
    L->mask = L->method;
    L->mask.y = (int16_t)y;
    y += 16;
    L->gw = L->method;
    L->gw.y = (int16_t)y;
    y += 16;
    L->dns = L->method;
    L->dns.y = (int16_t)y;
    y += 20;
    L->apply.x = page->x;
    L->apply.y = (int16_t)y;
    L->apply.w = 88;
    L->apply.h = 16;
    L->iface_back.x = (int16_t)(page->x + 94);
    L->iface_back.y = (int16_t)y;
    L->iface_back.w = 52;
    L->iface_back.h = 16;
}

static void load_iface(void)
{
    char path[512];

    crisp_config_path("network/interfaces", path, sizeof(path));
    strcpy(g_method, "dhcp");
    strcpy(g_address, "10.0.0.2");
    strcpy(g_netmask, "255.255.255.0");
    strcpy(g_gateway, "10.0.0.1");
    strcpy(g_dns, "10.0.0.1");
    crisp_config_get(path, "method", g_method, sizeof(g_method));
    crisp_config_get(path, "address", g_address, sizeof(g_address));
    crisp_config_get(path, "netmask", g_netmask, sizeof(g_netmask));
    crisp_config_get(path, "gateway", g_gateway, sizeof(g_gateway));
    crisp_config_get(path, "dns", g_dns, sizeof(g_dns));
    if (!g_method[0])
        strcpy(g_method, "dhcp");
    init_tf(&g_tf_ip, g_address, sizeof(g_address));
    init_tf(&g_tf_gw, g_gateway, sizeof(g_gateway));
    init_tf(&g_tf_dns, g_dns, sizeof(g_dns));
    sync_bs_focus();
}

static void save_iface(void)
{
    char path[512], body[300];

    crisp_config_path("network/interfaces", path, sizeof(path));
    snprintf(body, sizeof(body),
             "# the crisp network interface config\n"
             "iface=dp0\nmode=%s\nmethod=%s\naddress=%s\nnetmask=%s\n"
             "gateway=%s\ndns=%s\nauto=%s\n",
             g_mode == CRISP_NETMODE_BLUESCSI_INI ? "bluescsi_ini" : "dhcp_wifi",
             g_method, g_address, g_netmask, g_gateway, g_dns,
             crisp_netcfg_get_auto() ? "up" : "off");
    crisp_config_write(path, body);
}

static void reload_nets(void)
{
    int i;

    crisp_netcfg_ensure();
    crisp_netcfg_load(g_nets, &g_nnets, &g_active);
    if (g_view == NV_SCAN) {
        g_list.count = (int16_t)g_naps;
        for (i = 0; i < g_naps; i++) {
            snprintf(g_labels[i], sizeof(g_labels[i]), "%s  ch%u  %d",
                     g_aps[i].ssid, (unsigned)g_aps[i].channel, (int)g_aps[i].rssi);
            g_items[i] = g_labels[i];
        }
    } else {
        g_list.count = (int16_t)g_nnets;
        for (i = 0; i < g_nnets; i++) {
            snprintf(g_labels[i], sizeof(g_labels[i]), "%s%s",
                     g_nets[i].ssid, i == g_active ? "  *" : "");
            g_items[i] = g_labels[i];
        }
    }
    g_list.items = g_items;
    g_list.row_h = 14;
    g_list.sb.step = 1;
    g_list.sb.viewport = 5;
    g_list.sb.content = g_list.count;
    if (g_list.selected >= g_list.count)
        g_list.selected = g_list.count ? 0 : -1;
}

static int adapter_present(void)
{
    sys_netif_info_t ni;

    memset(&ni, 0, sizeof(ni));
    net_info(&ni);
    return ni.present ? 1 : 0;
}

static int stock_manual_fields(void)
{
    return (strcmp(g_address, "10.0.0.2") == 0 || !g_address[0]) &&
           (strcmp(g_gateway, "10.0.0.1") == 0 || !g_gateway[0]);
}

void settings_net_init(void)
{
    char path[512], modev[24];

    memset(&g_list, 0, sizeof(g_list));
    g_list.selected = 0;
    g_view = NV_MAIN;
    g_bs_focus = 0;
    crisp_netcfg_set_progress(progress);
    crisp_netcfg_set_yield(yield_ui);
    crisp_netcfg_set_cancel(net_cancel_requested);
    g_mode = crisp_netcfg_get_mode();
    crisp_config_path("network/interfaces", path, sizeof(path));
    modev[0] = '\0';
    if (adapter_present() &&
        (crisp_config_get(path, "mode", modev, sizeof(modev)) != 0 || !modev[0]))
        crisp_netcfg_set_mode(g_mode);
    load_iface();
    reload_nets();
}

static void run_busy(const char *msg)
{
    ui_busy_begin(msg, UI_BUSY_NO_DIM);
}

static void run_busy_cancel(const char *msg)
{
    ui_busy_begin(msg, UI_BUSY_NO_DIM | UI_BUSY_CANCELABLE);
}

static void end_busy(void)
{
    ui_busy_end();
    reload_nets();
    settings_redraw_parent();
}

static void apply_manual_suggest(void)
{
    if (!stock_manual_fields())
        return;
    run_busy("Detecting LAN...");
    crisp_netcfg_suggest_static(g_address, g_netmask, g_gateway, g_dns,
                                (int)sizeof(g_address));
    end_busy();
    init_tf(&g_tf_ip, g_address, sizeof(g_address));
    init_tf(&g_tf_gw, g_gateway, sizeof(g_gateway));
    init_tf(&g_tf_dns, g_dns, sizeof(g_dns));
}

static void toast_conn(int ok, const char *fail)
{
    sys_netif_info_t ni;
    sys_wifi_ap_t w;
    char ip[20], msg[48];

    if (ui_busy_cancelled()) {
        net_toast("Cancelled");
        return;
    }
    memset(&ni, 0, sizeof(ni));
    net_info(&ni);
    if (ok && ni.ip) {
        net_format_ip(ni.ip, ip, sizeof(ip));
        memset(&w, 0, sizeof(w));
        if (ni.wifi && net_wifi_info(&w) == 0 && w.ssid[0])
            snprintf(msg, sizeof(msg), "%s  %s", w.ssid, ip);
        else
            snprintf(msg, sizeof(msg), "Connected  %s", ip);
        net_toast(msg);
    } else {
        net_toast(fail ? fail : "Connection failed");
    }
}

static void do_scan(void)
{
    sys_netif_info_t ni;

    memset(&ni, 0, sizeof(ni));
    net_info(&ni);
    if (!ni.present) {
        net_toast("No DaynaPORT adapter");
        return;
    }
    if (!ni.wifi) {
        net_toast("No Wi-Fi radio");
        return;
    }
    run_busy("Scanning Wi-Fi...");
    yield_ui();
    g_naps = crisp_netcfg_scan(g_aps, 10);
    end_busy();
    if (g_naps < 0) {
        net_toast("Scan failed");
        g_naps = 0;
        return;
    }
    if (g_naps == 0) {
        net_toast("No networks found");
        return;
    }
    g_view = NV_SCAN;
    g_list.selected = 0;
    reload_nets();
}

static void join_scan_sel(void)
{
    char key[64];
    int sel = g_list.selected;
    int saved;

    if (sel < 0 || sel >= g_naps)
        return;
    key[0] = '\0';
    saved = crisp_netcfg_find(g_nets, g_nnets, g_aps[sel].ssid);
    if (saved >= 0)
        strncpy(key, g_nets[saved].key, sizeof(key) - 1);
    key[sizeof(key) - 1] = '\0';
    if (g_aps[sel].flags & 1) {
        if (ui_prompt("Wi-Fi password", g_aps[sel].ssid, key, (int)sizeof(key)) < 0)
            return;
    }
    if (crisp_netcfg_add(g_nets, &g_nnets, &g_active, g_aps[sel].ssid, key) < 0) {
        net_toast("Saved list is full");
        return;
    }
    run_busy_cancel("Connecting...");
    toast_conn(crisp_netcfg_connect(g_nets, g_active, g_aps[sel].channel) == 0,
               "Could not join network");
    end_busy();
    g_view = NV_MAIN;
    reload_nets();
}

static void do_connect_saved(int idx)
{
    if (idx < 0 || idx >= g_nnets)
        return;
    run_busy_cancel("Connecting...");
    {
        int ok = crisp_netcfg_connect(g_nets, idx, 0) == 0;
        toast_conn(ok, "Could not connect");
        if (!ui_busy_cancelled()) {
            g_active = idx;
            crisp_netcfg_save(g_nets, g_nnets, g_active);
        }
    }
    end_busy();
}

static void do_bring_up(void)
{
    sys_netif_info_t ni;

    memset(&ni, 0, sizeof(ni));
    net_info(&ni);
    if (ni.wifi && g_active >= 0) {
        do_connect_saved(g_active);
        return;
    }
    run_busy_cancel("Bringing interface up...");
    toast_conn(crisp_netcfg_bring_up() == 0, "Bring-up failed");
    end_busy();
}

static void do_reconnect(void)
{
    crisp_netcfg_disconnect();
    do_bring_up();
}

static void do_bluescsi_connect(void)
{
    /* If blueSCSI has no bluescsi.ini Wi-Fi join up yet, use Crisp's saved
     * network to associate before bringing the interface up. */
    if (g_active >= 0 && g_active < g_nnets) {
        sys_netif_info_t ni;
        sys_wifi_ap_t w;
        memset(&ni, 0, sizeof(ni));
        net_info(&ni);
        if (ni.wifi) {
            memset(&w, 0, sizeof(w));
            if (!(net_wifi_info(&w) == 0 && crisp_netcfg_wifi_associated(&w))) {
                do_connect_saved(g_active);
                return;
            }
        }
    }
    if (strcmp(g_method, "static") == 0) {
        run_busy_cancel("Connecting...");
        toast_conn(crisp_netcfg_bring_up_static(g_address, g_netmask, g_gateway, g_dns) == 0,
                   "Static bring-up failed");
        end_busy();
    } else {
        strcpy(g_method, "dhcp");
        save_iface();
        run_busy_cancel("Requesting IP via DHCP...");
        toast_conn(crisp_netcfg_bring_up() == 0, "DHCP bring-up failed");
        end_busy();
    }
}

static void apply_iface(void)
{
    save_iface();
    run_busy_cancel("Applying interface...");
    toast_conn(crisp_netcfg_bring_up() == 0, "Saved, apply failed");
    end_busy();
}

static void draw_mode_radio(const gfx_rect_t *r, const char *label, int16_t val)
{
    gfx_rect_t rr = { r->x, r->y, 12, 12 };
    ui_radio_t rb;

    memset(&rb, 0, sizeof(rb));
    rb.label = label;
    rb.value = val;
    ui_w_radio_draw(&rr, &rb, (int16_t)g_mode);
}

void settings_net_draw(const gfx_rect_t *page)
{
    net_lay_t L;
    sys_netif_info_t ni;
    sys_wifi_ap_t w;
    char line[64], ip[20], gw[20], dns[20];
    int auto_on;
    ui_checkbox_t box;

    if (!page)
        return;
    net_layout(page, &L);
    auto_on = crisp_netcfg_get_auto();

    memset(&ni, 0, sizeof(ni));
    net_info(&ni);
    if (!ni.present) {
        gfx_draw_header(page->x, page->y + 4, "Network");
        gfx_draw_bold(page->x, page->y + 28, "No network SCSI detected.");
        return;
    }

    gfx_draw_header(page->x, page->y + 4,
                    g_mode == CRISP_NETMODE_BLUESCSI_INI ? "Network" :
                    g_view == NV_SCAN ? "Scan Wi-Fi" :
                    g_view == NV_IFACE ? "Interface" : "Network");

    draw_mode_radio(&L.rb_dhcp, "DHCP Wi-Fi", CRISP_NETMODE_DHCP_WIFI);
    draw_mode_radio(&L.rb_bs, "bluescsi.ini", CRISP_NETMODE_BLUESCSI_INI);

    if (g_mode == CRISP_NETMODE_BLUESCSI_INI) {
        int bs_manual = (strcmp(g_method, "static") == 0);
        gfx_rect_t r1 = { L.rb_bs_dhcp.x, L.rb_bs_dhcp.y, 12, 12 };
        gfx_rect_t r2 = { L.rb_bs_manual.x, L.rb_bs_manual.y, 12, 12 };
        ui_radio_t rb;

        memset(&rb, 0, sizeof(rb));
        rb.label = "DHCP";
        rb.value = 0;
        ui_w_radio_draw(&r1, &rb, bs_manual ? 1 : 0);
        rb.label = "Manual IP";
        rb.value = 1;
        ui_w_radio_draw(&r2, &rb, bs_manual ? 1 : 0);

        if (bs_manual) {
            gfx_draw_bold(page->x, L.bs_ip.y + 3, "IP Address:");
            ui_w_textfield_draw(&L.bs_ip, &g_tf_ip);

            gfx_draw_bold(page->x, L.bs_gw.y + 3, "Router:");
            ui_w_textfield_draw(&L.bs_gw, &g_tf_gw);

            gfx_draw_bold(page->x, L.bs_dns.y + 3, "DNS:");
            ui_w_textfield_draw(&L.bs_dns, &g_tf_dns);
        } else {
            net_format_ip(ni.gateway, gw, sizeof(gw));
            net_format_ip(ni.dns, dns, sizeof(dns));
            snprintf(line, sizeof(line), "DHCP: %s   GW %s",
                     ni.dhcp ? "bound" : "not bound",
                     ni.gateway ? gw : "-");
            gfx_draw_text(page->x, L.bs_ip.y, line);
            snprintf(line, sizeof(line), "DNS: %s", ni.dns ? dns : "-");
            gfx_draw_text(page->x, L.bs_ip.y + 14, line);
        }

        memset(&box, 0, sizeof(box));
        box.label = "Auto-connect to network on boot";
        box.checked = auto_on ? 1 : 0;
        ui_w_checkbox_draw(&L.bs_auto, &box);

        ui_draw_button(&L.bs_conn, "Connect", 0);
        ui_draw_button(&L.bs_disc, "Disconnect", 0);

        if (!ni.present) {
            gfx_draw_bold(page->x, L.bs_status_y, "No DaynaPORT adapter.");
        } else if (ni.up && ni.ip) {
            net_format_ip(ni.ip, ip, sizeof(ip));
            snprintf(line, sizeof(line), "Connected (%s).", ip);
            gfx_draw_bold(page->x, L.bs_status_y, line);
        } else {
            gfx_draw_bold(page->x, L.bs_status_y, "Not connected.");
        }
        if (ni.present && ni.wifi) {
            memset(&w, 0, sizeof(w));
            if (net_wifi_info(&w) == 0 && w.ssid[0]) {
                snprintf(line, sizeof(line), "BlueSCSI Wi-Fi: %s (%d dBm)",
                         w.ssid, (int)w.rssi);
                gfx_draw_text(page->x, L.bs_status_y + 16, line);
            }
        }
        return;
    }

    reload_nets();
    net_format_ip(ni.ip, ip, sizeof(ip));
    net_format_ip(ni.gateway, gw, sizeof(gw));
    net_format_ip(ni.dns, dns, sizeof(dns));
    snprintf(line, sizeof(line), "%s  %s  %s",
             ni.present ? (ni.wifi ? "Wi-Fi" : "Ethernet") : "No adapter",
             ni.present ? (ni.up ? "up" : "down") : "",
             ni.ip ? ip : "(no IP)");
    gfx_draw_text(page->x, L.status_y, line);
    if (ni.wifi) {
        memset(&w, 0, sizeof(w));
        if (net_wifi_info(&w) == 0 && w.ssid[0])
            snprintf(line, sizeof(line), "%s  %d dBm", w.ssid, (int)w.rssi);
        else
            strcpy(line, "Wi-Fi idle");
    } else {
        snprintf(line, sizeof(line), "Link %s  DHCP %s",
                 ni.link ? "up" : "down", ni.dhcp ? "bound" : "no");
    }
    gfx_draw_text(page->x, L.status_y + 13, line);
    snprintf(line, sizeof(line), "GW %s  DNS %s",
             ni.gateway ? gw : "-", ni.dns ? dns : "-");
    gfx_draw_text(page->x, L.status_y + 26, line);

    if (g_view == NV_IFACE) {
        snprintf(line, sizeof(line), "Method: %s  (click to toggle)", g_method);
        gfx_draw_text(L.method.x, L.method.y, line);
        snprintf(line, sizeof(line), "Address: %s", g_address);
        gfx_draw_text(L.addr.x, L.addr.y, line);
        snprintf(line, sizeof(line), "Netmask: %s", g_netmask);
        gfx_draw_text(L.mask.x, L.mask.y, line);
        snprintf(line, sizeof(line), "Gateway: %s", g_gateway);
        gfx_draw_text(L.gw.x, L.gw.y, line);
        snprintf(line, sizeof(line), "DNS: %s", g_dns);
        gfx_draw_text(L.dns.x, L.dns.y, line);
        ui_draw_button(&L.apply, "Save & apply", UI_BUTTON_DEFAULT);
        ui_draw_button(&L.iface_back, "Back", 0);
        return;
    }

    ui_draw_button(&L.scan, "Scan", 0);
    ui_draw_button(&L.conn,
                   g_view == NV_SCAN ? "Join" :
                   ((ni.up && ni.ip) ? "Reconnect" : "Connect"), 0);
    ui_draw_button(&L.disc, "Disconnect", 0);
    ui_w_list_draw(&L.list, &g_list);

    if (g_view == NV_MAIN) {
        ui_draw_button(&L.add, "Add", 0);
        ui_draw_button(&L.edit, "Edit", 0);
        ui_draw_button(&L.del, "Delete", 0);
        ui_draw_button(&L.iface, "Interface", 0);
        memset(&box, 0, sizeof(box));
        box.label = "Auto-connect on boot";
        box.checked = auto_on ? 1 : 0;
        ui_w_checkbox_draw(&L.auto_cb, &box);
    } else {
        ui_draw_button(&L.back, "Back", 0);
    }
}

int settings_net_event(const gfx_rect_t *page, const ui_event_t *ev)
{
    net_lay_t L;
    int lr;

    if (!page || !ev)
        return 0;
    if (!adapter_present())
        return 0;
    net_layout(page, &L);

    /* Mode radio toggle */
    if (ev->type == UI_EV_MOUSE_UP) {
        if (hit(&L.rb_dhcp, ev->x, ev->y)) {
            if (g_mode != CRISP_NETMODE_DHCP_WIFI) {
                g_mode = CRISP_NETMODE_DHCP_WIFI;
                g_view = NV_MAIN;
                crisp_netcfg_set_mode(g_mode);
                load_iface();
                reload_nets();
            }
            return 1;
        }
        if (hit(&L.rb_bs, ev->x, ev->y)) {
            if (g_mode != CRISP_NETMODE_BLUESCSI_INI) {
                g_mode = CRISP_NETMODE_BLUESCSI_INI;
                g_view = NV_MAIN;
                crisp_netcfg_set_mode(g_mode);
                load_iface();
            }
            return 1;
        }
    }

    if (g_mode == CRISP_NETMODE_BLUESCSI_INI) {
        int bs_manual = (strcmp(g_method, "static") == 0);

        if (bs_manual && ev->type == UI_EV_MOUSE_DOWN) {
            if (hit(&L.bs_ip, ev->x, ev->y)) {
                g_bs_focus = 0;
                sync_bs_focus();
                ui_w_textfield_event(&L.bs_ip, &g_tf_ip, ev);
                return 1;
            }
            if (hit(&L.bs_gw, ev->x, ev->y)) {
                g_bs_focus = 1;
                sync_bs_focus();
                ui_w_textfield_event(&L.bs_gw, &g_tf_gw, ev);
                return 1;
            }
            if (hit(&L.bs_dns, ev->x, ev->y)) {
                g_bs_focus = 2;
                sync_bs_focus();
                ui_w_textfield_event(&L.bs_dns, &g_tf_dns, ev);
                return 1;
            }
        }
        if (bs_manual && ev->type == UI_EV_KEY) {
            if (ev->key == UI_KEY_TAB || ev->key == '\t') {
                g_bs_focus = (g_bs_focus + 1) % 3;
                sync_bs_focus();
                return 1;
            }
            if (ev->key == UI_KEY_ENTER || ev->key == '\r' || ev->key == '\n') {
                do_bluescsi_connect();
                return 1;
            }
            if (ev->key == UI_KEY_ESC)
                return 0;
            if (g_bs_focus == 0)
                ui_w_textfield_event(&L.bs_ip, &g_tf_ip, ev);
            else if (g_bs_focus == 1)
                ui_w_textfield_event(&L.bs_gw, &g_tf_gw, ev);
            else
                ui_w_textfield_event(&L.bs_dns, &g_tf_dns, ev);
            return 1;
        }
        if (bs_manual && (ev->type == UI_EV_MOUSE_MOVE || ev->type == UI_EV_DOUBLE_CLICK)) {
            if (g_bs_focus == 0 && ui_w_textfield_event(&L.bs_ip, &g_tf_ip, ev))
                return 1;
            if (g_bs_focus == 1 && ui_w_textfield_event(&L.bs_gw, &g_tf_gw, ev))
                return 1;
            if (g_bs_focus == 2 && ui_w_textfield_event(&L.bs_dns, &g_tf_dns, ev))
                return 1;
        }
        if (ev->type != UI_EV_MOUSE_UP)
            return 0;
        if (hit(&L.rb_bs_dhcp, ev->x, ev->y)) {
            if (bs_manual) {
                strcpy(g_method, "dhcp");
                save_iface();
            }
            return 1;
        }
        if (hit(&L.rb_bs_manual, ev->x, ev->y)) {
            if (!bs_manual) {
                apply_manual_suggest();
                strcpy(g_method, "static");
                save_iface();
                sync_bs_focus();
            }
            return 1;
        }
        if (bs_manual && hit(&L.bs_ip, ev->x, ev->y)) {
            ui_w_textfield_event(&L.bs_ip, &g_tf_ip, ev);
            return 1;
        }
        if (bs_manual && hit(&L.bs_gw, ev->x, ev->y)) {
            ui_w_textfield_event(&L.bs_gw, &g_tf_gw, ev);
            return 1;
        }
        if (bs_manual && hit(&L.bs_dns, ev->x, ev->y)) {
            ui_w_textfield_event(&L.bs_dns, &g_tf_dns, ev);
            return 1;
        }
        if (ev->y >= L.bs_auto.y && ev->y < L.bs_auto.y + 16 &&
            ev->x >= page->x && ev->x < page->x + page->w) {
            crisp_netcfg_set_auto(!crisp_netcfg_get_auto());
            return 1;
        }
        if (hit(&L.bs_conn, ev->x, ev->y)) {
            do_bluescsi_connect();
            return 1;
        }
        if (hit(&L.bs_disc, ev->x, ev->y)) {
            crisp_netcfg_disconnect();
            net_toast("Disconnected");
            return 1;
        }
        return 0;
    }

    if (g_view != NV_IFACE) {
        lr = ui_w_list_event(&L.list, &g_list, ev);
        if (lr) {
            if (lr == 2) {
                if (g_view == NV_SCAN)
                    join_scan_sel();
                else if (g_list.selected >= 0)
                    do_connect_saved(g_list.selected);
            }
            return 1;
        }
    }

    if (ev->type != UI_EV_MOUSE_UP)
        return 0;

    if (g_view == NV_IFACE) {
        if (hit(&L.method, ev->x, ev->y)) {
            strcpy(g_method, strcmp(g_method, "static") == 0 ? "dhcp" : "static");
            return 1;
        }
        if (hit(&L.addr, ev->x, ev->y)) {
            ui_prompt("Static address", "IPv4", g_address, (int)sizeof(g_address));
            return 1;
        }
        if (hit(&L.mask, ev->x, ev->y)) {
            ui_prompt("Netmask", "IPv4", g_netmask, (int)sizeof(g_netmask));
            return 1;
        }
        if (hit(&L.gw, ev->x, ev->y)) {
            ui_prompt("Gateway", "IPv4", g_gateway, (int)sizeof(g_gateway));
            return 1;
        }
        if (hit(&L.dns, ev->x, ev->y)) {
            ui_prompt("DNS", "IPv4", g_dns, (int)sizeof(g_dns));
            return 1;
        }
        if (hit(&L.apply, ev->x, ev->y)) {
            apply_iface();
            return 1;
        }
        if (hit(&L.iface_back, ev->x, ev->y)) {
            g_view = NV_MAIN;
            return 1;
        }
        return 0;
    }

    if (hit(&L.scan, ev->x, ev->y)) {
        do_scan();
        return 1;
    }
    if (hit(&L.conn, ev->x, ev->y)) {
        if (g_view == NV_SCAN) {
            join_scan_sel();
        } else {
            sys_netif_info_t ni;
            memset(&ni, 0, sizeof(ni));
            net_info(&ni);
            if (ni.up && ni.ip)
                do_reconnect();
            else if (g_list.selected >= 0)
                do_connect_saved(g_list.selected);
            else
                do_bring_up();
        }
        return 1;
    }
    if (hit(&L.disc, ev->x, ev->y)) {
        crisp_netcfg_disconnect();
        net_toast("Disconnected");
        reload_nets();
        return 1;
    }

    if (g_view == NV_SCAN) {
        if (hit(&L.back, ev->x, ev->y)) {
            g_view = NV_MAIN;
            reload_nets();
            return 1;
        }
        return 0;
    }

    if (hit(&L.add, ev->x, ev->y)) {
        char ssid[64], key[64];
        ssid[0] = key[0] = '\0';
        if (ui_prompt("Add network", "SSID", ssid, (int)sizeof(ssid)) < 0 || !ssid[0])
            return 1;
        ui_prompt("Add network", "Password (optional)", key, (int)sizeof(key));
        if (crisp_netcfg_add(g_nets, &g_nnets, &g_active, ssid, key) < 0)
            net_toast("Saved list is full");
        reload_nets();
        return 1;
    }
    if (hit(&L.edit, ev->x, ev->y)) {
        int sel = g_list.selected;
        char key[64];
        if (sel < 0 || sel >= g_nnets)
            return 1;
        memset(key, 0, sizeof(key));
        strncpy(key, g_nets[sel].key, sizeof(key) - 1);
        if (ui_prompt("Wi-Fi password", g_nets[sel].ssid, key, (int)sizeof(key)) >= 0) {
            crisp_netcfg_add(g_nets, &g_nnets, &g_active, g_nets[sel].ssid, key);
            net_toast("Password updated");
        }
        reload_nets();
        return 1;
    }
    if (hit(&L.del, ev->x, ev->y)) {
        int sel = g_list.selected;
        int i;
        if (sel < 0 || sel >= g_nnets)
            return 1;
        if (!ui_confirm("Delete", "Remove this saved network?"))
            return 1;
        for (i = sel; i + 1 < g_nnets; i++)
            g_nets[i] = g_nets[i + 1];
        g_nnets--;
        if (g_active == sel)
            g_active = g_nnets ? 0 : -1;
        else if (g_active > sel)
            g_active--;
        crisp_netcfg_save(g_nets, g_nnets, g_active);
        reload_nets();
        return 1;
    }
    if (hit(&L.iface, ev->x, ev->y)) {
        load_iface();
        g_view = NV_IFACE;
        return 1;
    }
    if (ev->y >= L.auto_cb.y && ev->y < L.auto_cb.y + 16 &&
        ev->x >= page->x && ev->x < page->x + page->w) {
        crisp_netcfg_set_auto(!crisp_netcfg_get_auto());
        return 1;
    }
    return 0;
}
