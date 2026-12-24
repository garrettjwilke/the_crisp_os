/*
 * /bin/nslookup — resolve a hostname with the configured DNS server
 */
#include <crisp_user.h>

int main(int argc, char **argv)
{
    if (argc < 2) {
        puts("usage: nslookup <hostname>");
        return 1;
    }
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    if (!inf.present || inf.ip == 0) {
        puts("nslookup: network is down (try: net up)");
        return 1;
    }
    uint32_t ip = 0;
    if (net_dns(argv[1], &ip) != 0) {
        printf("nslookup: cannot resolve %s\n", argv[1]);
        return 1;
    }
    char sip[16], dns[16];
    net_format_ip(ip, sip, sizeof(sip));
    net_format_ip(inf.dns, dns, sizeof(dns));
    printf("Server:  %s\n", dns);
    printf("Name:    %s\n", argv[1]);
    printf("Address: %s\n", sip);
    return 0;
}
