/*
 * the crisp OS — BSD sockets, inet helpers, DNS, and ~/.config utilities
 */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include "syscall.h"
#include "crisp_config.h"
#include "crisp_net.h"

extern int32_t sys_call0(uint32_t num);
extern int32_t sys_call1(uint32_t num, uint32_t a1);
extern int32_t sys_call2(uint32_t num, uint32_t a1, uint32_t a2);
extern int32_t sys_call3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);
extern int32_t sys_call4(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);

uint16_t htons(uint16_t x) { return x; }
uint16_t ntohs(uint16_t x) { return x; }
uint32_t htonl(uint32_t x) { return x; }
uint32_t ntohl(uint32_t x) { return x; }

int socket(int domain, int type, int protocol)
{
    return sys_call3(SYS_SOCKET, (uint32_t)domain, (uint32_t)type, (uint32_t)protocol);
}

int connect(int fd, const struct sockaddr *addr, socklen_t addrlen)
{
    return sys_call3(SYS_CONNECT, (uint32_t)fd, (uint32_t)(uintptr_t)addr, addrlen);
}

int bind(int fd, const struct sockaddr *addr, socklen_t addrlen)
{
    return sys_call3(SYS_BIND, (uint32_t)fd, (uint32_t)(uintptr_t)addr, addrlen);
}

int listen(int fd, int backlog)
{
    return sys_call2(SYS_LISTEN, (uint32_t)fd, (uint32_t)backlog);
}

int accept(int fd, struct sockaddr *addr, socklen_t *addrlen)
{
    return sys_call3(SYS_ACCEPT, (uint32_t)fd, (uint32_t)(uintptr_t)addr,
                     (uint32_t)(uintptr_t)addrlen);
}

int sendto(int fd, const void *buf, size_t len, int flags,
           const struct sockaddr *addr, socklen_t addrlen)
{
    (void)flags;
    (void)addrlen;
    return sys_call4(SYS_SENDTO, (uint32_t)fd, (uint32_t)(uintptr_t)buf,
                     (uint32_t)len, (uint32_t)(uintptr_t)addr);
}

int recvfrom(int fd, void *buf, size_t len, int flags,
             struct sockaddr *addr, socklen_t *addrlen)
{
    (void)flags;
    (void)addrlen;
    return sys_call4(SYS_RECVFROM, (uint32_t)fd, (uint32_t)(uintptr_t)buf,
                     (uint32_t)len, (uint32_t)(uintptr_t)addr);
}

int send(int fd, const void *buf, size_t len, int flags)
{
    return sendto(fd, buf, len, flags, NULL, 0);
}

int recv(int fd, void *buf, size_t len, int flags)
{
    return recvfrom(fd, buf, len, flags, NULL, NULL);
}

int setsockopt(int fd, int level, int optname, const void *optval, socklen_t optlen)
{
    uint32_t v = 0;
    (void)optlen;
    if (optval)
        v = *(const uint32_t *)optval;
    return sys_call4(SYS_SETSOCKOPT, (uint32_t)fd, (uint32_t)level,
                     (uint32_t)optname, v);
}

int closesocket(int fd)
{
    return close(fd);
}

int inet_aton(const char *cp, struct in_addr *inp)
{
    uint32_t ip;
    if (net_parse_ip(cp, &ip) != 0)
        return 0;
    if (inp)
        inp->s_addr = ip;
    return 1;
}

in_addr_t inet_addr(const char *cp)
{
    uint32_t ip = 0xFFFFFFFFUL;
    net_parse_ip(cp, &ip);
    return ip;
}

char *inet_ntoa(struct in_addr in)
{
    static char buf[16];
    net_format_ip(in.s_addr, buf, sizeof(buf));
    return buf;
}

const char *inet_ntop(int af, const void *src, char *dst, socklen_t size)
{
    if (af != AF_INET || !src || !dst)
        return NULL;
    net_format_ip(((const struct in_addr *)src)->s_addr, dst, (int)size);
    return dst;
}

int inet_pton(int af, const char *src, void *dst)
{
    uint32_t ip;
    if (af != AF_INET || !src || !dst)
        return -1;
    if (net_parse_ip(src, &ip) != 0)
        return 0;
    ((struct in_addr *)dst)->s_addr = ip;
    return 1;
}

static struct hostent g_he;
static char *g_he_aliases[1];
static char *g_he_addrs[2];
static struct in_addr g_he_addr;
static char g_he_name[64];

struct hostent *gethostbyname(const char *name)
{
    uint32_t ip = 0;
    if (!name || sys_call2(SYS_NETDNS, (uint32_t)(uintptr_t)name,
                           (uint32_t)(uintptr_t)&ip) != 0)
        return NULL;
    strncpy(g_he_name, name, sizeof(g_he_name) - 1);
    g_he_name[sizeof(g_he_name) - 1] = '\0';
    g_he_addr.s_addr = ip;
    g_he_aliases[0] = NULL;
    g_he_addrs[0] = (char *)&g_he_addr;
    g_he_addrs[1] = NULL;
    g_he.h_name = g_he_name;
    g_he.h_aliases = g_he_aliases;
    g_he.h_addrtype = AF_INET;
    g_he.h_length = 4;
    g_he.h_addr_list = g_he_addrs;
    return &g_he;
}

int gethostbyname_r_ip(const char *name, uint32_t *ip_out)
{
    if (!name || !ip_out)
        return -1;
    return sys_call2(SYS_NETDNS, (uint32_t)(uintptr_t)name,
                     (uint32_t)(uintptr_t)ip_out);
}

int crisp_config_mkdirs(const char *dir)
{
    if (!dir || !dir[0])
        return -1;
    char tmp[512];
    strncpy(tmp, dir, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
    return 0;
}

int crisp_config_path(const char *rel, char *out, size_t cap)
{
    const char *cfg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    if (!out || cap == 0)
        return -1;
    if (cfg && cfg[0])
        snprintf(out, cap, "%s/%s", cfg, rel ? rel : "");
    else if (home && home[0])
        snprintf(out, cap, "%s/.config/%s", home, rel ? rel : "");
    else
        snprintf(out, cap, "/tmp/%s", rel ? rel : "config");
    return 0;
}

int crisp_config_read_file(const char *path, char *buf, size_t cap)
{
    int fd;
    size_t used = 0;

    if (!path || !buf || cap == 0)
        return -1;
    buf[0] = '\0';
    fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    while (used + 1 < cap) {
        int n = (int)read(fd, buf + used, cap - 1 - used);
        if (n <= 0)
            break;
        used += (size_t)n;
    }
    close(fd);
    buf[used] = '\0';
    return (int)used;
}

int crisp_config_buf_get(const char *buf, const char *key, char *val, size_t cap)
{
    size_t klen;
    const char *p;

    if (!buf || !key || !val || cap == 0)
        return -1;
    val[0] = '\0';
    klen = strlen(key);
    p = buf;
    while (*p) {
        const char *eol = strchr(p, '\n');
        const char *s = p;
        const char *end = eol ? eol : p + strlen(p);

        while (s < end && (*s == ' ' || *s == '\t'))
            s++;
        if (s < end && *s != '#' && (size_t)(end - s) >= klen &&
            strncmp(s, key, klen) == 0 &&
            (s[klen] == '=' || s[klen] == ' ')) {
            size_t n = 0;
            s += klen;
            if (s < end && *s == '=') {
                s++;
            } else {
                while (s < end && *s == ' ')
                    s++;
                if (s < end && *s == '=')
                    s++;
            }
            while (s < end && *s != '\r' && n + 1 < cap)
                val[n++] = *s++;
            val[n] = '\0';
            return 0;
        }
        if (!eol)
            break;
        p = eol + 1;
    }
    return -1;
}

int crisp_config_get(const char *path, const char *key, char *val, size_t cap)
{
    if (!path || !key || !val || cap == 0)
        return -1;
    val[0] = '\0';
    FILE *fp = fopen(path, "r");
    if (!fp)
        return -1;
    char line[128];
    size_t klen = strlen(key);
    int found = -1;
    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#' || *p == '\0' || *p == '\n')
            continue;
        if (strncmp(p, key, klen) == 0 && (p[klen] == '=' || p[klen] == ' ')) {
            p += klen;
            if (*p == '=') {
                p++;
            } else {
                while (*p == ' ')
                    p++;
                if (*p == '=')
                    p++;
            }
            size_t n = 0;
            while (p[n] && p[n] != '\n' && p[n] != '\r' && n + 1 < cap) {
                val[n] = p[n];
                n++;
            }
            val[n] = '\0';
            found = 0;
            break;
        }
    }
    fclose(fp);
    return found;
}

int crisp_config_app_path(const char *app, const char *rel, char *out, size_t cap)
{
    char tmp[512];
    if (!app || !out || cap == 0)
        return -1;
    if (rel && rel[0])
        snprintf(tmp, sizeof(tmp), "%s/%s", app, rel);
    else
        snprintf(tmp, sizeof(tmp), "%s", app);
    return crisp_config_path(tmp, out, cap);
}

int crisp_config_set(const char *path, const char *key, const char *val)
{
    char buf[1024];
    char line[128];
    size_t n = 0;
    size_t klen;
    int replaced = 0;
    FILE *fp;

    if (!path || !key)
        return -1;
    klen = strlen(key);
    buf[0] = '\0';
    fp = fopen(path, "r");
    if (fp) {
        while (fgets(line, sizeof(line), fp)) {
            char *p = line;
            while (*p == ' ' || *p == '\t')
                p++;
            if (strncmp(p, key, klen) == 0 && (p[klen] == '=' || p[klen] == ' ')) {
                int w = snprintf(buf + n, sizeof(buf) - n, "%s=%s\n", key, val ? val : "");
                if (w > 0)
                    n += (size_t)w;
                replaced = 1;
            } else {
                size_t ln = strlen(line);
                if (n + ln + 1 < sizeof(buf)) {
                    memcpy(buf + n, line, ln);
                    n += ln;
                    buf[n] = '\0';
                }
            }
        }
        fclose(fp);
    }
    if (!replaced) {
        int w = snprintf(buf + n, sizeof(buf) - n, "%s=%s\n", key, val ? val : "");
        if (w > 0)
            n += (size_t)w;
    }
    return crisp_config_write(path, buf);
}

int crisp_config_write(const char *path, const char *contents)
{
    FILE *fp;

    if (!path)
        return -1;
    /* Fast path: the parent directory almost always exists. Only walk and
     * create directories when the initial open fails. */
    fp = fopen(path, "w");
    if (!fp) {
        char dir[512];
        char *slash;
        strncpy(dir, path, sizeof(dir) - 1);
        dir[sizeof(dir) - 1] = '\0';
        slash = strrchr(dir, '/');
        if (slash) {
            *slash = '\0';
            crisp_config_mkdirs(dir);
        }
        fp = fopen(path, "w");
        if (!fp)
            return -1;
    }
    if (contents)
        fputs(contents, fp);
    fclose(fp);
    return 0;
}

int net_info(sys_netif_info_t *out)
{
    return sys_call1(SYS_NETINFO, (uint32_t)(uintptr_t)out);
}

int net_cfg(const sys_netif_cfg_t *cfg)
{
    return sys_call1(SYS_NETCFG, (uint32_t)(uintptr_t)cfg);
}

int net_dhcp_start(void)
{
    return sys_call1(SYS_NETDHCP, 0);
}

int net_dhcp_wait(int timeout_ticks)
{
    uint32_t t0 = (uint32_t)sys_call0(SYS_TICKS);
    while ((int32_t)((uint32_t)sys_call0(SYS_TICKS) - t0) < timeout_ticks) {
        int st = sys_call1(SYS_NETDHCP, 1);
        if (st == 1)
            return 0;
        if (st < 0)
            return -1;
        sys_call1(SYS_SLEEP, 1);
    }
    return -1;
}

int net_dns(const char *name, uint32_t *ip_out)
{
    return gethostbyname_r_ip(name, ip_out);
}

int net_wifi_scan(sys_wifi_ap_t *out, int max)
{
    return sys_call2(SYS_WIFI_SCAN, (uint32_t)(uintptr_t)out, (uint32_t)max);
}

int net_wifi_join_ch(const char *ssid, const char *key, uint8_t channel)
{
    sys_wifi_join_t req;
    memset(&req, 0, sizeof(req));
    if (ssid)
        strncpy(req.ssid, ssid, sizeof(req.ssid) - 1);
    if (key)
        strncpy(req.key, key, sizeof(req.key) - 1);
    req.channel = channel;
    return sys_call1(SYS_WIFI_JOIN, (uint32_t)(uintptr_t)&req);
}

int net_wifi_join(const char *ssid, const char *key)
{
    return net_wifi_join_ch(ssid, key, 0);
}

int net_wifi_info(sys_wifi_ap_t *out)
{
    return sys_call1(SYS_WIFI_INFO, (uint32_t)(uintptr_t)out);
}

int net_stats(sys_netstats_t *out, int reset)
{
    return sys_call2(SYS_NETSTATS, (uint32_t)(uintptr_t)out, (uint32_t)(reset ? 1 : 0));
}

int sock_poll(int fd, int timeout_ticks)
{
    return sys_call3(SYS_POLLSOCK, (uint32_t)fd, 1, (uint32_t)timeout_ticks);
}

void net_format_ip(uint32_t ip, char *out, int cap)
{
    snprintf(out, (size_t)cap, "%u.%u.%u.%u",
             (ip >> 24) & 255, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
}

int net_parse_ip(const char *s, uint32_t *ip_out)
{
    uint32_t part[4];
    int n = 0;
    if (!s || !ip_out)
        return -1;
    while (*s && n < 4) {
        if (*s < '0' || *s > '9')
            return -1;
        uint32_t v = 0;
        while (*s >= '0' && *s <= '9') {
            v = v * 10 + (uint32_t)(*s - '0');
            if (v > 255)
                return -1;
            s++;
        }
        part[n++] = v;
        if (n < 4) {
            if (*s != '.')
                return -1;
            s++;
        }
    }
    if (n != 4 || *s)
        return -1;
    *ip_out = (part[0] << 24) | (part[1] << 16) | (part[2] << 8) | part[3];
    return 0;
}
