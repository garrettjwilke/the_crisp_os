/* the crisp OS — POSIX <termios.h> */
#ifndef _CRISP_TERMIOS_H
#define _CRISP_TERMIOS_H

#include <stdint.h>

#define NCCS 20

#define ICANON 0x0002U
#define ECHO   0x0008U
#define ISIG   0x0001U
#define IEXTEN 0x8000U
#define ICRNL  0x0100U
#define IXON   0x0200U
#define OPOST  0x0001U
#define CS8    0x0030U
#define BRKINT 0x0002U
#define INPCK  0x0010U
#define ISTRIP 0x0020U

#define VMIN  6
#define VTIME 5

#define TCSANOW   0
#define TCSADRAIN 1
#define TCSAFLUSH 2

#define TCGETS 0x5401UL
#define TCSETS 0x5402UL

typedef uint32_t tcflag_t;
typedef uint8_t  cc_t;
typedef uint32_t speed_t;

struct termios {
    tcflag_t c_iflag;
    tcflag_t c_oflag;
    tcflag_t c_cflag;
    tcflag_t c_lflag;
    cc_t     c_cc[NCCS];
};

int tcgetattr(int fd, struct termios *t);
int tcsetattr(int fd, int actions, const struct termios *t);
void cfmakeraw(struct termios *t);

#endif
