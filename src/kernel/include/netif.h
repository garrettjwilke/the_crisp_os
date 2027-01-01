/*
 * the crisp kernel — network interface abstraction
 */
#ifndef THE_CRISP_NETIF_H
#define THE_CRISP_NETIF_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define NETIF_NAME_MAX 8
#define NETIF_MTU      1500
#define NETIF_FRAME_MAX 1518

typedef struct netif_hw {
    char     name[NETIF_NAME_MAX];
    uint8_t  mac[6];
    uint8_t  scsi_id;
    bool     present;
    bool     link_up;
    bool     wifi;          /* BlueSCSI DaynaPORT Wi-Fi commands available */
    bool     wifi_known;    /* Wi-Fi capability probe has run */
    int      (*tx_packet)(const uint8_t *frame, uint32_t len);
    int      (*rx_poll)(const uint8_t **frame_out, uint32_t *out_len);
    int      (*set_up)(bool up);
} netif_hw_t;

netif_hw_t *netif_hw_get(void);
void        net_init(void);
void        net_poll(void);
void        net_timer(void);
void        net_tx_batch_begin(void);
void        net_tx_batch_flush(void);

#endif /* THE_CRISP_NETIF_H */
