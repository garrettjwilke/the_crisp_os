/*
 * /bin/ping — ICMP echo with round-trip timing
 */
#include <crisp_user.h>

static uint16_t icmp_cksum(const uint8_t *p, int len)
{
    uint32_t sum = 0;
    while (len > 1) {
        sum += ((uint16_t)p[0] << 8) | p[1];
        p += 2;
        len -= 2;
    }
    if (len)
        sum += (uint16_t)p[0] << 8;
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        puts("usage: ping <host> [count]");
        return 1;
    }
    int count = (argc >= 3) ? atoi(argv[2]) : 4;
    if (count <= 0)
        count = 4;

    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    if (!inf.present || inf.ip == 0) {
        puts("ping: network is down (try: net up)");
        return 1;
    }

    uint32_t dst = 0;
    if (net_parse_ip(argv[1], &dst) != 0) {
        if (net_dns(argv[1], &dst) != 0) {
            printf("ping: cannot resolve %s\n", argv[1]);
            return 1;
        }
    }
    char dip[16];
    net_format_ip(dst, dip, sizeof(dip));

    int fd = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
    if (fd < 0) {
        puts("ping: socket failed");
        return 1;
    }

    printf("PING %s (%s)\n", argv[1], dip);
    int ok = 0;
    uint16_t id = (uint16_t)getpid();
    for (int seq = 1; seq <= count; seq++) {
        uint8_t pkt[32];
        memset(pkt, 0, sizeof(pkt));
        pkt[0] = 8; /* echo request */
        pkt[4] = (uint8_t)(id >> 8);
        pkt[5] = (uint8_t)id;
        pkt[6] = (uint8_t)(seq >> 8);
        pkt[7] = (uint8_t)seq;
        memcpy(pkt + 8, "crisp", 5);
        uint16_t c = icmp_cksum(pkt, 16);
        pkt[2] = (uint8_t)(c >> 8);
        pkt[3] = (uint8_t)c;

        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = dst;
        uint32_t t0 = get_ticks();
        if (sendto(fd, pkt, 16, 0, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
            printf("ping: send failed\n");
            continue;
        }

        int got = 0;
        if (sock_poll(fd, 120) > 0) {
            uint8_t rx[128];
            struct sockaddr_in from;
            memset(&from, 0, sizeof(from));
            int n = recvfrom(fd, rx, sizeof(rx), 0, (struct sockaddr *)&from, NULL);
            if (n >= 8 && rx[0] == 0) {
                uint32_t dt = get_ticks() - t0;
                char sip[16];
                net_format_ip(from.sin_addr.s_addr ? from.sin_addr.s_addr : dst, sip, sizeof(sip));
                printf("%d bytes from %s: icmp_seq=%d time=%u ticks\n", n, sip, seq, dt);
                ok++;
                got = 1;
            }
        }
        if (!got)
            printf("Request timeout for icmp_seq %d\n", seq);
    }
    close(fd);
    printf("%d packets transmitted, %d received\n", count, ok);
    return ok ? 0 : 1;
}
