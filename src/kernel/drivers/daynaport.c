/*
 * the crisp kernel — DaynaPORT SCSI/Link Ethernet driver
 *
 * Speaks the DaynaPORT command set used by Snow NAT Ethernet and BlueSCSI v2
 * Wi-Fi/network firmware: INQUIRY type 0x03, READ(6)/WRITE(6) frames,
 * MAC at 0x09, enable at 0x0E. Optional BlueSCSI Wi-Fi uses opcode 0x1C.
 */
#include "crisp.h"
#include "blk.h"
#include "daynaport.h"
#include "net.h"
#include "proc.h"
#include "kalloc.h"
#include "kstring.h"

#define DP_READ6     0x08
#define DP_STATS     0x09
#define DP_WRITE6    0x0A
#define DP_MCAST     0x0D
#define DP_ENABLE    0x0E
#define DP_WIFI      0x1C
#define DP_WIFI_SCAN     0x01
#define DP_WIFI_COMPLETE 0x02
#define DP_WIFI_RESULTS  0x03
#define DP_WIFI_INFO     0x04
#define DP_WIFI_JOIN     0x05

#define DP_RX_CAP       8192
#define DP_TX_BATCH_CAP 8192
#define DP_MORE         0x10

static netif_hw_t *g_hw;
static uint8_t    *g_rx;
static uint8_t    *g_tx_batch;
static uint32_t    g_tx_batch_len;
static uint32_t    g_tx_batch_bytes;
static uint16_t    g_tx_batch_first_len;
static uint8_t     g_tx_batch_cnt;
static uint8_t     g_tx_batch_active;
static uint16_t    g_pq_off[16];
static uint16_t    g_pq_len[16];
static uint8_t     g_pq_r, g_pq_w, g_pq_n;
static uint8_t     g_dp_more;

static int dp_cmd(const uint8_t *cdb, int clen, void *buf, uint32_t len,
                  int out, uint32_t *got)
{
    if (!g_hw)
        return -1;
    preempt_disable();
    int st = scsi_xfer(g_hw->scsi_id, cdb, clen, buf, len, out, got);
    preempt_enable();
    return st;
}

static void dp_mcast_ipv4_allhosts(void)
{
    /* IPv4 all-hosts 01:00:5e:00:00:01 — needed for some IGMP/mDNS paths;
     * ARP/DHCP/unicast work without it, but subscribe when the adapter allows. */
    uint8_t mac[6] = { 0x01, 0x00, 0x5e, 0x00, 0x00, 0x01 };
    uint8_t cdb[6] = { DP_MCAST, 0, 0, 0, 6, 0 };
    dp_cmd(cdb, 6, mac, 6, 1, NULL);
}

static int dp_set_up(bool up)
{
    uint8_t cdb[6] = { DP_ENABLE, 0, 0, 0, 0, 0 };
    if (up)
        cdb[5] = 0x80;
    int st = dp_cmd(cdb, 6, NULL, 0, 0, NULL);
    if (st == 0 && g_hw) {
        g_hw->link_up = up;
        if (up)
            dp_mcast_ipv4_allhosts();
    }
    return st == 0 ? 0 : -1;
}

static int dp_tx_single(const uint8_t *frame, uint32_t len)
{
    uint8_t cdb[6];
    kmemset(cdb, 0, sizeof(cdb));
    cdb[0] = DP_WRITE6;
    cdb[3] = (uint8_t)(len >> 8);
    cdb[4] = (uint8_t)len;
    cdb[5] = 0; /* single-packet mode */
    uint32_t got = 0;
    int st = dp_cmd(cdb, 6, (void *)frame, len, 1, &got);
    if (st == 0) {
        g_net_stats.dp_tx_frames++;
        g_net_stats.dp_tx_bytes += len;
        return 0;
    }
    g_net_stats.dp_tx_errors++;
    g_net_stats.dp_last_scsi_status = (uint32_t)st;
    net_dbg_event(NET_EV_DP_TX_ERR, (uint8_t)st, (uint16_t)len);
    return -1;
}

static int dp_tx_flush_internal(void)
{
    if (g_tx_batch_cnt == 0)
        return 0;
    uint8_t cnt = g_tx_batch_cnt;
    uint32_t fbytes = g_tx_batch_bytes;
    uint32_t blen = g_tx_batch_len;
    uint16_t flen0 = g_tx_batch_first_len;
    g_tx_batch_cnt = 0;
    g_tx_batch_len = 0;
    g_tx_batch_bytes = 0;
    g_tx_batch_first_len = 0;

    if (cnt == 1)
        return dp_tx_single(g_tx_batch + 4, flen0);

    /* Multi-packet WRITE(6) (cdb[5] = 0x80): 4-byte zero terminator */
    g_tx_batch[blen + 0] = 0;
    g_tx_batch[blen + 1] = 0;
    g_tx_batch[blen + 2] = 0;
    g_tx_batch[blen + 3] = 0;
    blen += 4U;

    uint8_t cdb[6] = {
        DP_WRITE6, 0, 0,
        (uint8_t)(blen >> 8), (uint8_t)blen, 0x80
    };
    uint32_t got = 0;
    int st = dp_cmd(cdb, 6, g_tx_batch, blen, 1, &got);
    if (st == 0) {
        g_net_stats.dp_tx_frames += cnt;
        g_net_stats.dp_tx_bytes += fbytes;
        return 0;
    }
    g_net_stats.dp_tx_errors += cnt;
    g_net_stats.dp_last_scsi_status = (uint32_t)st;
    net_dbg_event(NET_EV_DP_TX_ERR, (uint8_t)st, (uint16_t)blen);
    return -1;
}

void daynaport_tx_batch_begin(void)
{
    if (!g_hw || !g_hw->wifi)
        return;
    if (!g_tx_batch)
        g_tx_batch = (uint8_t *)kmalloc(DP_TX_BATCH_CAP);
    if (g_tx_batch)
        g_tx_batch_active = 1;
}

void daynaport_tx_batch_flush(void)
{
    if (!g_tx_batch_active)
        return;
    g_tx_batch_active = 0;
    dp_tx_flush_internal();
}

static int dp_tx(const uint8_t *frame, uint32_t len)
{
    if (!frame || len < 14 || len > NETIF_FRAME_MAX)
        return -1;
    if (g_tx_batch_active && g_tx_batch) {
        if (g_tx_batch_cnt >= 4 || g_tx_batch_len + 4U + len + 4U > DP_TX_BATCH_CAP) {
            if (dp_tx_flush_internal() != 0)
                return -1;
        }
        uint8_t *dst = g_tx_batch + g_tx_batch_len;
        dst[0] = (uint8_t)(len >> 8);
        dst[1] = (uint8_t)len;
        dst[2] = 0;
        dst[3] = 0;
        kmemcpy(dst + 4, frame, len);
        if (g_tx_batch_cnt == 0)
            g_tx_batch_first_len = (uint16_t)len;
        g_tx_batch_len += 4U + len;
        g_tx_batch_bytes += len;
        g_tx_batch_cnt++;
        return 0;
    }
    return dp_tx_single(frame, len);
}

static void pq_push(uint16_t off, uint32_t len)
{
    if (len == 0 || len > NETIF_FRAME_MAX) {
        g_net_stats.dp_rx_malformed++;
        net_dbg_event(NET_EV_DP_TRUNC, 1, (uint16_t)len);
        return;
    }
    if (g_pq_n >= 16) {
        g_net_stats.dp_rx_queue_drops++;
        net_dbg_event(NET_EV_DP_RX_DROP, g_pq_n, (uint16_t)len);
        return;
    }
    g_pq_off[g_pq_w] = off;
    g_pq_len[g_pq_w] = (uint16_t)len;
    g_pq_w = (uint8_t)((g_pq_w + 1) & 15);
    g_pq_n++;
    g_net_stats.dp_rx_frames++;
    g_net_stats.dp_rx_bytes += len;
}

static int pq_pop(const uint8_t **frame_out, uint32_t *out_len)
{
    if (!g_rx || g_pq_n == 0)
        return 0;
    *frame_out = g_rx + g_pq_off[g_pq_r];
    if (out_len)
        *out_len = g_pq_len[g_pq_r];
    g_pq_r = (uint8_t)((g_pq_r + 1) & 15);
    g_pq_n--;
    return 1;
}

static int dp_fill_queue(void)
{
    if (!g_rx) {
        g_rx = (uint8_t *)kmalloc(DP_RX_CAP);
        if (!g_rx)
            return -1;
    }
    /* cdb[2] bit 0 requests BlueSCSI fast READ(6) mode (no legacy Mac OS
     * 75us/300us bus delays, up to 4 frames per batch); ignored by stock FW. */
    uint8_t cdb[6] = { DP_READ6, 0, (g_hw && g_hw->wifi) ? 0x01 : 0x00, 0x1F, 0xFF, 0 };
    uint32_t got = 0;
    g_net_stats.dp_read6_calls++;
    int st = dp_cmd(cdb, 6, g_rx, DP_RX_CAP, 0, &got);
    if (st != 0) {
        g_net_stats.dp_last_scsi_status = (uint32_t)st;
        return -1;
    }
    if (got < 6) {
        g_net_stats.dp_read6_empty++;
        return 0;
    }

    uint32_t off = 0;
    int pushed = 0;
    g_dp_more = 0;
    while (off + 6 <= got) {
        uint16_t plen = (uint16_t)(((uint16_t)g_rx[off] << 8) | g_rx[off + 1]);
        uint8_t flags = g_rx[off + 5];
        if (plen == 0) {
            if (pushed == 0)
                g_net_stats.dp_read6_empty++;
            break;
        }
        if (off + 6U + plen > got) {
            g_net_stats.dp_rx_malformed++;
            net_dbg_event(NET_EV_DP_TRUNC, 2, plen);
            break;
        }
        /* plen includes 4-byte FCS */
        uint32_t flen = (plen >= 4) ? (uint32_t)(plen - 4) : 0;
        if (flen >= 14 && flen <= NETIF_FRAME_MAX) {
            pq_push((uint16_t)(off + 6U), flen);
            pushed++;
        } else {
            g_net_stats.dp_rx_malformed++;
            net_dbg_event(NET_EV_DP_TRUNC, 3, (uint16_t)flen);
        }
        off += 6U + plen;
        if ((flags & DP_MORE) == 0) {
            /* If BlueSCSI capped a multi-packet batch at 2 frames, more may remain */
            if (pushed >= 2)
                g_dp_more = 1;
            break;
        }
        g_dp_more = 1;
        g_net_stats.dp_read6_multi++;
    }
    return (int)g_pq_n;
}

static int dp_rx(const uint8_t **frame_out, uint32_t *out_len)
{
    if (g_pq_n == 0) {
        if (dp_fill_queue() < 0)
            return -1;
    }
    if (!pq_pop(frame_out, out_len))
        return 0;
    /* Return 2 when this was the last frame and BlueSCSI's queue is now empty */
    return (g_pq_n == 0 && !g_dp_more) ? 2 : 1;
}

static int inq_is_dayna(const uint8_t *inq)
{
    if ((inq[0] & 0x1F) != 0x03)
        return 0;
    /* Vendor "Dayna" at bytes 8..15, product "SCSI/Link" at 16..31 */
    if (kstrncmp((const char *)(inq + 8), "Dayna", 5) != 0)
        return 0;
    if (!kstrstr((const char *)(inq + 16), "SCSI/Link"))
        return 0;
    return 1;
}

int daynaport_probe(netif_hw_t *hw)
{
    static uint8_t inq[36];
    if (!hw)
        return -1;

    for (uint8_t id = 0; id < 7; id++) {
        if (scsi_inquiry(id, inq, 36) != 0)
            continue;
        if (!inq_is_dayna(inq))
            continue;

        kmemset(hw, 0, sizeof(*hw));
        kstrcpy(hw->name, "dp0");
        hw->scsi_id = id;
        hw->present = true;
        hw->tx_packet = dp_tx;
        hw->rx_poll = dp_rx;
        hw->set_up = dp_set_up;
        g_hw = hw;

        uint8_t macbuf[18];
        uint8_t cdb[6] = { DP_STATS, 0, 0, 0, 18, 0 };
        uint32_t got = 0;
        kmemset(macbuf, 0, sizeof(macbuf));
        if (dp_cmd(cdb, 6, macbuf, sizeof(macbuf), 0, &got) == 0 && got >= 6)
            kmemcpy(hw->mac, macbuf, 6);

        /* Do NOT probe BlueSCSI Wi-Fi INFO here: this runs during Mac boot,
         * while BlueSCSI is still associating from bluescsi.ini on a cold
         * power-on. SCSI traffic to the network ID during the CYW43 handshake
         * disrupts association and makes the first connection fail. The
         * capability probe is deferred to after a short settle period. */
        hw->wifi = false;
        hw->wifi_known = false;

        kprintf("net:    dp0 DaynaPORT SCSI/Link ID %u MAC %02x:%02x:%02x:%02x:%02x:%02x\n",
                id, hw->mac[0], hw->mac[1], hw->mac[2],
                hw->mac[3], hw->mac[4], hw->mac[5]);
        return 0;
    }
    return -1;
}

bool daynaport_wifi_known(void)
{
    return g_hw && g_hw->wifi_known;
}

/* Probe BlueSCSI Wi-Fi INFO once; Snow CHECK CONDITIONs unknown opcodes. */
bool daynaport_wifi_probe(void)
{
    if (!g_hw)
        return false;
    if (g_hw->wifi_known)
        return g_hw->wifi;

    uint8_t wcdb[6] = { DP_WIFI, DP_WIFI_INFO, 0, 0, 80, 0 };
    uint8_t winfo[80];
    uint32_t got = 0;
    kmemset(winfo, 0, sizeof(winfo));
    g_hw->wifi = (dp_cmd(wcdb, 6, winfo, sizeof(winfo), 0, &got) == 0);
    g_hw->wifi_known = true;
    if (g_hw->wifi)
        kputs("net:    dp0 BlueSCSI Wi-Fi detected\n");
    return g_hw->wifi;
}

int daynaport_wifi_scan(dayna_wifi_ap_t *out, int max)
{
    if (!g_hw || !g_hw->wifi || !out || max <= 0)
        return -1;

    uint8_t cdb[6] = { DP_WIFI, DP_WIFI_SCAN, 0, 0, 1, 0 };
    uint8_t b = 0;
    uint32_t got = 0;
    if (dp_cmd(cdb, 6, &b, 1, 0, &got) != 0)
        return -1;

    for (int i = 0; i < 80; i++) {
        cdb[1] = DP_WIFI_COMPLETE;
        b = 0;
        if (dp_cmd(cdb, 6, &b, 1, 0, &got) != 0)
            return -1;
        if (b)
            break;
        proc_sleep_ticks(3);
    }

    /* BlueSCSI returns every AP in one RESULTS transfer:
     * 2-byte payload length, then packed wifi_network_entry records (74 bytes). */
    enum { WIFI_ENTRY = 74, WIFI_RESULTS_MAX = 2 + DAYNA_WIFI_SCAN_MAX * 74 };
    uint8_t raw[WIFI_RESULTS_MAX];
    uint16_t alloc = (uint16_t)sizeof(raw);
    uint8_t rcdb[6] = { DP_WIFI, DP_WIFI_RESULTS, 0,
                        (uint8_t)(alloc >> 8), (uint8_t)alloc, 0 };
    kmemset(raw, 0, sizeof(raw));
    got = 0;
    if (dp_cmd(rcdb, 6, raw, sizeof(raw), 0, &got) != 0)
        return -1;
    if (got < 2)
        return 0;
    uint16_t nbytes = (uint16_t)(((uint16_t)raw[0] << 8) | raw[1]);
    if (nbytes > got - 2)
        nbytes = (uint16_t)(got - 2);

    int n = 0;
    uint32_t off = 2;
    while (n < max && off + WIFI_ENTRY <= 2U + nbytes) {
        kmemset(&out[n], 0, sizeof(out[n]));
        kstrncpy(out[n].ssid, (const char *)(raw + off), DAYNA_WIFI_SSID_MAX - 1);
        kmemcpy(out[n].bssid, raw + off + 64, 6);
        out[n].rssi = (int8_t)raw[off + 64 + 6];
        out[n].channel = raw[off + 64 + 7];
        out[n].flags = raw[off + 64 + 8];
        if (out[n].ssid[0])
            n++;
        off += WIFI_ENTRY;
    }
    return n;
}

int daynaport_wifi_join(const char *ssid, const char *key, uint8_t channel)
{
    if (!g_hw || !g_hw->wifi || !ssid)
        return -1;
    uint8_t req[130];
    kmemset(req, 0, sizeof(req));
    kstrncpy((char *)req, ssid, 63);
    if (key)
        kstrncpy((char *)(req + 64), key, 63);
    req[128] = channel;
    uint8_t cdb[6] = { DP_WIFI, DP_WIFI_JOIN, 0, 0, 130, 0 };
    return dp_cmd(cdb, 6, req, sizeof(req), 1, NULL) == 0 ? 0 : -1;
}

int daynaport_wifi_info(dayna_wifi_ap_t *out)
{
    if (!g_hw || !g_hw->wifi || !out)
        return -1;
    kmemset(out, 0, sizeof(*out));
    uint8_t cdb[6] = { DP_WIFI, DP_WIFI_INFO, 0, 0, 80, 0 };
    uint8_t raw[80];
    uint32_t got = 0;
    kmemset(raw, 0, sizeof(raw));
    if (dp_cmd(cdb, 6, raw, sizeof(raw), 0, &got) != 0)
        return -1;
    const char *ssid = (got >= 2) ? (const char *)(raw + 2) : (const char *)raw;
    kstrncpy(out->ssid, ssid, sizeof(out->ssid) - 1);
    if (got >= 2 + 74) {
        kmemcpy(out->bssid, raw + 2 + 64, 6);
        out->rssi = (int8_t)raw[2 + 64 + 6];
        out->channel = raw[2 + 64 + 7];
        out->flags = raw[2 + 64 + 8];
    }
    return out->ssid[0] ? 0 : -1;
}
