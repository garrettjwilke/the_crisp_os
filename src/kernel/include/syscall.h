/*
 * the crisp kernel — TRAP #0 Unix/POSIX syscall numbers & shared ABI structs
 */
#ifndef THE_CRISP_SYSCALL_H
#define THE_CRISP_SYSCALL_H

#include <stdint.h>

#define SYS_EXIT     1
#define SYS_READ     2
#define SYS_WRITE    3
#define SYS_OPEN     4
#define SYS_CLOSE    5
#define SYS_LSEEK    6
#define SYS_STAT     7
#define SYS_READDIR  8
#define SYS_MKDIR    9
#define SYS_UNLINK   10
#define SYS_GETCWD   11
#define SYS_CHDIR    12
#define SYS_GETPID   13
#define SYS_YIELD    14
#define SYS_SLEEP    15
#define SYS_TICKS    16
#define SYS_MALLOC   17
#define SYS_FREE     18
#define SYS_MEMINFO  19
#define SYS_SPAWN    20
#define SYS_GETENV   21
#define SYS_SETENV   22
#define SYS_UNSETENV 23
#define SYS_ENV_AT   24
#define SYS_IOCTL    25
#define SYS_STATFS   26
#define SYS_MOUNT    27
#define SYS_UMOUNT   28
#define SYS_REBOOT      29
#define SYS_PIPE        30
#define SYS_HWINFO      31
#define SYS_CACHE_BENCH 32
#define SYS_FPU_TEST    33
#define SYS_SOCKET      34
#define SYS_CONNECT     35
#define SYS_BIND        36
#define SYS_LISTEN      37
#define SYS_ACCEPT      38
#define SYS_SENDTO      39
#define SYS_RECVFROM    40
#define SYS_SETSOCKOPT  41
#define SYS_POLLSOCK    42
#define SYS_NETINFO     43
#define SYS_NETCFG      44
#define SYS_NETDHCP     45
#define SYS_NETDNS      46
#define SYS_WIFI_SCAN   47
#define SYS_WIFI_JOIN   48
#define SYS_WIFI_INFO   49
#define SYS_GETDENTS    50
#define SYS_DUP         51
#define SYS_DUP2        52
#define SYS_WAIT        53
#define SYS_KILL        54
#define SYS_SIGNAL      55
#define SYS_RENAME      56
#define SYS_RMDIR       57
#define SYS_CHMOD       58
#define SYS_SYMLINK     59
#define SYS_READLINK    60
#define SYS_TIME        61
#define SYS_ISATTY      62
#define SYS_PROCLIST    63
#define SYS_MOUNTLIST   64
#define SYS_FTRUNCATE   65
#define SYS_SETTIME     66
#define SYS_SPAWNFD     67
#define SYS_PROCTAB     68
#define SYS_REALLOC     69
#define SYS_NETSTATS    70
#define SYS_POWEROFF    71
#define SYS_GETRANDOM   72
#define SYS_DISKCTL     73

#define SOCK_FD_BASE    32
#define SOCK_FD_COUNT   16

/* Standard file descriptors */
#define STDIN_FD     0
#define STDOUT_FD    1
#define STDERR_FD    2

/* ioctl requests */
#define TIOCGWINSZ       0x5413UL
#define TIOCSWINSZ       0x5414UL
#define TCGETS           0x5401UL
#define TCSETS           0x5402UL
#define CRISP_TTY_RAW    0x5480UL
#define CRISP_TTY_COOKED 0x5481UL
#define CRISP_PTY_INDEX  0x5482UL

typedef struct {
    uint16_t ws_row;
    uint16_t ws_col;
    uint16_t ws_xpixel;
    uint16_t ws_ypixel;
} crisp_winsize_t;

/* CRX1 relocatable executable header (32 bytes, big-endian) */
#define CRX1_MAGIC   0x43525831UL  /* "CRX1" */

typedef struct {
    uint32_t magic;        /* CRX1_MAGIC ("CRX1") */
    uint32_t text_size;    /* .text + .rodata size */
    uint32_t data_size;    /* .data size */
    uint32_t bss_size;     /* .bss size (zero-filled on load) */
    uint32_t entry_off;    /* entry offset from image base */
    uint32_t reloc_count;  /* number of 32-bit R_68K_32 offsets after data */
    uint32_t stack_size;   /* stack size in bytes (default 8192) */
    uint32_t flags;        /* 0 = console app, 1 = GUI app */
} crx1_hdr_t;

typedef struct {
    uint32_t total_bytes;
    uint32_t used_bytes;
    uint32_t free_bytes;
    uint32_t alloc_count;
} sys_meminfo_t;

typedef struct {
    uint16_t pid;
    uint16_t ppid;
    uint8_t  state;
    uint8_t  pad;
    uint32_t ticks;
    uint32_t ram;
    char     name[16];
} sys_procinfo_t;

typedef struct {
    const char *path;
    int         argc;
    char      **argv;
    int         wait;
    int         in_fd;
    int         out_fd;
    int         err_fd;
} sys_spawnfd_t;

#include "disk.h"

typedef struct {
    uint8_t  is_68020;
    uint8_t  radius_present;
    uint8_t  sram_active;
    uint8_t  has_fpu;
    uint16_t rom_version;
    uint16_t pad;
    uint32_t memtop;
    char     board_name[36];
    char     rom_date[12];
    uint8_t  boot_from_floppy;
    uint8_t  boot_from_ramdisk;
    uint8_t  boot_menu_hotkey;
    uint8_t  pad2;
} sys_hwinfo_t;

typedef struct {
    uint32_t icache_off_ticks;
    uint32_t icache_on_ticks;
    uint32_t sram_off_ticks;
    uint32_t sram_on_ticks;
    uint8_t  sram_integrity_ok;
    uint8_t  pad[3];
} sys_cache_bench_t;

typedef struct {
    uint8_t  fpu_present;
    uint8_t  add_mul_ok;
    uint8_t  sqrt_ok;
    uint8_t  pad;
    int32_t  add_mul_val;  /* expected: 3 * 7 + 4 = 25 */
    int32_t  sqrt_val;     /* expected: sqrt(144) = 12 */
} sys_fpu_test_t;

typedef struct {
    uint8_t  present;
    uint8_t  up;
    uint8_t  link;
    uint8_t  wifi;
    uint8_t  wifi_known; /* BlueSCSI Wi-Fi probe has completed */
    uint8_t  scsi_id;
    uint8_t  dhcp;       /* 1 = DHCP bound */
    uint8_t  mac[6];
    uint32_t ip;
    uint32_t netmask;
    uint32_t gateway;
    uint32_t dns;
    char     name[8];
} sys_netif_info_t;

typedef struct {
    uint32_t ip;
    uint32_t netmask;
    uint32_t gateway;
    uint32_t dns;
    uint8_t  up;
    uint8_t  use_dhcp;
    uint8_t  pad[2];
} sys_netif_cfg_t;

typedef struct {
    char    ssid[64];
    int8_t  rssi;
    uint8_t channel;
    uint8_t flags;
    uint8_t pad;
    uint8_t bssid[6];
} sys_wifi_ap_t;

typedef struct {
    char    ssid[64];
    char    key[64];
    uint8_t channel;
    uint8_t pad[3];
} sys_wifi_join_t;

#define NET_DBG_EVENTS_MAX 32

#define NET_EV_SCSI_RESET       1
#define NET_EV_SCSI_TIMEOUT     2
#define NET_EV_SCSI_SEL_FAIL    3
#define NET_EV_DP_RX_DROP       4
#define NET_EV_DP_TRUNC         5
#define NET_EV_DP_TX_ERR        6
#define NET_EV_LWIP_PBUF_FAIL   7
#define NET_EV_TCP_BACKPRESSURE 8
#define NET_EV_TCP_ERR          9
#define NET_EV_SOCK_TIMEOUT     10

typedef struct {
    uint32_t tick;
    uint8_t  kind;
    uint8_t  code;
    uint16_t val;
} sys_netevent_t;

typedef struct {
    uint32_t uptime_ticks;
    uint32_t reset_ticks;

    /* SCSI layer (scsi_xfer) */
    uint32_t scsi_xfer_calls;
    uint32_t scsi_select_fails;
    uint32_t scsi_phase_timeouts;
    uint32_t scsi_bus_resets;
    uint32_t scsi_bytes_in;
    uint32_t scsi_bytes_out;
    uint32_t scsi_xfer_ticks_total;
    uint32_t scsi_xfer_ticks_max;

    /* DaynaPORT driver */
    uint32_t dp_read6_calls;
    uint32_t dp_read6_empty;
    uint32_t dp_read6_multi;
    uint32_t dp_rx_frames;
    uint32_t dp_rx_bytes;
    uint32_t dp_rx_queue_drops;
    uint32_t dp_rx_malformed;
    uint32_t dp_tx_frames;
    uint32_t dp_tx_bytes;
    uint32_t dp_tx_errors;
    uint32_t dp_last_scsi_status;

    /* Kernel net / socket layer */
    uint32_t net_poll_calls;
    uint32_t net_pbuf_alloc_fails;
    uint32_t net_input_drops;
    uint32_t sock_tcp_backpressure;
    uint32_t sock_tcp_tx_retries;
    uint32_t sock_tcp_err_resets;
    uint32_t sock_recv_timeouts;

    /* lwIP stats */
    uint32_t lwip_link_xmit;
    uint32_t lwip_link_recv;
    uint32_t lwip_link_drop;
    uint32_t lwip_ip_xmit;
    uint32_t lwip_ip_recv;
    uint32_t lwip_ip_drop;
    uint32_t lwip_ip_chkerr;
    uint32_t lwip_tcp_xmit;
    uint32_t lwip_tcp_recv;
    uint32_t lwip_tcp_drop;
    uint32_t lwip_tcp_chkerr;
    uint32_t lwip_tcp_rterr;
    uint32_t lwip_tcp_memerr;
    uint32_t lwip_tcp_err;
    uint32_t lwip_udp_xmit;
    uint32_t lwip_udp_recv;
    uint32_t lwip_udp_drop;
    uint32_t lwip_udp_chkerr;
    uint32_t lwip_mem_used;
    uint32_t lwip_mem_max;
    uint32_t lwip_mem_err;
    uint32_t lwip_pbuf_used;
    uint32_t lwip_pbuf_max;
    uint32_t lwip_pbuf_err;

    /* Anomaly event ring (chronological order, newest last) */
    uint32_t event_total;
    uint32_t event_count;
    sys_netevent_t events[NET_DBG_EVENTS_MAX];

    /* Microsecond profiling (VIA Timer 1 @ 783.36 kHz) */
    uint32_t scsi_sel_us;
    uint32_t scsi_data_in_us;
    uint32_t scsi_data_out_us;
    uint32_t scsi_wait_us;
    uint32_t net_rx_cpu_us;
    uint32_t net_tx_cpu_us;
} sys_netstats_t;

#endif /* THE_CRISP_SYSCALL_H */
