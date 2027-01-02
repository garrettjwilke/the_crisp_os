/* /bin/tee — read stdin and write to stdout and files */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    int append = 0, i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (strcmp(argv[i], "-a") == 0) append = 1;
        i++;
    }

    int fds[8];
    int nfds = 0;
    for (; i < argc && nfds < 8; i++) {
        int fd = open(argv[i], O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC), 0644);
        if (fd < 0) {
            printf("tee: cannot open %s\n", argv[i]);
            continue;
        }
        if (append)
            lseek(fd, 0, SEEK_END);
        fds[nfds++] = fd;
    }

    char buf[512];
    ssize_t n;
    while ((n = read(STDIN_FILENO, buf, sizeof(buf))) > 0) {
        (void)write(STDOUT_FILENO, buf, (size_t)n);
        for (int k = 0; k < nfds; k++)
            (void)write(fds[k], buf, (size_t)n);
    }
    for (int k = 0; k < nfds; k++)
        close(fds[k]);
    return 0;
}
