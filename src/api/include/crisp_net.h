/* the crisp OS — userland network control helpers */
#ifndef THE_CRISP_NET_USER_H
#define THE_CRISP_NET_USER_H

#include "syscall.h"

int net_info(sys_netif_info_t *out);
int net_cfg(const sys_netif_cfg_t *cfg);
int net_dhcp_start(void);
int net_dhcp_wait(int timeout_ticks);
int net_dns(const char *name, uint32_t *ip_out);
int net_wifi_scan(sys_wifi_ap_t *out, int max);
int net_wifi_join(const char *ssid, const char *key);
int net_wifi_join_ch(const char *ssid, const char *key, uint8_t channel);
int net_wifi_info(sys_wifi_ap_t *out);
int net_stats(sys_netstats_t *out, int reset);
int sock_poll(int fd, int timeout_ticks);

void net_format_ip(uint32_t ip, char *out, int cap);
int  net_parse_ip(const char *s, uint32_t *ip_out);

#endif
