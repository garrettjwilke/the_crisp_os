/*
 * Compat shim for ports/nugsurf/src/http.c:
 * Maps select() on a single socket to Crisp OS's sock_poll() and defines
 * SO_RCVTIMEO/SO_SNDTIMEO so http.c compiles cleanly against libcrisp.a.
 */
#ifndef CRISP_BROWSER_COMPAT_SYS_TIME_H
#define CRISP_BROWSER_COMPAT_SYS_TIME_H

#include_next <sys/time.h>
#include <sys/socket.h>
#include <crisp_net.h>

#ifndef SO_RCVTIMEO
#define SO_RCVTIMEO 20
#endif
#ifndef SO_SNDTIMEO
#define SO_SNDTIMEO 21
#endif

typedef struct {
    int fd;
} fd_set;

#define FD_ZERO(s)      do { (s)->fd = -1; } while (0)
#define FD_SET(f, s)    do { (s)->fd = (f); } while (0)
#define FD_ISSET(f, s)  ((s)->fd == (f))

static inline int select(int nfds, fd_set *rfds, fd_set *wfds,
                         fd_set *efds, struct timeval *tv)
{
    int ticks = 30;
    (void)nfds;
    (void)wfds;
    (void)efds;
    if (!rfds || rfds->fd < 0)
        return 0;
    if (tv) {
        long ms = (long)tv->tv_sec * 1000L + (long)(tv->tv_usec / 1000L);
        if (ms <= 0)
            ticks = 1;
        else
            ticks = (int)((ms * 60L + 999L) / 1000L);
        if (ticks < 1)
            ticks = 1;
    }
    return sock_poll(rfds->fd, ticks);
}

#endif /* CRISP_BROWSER_COMPAT_SYS_TIME_H */
