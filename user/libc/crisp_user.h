/*
 * the crisp OS — userland tiny libc header (TRAP #0 syscall wrappers)
 */
#ifndef THE_CRISP_USER_H
#define THE_CRISP_USER_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "../../kernel/include/syscall.h"

/* Raw TRAP #0 syscall wrappers */
int32_t sys_call0(uint32_t num);
int32_t sys_call1(uint32_t num, uint32_t a1);
int32_t sys_call2(uint32_t num, uint32_t a1, uint32_t a2);
int32_t sys_call3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);
int32_t sys_call4(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);

/* Unix-like API */
void     exit(int code);
int      read(int fd, void *buf, uint32_t len);
int      write(int fd, const void *buf, uint32_t len);
int      open(const char *path, int flags);
int      close(int fd);
int      getpid(void);
void     yield(void);
void     sleep_ticks(uint32_t ticks);
uint32_t get_ticks(void);
void    *malloc(uint32_t size);
void     free(void *ptr);
int      meminfo(sys_meminfo_t *out);
int      spawn(const char *path, int argc, char **argv, bool wait);

/* Formatted output & strings */
void     putchar(char c);
void     puts(const char *s);
void     printf(const char *fmt, ...);
size_t   strlen(const char *s);
int      strcmp(const char *a, const char *b);

#endif /* THE_CRISP_USER_H */
