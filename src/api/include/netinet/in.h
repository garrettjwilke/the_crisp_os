/* the crisp OS — POSIX <netinet/in.h> */
#ifndef _CRISP_NETINET_IN_H
#define _CRISP_NETINET_IN_H

#include <stdint.h>
#include <sys/socket.h>

#define IPPROTO_IP    0
#define IPPROTO_ICMP  1
#define IPPROTO_TCP   6
#define IPPROTO_UDP   17

#define INADDR_ANY       0x00000000UL
#define INADDR_BROADCAST 0xFFFFFFFFUL
#define INADDR_LOOPBACK  0x7F000001UL

typedef uint32_t in_addr_t;
typedef uint16_t in_port_t;

struct in_addr {
    in_addr_t s_addr;
};

struct sockaddr_in {
    sa_family_t    sin_family;
    in_port_t      sin_port;
    struct in_addr sin_addr;
    char           sin_zero[8];
};

uint16_t htons(uint16_t x);
uint16_t ntohs(uint16_t x);
uint32_t htonl(uint32_t x);
uint32_t ntohl(uint32_t x);

#endif
