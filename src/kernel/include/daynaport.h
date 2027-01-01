/*
 * the crisp kernel — DaynaPORT SCSI/Link (Snow + BlueSCSI v2)
 */
#ifndef THE_CRISP_DAYNAPORT_H
#define THE_CRISP_DAYNAPORT_H

#include <stdint.h>
#include <stdbool.h>
#include "netif.h"

#define DAYNA_WIFI_SSID_MAX 64
#define DAYNA_WIFI_KEY_MAX  64
#define DAYNA_WIFI_SCAN_MAX 10

typedef struct {
    char    ssid[DAYNA_WIFI_SSID_MAX];
    int8_t  rssi;
    uint8_t channel;
    uint8_t flags; /* bit 0 = auth required */
    uint8_t bssid[6];
} dayna_wifi_ap_t;

int  daynaport_probe(netif_hw_t *hw);
bool daynaport_wifi_probe(void);
bool daynaport_wifi_known(void);
int  daynaport_wifi_scan(dayna_wifi_ap_t *out, int max);
int  daynaport_wifi_join(const char *ssid, const char *key, uint8_t channel);
int  daynaport_wifi_info(dayna_wifi_ap_t *out);
void daynaport_tx_batch_begin(void);
void daynaport_tx_batch_flush(void);

#endif /* THE_CRISP_DAYNAPORT_H */
