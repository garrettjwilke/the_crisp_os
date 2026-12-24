/* the crisp OS — POSIX <netdb.h> */
#ifndef _CRISP_NETDB_H
#define _CRISP_NETDB_H

#include <stdint.h>
#include <netinet/in.h>

struct hostent {
    char  *h_name;
    char **h_aliases;
    int    h_addrtype;
    int    h_length;
    char **h_addr_list;
#define h_addr h_addr_list[0]
};

struct hostent *gethostbyname(const char *name);
int gethostbyname_r_ip(const char *name, uint32_t *ip_out);

#endif
