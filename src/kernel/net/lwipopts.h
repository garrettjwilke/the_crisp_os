/*
 * lwIP options for the crisp OS — IPv4 Ethernet, modest RAM for 4 MB Macs
 */
#ifndef LWIPOPTS_H
#define LWIPOPTS_H

#define NO_SYS                      1
#define SYS_LIGHTWEIGHT_PROT        0
#define LWIP_NETCONN                0
#define LWIP_SOCKET                 0
#define LWIP_NETIF_API              0

#define LWIP_IPV4                   1
#define LWIP_IPV6                   0
#define LWIP_ARP                    1
#define LWIP_ETHERNET               1
#define LWIP_ICMP                   1
#define LWIP_RAW                    1
#define LWIP_UDP                    1
#define LWIP_TCP                    1
#define LWIP_DHCP                   1
#define LWIP_DNS                    1
#define LWIP_IGMP                   0
#define LWIP_AUTOIP                 0
#define LWIP_ACD                    0

#include "kalloc.h"

#define MEM_ALIGNMENT               4
#define MEM_LIBC_MALLOC             1
#define MEMP_MEM_MALLOC             0
#define mem_clib_malloc(s)          kmalloc((uint32_t)(s))
#define mem_clib_free(p)            kfree(p)
#define mem_clib_calloc(n, s)       kzalloc((uint32_t)(n) * (uint32_t)(s))
#define MEM_SIZE                    (32 * 1024)
#define MEMP_NUM_PBUF               32
#define MEMP_NUM_UDP_PCB            6
#define MEMP_NUM_TCP_PCB            12
#define MEMP_NUM_TCP_PCB_LISTEN     2
#define MEMP_NUM_TCP_SEG            40
#define MEMP_NUM_REASSDATA          2
#define MEMP_NUM_ARP_QUEUE          4
#define PBUF_POOL_SIZE              24
#define PBUF_POOL_BUFSIZE           1536

#define TCP_MSS                     1460
#define TCP_SND_BUF                 (16 * TCP_MSS)
#define TCP_WND                     (16 * TCP_MSS)
#define TCP_SND_QUEUELEN            32
#define LWIP_WND_SCALE              0

#define LWIP_NETIF_HOSTNAME         1
#define LWIP_NETIF_STATUS_CALLBACK  0
#define LWIP_DHCP_DOES_ACD_CHECK    0
#define ETHARP_SUPPORT_STATIC_ENTRIES 0

#define DNS_MAX_SERVERS             2
#define SO_REUSE                    1

#define LWIP_STATS                  1
#define LWIP_STATS_DISPLAY          0
#define LINK_STATS                  1
#define ETHARP_STATS                0
#define IP_STATS                    1
#define IPFRAG_STATS                0
#define ICMP_STATS                  0
#define IGMP_STATS                  0
#define UDP_STATS                   1
#define TCP_STATS                   1
#define MEM_STATS                   0
#define MEMP_STATS                  1
#define SYS_STATS                   0
#define MIB2_STATS                  0
#define LWIP_DEBUG                  0

#define CHECKSUM_GEN_IP             1
#define CHECKSUM_GEN_UDP            1
#define CHECKSUM_GEN_TCP            1
#define CHECKSUM_GEN_ICMP           1
#define CHECKSUM_CHECK_IP           1
#define CHECKSUM_CHECK_UDP          1
#define CHECKSUM_CHECK_TCP          1
#define CHECKSUM_CHECK_ICMP         1

#endif /* LWIPOPTS_H */
