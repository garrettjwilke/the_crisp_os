/* the crisp OS — POSIX <sys/ioctl.h> */
#ifndef _CRISP_SYS_IOCTL_H
#define _CRISP_SYS_IOCTL_H

#include <stdint.h>

#define TIOCGWINSZ       0x5413UL
#define TIOCSWINSZ       0x5414UL
#define TCGETS           0x5401UL
#define TCSETS           0x5402UL
#define CRISP_TTY_RAW    0x5480UL
#define CRISP_TTY_COOKED 0x5481UL
#define CRISP_PTY_INDEX  0x5482UL

struct winsize {
    uint16_t ws_row;
    uint16_t ws_col;
    uint16_t ws_xpixel;
    uint16_t ws_ypixel;
};

int ioctl(int fd, unsigned long request, ...);

#endif
