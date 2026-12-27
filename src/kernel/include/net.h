/*
 * the crisp kernel — lwIP control plane & socket layer
 */
#ifndef THE_CRISP_NET_H
#define THE_CRISP_NET_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "syscall.h"

#define SOCK_FD_BASE 32
#define SOCK_FD_MAX  16

void net_stack_init(void);
void net_timer(void);

int  sock_is_fd(int fd);
int  sock_close_fd(int fd);
int  sock_read_fd(int fd, void *buf, uint32_t len);
int  sock_write_fd(int fd, const void *buf, uint32_t len);
void sock_close_pid(uint16_t pid);
void sock_ref(int fd);
int  sock_user_fd(int user_fd);

int32_t sys_socket(uint32_t domain, uint32_t type, uint32_t proto);
int32_t sys_connect(uint32_t fd, uint32_t addr, uint32_t addrlen);
int32_t sys_bind(uint32_t fd, uint32_t addr, uint32_t addrlen);
int32_t sys_listen(uint32_t fd, uint32_t backlog);
int32_t sys_accept(uint32_t fd, uint32_t addr, uint32_t addrlen_ptr);
int32_t sys_sendto(uint32_t fd, uint32_t buf, uint32_t len, uint32_t addr);
int32_t sys_recvfrom(uint32_t fd, uint32_t buf, uint32_t len, uint32_t addr);
int32_t sys_setsockopt(uint32_t fd, uint32_t level, uint32_t opt, uint32_t val);
int32_t sys_pollsock(uint32_t fd, uint32_t events, uint32_t timeout_ticks);

int32_t sys_netinfo(sys_netif_info_t *out);
int32_t sys_netcfg(const sys_netif_cfg_t *cfg);
int32_t sys_netdhcp(uint32_t op); /* 0=start, 1=status (1=bound) */
int32_t sys_netdns(const char *name, uint32_t *ip_out);
int32_t sys_wifi_scan(sys_wifi_ap_t *out, uint32_t max);
int32_t sys_wifi_join(const sys_wifi_join_t *req);
int32_t sys_wifi_info(sys_wifi_ap_t *out);
int32_t sys_netstats(sys_netstats_t *out, uint32_t reset);

/* Kernel telemetry counters & anomaly ring buffer */
extern sys_netstats_t g_net_stats;
void net_dbg_event(uint8_t kind, uint8_t code, uint16_t val);

#endif /* THE_CRISP_NET_H */
