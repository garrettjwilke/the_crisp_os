/*
 * /bin/nc — simple TCP client
 */
#include <crisp_user.h>

int main(int argc, char **argv)
{
    if (argc < 3) {
        puts("usage: nc <host> <port> [message]");
        return 1;
    }
    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    net_info(&inf);
    if (!inf.present || inf.ip == 0) {
        puts("nc: network is down (try: net up)");
        return 1;
    }

    uint32_t ip = 0;
    if (net_parse_ip(argv[1], &ip) != 0 && net_dns(argv[1], &ip) != 0) {
        printf("nc: cannot resolve %s\n", argv[1]);
        return 1;
    }
    int port = atoi(argv[2]);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        puts("nc: socket failed");
        return 1;
    }
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = (uint16_t)port;
    sa.sin_addr.s_addr = ip;
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        printf("nc: connect to %s:%d failed\n", argv[1], port);
        close(fd);
        return 1;
    }
    printf("nc: connected to %s:%d\n", argv[1], port);

    if (argc >= 4) {
        write(fd, argv[3], strlen(argv[3]));
        write(fd, "\n", 1);
    }

    uint32_t t0 = get_ticks();
    while ((get_ticks() - t0) < 180) {
        char buf[128];
        int n = recv(fd, buf, sizeof(buf) - 1, 0);
        if (n > 0) {
            buf[n] = '\0';
            fputs(buf, stdout);
            t0 = get_ticks();
        } else if (n == 0) {
            break;
        }
    }
    close(fd);
    puts("");
    return 0;
}
