/*
 * /bin/ifconfig — view or set dp0 address, netmask, and gateway
 */
#include <crisp_user.h>

static void show(void)
{
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    if (net_info(&inf) != 0 || !inf.present) {
        puts("ifconfig: no DaynaPORT adapter");
        return;
    }
    char ip[16], mask[16], gw[16];
    net_format_ip(inf.ip, ip, sizeof(ip));
    net_format_ip(inf.netmask, mask, sizeof(mask));
    net_format_ip(inf.gateway, gw, sizeof(gw));
    printf("%s: flags=%s%s  SCSI ID %u\n", inf.name,
           inf.up ? "UP" : "DOWN", inf.link ? ",LINK" : "", inf.scsi_id);
    printf("      ether %02x:%02x:%02x:%02x:%02x:%02x\n",
           inf.mac[0], inf.mac[1], inf.mac[2], inf.mac[3], inf.mac[4], inf.mac[5]);
    printf("      inet %s  netmask %s  gateway %s\n", ip, mask, gw);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        show();
        return 0;
    }
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);

    sys_netif_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.up = 1;
    cfg.ip = inf.ip;
    cfg.netmask = inf.netmask ? inf.netmask : 0xFFFFFF00UL;
    cfg.gateway = inf.gateway;
    cfg.dns = inf.dns;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "up") == 0)
            cfg.up = 1;
        else if (strcmp(argv[i], "down") == 0)
            cfg.up = 0;
        else if (strcmp(argv[i], "inet") == 0 && i + 1 < argc)
            net_parse_ip(argv[++i], &cfg.ip);
        else if (strcmp(argv[i], "netmask") == 0 && i + 1 < argc)
            net_parse_ip(argv[++i], &cfg.netmask);
        else if (strcmp(argv[i], "gateway") == 0 && i + 1 < argc)
            net_parse_ip(argv[++i], &cfg.gateway);
        else if (strchr(argv[i], '.'))
            net_parse_ip(argv[i], &cfg.ip);
    }
    if (net_cfg(&cfg) != 0) {
        puts("ifconfig: failed");
        return 1;
    }
    show();
    return 0;
}
