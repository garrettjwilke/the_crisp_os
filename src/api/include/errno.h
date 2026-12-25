/* the crisp OS — POSIX <errno.h> */
#ifndef _CRISP_ERRNO_H
#define _CRISP_ERRNO_H

extern int errno;

#define EPERM    1
#define ENOENT   2
#define ESRCH    3
#define EINTR    4
#define EAGAIN   11
#define EIO      5
#define EBADF    9
#define ENOMEM   12
#define EACCES   13
#define EEXIST   17
#define ENOTDIR  20
#define EISDIR   21
#define EINVAL   22
#define ENOSPC   28
#define ENOTTY   25
#define ENOSYS   38

#endif
