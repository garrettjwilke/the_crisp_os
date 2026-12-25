/* the crisp OS — POSIX <sys/wait.h> */
#ifndef _CRISP_SYS_WAIT_H
#define _CRISP_SYS_WAIT_H

#include <unistd.h>

#define WNOHANG 1

pid_t wait(int *status);
pid_t waitpid(pid_t pid, int *status, int options);

#endif
