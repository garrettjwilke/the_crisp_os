/* the crisp OS — saved Wi-Fi / interface helpers shared by TUI and Settings */
#ifndef THE_CRISP_NETCFG_H
#define THE_CRISP_NETCFG_H

#include "syscall.h"

#define CRISP_NETCFG_MAX 8

#define CRISP_NETMODE_DHCP_WIFI    0
#define CRISP_NETMODE_BLUESCSI_INI 1

typedef struct {
    char ssid[64];
    char key[64];
} crisp_netcfg_net_t;

typedef void (*crisp_netcfg_progress_fn)(const char *msg);
typedef void (*crisp_netcfg_yield_fn)(void);
typedef int  (*crisp_netcfg_cancel_fn)(void);

void crisp_netcfg_set_progress(crisp_netcfg_progress_fn fn);
void crisp_netcfg_set_yield(crisp_netcfg_yield_fn fn);
void crisp_netcfg_set_cancel(crisp_netcfg_cancel_fn fn);

void crisp_netcfg_ensure(void);
int  crisp_netcfg_get_auto(void);
void crisp_netcfg_set_auto(int on);
int  crisp_netcfg_get_mode(void);
void crisp_netcfg_set_mode(int mode);
int  crisp_netcfg_bring_up_static(const char *ip, const char *netmask,
                                  const char *router, const char *dns);
int  crisp_netcfg_suggest_static(char *address, char *netmask,
                                 char *gateway, char *dns, int cap);

void crisp_netcfg_load(crisp_netcfg_net_t *nets, int *nnets, int *active);
void crisp_netcfg_save(const crisp_netcfg_net_t *nets, int nnets, int active);
int  crisp_netcfg_find(const crisp_netcfg_net_t *nets, int nnets, const char *ssid);
int  crisp_netcfg_add(crisp_netcfg_net_t *nets, int *nnets, int *active,
                      const char *ssid, const char *key);

int  crisp_netcfg_wifi_ready(void);
int  crisp_netcfg_wifi_associated(const sys_wifi_ap_t *w);
int  crisp_netcfg_connected(sys_netif_info_t *inf);
void crisp_netcfg_status_line(char *out, int cap);
int  crisp_netcfg_bring_up(void);
int  crisp_netcfg_disconnect(void);
int  crisp_netcfg_connect(const crisp_netcfg_net_t *nets, int idx, uint8_t channel);
int  crisp_netcfg_scan(sys_wifi_ap_t *aps, int max);

int  crisp_netcfg_auto_up(void);

#endif
