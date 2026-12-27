/*
 * /bin/dhcp — request an IPv4 lease on dp0
 */
#include <crisp_user.h>

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    if (net_info(&inf) != 0 || !inf.present) {
        puts("dhcp: no DaynaPORT adapter");
        return 1;
    }
    puts("dhcp: requesting lease on dp0...");
    if (net_dhcp_start() != 0) {
        puts("dhcp: start failed");
        return 1;
    }
    if (net_dhcp_wait(300) != 0) {
        puts("dhcp: timeout");
        return 1;
    }
    net_info(&inf);
    char ip[16], gw[16], dns[16];
    net_format_ip(inf.ip, ip, sizeof(ip));
    net_format_ip(inf.gateway, gw, sizeof(gw));
    net_format_ip(inf.dns, dns, sizeof(dns));
    printf("dhcp: bound %s  gateway %s  dns %s\n", ip, gw, dns);
    return 0;
}
