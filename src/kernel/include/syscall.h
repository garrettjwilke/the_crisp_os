/*
 * the crisp kernel — TRAP #0 Unix/POSIX syscall numbers & shared ABI structs
 */
#ifndef THE_CRISP_SYSCALL_H
#define THE_CRISP_SYSCALL_H

#include <stdint.h>

#define SYS_EXIT     1
#define SYS_READ     2
#define SYS_WRITE    3
#define SYS_OPEN     4
#define SYS_CLOSE    5
#define SYS_LSEEK    6
#define SYS_STAT     7
#define SYS_READDIR  8
#define SYS_MKDIR    9
#define SYS_UNLINK   10
#define SYS_GETCWD   11
#define SYS_CHDIR    12
#define SYS_GETPID   13
#define SYS_YIELD    14
#define SYS_SLEEP    15
#define SYS_TICKS    16
#define SYS_MALLOC   17
#define SYS_FREE     18
#define SYS_MEMINFO  19
#define SYS_SPAWN    20
#define SYS_GETENV   21
#define SYS_SETENV   22
#define SYS_UNSETENV 23
#define SYS_ENV_AT   24
#define SYS_IOCTL    25
#define SYS_STATFS   26
#define SYS_MOUNT    27
#define SYS_UMOUNT   28
#define SYS_REBOOT   29
#define SYS_PIPE     30

/* Standard file descriptors */
#define STDIN_FD     0
#define STDOUT_FD    1
#define STDERR_FD    2

/* ioctl requests */
#define TIOCGWINSZ       0x5413UL
#define CRISP_TTY_RAW    0x5480UL
#define CRISP_TTY_COOKED 0x5481UL

typedef struct {
    uint16_t ws_row;
    uint16_t ws_col;
    uint16_t ws_xpixel;
    uint16_t ws_ypixel;
} crisp_winsize_t;

/* CRX1 relocatable executable header (32 bytes, big-endian) */
#define CRX1_MAGIC   0x43525831UL  /* "CRX1" */

typedef struct {
    uint32_t magic;        /* CRX1_MAGIC ("CRX1") */
    uint32_t text_size;    /* .text + .rodata size */
    uint32_t data_size;    /* .data size */
    uint32_t bss_size;     /* .bss size (zero-filled on load) */
    uint32_t entry_off;    /* entry offset from image base */
    uint32_t reloc_count;  /* number of 32-bit R_68K_32 offsets after data */
    uint32_t stack_size;   /* stack size in bytes (default 8192) */
    uint32_t flags;        /* 0 = console app, 1 = GUI app */
} crx1_hdr_t;

typedef struct {
    uint32_t total_bytes;
    uint32_t used_bytes;
    uint32_t free_bytes;
    uint32_t alloc_count;
} sys_meminfo_t;

#endif /* THE_CRISP_SYSCALL_H */
