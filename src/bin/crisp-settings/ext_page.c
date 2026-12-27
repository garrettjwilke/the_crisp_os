/*
 * Dynamic app settings pages for /bin/crisp-settings
 *
 * Scans /apps/etc/settings and /etc/settings for .conf manifests.
 * A page is shown ONLY if its binary exists on disk (stat == 0).
 * User preferences are persisted under /home/.config/<config> so
 * removing and reinstalling an app preserves all user settings.
 */
#include "ext_page.h"
#include <crisp_user.h>
#include <crisp_net.h>
#include <crisp_xdg.h>
#include <crisp_config.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <dirent.h>
#include <sys/stat.h>

typedef struct {
    char id[24];
    char title[24];
    char binary[96];
    char config_rel[64];
    char service[24];
    int  default_autostart;
    int  default_port;
    /* Saved user settings (loaded from /home/.config/<config_rel>) */
    int  configured;
    int  autostart;
    int  port;
    int  password_auth;
    /* Live feedback message */
    char msg[56];
} ext_page_t;

static ext_page_t g_ext[EXT_PAGE_MAX];
static int g_next;

static void trim_line(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
}

static void cfg_full_path(const ext_page_t *e, char *out, size_t cap)
{
    char base[128];
    crisp_xdg_config(base, sizeof(base));
    snprintf(out, cap, "%s/%s", base, e->config_rel[0] ? e->config_rel : e->id);
}

static void ext_load_user_cfg(ext_page_t *e)
{
    char path[256];
    char val[32];

    e->configured = (strcmp(e->id, "ssh") == 0) ? 0 : 1;
    e->autostart = e->default_autostart;
    e->port = e->default_port;
    e->password_auth = 0;

    cfg_full_path(e, path, sizeof(path));
    if (crisp_config_get(path, "configured", val, sizeof(val)) == 0)
        e->configured = atoi(val) ? 1 : 0;
    if (crisp_config_get(path, "autostart", val, sizeof(val)) == 0)
        e->autostart = atoi(val) ? 1 : 0;
    if (e->default_port > 0 && crisp_config_get(path, "port", val, sizeof(val)) == 0) {
        int p = atoi(val);
        if (p > 0 && p < 65536)
            e->port = p;
    }
    if (crisp_config_get(path, "password_auth", val, sizeof(val)) == 0)
        e->password_auth = atoi(val) ? 1 : 0;
}

static void ext_save_user_cfg(const ext_page_t *e)
{
    char path[256];
    char dir[256];
    char buf[224];
    char *slash;

    cfg_full_path(e, path, sizeof(path));
    strncpy(dir, path, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = '\0';
    slash = strrchr(dir, '/');
    if (slash && slash > dir) {
        *slash = '\0';
        crisp_config_mkdirs(dir);
    }
    if (e->default_port > 0) {
        snprintf(buf, sizeof(buf),
                 "configured=%d\nautostart=%d\nport=%d\npassword_auth=%d\n",
                 e->configured ? 1 : 0, e->autostart ? 1 : 0,
                 e->port, e->password_auth ? 1 : 0);
    } else {
        snprintf(buf, sizeof(buf), "configured=%d\nautostart=%d\n",
                 e->configured ? 1 : 0, e->autostart ? 1 : 0);
    }
    crisp_config_write(path, buf);
}

static int find_service_pid(const char *svc)
{
    sys_procinfo_t procs[16];
    int n, i;

    if (!svc || !svc[0])
        return 0;
    n = crisp_proc_list(procs, 16);
    for (i = 0; i < n; i++) {
        if (strcmp(procs[i].name, svc) == 0 && procs[i].state != 4)
            return (int)procs[i].pid;
    }
    return 0;
}

static void scan_dir(const char *dir_path)
{
    DIR *d = opendir(dir_path);
    struct dirent *de;

    if (!d)
        return;
    while ((de = readdir(d)) != NULL && g_next < EXT_PAGE_MAX) {
        size_t nlen = strlen(de->d_name);
        char full[256];
        FILE *fp;
        char line[160];
        ext_page_t tmp;
        struct stat st;
        int dup = 0, i;

        if (nlen < 6 || strcmp(de->d_name + nlen - 5, ".conf") != 0)
            continue;
        snprintf(full, sizeof(full), "%s/%s", dir_path, de->d_name);
        fp = fopen(full, "r");
        if (!fp)
            continue;
        memset(&tmp, 0, sizeof(tmp));
        tmp.default_autostart = 0;
        while (fgets(line, (int)sizeof(line), fp)) {
            char *eq;
            trim_line(line);
            if (!line[0] || line[0] == '#')
                continue;
            eq = strchr(line, '=');
            if (!eq)
                continue;
            *eq++ = '\0';
            if (strcmp(line, "id") == 0)
                strncpy(tmp.id, eq, sizeof(tmp.id) - 1);
            else if (strcmp(line, "title") == 0)
                strncpy(tmp.title, eq, sizeof(tmp.title) - 1);
            else if (strcmp(line, "binary") == 0)
                strncpy(tmp.binary, eq, sizeof(tmp.binary) - 1);
            else if (strcmp(line, "config") == 0)
                strncpy(tmp.config_rel, eq, sizeof(tmp.config_rel) - 1);
            else if (strcmp(line, "service") == 0)
                strncpy(tmp.service, eq, sizeof(tmp.service) - 1);
            else if (strcmp(line, "default_autostart") == 0)
                tmp.default_autostart = atoi(eq) ? 1 : 0;
            else if (strcmp(line, "default_port") == 0)
                tmp.default_port = atoi(eq);
        }
        fclose(fp);

        if (!tmp.id[0] || !tmp.title[0] || !tmp.binary[0])
            continue;
        /* Only expose page when the app binary is actually installed */
        if (stat(tmp.binary, &st) != 0)
            continue;
        for (i = 0; i < g_next; i++) {
            if (strcmp(g_ext[i].id, tmp.id) == 0) {
                dup = 1;
                break;
            }
        }
        if (dup)
            continue;
        if (!tmp.service[0]) {
            const char *bn = strrchr(tmp.binary, '/');
            strncpy(tmp.service, bn ? (bn + 1) : tmp.binary, sizeof(tmp.service) - 1);
        }
        ext_load_user_cfg(&tmp);
        g_ext[g_next++] = tmp;
    }
    closedir(d);
}

void ext_pages_init(void)
{
    g_next = 0;
    scan_dir("/apps/etc/settings");
    scan_dir("/etc/settings");
}

int ext_pages_count(void)
{
    return g_next;
}

const char *ext_page_title(int idx)
{
    if (idx < 0 || idx >= g_next)
        return "";
    return g_ext[idx].title;
}

int ext_page_find_by_id(const char *id)
{
    int i;
    if (!id || !id[0])
        return -1;
    for (i = 0; i < g_next; i++) {
        if (strcmp(g_ext[i].id, id) == 0)
            return i;
    }
    return -1;
}

static void start_service(ext_page_t *e)
{
    char *argv[2];
    int pid = find_service_pid(e->service);
    if (pid > 0) {
        strncpy(e->msg, "Already running", sizeof(e->msg) - 1);
        return;
    }
    argv[0] = e->service;
    argv[1] = 0;
    if (crisp_spawnp(e->service, 1, argv, 0) > 0) {
        usleep(40000);
        strncpy(e->msg, "Started", sizeof(e->msg) - 1);
    } else {
        strncpy(e->msg, "Failed to start", sizeof(e->msg) - 1);
    }
}

static void stop_service(ext_page_t *e)
{
    int pid = find_service_pid(e->service);
    if (pid <= 0) {
        strncpy(e->msg, "Not running", sizeof(e->msg) - 1);
        return;
    }
    kill(pid, SIGTERM);
    usleep(50000);
    if (find_service_pid(e->service) == pid) {
        kill(pid, SIGKILL);
        usleep(20000);
    }
    strncpy(e->msg, "Stopped", sizeof(e->msg) - 1);
}

static void ssh_run_keygen(ext_page_t *e)
{
    char *kargv[2] = { "ssh-keygen", 0 };
    struct stat st;
    if (stat("/apps/bin/ssh-keygen", &st) != 0) {
        strncpy(e->msg, "ssh-keygen not found", sizeof(e->msg) - 1);
        return;
    }
    ui_busy_begin("Generating Ed25519 SSH keys...", 0);
    crisp_spawnp("ssh-keygen", 1, kargv, 1);
    ui_busy_end();
}

static void ssh_configure_password_flow(ext_page_t *e)
{
    int enable_pw = ui_confirm_ex("SSH Password Login",
                                  "Enable password login for SSH?",
                                  "Enable Password", "Disable (Keys Only)");
    if (enable_pw == 1) {
        char pw[64];
        pw[0] = '\0';
        if (ui_prompt("SSH Password", "Enter SSH login password:", pw, (int)sizeof(pw)) == 0 &&
            pw[0] != '\0') {
            char *pargv[4] = { "sshd", "--set-password", pw, 0 };
            crisp_spawnp("sshd", 3, pargv, 1);
            e->password_auth = 1;
            strncpy(e->msg, "Password login enabled", sizeof(e->msg) - 1);
        } else {
            strncpy(e->msg, "Password unchanged", sizeof(e->msg) - 1);
        }
        memset(pw, 0, sizeof(pw));
    } else {
        e->password_auth = 0;
        strncpy(e->msg, "Password login disabled (keys only)", sizeof(e->msg) - 1);
    }
    ext_save_user_cfg(e);
}

static void ssh_run_setup_wizard(ext_page_t *e)
{
    int want_keys = ui_confirm_ex("SSH Setup (1/3)",
                                  "Generate Ed25519 SSH keys in /home/.ssh?",
                                  "Generate Keys", "Skip");
    if (want_keys == 1)
        ssh_run_keygen(e);

    ssh_configure_password_flow(e);

    {
        int en = ui_confirm_ex("SSH Setup (3/3)",
                               "Enable SSH now and auto-start on boot?",
                               "Enable & Start", "Keep Manual");
        e->configured = 1;
        if (en == 1) {
            e->autostart = 1;
            ext_save_user_cfg(e);
            start_service(e);
            if (strcmp(e->msg, "Started") == 0)
                strncpy(e->msg, "SSH configured and running", sizeof(e->msg) - 1);
        } else {
            e->autostart = 0;
            ext_save_user_cfg(e);
            strncpy(e->msg, "SSH configured (Manual mode)", sizeof(e->msg) - 1);
        }
    }
}

static void format_ssh_connect_cmd(const ext_page_t *e, char *out, size_t cap)
{
    sys_netif_info_t ni;
    char ip[24];
    const char *user = getenv("USER");

    if (!user || !user[0])
        user = "crisp";
    memset(&ni, 0, sizeof(ni));
    if (net_info(&ni) == 0 && ni.ip != 0)
        net_format_ip(ni.ip, ip, (int)sizeof(ip));
    else
        strcpy(ip, "<no-ip>");

    if (e->port > 0 && e->port != 22)
        snprintf(out, cap, "ssh -p %d %s@%s", e->port, user, ip);
    else
        snprintf(out, cap, "ssh %s@%s", user, ip);
}

static void draw_radio_row(int x, int y, const char *label, int selected)
{
    ui_radio_t rb;
    gfx_rect_t r = { (int16_t)x, (int16_t)y, 12, 12 };
    memset(&rb, 0, sizeof(rb));
    rb.label = label;
    rb.value = 1;
    ui_w_radio_draw(&r, &rb, selected ? 1 : 0);
}

void ext_page_draw(int idx, const gfx_rect_t *page)
{
    ext_page_t *e;
    int pid, y = 4;
    char hdr[48], st_line[64], port_line[40];
    gfx_rect_t b;

    if (idx < 0 || idx >= g_next)
        return;
    e = &g_ext[idx];
    pid = find_service_pid(e->service);

    snprintf(hdr, sizeof(hdr), "%s Service", e->title);
    gfx_draw_header(page->x, page->y + y, hdr);
    y += 22;

    /* First-time setup guide for SSH on a fresh system */
    if (strcmp(e->id, "ssh") == 0 && !e->configured) {
        gfx_draw_bold(page->x, page->y + y, "SSH is not set up yet.");
        y += 18;
        gfx_draw_text(page->x, page->y + y, "Run setup to create Ed25519 keys,");
        y += 14;
        gfx_draw_text(page->x, page->y + y, "choose password or key-only login,");
        y += 14;
        gfx_draw_text(page->x, page->y + y, "and enable the SSH server.");
        y += 22;
        b.x = page->x;
        b.y = (int16_t)(page->y + y);
        b.w = 120;
        b.h = 22;
        ui_draw_button(&b, "Set Up SSH...", UI_W_DEFAULT);
        return;
    }

    if (pid > 0)
        snprintf(st_line, sizeof(st_line), "Status: Running (PID %d)", pid);
    else
        snprintf(st_line, sizeof(st_line), "Status: Stopped");
    gfx_draw_bold(page->x, page->y + y, st_line);
    y += 16;

    if (e->msg[0]) {
        gfx_draw_text(page->x, page->y + y, e->msg);
        y += 15;
    } else {
        y += 4;
    }

    /* Always-visible Start / Stop / Restart controls */
    b.y = (int16_t)(page->y + y);
    b.h = 20;
    b.w = 68;
    b.x = page->x;
    ui_draw_button(&b, "Start", 0);
    b.x = (int16_t)(page->x + 74);
    ui_draw_button(&b, "Stop", 0);
    b.x = (int16_t)(page->x + 148);
    b.w = 76;
    ui_draw_button(&b, "Restart", 0);
    y += 26;

    /* Easy-to-see connect command when SSH is active */
    if (strcmp(e->id, "ssh") == 0 && pid > 0) {
        char cmd[72];
        gfx_rect_t box = { page->x, (int16_t)(page->y + y), (int16_t)(page->w - 8), 32 };
        format_ssh_connect_cmd(e, cmd, sizeof(cmd));
        gfx_frame_rect(&box);
        gfx_draw_text(box.x + 6, box.y + 4, "SSH into this system with:");
        gfx_draw_bold(box.x + 6, box.y + 17, cmd);
        y += 38;
    }

    gfx_hline(page->x, page->y + y, page->w - 8);
    y += 7;

    gfx_draw_bold(page->x, page->y + y, "Startup");
    y += 15;
    draw_radio_row(page->x, page->y + y, "Automatic (start on boot)", e->autostart);
    y += 16;
    draw_radio_row(page->x, page->y + y, "Manual", !e->autostart);
    y += 20;

    if (e->default_port > 0) {
        gfx_hline(page->x, page->y + y, page->w - 8);
        y += 7;
        snprintf(port_line, sizeof(port_line), "Port: %d", e->port);
        gfx_draw_text(page->x, page->y + y + 3, port_line);
        b.x = (int16_t)(page->x + 78);
        b.y = (int16_t)(page->y + y);
        b.w = 88;
        b.h = 18;
        ui_draw_button(&b, "Change Port", 0);
        y += 24;
    }

    if (strcmp(e->id, "ssh") == 0) {
        b.y = (int16_t)(page->y + y);
        b.h = 18;
        b.x = page->x;
        b.w = 114;
        ui_draw_button(&b, "Keygen & Auth...", 0);
        b.x = (int16_t)(page->x + 120);
        b.w = 104;
        ui_draw_button(&b, e->password_auth ? "Password: On" : "Password: Off", 0);
    }
}

int ext_page_click(int idx, const gfx_rect_t *page, int x, int y)
{
    ext_page_t *e;
    int pid, cy = 4 + 22;
    gfx_rect_t b;

    if (idx < 0 || idx >= g_next)
        return 0;
    e = &g_ext[idx];
    pid = find_service_pid(e->service);

    if (strcmp(e->id, "ssh") == 0 && !e->configured) {
        cy += 18 + 14 + 14 + 22;
        b.x = page->x;
        b.y = (int16_t)(page->y + cy);
        b.w = 120;
        b.h = 22;
        if (gfx_rect_contains(&b, x, y)) {
            ssh_run_setup_wizard(e);
            return 1;
        }
        return 0;
    }

    cy += 16 + (e->msg[0] ? 15 : 4);

    /* Start / Stop / Restart buttons */
    b.y = (int16_t)(page->y + cy);
    b.h = 20;
    b.w = 68;
    b.x = page->x;
    if (gfx_rect_contains(&b, x, y)) {
        start_service(e);
        return 1;
    }
    b.x = (int16_t)(page->x + 74);
    if (gfx_rect_contains(&b, x, y)) {
        stop_service(e);
        return 1;
    }
    b.x = (int16_t)(page->x + 148);
    b.w = 76;
    if (gfx_rect_contains(&b, x, y)) {
        if (find_service_pid(e->service) > 0)
            stop_service(e);
        start_service(e);
        if (strcmp(e->msg, "Started") == 0)
            strncpy(e->msg, "Restarted", sizeof(e->msg) - 1);
        return 1;
    }
    cy += 26;

    if (strcmp(e->id, "ssh") == 0 && pid > 0)
        cy += 38;

    cy += 7 + 15;

    /* Startup mode radios */
    if (y >= page->y + cy && y < page->y + cy + 16 && x >= page->x && x < page->x + page->w) {
        e->autostart = 1;
        ext_save_user_cfg(e);
        strncpy(e->msg, "Saved: Automatic startup", sizeof(e->msg) - 1);
        return 1;
    }
    cy += 16;
    if (y >= page->y + cy && y < page->y + cy + 16 && x >= page->x && x < page->x + page->w) {
        e->autostart = 0;
        ext_save_user_cfg(e);
        strncpy(e->msg, "Saved: Manual startup", sizeof(e->msg) - 1);
        return 1;
    }
    cy += 20;

    if (e->default_port > 0) {
        cy += 7;
        b.x = (int16_t)(page->x + 78);
        b.y = (int16_t)(page->y + cy);
        b.w = 88;
        b.h = 18;
        if (gfx_rect_contains(&b, x, y)) {
            char pbuf[16];
            snprintf(pbuf, sizeof(pbuf), "%d", e->port);
            if (ui_prompt(e->title, "Listen Port (1-65535):", pbuf, (int)sizeof(pbuf)) == 0) {
                int np = atoi(pbuf);
                if (np > 0 && np < 65536) {
                    e->port = np;
                    ext_save_user_cfg(e);
                    snprintf(e->msg, sizeof(e->msg), "Port set to %d", np);
                }
            }
            return 1;
        }
        cy += 24;
    }

    if (strcmp(e->id, "ssh") == 0) {
        b.y = (int16_t)(page->y + cy);
        b.h = 18;
        b.x = page->x;
        b.w = 114;
        if (gfx_rect_contains(&b, x, y)) {
            ssh_run_keygen(e);
            ssh_configure_password_flow(e);
            return 1;
        }
        b.x = (int16_t)(page->x + 120);
        b.w = 104;
        if (gfx_rect_contains(&b, x, y)) {
            ssh_configure_password_flow(e);
            return 1;
        }
    }

    return 0;
}
