/*
 * /bin/crisp-ota — Over-the-network OS and App updater for the crisp OS
 *
 * Runs as an exclusive-mode GUI app ("OTA Update") when launched from the
 * Desktop, or in headless terminal mode with `--cli` (or when no desktop is
 * running).
 *
 * Listens on UDP 4712 (LAN discovery) and TCP 4712 (framed OTA sessions).
 * Supports:
 *   - CMD_INFO       : report CPU arch (68000/68020), free RAM, /dev/boot size
 *   - CMD_STAT_CRC   : return file size + CRC32 so host skips unchanged files
 *   - CMD_STOP_APP   : safely stop running instances of an app before updating
 *   - CMD_PUT_FILE   : auto-stop app -> stream -> verify CRC32 -> atomic rename
 *   - CMD_FLASH_BOOT : stage + verify CRC32 & 'LK'/'BD' magic -> flash /dev/boot
 *   - CMD_REBOOT     : flush filesystems and reboot into updated OS
 *   - CMD_GET_FILE   : read small files (e.g. /etc/ota.manifest, /etc/mounts)
 *   - CMD_DELETE     : delete stale shadow files
 *   - CMD_RELAUNCH   : verify CRX1 on disk, release sockets/UI, spawn new crisp-ota
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <crisp_help.h>
#include <signal.h>
#include <stdarg.h>
#include "../../boot/layout.h"

extern int32_t sys_call1(uint32_t num, uint32_t a1);

#define OTA_PORT            4712
#define OTA_MAGIC           0x4F544131UL /* "OTA1" */
#define OTA_PROTO_VER       3
#define OTA_HDR_LEN         16

#define CMD_INFO            0x01
#define CMD_STAT_CRC        0x02
#define CMD_STOP_APP        0x03
#define CMD_PUT_FILE        0x04
#define CMD_FLASH_BOOT      0x05
#define CMD_REBOOT          0x06
#define CMD_GET_FILE        0x07
#define CMD_DELETE          0x08
#define CMD_RELAUNCH        0x09

#define ST_OK               0
#define ST_ENOENT           1
#define ST_BAD_CRC          2
#define ST_BAD_MAGIC        3
#define ST_IO_ERR           4
#define ST_NO_MEM           5
#define ST_BAD_REQ          6

#define PUT_FLAG_GUI_APP     0x0001U
#define PUT_FLAG_LZ4         0x0002U
#define PUT_FLAG_VERIFY_DISK 0x0004U
#define FLASH_FLAG_REBOOT    0x0001U
#define FLASH_FLAG_LZ4       0x0002U

#define OTA_CHUNK_SZ        32768
#define OTA_FLASH_CHUNK_SZ  32768
#define OTA_RAM_BUF_MAX     262144UL
#define OTA_MAX_PATH        240
#define OTA_BOOT_PATH       "/dev/boot"
#define OTA_BOOT_TMP        "/tmp/.ota_boot"

#define OTA_HIDDEN_MAX      16
#define OTA_LOG_MAX         64
#define OTA_LOG_LINE        72

static uint8_t *g_io_buf;
static uint8_t *g_comp_buf;
static uint32_t g_crc_table[256];
static int      g_crc_ready = 0;

/* Mode & lifecycle state */
static int      g_cli_mode = 0;
static int      g_relaunch_arg = 0;
static int      g_stop = 0;
static int      g_flashing_boot = 0;
static int      g_relaunch_pending = 0;
static char     g_relaunch_path[64];
static int      g_net_ready = 0;
static int      g_retry_net = 0;
static char     g_ip_str[24];

/* GUI state */
static int           g_win = -1;
static int           g_hidden[OTA_HIDDEN_MAX];
static int           g_hidden_n = 0;
static char          g_status[96];
static int32_t       g_prog_val = 0;
static int32_t       g_prog_max = 1;
static uint32_t      g_last_draw_tick = 0;
static ui_button_t   g_stop_btn;
static ui_button_t   g_clear_btn;
static ui_button_t   g_help_btn;
static ui_button_t   g_retry_btn;

/* Heap-allocated activity log ring buffer (keeps BSS tiny) */
static char         *g_log_buf = NULL;
static const char  **g_log_ptrs = NULL;
static int           g_log_count = 0;
static ui_list_t     g_log_list;

/* Forward declarations */
static void ota_draw(void);

static void ota_redraw_now(void)
{
    if (g_cli_mode || g_win <= 0)
        return;
    ui_win_invalidate(g_win, NULL);
    ota_draw();
}
static int  ota_poll_ui(void);
static uint32_t get_arch_num(void);
static uint32_t get_free_ram(void);
static uint32_t get_boot_size(void);

/* ---- Byte / CRC32 / LZ4 Helpers ---- */

static void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)((v >> 16) & 0xFF);
    p[2] = (uint8_t)((v >> 8) & 0xFF);
    p[3] = (uint8_t)(v & 0xFF);
}

static uint16_t get_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |
           (uint32_t)p[3];
}

static void crc32_init_table(void)
{
    if (g_crc_ready)
        return;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int b = 0; b < 8; b++)
            c = (c & 1U) ? (0xEDB88320UL ^ (c >> 1)) : (c >> 1);
        g_crc_table[i] = c;
    }
    g_crc_ready = 1;
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *buf, uint32_t len)
{
    crc32_init_table();
    uint32_t c = ~crc;
    for (uint32_t i = 0; i < len; i++)
        c = g_crc_table[(c ^ buf[i]) & 0xFFU] ^ (c >> 8);
    return ~c;
}

/* ---- Logging & Exclusive-Mode GUI ---- */

static void ota_log_clear(void)
{
    g_log_count = 0;
    g_log_list.count = 0;
    g_log_list.selected = -1;
    g_log_list.sb.pos = 0;
    g_log_list.sb.content = 0;
}

static void ota_log(const char *fmt, ...)
{
    char line[OTA_LOG_LINE];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);

    if (g_cli_mode) {
        puts(line);
        return;
    }

    if (g_log_buf && g_log_ptrs) {
        if (g_log_count >= OTA_LOG_MAX) {
            memmove(g_log_buf, g_log_buf + OTA_LOG_LINE,
                    (size_t)(OTA_LOG_MAX - 1) * OTA_LOG_LINE);
            g_log_count = OTA_LOG_MAX - 1;
        }
        char *dst = g_log_buf + (size_t)g_log_count * OTA_LOG_LINE;
        strncpy(dst, line, OTA_LOG_LINE - 1);
        dst[OTA_LOG_LINE - 1] = '\0';
        g_log_ptrs[g_log_count] = dst;
        g_log_count++;

        g_log_list.items = g_log_ptrs;
        g_log_list.count = (int16_t)g_log_count;
        g_log_list.selected = -1;
        /* Auto-scroll to show latest log entry (ui_list_t uses row units) */
        g_log_list.sb.content = g_log_count;
        if (g_log_list.sb.viewport > 0 && g_log_count > g_log_list.sb.viewport)
            g_log_list.sb.pos = g_log_count - g_log_list.sb.viewport;
        else
            g_log_list.sb.pos = 0;
    }

    ota_redraw_now();
}

static void ota_set_status(const char *msg, int32_t val, int32_t max, int force_draw)
{
    int text_changed = 0;
    if (msg && strcmp(g_status, msg) != 0) {
        strncpy(g_status, msg, sizeof(g_status) - 1);
        g_status[sizeof(g_status) - 1] = '\0';
        text_changed = 1;
    }
    g_prog_val = val;
    g_prog_max = max > 0 ? max : 1;

    if (g_cli_mode || g_win <= 0)
        return;

    uint32_t now = get_ticks();
    if (force_draw || text_changed || val == g_prog_max ||
        (now - g_last_draw_tick) >= 8U) {
        ota_redraw_now();
    }
}

static void ota_layout(const gfx_rect_t *c, gfx_rect_t *bar, gfx_rect_t *log_r,
                       gfx_rect_t *clear_btn, gfx_rect_t *help_btn,
                       gfx_rect_t *retry_btn, gfx_rect_t *stop_btn)
{
    bar->x = 12;
    bar->y = 78;
    bar->w = (int16_t)(c->w - 24);
    bar->h = 14;

    stop_btn->w = 88;
    stop_btn->h = 20;
    stop_btn->x = (int16_t)(c->w - stop_btn->w - 12);
    stop_btn->y = (int16_t)(c->h - stop_btn->h - 8);

    clear_btn->w = 76;
    clear_btn->h = 20;
    clear_btn->x = 12;
    clear_btn->y = stop_btn->y;

    help_btn->w = 56;
    help_btn->h = 20;
    help_btn->x = (int16_t)(clear_btn->x + clear_btn->w + 8);
    help_btn->y = stop_btn->y;

    retry_btn->w = 76;
    retry_btn->h = 20;
    retry_btn->x = (int16_t)(help_btn->x + help_btn->w + 8);
    retry_btn->y = stop_btn->y;

    log_r->x = 12;
    log_r->y = 98;
    log_r->w = (int16_t)(c->w - 24);
    log_r->h = (int16_t)(stop_btn->y - log_r->y - 8);
    if (log_r->h < 28)
        log_r->h = 28;
}

static void ota_show_help(void)
{
    char msg[512];
    snprintf(msg, sizeof(msg),
             "Run on your host computer (same LAN):\n\n"
             "Full OS + apps update:\n"
             "  python3 scripts/crisp-ota.py update\n\n"
             "Single app update:\n"
             "  python3 scripts/crisp-ota.py app <name> --build\n\n"
             "Apps disk only:\n"
             "  python3 scripts/crisp-ota.py apps --build\n\n"
             "Check Mac status:\n"
             "  python3 scripts/crisp-ota.py status\n\n"
             "Manual IP: add --host %s",
             g_net_ready ? g_ip_str : "<mac-ip>");
    ui_alert("OTA Host Instructions", msg);
    ota_redraw_now();
}

static void ota_draw(void)
{
    gfx_rect_t c, bar, log_r, clear_btn, help_btn, retry_btn, stop_btn;
    ui_progress_t pb;
    char info1[80], info2[80], trunc_status[96];

    if (g_cli_mode || g_win <= 0)
        return;
    if (ui_win_begin_draw(g_win) != 0)
        return;
    if (ui_win_content(g_win, &c) != 0) {
        ui_win_end_draw();
        return;
    }

    ota_layout(&c, &bar, &log_r, &clear_btn, &help_btn, &retry_btn, &stop_btn);
    {
        int vis_rows = (log_r.h - 4) / (g_log_list.row_h > 0 ? g_log_list.row_h : 13);
        g_log_list.sb.viewport = vis_rows > 0 ? vis_rows : 1;
    }

    memset(&pb, 0, sizeof(pb));
    pb.value = g_prog_val;
    pb.max = g_prog_max > 0 ? g_prog_max : 1;

    if (g_net_ready) {
        snprintf(info1, sizeof(info1), "IP: %s:%d   Arch: 680%02lu",
                 g_ip_str, OTA_PORT, (unsigned long)(get_arch_num() % 100UL));
    } else {
        snprintf(info1, sizeof(info1), "Network: offline   Arch: 680%02lu",
                 (unsigned long)(get_arch_num() % 100UL));
    }

    uint32_t bsz = get_boot_size();
    snprintf(info2, sizeof(info2), "Free RAM: %lu KB   Boot: %s (%lu KB)",
             (unsigned long)(get_free_ram() / 1024UL),
             bsz ? OTA_BOOT_PATH : "none",
             (unsigned long)(bsz / 1024UL));

    gfx_truncate_text(g_status, trunc_status, (int)sizeof(trunc_status),
                      c.w - 24, "...");

    g_stop_btn.flags = UI_W_CANCEL | (g_flashing_boot ? UI_W_DISABLED : 0);

    do {
        gfx_rect_t fill = { 0, 0, c.w, c.h };
        gfx_fill_rect(&fill, GFX_PAT_WHITE);

        gfx_draw_bold(12, 8, "the crisp OTA updater");
        gfx_draw_text(12, 26, info1);
        gfx_draw_text(12, 40, info2);
        gfx_hline(12, 55, c.w - 24);

        gfx_draw_text(12, 62, trunc_status);
        ui_w_progress_draw(&bar, &pb);
        ui_w_list_draw(&log_r, &g_log_list);

        ui_w_button_draw(&clear_btn, &g_clear_btn);
        ui_w_button_draw(&help_btn, &g_help_btn);
        if (!g_net_ready)
            ui_w_button_draw(&retry_btn, &g_retry_btn);
        ui_w_button_draw(&stop_btn, &g_stop_btn);
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();

    g_last_draw_tick = get_ticks();
}

static int ota_poll_ui(void)
{
    ui_event_t ev;
    gfx_rect_t c, bar, log_r, clear_btn, help_btn, retry_btn, stop_btn;

    if (g_cli_mode || g_win <= 0)
        return g_stop;

    while (ui_poll_event(&ev) > 0) {
        if (ev.type == UI_EV_CLOSE && ev.win == (uint16_t)g_win) {
            if (!g_flashing_boot)
                g_stop = 1;
            break;
        }
        if (ev.type == UI_EV_KEY && ev.key == UI_KEY_ESC) {
            if (!g_flashing_boot)
                g_stop = 1;
            break;
        }
        if (ev.type == UI_EV_REDRAW) {
            ota_draw();
            continue;
        }
        if ((ev.type == UI_EV_MOUSE_DOWN || ev.type == UI_EV_MOUSE_UP ||
             ev.type == UI_EV_MOUSE_MOVE || ev.type == UI_EV_MOUSE_WHEEL) &&
            ev.win == (uint16_t)g_win && ui_win_content(g_win, &c) == 0) {
            ota_layout(&c, &bar, &log_r, &clear_btn, &help_btn, &retry_btn, &stop_btn);

            if (!g_flashing_boot &&
                ui_w_button_event(&stop_btn, &g_stop_btn, &ev) == 2) {
                g_stop = 1;
                break;
            }
            if (ui_w_button_event(&clear_btn, &g_clear_btn, &ev) == 2) {
                ota_log_clear();
                ota_redraw_now();
                continue;
            }
            if (!g_flashing_boot &&
                ui_w_button_event(&help_btn, &g_help_btn, &ev) == 2) {
                ota_show_help();
                continue;
            }
            if (!g_net_ready &&
                ui_w_button_event(&retry_btn, &g_retry_btn, &ev) == 2) {
                g_retry_net = 1;
                ota_redraw_now();
                continue;
            }
            if (ui_w_list_event(&log_r, &g_log_list, &ev) != 0)
                continue;
        }
    }
    return g_stop;
}

static int ota_ui_begin(void)
{
    ui_win_desc_t d;
    int ids[OTA_HIDDEN_MAX];
    int n, i;

    g_log_buf = (char *)malloc((size_t)OTA_LOG_MAX * OTA_LOG_LINE);
    g_log_ptrs = (const char **)malloc((size_t)OTA_LOG_MAX * sizeof(const char *));
    memset(&g_log_list, 0, sizeof(g_log_list));
    g_log_list.row_h = 13;
    g_log_list.selected = -1;
    g_log_count = 0;

    g_hidden_n = 0;
    n = ui_win_order(ids, OTA_HIDDEN_MAX);
    if (n < 0)
        n = 0;
    for (i = 0; i < n; i++) {
        if (ui_win_minimize(ids[i], 1) == 0)
            g_hidden[g_hidden_n++] = ids[i];
    }

    memset(&g_stop_btn, 0, sizeof(g_stop_btn));
    g_stop_btn.label = "Stop OTA";
    g_stop_btn.flags = UI_W_CANCEL;

    memset(&g_clear_btn, 0, sizeof(g_clear_btn));
    g_clear_btn.label = "Clear Log";

    memset(&g_help_btn, 0, sizeof(g_help_btn));
    g_help_btn.label = "Help";

    memset(&g_retry_btn, 0, sizeof(g_retry_btn));
    g_retry_btn.label = "Reconnect";

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_SYS_MODAL;
    d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_BORDER | UI_WF_DOUBLE_BORDER |
              UI_WF_SHADOW | UI_WF_MODAL | UI_WF_SYS_CRITICAL | UI_WF_CONFINED;
    d.title = "OTA Update";
    ui_win_center(&d, 400, 248);
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        for (i = 0; i < g_hidden_n; i++)
            ui_win_minimize(g_hidden[i], 0);
        g_hidden_n = 0;
        return -1;
    }
    ui_win_set_overflow(g_win, UI_OVERFLOW_CLIP);
    ota_set_status("Initializing OTA updater...", 0, 1, 1);
    ota_poll_ui();
    return 0;
}

static void ota_ui_end(void)
{
    int i;
    if (g_win > 0) {
        ui_win_destroy(g_win);
        g_win = -1;
    }
    for (i = 0; i < g_hidden_n; i++)
        ui_win_minimize(g_hidden[i], 0);
    g_hidden_n = 0;
    if (g_log_buf) {
        free(g_log_buf);
        g_log_buf = NULL;
    }
    if (g_log_ptrs) {
        free(g_log_ptrs);
        g_log_ptrs = NULL;
    }
}

/* ---- LZ4 & Socket Helpers ---- */

static int lz4_decompress_block(const uint8_t *src, uint32_t src_len,
                                uint8_t *dst, uint32_t dst_len)
{
    const uint8_t *ip = src;
    const uint8_t *iend = src + src_len;
    uint8_t *op = dst;
    uint8_t *oend = dst + dst_len;

    while (ip < iend) {
        uint8_t token = *ip++;
        uint32_t lit_len = (uint32_t)(token >> 4);
        if (lit_len == 15U) {
            uint8_t s;
            do {
                if (ip >= iend)
                    return -1;
                s = *ip++;
                lit_len += s;
            } while (s == 255U);
        }
        if (lit_len > (uint32_t)(iend - ip) || lit_len > (uint32_t)(oend - op))
            return -1;
        if (lit_len > 0) {
            memcpy(op, ip, lit_len);
            ip += lit_len;
            op += lit_len;
        }
        if (ip >= iend)
            break;
        if ((uint32_t)(iend - ip) < 2U)
            return -1;
        uint32_t offset = (uint32_t)ip[0] | ((uint32_t)ip[1] << 8);
        ip += 2;
        if (offset == 0 || offset > (uint32_t)(op - dst))
            return -1;
        uint32_t match_len = (uint32_t)(token & 0x0FU) + 4U;
        if ((token & 0x0FU) == 15U) {
            uint8_t s;
            do {
                if (ip >= iend)
                    return -1;
                s = *ip++;
                match_len += s;
            } while (s == 255U);
        }
        if (match_len > (uint32_t)(oend - op))
            return -1;
        const uint8_t *ref = op - offset;
        while (match_len--)
            *op++ = *ref++;
    }
    return (op == oend) ? 0 : -1;
}

static int tcp_recv_exact(int fd, void *buf, uint32_t len);

/* Receive one LZ4-framed block (<= max_out bytes) into dst.
 * Returns raw_len (>0) on success, -1 on TCP error, -2 on corrupt stream. */
static int recv_lz4_block(int fd, uint32_t *stream_rem,
                          uint8_t *dst, uint32_t max_out)
{
    if (*stream_rem < 8U)
        return -2;
    uint8_t bhdr[8];
    if (tcp_recv_exact(fd, bhdr, 8) != 0)
        return -1;
    *stream_rem -= 8U;

    uint32_t raw_len  = get_be32(bhdr + 0);
    uint32_t comp_len = get_be32(bhdr + 4);
    if (raw_len == 0 || raw_len > max_out || comp_len == 0 ||
        comp_len > raw_len || comp_len > *stream_rem) {
        return -2;
    }

    if (comp_len == raw_len) {
        if (tcp_recv_exact(fd, dst, raw_len) != 0)
            return -1;
        *stream_rem -= raw_len;
        return (int)raw_len;
    }

    if (tcp_recv_exact(fd, g_comp_buf, comp_len) != 0)
        return -1;
    *stream_rem -= comp_len;
    if (lz4_decompress_block(g_comp_buf, comp_len, dst, raw_len) != 0)
        return -2;
    return (int)raw_len;
}

static int tcp_recv_exact(int fd, void *buf, uint32_t len)
{
    uint8_t *dst = (uint8_t *)buf;
    uint32_t got = 0;
    uint32_t idle_ticks = 0;

    while (got < len) {
        int r = recv(fd, dst + got, len - got, 0);
        if (r > 0) {
            got += (uint32_t)r;
            idle_ticks = 0;
        } else if (r == 0) {
            return -1;
        } else {
            if (++idle_ticks > 1800) /* ~30s stall timeout */
                return -1;
            if ((idle_ticks & 7U) == 0) {
                if (ota_poll_ui() && !g_flashing_boot)
                    return -1;
            }
            sleep_ticks(1);
        }
    }
    return 0;
}

static int tcp_send_all(int fd, const void *buf, uint32_t len)
{
    const uint8_t *src = (const uint8_t *)buf;
    uint32_t sent = 0;
    uint32_t idle_ticks = 0;

    while (sent < len) {
        int w = send(fd, src + sent, len - sent, 0);
        if (w > 0) {
            sent += (uint32_t)w;
            idle_ticks = 0;
        } else if (w == 0) {
            return -1;
        } else {
            if (++idle_ticks > 600)
                return -1;
            sleep_ticks(1);
        }
    }
    return 0;
}

static int tcp_drain(int fd, uint32_t len)
{
    while (len > 0) {
        uint32_t chunk = len > OTA_FLASH_CHUNK_SZ ? (uint32_t)OTA_FLASH_CHUNK_SZ : len;
        if (tcp_recv_exact(fd, g_io_buf, chunk) != 0)
            return -1;
        len -= chunk;
    }
    return 0;
}

static int send_resp(int fd, uint16_t status, uint32_t arg1,
                     const void *payload, uint32_t plen)
{
    uint8_t hdr[OTA_HDR_LEN];
    put_be32(hdr + 0,  OTA_MAGIC);
    put_be16(hdr + 4,  status);
    put_be16(hdr + 6,  0);
    put_be32(hdr + 8,  plen);
    put_be32(hdr + 12, arg1);
    if (tcp_send_all(fd, hdr, sizeof(hdr)) != 0)
        return -1;
    if (plen > 0 && payload) {
        if (tcp_send_all(fd, payload, plen) != 0)
            return -1;
    }
    return 0;
}

/* ---- System & Process Safety Harness ---- */

static uint32_t get_arch_num(void)
{
    sys_hwinfo_t hw;
    memset(&hw, 0, sizeof(hw));
    sys_call1(SYS_HWINFO, (uint32_t)(uintptr_t)&hw);
    return hw.is_68020 ? 68020UL : 68000UL;
}

static uint32_t get_free_ram(void)
{
    sys_meminfo_t mi;
    memset(&mi, 0, sizeof(mi));
    meminfo(&mi);
    return mi.free_bytes;
}

static uint32_t get_boot_size(void)
{
    struct stat st;
    if (stat(OTA_BOOT_PATH, &st) == 0)
        return (uint32_t)st.st_size;
    return 0;
}

static void ensure_parent_dirs(const char *path)
{
    char tmp[OTA_MAX_PATH + 16];
    size_t len = strlen(path);
    if (len >= sizeof(tmp))
        return;
    memcpy(tmp, path, len + 1);
    for (size_t i = 1; i < len; i++) {
        if (tmp[i] == '/') {
            tmp[i] = '\0';
            mkdir(tmp, 0755);
            tmp[i] = '/';
        }
    }
}

static void register_gui_app(const char *dest_path)
{
    /* Only auto-register binaries installed in /bin/<name> */
    if (strncmp(dest_path, "/bin/", 5) != 0)
        return;
    const char *name = dest_path + 5;
    if (!name[0] || strchr(name, '/') != NULL)
        return;

    char entry[128];
    snprintf(entry, sizeof(entry), "%s %s\n", name, dest_path);

    int fd = open("/etc/gui_apps", O_RDONLY);
    if (fd >= 0) {
        char *list_buf = (char *)malloc(4096);
        if (list_buf) {
            int n = read(fd, list_buf, 4095);
            close(fd);
            if (n > 0) {
                list_buf[n] = '\0';
                size_t nlen = strlen(name);
                const char *p = list_buf;
                while (*p) {
                    if (strncmp(p, name, nlen) == 0 && p[nlen] == ' ') {
                        free(list_buf);
                        return; /* already registered */
                    }
                    const char *nl = strchr(p, '\n');
                    if (!nl)
                        break;
                    p = nl + 1;
                }
            }
            free(list_buf);
        } else {
            close(fd);
        }
    }

    fd = open("/etc/gui_apps", O_WRONLY | O_CREAT | O_APPEND);
    if (fd >= 0) {
        write(fd, entry, strlen(entry));
        close(fd);
        ota_log("Registered GUI app: %s", name);
    }
}

static int proc_is_alive(uint16_t pid)
{
    sys_procinfo_t procs[32];
    int n = crisp_proc_list(procs, 32);
    for (int i = 0; i < n; i++) {
        if (procs[i].pid == pid && procs[i].state != 0 && procs[i].state != 4)
            return 1;
    }
    return 0;
}

/* Walk ppid chain from my_pid up to PID 0 to protect parent terminal/shell/desktop. */
static int is_ancestor_pid(uint16_t cand, uint16_t my_pid,
                           const sys_procinfo_t *procs, int n)
{
    uint16_t cur = my_pid;
    for (int hop = 0; hop < 32 && cur > 0; hop++) {
        if (cur == cand)
            return 1;
        uint16_t parent = 0;
        for (int i = 0; i < n; i++) {
            if (procs[i].pid == cur) {
                parent = procs[i].ppid;
                break;
            }
        }
        if (parent == cur)
            break;
        cur = parent;
    }
    return 0;
}

static int proc_matches_app(const char *proc_name, const char *app_name)
{
    if (strcmp(proc_name, app_name) == 0)
        return 1;
    if (strcmp(app_name, "crisp-ssh") == 0 &&
        (strcmp(proc_name, "ssh") == 0 ||
         strcmp(proc_name, "sshd") == 0 ||
         strcmp(proc_name, "ssh-keygen") == 0))
        return 1;
    if (strcmp(app_name, "crisp-book") == 0 &&
        strcmp(proc_name, "epubReader") == 0)
        return 1;
    return 0;
}

static uint32_t stop_app_by_name(const char *name)
{
    if (!name || !name[0])
        return 0;

    /* Never kill critical system processes, the GUI session owner, or ourselves */
    if (strcmp(name, "init") == 0 ||
        strcmp(name, "sh") == 0 ||
        strcmp(name, "crisp-ota") == 0) {
        return 0;
    }
    if (strcmp(name, "crisp-desktop") == 0 || strcmp(name, "desktop") == 0) {
        ota_log("Note: updating %s on disk (reboot to apply)", name);
        return 0;
    }

    uint16_t my_pid = (uint16_t)getpid();
    sys_procinfo_t procs[32];
    uint16_t targets[16];
    int ntargets = 0;
    int skipped_ancestor = 0;

    int n = crisp_proc_list(procs, 32);
    for (int i = 0; i < n && ntargets < 16; i++) {
        if (procs[i].pid <= 1 || procs[i].pid == my_pid)
            continue;
        if (!proc_matches_app(procs[i].name, name))
            continue;
        if (is_ancestor_pid(procs[i].pid, my_pid, procs, n)) {
            skipped_ancestor = 1;
            continue;
        }
        targets[ntargets++] = procs[i].pid;
    }

    if (skipped_ancestor)
        ota_log("Skipped ancestor '%s' (keeps OTA session alive)", name);

    uint32_t stopped = 0;
    for (int i = 0; i < ntargets; i++) {
        uint16_t pid = targets[i];
        char stmsg[80];
        snprintf(stmsg, sizeof(stmsg), "Closing %s (PID %u)...", name, (unsigned)pid);
        ota_set_status(stmsg, 0, 1, 1);
        ota_log("Stopping '%s' (PID %u)...", name, (unsigned)pid);

        kill((int)pid, SIGTERM);
        int waited = 0;
        while (proc_is_alive(pid) && waited < 30) {
            ota_poll_ui();
            sleep_ticks(2);
            waited += 2;
        }
        if (proc_is_alive(pid)) {
            kill((int)pid, SIGKILL);
            waited = 0;
            while (proc_is_alive(pid) && waited < 30) {
                ota_poll_ui();
                sleep_ticks(2);
                waited += 2;
            }
        }
        stopped++;
    }
    return stopped;
}

static const char *bin_basename_for_autostop(const char *path)
{
    if (strncmp(path, "/bin/", 5) == 0 && !strchr(path + 5, '/'))
        return path + 5;
    if (strncmp(path, "/bin020/", 8) == 0 && !strchr(path + 8, '/'))
        return path + 8;
    if (strncmp(path, "/apps/bin/", 10) == 0 && !strchr(path + 10, '/'))
        return path + 10;
    if (strncmp(path, "/apps/bin020/", 13) == 0 && !strchr(path + 13, '/'))
        return path + 13;
    return NULL;
}

/* ---- OTA Command Handlers ---- */

static int handle_cmd_info(int cfd)
{
    uint8_t body[16];
    uint32_t bsz = get_boot_size();
    put_be32(body + 0,  get_arch_num());
    put_be32(body + 4,  get_free_ram());
    put_be32(body + 8,  bsz);
    put_be32(body + 12, OTA_PROTO_VER);
    return send_resp(cfd, ST_OK, bsz, body, sizeof(body));
}

static int handle_cmd_stat_crc(int cfd, uint32_t len)
{
    if (len == 0 || len > OTA_MAX_PATH) {
        tcp_drain(cfd, len);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }
    char path[OTA_MAX_PATH + 1];
    if (tcp_recv_exact(cfd, path, len) != 0)
        return -1;
    path[len] = '\0';

    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return send_resp(cfd, ST_ENOENT, 0, NULL, 0);

    uint32_t crc = 0;
    uint32_t total = 0;
    for (;;) {
        int r = read(fd, g_io_buf, OTA_CHUNK_SZ);
        if (r < 0) {
            close(fd);
            return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
        }
        if (r == 0)
            break;
        crc = crc32_update(crc, g_io_buf, (uint32_t)r);
        total += (uint32_t)r;
    }
    close(fd);

    uint8_t body[4];
    put_be32(body, total);
    return send_resp(cfd, ST_OK, crc, body, sizeof(body));
}

static int handle_cmd_get_file(int cfd, uint32_t len)
{
    if (len == 0 || len > OTA_MAX_PATH) {
        tcp_drain(cfd, len);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }
    char path[OTA_MAX_PATH + 1];
    if (tcp_recv_exact(cfd, path, len) != 0)
        return -1;
    path[len] = '\0';

    struct stat st;
    if (stat(path, &st) != 0 || st.st_size > 65536U)
        return send_resp(cfd, ST_ENOENT, 0, NULL, 0);

    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return send_resp(cfd, ST_ENOENT, 0, NULL, 0);

    uint32_t fsz = (uint32_t)st.st_size;
    uint8_t *buf = (fsz > 0) ? (uint8_t *)malloc(fsz) : NULL;
    if (fsz > 0 && !buf) {
        close(fd);
        return send_resp(cfd, ST_NO_MEM, 0, NULL, 0);
    }

    uint32_t got = 0;
    while (got < fsz) {
        int r = read(fd, buf + got, fsz - got);
        if (r <= 0)
            break;
        got += (uint32_t)r;
    }
    close(fd);

    uint32_t crc = (got > 0) ? crc32_update(0, buf, got) : 0;
    int rc = send_resp(cfd, ST_OK, crc, buf, got);
    if (buf)
        free(buf);
    return rc;
}

static int handle_cmd_stop_app(int cfd, uint32_t len)
{
    if (len == 0 || len > 63) {
        tcp_drain(cfd, len);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }
    char name[64];
    if (tcp_recv_exact(cfd, name, len) != 0)
        return -1;
    name[len] = '\0';

    uint32_t stopped = stop_app_by_name(name);
    return send_resp(cfd, ST_OK, stopped, NULL, 0);
}

static char g_sess_app[64];
static int  g_sess_files_ok;
static int  g_sess_app_count;
static int  g_sess_had_err;

static const char *path_basename_str(const char *p)
{
    const char *sl = strrchr(p, '/');
    return sl ? sl + 1 : p;
}

static int handle_cmd_put_file(int cfd, uint16_t flags, uint32_t len, uint32_t expected_crc)
{
    if (len < 3) {
        tcp_drain(cfd, len);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }

    uint8_t plen_buf[2];
    if (tcp_recv_exact(cfd, plen_buf, 2) != 0)
        return -1;
    uint16_t plen = get_be16(plen_buf);
    if (plen == 0 || plen > OTA_MAX_PATH || (uint32_t)plen + 2U > len) {
        tcp_drain(cfd, len - 2U);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }

    char path[OTA_MAX_PATH + 1];
    if (tcp_recv_exact(cfd, path, plen) != 0)
        return -1;
    path[plen] = '\0';

    uint32_t wire_len = len - 2U - (uint32_t)plen;
    if (path[0] != '/') {
        tcp_drain(cfd, wire_len);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }

    /* Safety harness: auto-stop any running non-protected app before overwriting its binary */
    const char *auto_app = bin_basename_for_autostop(path);
    if (auto_app)
        stop_app_by_name(auto_app);

    int use_lz4 = (flags & PUT_FLAG_LZ4) != 0;
    uint32_t stream_rem = wire_len;
    uint32_t raw_total = wire_len;

    if (use_lz4) {
        if (stream_rem < 4U) {
            tcp_drain(cfd, stream_rem);
            return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
        }
        uint8_t rlen_buf[4];
        if (tcp_recv_exact(cfd, rlen_buf, 4) != 0)
            return -1;
        stream_rem -= 4U;
        raw_total = get_be32(rlen_buf);
    }

    char stmsg[96];
    snprintf(stmsg, sizeof(stmsg), "Receiving %s...", path);
    ota_set_status(stmsg, 0, raw_total > 0 ? (int32_t)raw_total : 1, 1);

    ensure_parent_dirs(path);

    char tmp_path[OTA_MAX_PATH + 12];
    snprintf(tmp_path, sizeof(tmp_path), "%s.ota.tmp", path);

    /* Prefer full RAM buffering for files up to 256 KB so TCP stays hot
     * with zero interleaved SCSI writes, then flush in 32 KB CrispFS writes. */
    uint8_t *ram_buf = NULL;
    if (raw_total > 0 && raw_total <= OTA_RAM_BUF_MAX &&
        get_free_ram() > raw_total + 262144UL) {
        ram_buf = (uint8_t *)malloc(raw_total);
    }

    int fd = -1;
    if (!ram_buf) {
        fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC);
        if (fd < 0) {
            tcp_drain(cfd, stream_rem);
            ota_log("ERROR: open('%s') failed", tmp_path);
            return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
        }
    }

    uint32_t got_raw = 0;
    uint32_t crc = 0;
    int io_err = 0;
    int bad_stream = 0;

    while (got_raw < raw_total) {
        uint32_t rem_raw = raw_total - got_raw;
        uint32_t max_blk = rem_raw > OTA_CHUNK_SZ ? OTA_CHUNK_SZ : rem_raw;
        uint8_t *dst = ram_buf ? (ram_buf + got_raw) : g_io_buf;
        int got_blk;

        if (use_lz4) {
            got_blk = recv_lz4_block(cfd, &stream_rem, dst, max_blk);
            if (got_blk == -1) {
                if (ram_buf) free(ram_buf);
                if (fd >= 0) { close(fd); unlink(tmp_path); }
                return -1;
            }
            if (got_blk < 0) {
                bad_stream = 1;
                break;
            }
        } else {
            if (tcp_recv_exact(cfd, dst, max_blk) != 0) {
                if (ram_buf) free(ram_buf);
                if (fd >= 0) { close(fd); unlink(tmp_path); }
                return -1;
            }
            stream_rem -= max_blk;
            got_blk = (int)max_blk;
        }

        crc = crc32_update(crc, dst, (uint32_t)got_blk);
        if (!ram_buf && !io_err) {
            int w = write(fd, dst, (size_t)got_blk);
            if (w != got_blk)
                io_err = 1;
        }
        got_raw += (uint32_t)got_blk;
        ota_set_status(NULL, (int32_t)got_raw, (int32_t)raw_total, 0);
        ota_poll_ui();
    }

    if (stream_rem > 0) {
        if (tcp_drain(cfd, stream_rem) != 0) {
            if (ram_buf) free(ram_buf);
            if (fd >= 0) { close(fd); unlink(tmp_path); }
            return -1;
        }
        bad_stream = 1;
    }

    if (bad_stream) {
        if (ram_buf) free(ram_buf);
        if (fd >= 0) { close(fd); unlink(tmp_path); }
        g_sess_had_err = 1;
        ota_log("ERROR: corrupt LZ4 stream for %s", path);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }

    if (crc != expected_crc) {
        if (ram_buf) free(ram_buf);
        if (fd >= 0) { close(fd); unlink(tmp_path); }
        g_sess_had_err = 1;
        ota_log("ERROR: CRC mismatch for %s", path);
        return send_resp(cfd, ST_BAD_CRC, crc, NULL, 0);
    }

    if (ram_buf) {
        fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC);
        if (fd < 0) {
            free(ram_buf);
            ota_log("ERROR: open('%s') failed", tmp_path);
            return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
        }
        uint32_t off = 0;
        while (off < raw_total) {
            uint32_t chunk = (raw_total - off) > OTA_FLASH_CHUNK_SZ
                             ? OTA_FLASH_CHUNK_SZ : (raw_total - off);
            if (write(fd, ram_buf + off, chunk) != (int)chunk) {
                io_err = 1;
                break;
            }
            off += chunk;
        }
        free(ram_buf);
    }
    close(fd);

    if (io_err) {
        unlink(tmp_path);
        g_sess_had_err = 1;
        ota_log("ERROR: write('%s') failed", tmp_path);
        return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
    }

    /* Optional disk read-back verification (enabled via PUT_FLAG_VERIFY_DISK). */
    if (flags & PUT_FLAG_VERIFY_DISK) {
        int vfd = open(tmp_path, O_RDONLY);
        uint32_t vcrc = 0;
        uint32_t vtotal = 0;
        if (vfd < 0) {
            unlink(tmp_path);
            ota_log("ERROR: cannot verify '%s'", tmp_path);
            return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
        }
        for (;;) {
            int r = read(vfd, g_io_buf, OTA_CHUNK_SZ);
            if (r < 0) {
                close(vfd);
                unlink(tmp_path);
                ota_log("ERROR: read-back failed for %s", path);
                return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
            }
            if (r == 0)
                break;
            vcrc = crc32_update(vcrc, g_io_buf, (uint32_t)r);
            vtotal += (uint32_t)r;
        }
        close(vfd);
        if (vtotal != raw_total || vcrc != expected_crc) {
            unlink(tmp_path);
            ota_log("ERROR: disk verify failed for %s", path);
            return send_resp(cfd, ST_BAD_CRC, vcrc, NULL, 0);
        }
    }

    if (rename(tmp_path, path) != 0) {
        unlink(tmp_path);
        g_sess_had_err = 1;
        ota_log("ERROR: rename('%s') failed", path);
        return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
    }

    if (flags & PUT_FLAG_GUI_APP)
        register_gui_app(path);

    {
        const char *bn = path_basename_str(path);
        if (strstr(path, ".ota_manifest") == NULL) {
            g_sess_files_ok++;
            if (auto_app && auto_app[0]) {
                if (strcmp(g_sess_app, auto_app) != 0) {
                    snprintf(g_sess_app, sizeof(g_sess_app), "%s", auto_app);
                    g_sess_app_count++;
                }
            }
        }
        snprintf(stmsg, sizeof(stmsg), "Installed %s", bn);
    }
    ota_set_status(stmsg, raw_total > 0 ? (int32_t)raw_total : 1,
                   raw_total > 0 ? (int32_t)raw_total : 1, 1);
    ota_log("Installed %s (%lu KB%s)",
            path, (unsigned long)((raw_total + 1023UL) / 1024UL),
            use_lz4 ? ", lz4" : "");
    return send_resp(cfd, ST_OK, crc, NULL, 0);
}

static int handle_cmd_flash_boot(int cfd, uint16_t flags, uint32_t len, uint32_t expected_crc)
{
    uint32_t boot_sz = get_boot_size();
    if (boot_sz == 0) {
        tcp_drain(cfd, len);
        ota_log("ERROR: %s not found", OTA_BOOT_PATH);
        return send_resp(cfd, ST_ENOENT, 0, NULL, 0);
    }

    int use_lz4 = (flags & FLASH_FLAG_LZ4) != 0;
    uint32_t stream_rem = len;
    uint32_t raw_len = len;

    if (use_lz4) {
        if (stream_rem < 4U) {
            tcp_drain(cfd, stream_rem);
            return send_resp(cfd, ST_BAD_REQ, boot_sz, NULL, 0);
        }
        uint8_t rlen_buf[4];
        if (tcp_recv_exact(cfd, rlen_buf, 4) != 0)
            return -1;
        stream_rem -= 4U;
        raw_len = get_be32(rlen_buf);
    }

    if (raw_len < 2048 || raw_len > boot_sz || (raw_len & 511U) != 0) {
        tcp_drain(cfd, stream_rem);
        ota_log("ERROR: invalid boot size %lu", (unsigned long)raw_len);
        return send_resp(cfd, ST_BAD_REQ, boot_sz, NULL, 0);
    }

    /* Prefer RAM staging when plenty of RAM is free; otherwise stage to /tmp/.ota_boot */
    uint8_t *ram_buf = NULL;
    int stage_fd = -1;
    if (get_free_ram() > raw_len + 262144UL)
        ram_buf = (uint8_t *)malloc(raw_len);

    if (!ram_buf) {
        mkdir("/tmp", 0755);
        stage_fd = open(OTA_BOOT_TMP, O_WRONLY | O_CREAT | O_TRUNC);
        if (stage_fd < 0) {
            tcp_drain(cfd, stream_rem);
            return send_resp(cfd, ST_NO_MEM, 0, NULL, 0);
        }
    }

    ota_set_status("Receiving OS boot image...", 0, (int32_t)raw_len, 1);
    ota_log("Receiving boot image (%lu KB via %s)...",
            (unsigned long)(raw_len / 1024UL), ram_buf ? "RAM" : "tmp");

    uint32_t got = 0;
    uint32_t crc = 0;
    uint8_t hdr_lk[2] = { 0, 0 };
    uint8_t mdb_bd[2] = { 0, 0 };
    int io_err = 0;
    int bad_stream = 0;

    while (got < raw_len) {
        uint32_t rem = raw_len - got;
        uint32_t max_blk = rem > OTA_CHUNK_SZ ? OTA_CHUNK_SZ : rem;
        uint8_t *dst = ram_buf ? (ram_buf + got) : g_io_buf;
        int got_blk;

        if (use_lz4) {
            got_blk = recv_lz4_block(cfd, &stream_rem, dst, max_blk);
            if (got_blk == -1) {
                if (ram_buf) free(ram_buf);
                if (stage_fd >= 0) { close(stage_fd); unlink(OTA_BOOT_TMP); }
                return -1;
            }
            if (got_blk < 0) {
                bad_stream = 1;
                break;
            }
        } else {
            if (tcp_recv_exact(cfd, dst, max_blk) != 0) {
                if (ram_buf) free(ram_buf);
                if (stage_fd >= 0) { close(stage_fd); unlink(OTA_BOOT_TMP); }
                return -1;
            }
            stream_rem -= max_blk;
            got_blk = (int)max_blk;
        }

        crc = crc32_update(crc, dst, (uint32_t)got_blk);
        if (got == 0 && got_blk >= 1026) {
            hdr_lk[0] = dst[0];
            hdr_lk[1] = dst[1];
            mdb_bd[0] = dst[1024];
            mdb_bd[1] = dst[1025];
        }
        if (stage_fd >= 0 && !io_err) {
            if (write(stage_fd, dst, (size_t)got_blk) != got_blk)
                io_err = 1;
        }
        got += (uint32_t)got_blk;
        ota_set_status(NULL, (int32_t)got, (int32_t)raw_len, 0);
        ota_poll_ui();
    }

    if (stream_rem > 0) {
        if (tcp_drain(cfd, stream_rem) != 0) {
            if (ram_buf) free(ram_buf);
            if (stage_fd >= 0) { close(stage_fd); unlink(OTA_BOOT_TMP); }
            return -1;
        }
        bad_stream = 1;
    }

    if (stage_fd >= 0)
        close(stage_fd);

    if (bad_stream) {
        if (ram_buf) free(ram_buf); else unlink(OTA_BOOT_TMP);
        ota_log("ERROR: corrupt LZ4 boot stream");
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }

    if (io_err) {
        if (ram_buf) free(ram_buf); else unlink(OTA_BOOT_TMP);
        return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
    }

    if (crc != expected_crc) {
        if (ram_buf) free(ram_buf); else unlink(OTA_BOOT_TMP);
        ota_log("ERROR: boot CRC mismatch");
        return send_resp(cfd, ST_BAD_CRC, crc, NULL, 0);
    }

    if (hdr_lk[0] != 'L' || hdr_lk[1] != 'K' ||
        mdb_bd[0] != 'B' || mdb_bd[1] != 'D') {
        if (ram_buf) free(ram_buf); else unlink(OTA_BOOT_TMP);
        ota_log("ERROR: invalid Mac boot/HFS magic");
        return send_resp(cfd, ST_BAD_MAGIC, 0, NULL, 0);
    }

    g_flashing_boot = 1;
    ota_set_status("Flashing /dev/boot (do not power off)...", 0, (int32_t)raw_len, 1);
    ota_log("CRC32 + boot magic OK — flashing %s...", OTA_BOOT_PATH);

    int bfd = open(OTA_BOOT_PATH, O_RDWR);
    if (bfd < 0) {
        g_flashing_boot = 0;
        if (ram_buf) free(ram_buf); else unlink(OTA_BOOT_TMP);
        ota_log("ERROR: open('%s') failed", OTA_BOOT_PATH);
        return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
    }

    /* Preserve saved boot menu settings in Block 31 (BOOTCFG_OFFSET) across OTA flashes. */
    uint8_t saved_bootcfg[512];
    int has_bootcfg = 0;
    if (pread(bfd, saved_bootcfg, sizeof(saved_bootcfg), BOOTCFG_OFFSET) == (ssize_t)sizeof(saved_bootcfg) &&
        saved_bootcfg[0] == 'C' && saved_bootcfg[1] == 'B' &&
        saved_bootcfg[2] == 'C' && saved_bootcfg[3] == 'F') {
        saved_bootcfg[8] = 0; /* clear any pending one-shot action */
        has_bootcfg = 1;
    }
    lseek(bfd, 0, SEEK_SET);

    if (!ram_buf) {
        stage_fd = open(OTA_BOOT_TMP, O_RDONLY);
        if (stage_fd < 0) {
            g_flashing_boot = 0;
            close(bfd);
            unlink(OTA_BOOT_TMP);
            return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
        }
    }

    uint32_t written = 0;
    int last_pct = -1;
    int flash_err = 0;
    while (written < raw_len) {
        uint32_t chunk = (raw_len - written) > OTA_FLASH_CHUNK_SZ
                         ? OTA_FLASH_CHUNK_SZ : (raw_len - written);
        const uint8_t *src;
        if (ram_buf) {
            src = ram_buf + written;
        } else {
            int r = read(stage_fd, g_io_buf, chunk);
            if (r != (int)chunk) {
                flash_err = 1;
                break;
            }
            src = g_io_buf;
        }
        int w = write(bfd, src, chunk);
        if (w != (int)chunk) {
            flash_err = 1;
            break;
        }
        written += chunk;
        ota_set_status(NULL, (int32_t)written, (int32_t)raw_len, 0);
        ota_poll_ui();
        int pct = (int)((written * 100UL) / raw_len);
        if (pct / 25 != last_pct / 25) {
            if (g_cli_mode)
                printf("  flashing %s: %d%%\n", OTA_BOOT_PATH, pct);
            last_pct = pct;
        }
    }

    if (!flash_err && has_bootcfg) {
        if (lseek(bfd, BOOTCFG_OFFSET, SEEK_SET) == BOOTCFG_OFFSET &&
            write(bfd, saved_bootcfg, sizeof(saved_bootcfg)) == (ssize_t)sizeof(saved_bootcfg)) {
            ota_log("Preserved boot menu settings (Block 31).");
        }
    }

    close(bfd);
    g_flashing_boot = 0;
    if (ram_buf) {
        free(ram_buf);
    } else {
        close(stage_fd);
        unlink(OTA_BOOT_TMP);
    }

    if (flash_err) {
        ota_log("ERROR: write to %s failed at %lu", OTA_BOOT_PATH, (unsigned long)written);
        return send_resp(cfd, ST_IO_ERR, written, NULL, 0);
    }

    ota_set_status("OS boot image flashed OK.", (int32_t)raw_len, (int32_t)raw_len, 1);
    ota_log("Flashed %s (%lu KB).", OTA_BOOT_PATH, (unsigned long)(written / 1024UL));
    if (send_resp(cfd, ST_OK, crc, NULL, 0) != 0)
        return -1;

    if (flags & FLASH_FLAG_REBOOT) {
        ota_set_status("Rebooting into updated the crisp OS...", 1, 1, 1);
        ota_log("Rebooting...");
        sleep_ticks(20); /* let TCP ACK reach host */
        crisp_reboot();
    }
    return 0;
}

static int handle_cmd_delete(int cfd, uint32_t len)
{
    if (len == 0 || len > OTA_MAX_PATH) {
        tcp_drain(cfd, len);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }
    char path[OTA_MAX_PATH + 1];
    if (tcp_recv_exact(cfd, path, len) != 0)
        return -1;
    path[len] = '\0';
    if (path[0] != '/')
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    struct stat st;
    if (stat(path, &st) != 0)
        return send_resp(cfd, ST_OK, 0, NULL, 0);
    if (unlink(path) != 0) {
        ota_log("ERROR: delete '%s' failed", path);
        return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
    }
    ota_log("Removed stale %s", path);
    return send_resp(cfd, ST_OK, 1, NULL, 0);
}

static int verify_crx1_binary(const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    uint8_t magic[4];
    int n = read(fd, magic, 4);
    close(fd);
    return (n == 4 && magic[0] == 'C' && magic[1] == 'R' &&
            magic[2] == 'X' && magic[3] == '1');
}

static int handle_cmd_relaunch(int cfd, uint32_t len)
{
    if (len > 0 && tcp_drain(cfd, len) != 0)
        return -1;

    const char *bin_path = "/bin/crisp-ota";
    struct stat st;
    if (get_arch_num() == 68020UL && stat("/bin020/crisp-ota", &st) == 0)
        bin_path = "/bin020/crisp-ota";

    if (!verify_crx1_binary(bin_path)) {
        ota_log("ERROR: %s failed CRX1 check; refusing relaunch", bin_path);
        return send_resp(cfd, ST_BAD_MAGIC, 0, NULL, 0);
    }

    ota_set_status("Self-updated — relaunching crisp-ota...", 1, 1, 1);
    ota_log("Self-updated — relaunching %s...", bin_path);
    if (send_resp(cfd, ST_OK, 0, NULL, 0) != 0)
        return -1;

    /* Wait briefly for host to close TCP first so host takes TIME_WAIT, not Mac */
    uint8_t tmp[16];
    for (int t = 0; t < 60; t++) {
        if (sock_poll(cfd, 0) > 0) {
            int r = recv(cfd, tmp, sizeof(tmp), 0);
            if (r <= 0)
                break;
        }
        sleep_ticks(1);
    }

    strncpy(g_relaunch_path, bin_path, sizeof(g_relaunch_path) - 1);
    g_relaunch_path[sizeof(g_relaunch_path) - 1] = '\0';
    g_relaunch_pending = 1;
    g_stop = 1;
    return 1; /* end session cleanly and trigger relaunch */
}

static void handle_tcp_session(int cfd)
{
    uint8_t hdr[OTA_HDR_LEN];
    for (;;) {
        if (tcp_recv_exact(cfd, hdr, sizeof(hdr)) != 0)
            break;
        uint32_t magic = get_be32(hdr + 0);
        uint16_t cmd   = get_be16(hdr + 4);
        uint16_t flags = get_be16(hdr + 6);
        uint32_t len   = get_be32(hdr + 8);
        uint32_t arg1  = get_be32(hdr + 12);

        if (magic != OTA_MAGIC) {
            send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
            break;
        }

        int rc = 0;
        switch (cmd) {
        case CMD_INFO:
            if (len > 0) tcp_drain(cfd, len);
            rc = handle_cmd_info(cfd);
            break;
        case CMD_STAT_CRC:
            rc = handle_cmd_stat_crc(cfd, len);
            break;
        case CMD_STOP_APP:
            rc = handle_cmd_stop_app(cfd, len);
            break;
        case CMD_PUT_FILE:
            rc = handle_cmd_put_file(cfd, flags, len, arg1);
            break;
        case CMD_FLASH_BOOT:
            rc = handle_cmd_flash_boot(cfd, flags, len, arg1);
            break;
        case CMD_REBOOT:
            if (len > 0) tcp_drain(cfd, len);
            send_resp(cfd, ST_OK, 0, NULL, 0);
            ota_set_status("Reboot requested by host...", 1, 1, 1);
            ota_log("Rebooting...");
            sleep_ticks(20);
            crisp_reboot();
            break;
        case CMD_GET_FILE:
            rc = handle_cmd_get_file(cfd, len);
            break;
        case CMD_DELETE:
            rc = handle_cmd_delete(cfd, len);
            break;
        case CMD_RELAUNCH:
            rc = handle_cmd_relaunch(cfd, len);
            break;
        default:
            if (len > 0) tcp_drain(cfd, len);
            rc = send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
            break;
        }
        if (rc != 0)
            break;
    }
}

static void poll_udp_discovery(int ufd, const char *ip_str)
{
    uint8_t rx[64];
    struct sockaddr_in peer;
    socklen_t plen = sizeof(peer);
    int n = recvfrom(ufd, rx, sizeof(rx) - 1, 0, (struct sockaddr *)&peer, &plen);
    if (n < 4)
        return;
    rx[n] = '\0';
    if (memcmp(rx, "OTA?", 4) != 0)
        return;

    char reply[96];
    int rlen = snprintf(reply, sizeof(reply), "OTA! %s %lu %lu %lu\n",
                        ip_str,
                        (unsigned long)get_arch_num(),
                        (unsigned long)get_free_ram(),
                        (unsigned long)get_boot_size());
    if (rlen > 0)
        sendto(ufd, reply, (size_t)rlen, 0, (struct sockaddr *)&peer, plen);
}

static int ota_bind_sockets(int *ufd_out, int *lfd_out)
{
    int one = 1;
    int max_tries = g_relaunch_arg ? 30 : 3;

    for (int attempt = 0; attempt < max_tries; attempt++) {
        int ufd = socket(AF_INET, SOCK_DGRAM, 0);
        int lfd = -1;
        if (ufd >= 0) {
            setsockopt(ufd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
            struct sockaddr_in usa;
            memset(&usa, 0, sizeof(usa));
            usa.sin_family = AF_INET;
            usa.sin_port = OTA_PORT;
            usa.sin_addr.s_addr = 0;
            if (bind(ufd, (struct sockaddr *)&usa, sizeof(usa)) == 0) {
                lfd = socket(AF_INET, SOCK_STREAM, 0);
                if (lfd >= 0) {
                    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
                    struct sockaddr_in tsa;
                    memset(&tsa, 0, sizeof(tsa));
                    tsa.sin_family = AF_INET;
                    tsa.sin_port = OTA_PORT;
                    tsa.sin_addr.s_addr = 0;
                    if (bind(lfd, (struct sockaddr *)&tsa, sizeof(tsa)) == 0 &&
                        listen(lfd, 2) == 0) {
                        *ufd_out = ufd;
                        *lfd_out = lfd;
                        return 0;
                    }
                    close(lfd);
                }
            }
            close(ufd);
        }
        if (attempt + 1 < max_tries) {
            if (ota_poll_ui())
                return -1;
            sleep_ticks(5);
        }
    }
    return -1;
}

static int ota_setup_network(int *ufd_out, int *lfd_out)
{
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    if (net_info(&inf) != 0 || !inf.present) {
        g_net_ready = 0;
        ota_set_status("No DaynaPORT network adapter detected.", 0, 1, 1);
        ota_log("ERROR: no DaynaPORT adapter detected.");
        return -1;
    }

    if (inf.ip == 0) {
        ota_set_status("Bringing up network (net up)...", 0, 1, 1);
        ota_log("No IP address — running 'net up'...");
        char *nargv[3] = { "net", "up", NULL };
        crisp_spawnp("net", 2, nargv, 1);
        memset(&inf, 0, sizeof(inf));
        net_info(&inf);
        if (inf.ip == 0) {
            g_net_ready = 0;
            ota_set_status("No IP address. Configure Wi-Fi/Ethernet.", 0, 1, 1);
            ota_log("ERROR: still no IP address.");
            return -1;
        }
    }

    net_format_ip(inf.ip, g_ip_str, sizeof(g_ip_str));
    if (ota_bind_sockets(ufd_out, lfd_out) != 0) {
        g_net_ready = 0;
        ota_set_status("Failed to bind UDP/TCP port 4712.", 0, 1, 1);
        ota_log("ERROR: failed to bind port %d.", OTA_PORT);
        return -1;
    }

    g_net_ready = 1;
    ota_set_status("Connected, ready for updates", 0, 1, 1);
    return 0;
}

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "crisp-ota"))
        return 0;

    int force_gui = 0;
    int force_cli = 0;
    char open_arg[32];
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--gui") == 0)
            force_gui = 1;
        else if (strcmp(argv[i], "--cli") == 0)
            force_cli = 1;
        else if (strcmp(argv[i], "--relaunch") == 0)
            g_relaunch_arg = 1;
    }
    if (!force_gui && !force_cli) {
        open_arg[0] = '\0';
        if (ui_app_open_arg(open_arg, (int)sizeof(open_arg)) > 0 &&
            strcmp(open_arg, "--gui") == 0)
            force_gui = 1;
    }

    g_cli_mode = (force_gui && !force_cli) ? 0 : 1;

    /* Clean up any leftover temp boot image from an interrupted session */
    unlink(OTA_BOOT_TMP);

    g_io_buf = (uint8_t *)malloc(OTA_FLASH_CHUNK_SZ);
    g_comp_buf = (uint8_t *)malloc(OTA_FLASH_CHUNK_SZ);
    if (!g_io_buf || !g_comp_buf) {
        puts("crisp-ota: out of memory");
        return 1;
    }

    /* Daemons keep only stdio; inherited descriptors can fill the table. */
    for (int fd = 3; fd < 16; fd++)
        close(fd);

    if (!g_cli_mode) {
        if (ui_init() != 0 || ota_ui_begin() != 0) {
            if (g_win > 0)
                ota_ui_end();
            g_cli_mode = 1;
        }
    }

    int ufd = -1, lfd = -1;
    if (ota_setup_network(&ufd, &lfd) != 0 && g_cli_mode) {
        free(g_io_buf);
        free(g_comp_buf);
        return 1;
    }

    if (g_cli_mode) {
        uint32_t bsz = get_boot_size();
        puts("=== crisp-ota: over-the-network OS & app updater ===");
        printf("  IP   : %s  (UDP/TCP %d)\n", g_ip_str, OTA_PORT);
        printf("  Arch : 680%02lu  Free RAM: %lu KB  Boot: %s (%lu KB)\n",
               (unsigned long)(get_arch_num() % 100UL),
               (unsigned long)(get_free_ram() / 1024UL),
               bsz ? OTA_BOOT_PATH : "none",
               (unsigned long)(bsz / 1024UL));
        puts("  Host : python3 scripts/crisp-ota.py app <name> | apps | os | update");
        if (g_relaunch_arg)
            puts("  Relaunched updated crisp-ota — ready for updates.");
        puts("  Waiting for updates (press Ctrl-C to stop)...");
    } else if (g_net_ready) {
        if (g_relaunch_arg)
            ota_log("Relaunched updated crisp-ota — ready.");
        else
            ota_log("Listening on %s:%d (proto v%d).", g_ip_str, OTA_PORT, OTA_PROTO_VER);
    }

    while (!g_stop) {
        if (ota_poll_ui())
            break;

        if (!g_net_ready && g_retry_net) {
            g_retry_net = 0;
            if (ota_setup_network(&ufd, &lfd) == 0)
                ota_log("Listening on %s:%d (proto v%d).", g_ip_str, OTA_PORT, OTA_PROTO_VER);
        }

        if (g_net_ready) {
            for (int burst = 0; burst < 8 && sock_poll(ufd, 0) > 0; burst++)
                poll_udp_discovery(ufd, g_ip_str);

            if (sock_poll(lfd, 0) > 0) {
                struct sockaddr_in peer;
                socklen_t plen = sizeof(peer);
                int cfd = accept(lfd, (struct sockaddr *)&peer, &plen);
                if (cfd >= 0) {
                    char pip[16];
                    char cmsg[64];
                    net_format_ip(peer.sin_addr.s_addr, pip, sizeof(pip));
                    snprintf(cmsg, sizeof(cmsg), "Connected from %s", pip);
                    ota_set_status(cmsg, 0, 1, 1);
                    ota_log("Session connected from %s", pip);
                    g_sess_app[0] = '\0';
                    g_sess_files_ok = 0;
                    g_sess_app_count = 0;
                    g_sess_had_err = 0;
                    handle_tcp_session(cfd);
                    close(cfd);
                    if (!g_relaunch_pending) {
                        if (g_sess_had_err) {
                            ota_log("Session ended with errors.");
                            ota_set_status("Update failed -- check log.", 0, 1, 1);
                        } else if (g_sess_app_count == 1 && g_sess_app[0]) {
                            char done_msg[96];
                            snprintf(done_msg, sizeof(done_msg),
                                     "Updated %s successfully!", g_sess_app);
                            ota_log("Updated %s successfully. Safe to close OTA.", g_sess_app);
                            ota_set_status(done_msg, 1, 1, 1);
                        } else if (g_sess_files_ok > 0) {
                            char done_msg[96];
                            snprintf(done_msg, sizeof(done_msg),
                                     "Updated %d file(s) successfully!", g_sess_files_ok);
                            ota_log("Updated %d file(s) successfully. Safe to close OTA.", g_sess_files_ok);
                            ota_set_status(done_msg, 1, 1, 1);
                        } else {
                            ota_log("Session closed.");
                            ota_set_status("Connected, ready for updates", 0, 1, 1);
                        }
                    }
                }
            }
        }
        sleep_ticks(1);
    }

    if (lfd >= 0)
        close(lfd);
    if (ufd >= 0)
        close(ufd);

    if (!g_cli_mode) {
        ota_ui_end();
        ui_shutdown();
    }

    free(g_io_buf);
    free(g_comp_buf);

    if (g_relaunch_pending && g_relaunch_path[0]) {
        char *rargv[4];
        int rargc = 0;
        rargv[rargc++] = g_relaunch_path;
        rargv[rargc++] = "--relaunch";
        if (g_cli_mode)
            rargv[rargc++] = "--cli";
        else
            rargv[rargc++] = "--gui";
        rargv[rargc] = NULL;
        crisp_spawn_detached(g_relaunch_path, rargc, rargv);
    }

    return 0;
}
