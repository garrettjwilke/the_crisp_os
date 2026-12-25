/* the crisp OS — POSIX <signal.h> */
#ifndef _CRISP_SIGNAL_H
#define _CRISP_SIGNAL_H

#include <unistd.h>

typedef void (*sighandler_t)(int);

#define SIGHUP   1
#define SIGINT   2
#define SIGQUIT  3
#define SIGKILL  9
#define SIGTERM 15
#define SIGCHLD 17
#define SIGWINCH 28

#define SIG_DFL ((sighandler_t)0)
#define SIG_IGN ((sighandler_t)1)

sighandler_t signal(int sig, sighandler_t handler);
int kill(int pid, int sig);
int raise(int sig);

#endif
