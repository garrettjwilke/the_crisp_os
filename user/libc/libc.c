/*
 * the crisp OS — tiny userland libc
 */
#include <stdarg.h>
#include "crisp_user.h"

void exit(int code) { sys_call1(SYS_EXIT, (uint32_t)code); for (;;) {} }
int  read(int fd, void *buf, uint32_t len) { return sys_call3(SYS_READ, (uint32_t)fd, (uint32_t)(uintptr_t)buf, len); }
int  write(int fd, const void *buf, uint32_t len) { return sys_call3(SYS_WRITE, (uint32_t)fd, (uint32_t)(uintptr_t)buf, len); }
int  open(const char *path, int flags) { return sys_call2(SYS_OPEN, (uint32_t)(uintptr_t)path, (uint32_t)flags); }
int  close(int fd) { return sys_call1(SYS_CLOSE, (uint32_t)fd); }
int  getpid(void) { return sys_call0(SYS_GETPID); }
void yield(void) { sys_call0(SYS_YIELD); }
void sleep_ticks(uint32_t ticks) { sys_call1(SYS_SLEEP, ticks); }
uint32_t get_ticks(void) { return (uint32_t)sys_call0(SYS_TICKS); }
void *malloc(uint32_t size) { return (void *)(uintptr_t)sys_call1(SYS_MALLOC, size); }
void free(void *ptr) { sys_call1(SYS_FREE, (uint32_t)(uintptr_t)ptr); }
int  meminfo(sys_meminfo_t *out) { return sys_call1(SYS_MEMINFO, (uint32_t)(uintptr_t)out); }
int  spawn(const char *path, int argc, char **argv, bool wait) {
    return sys_call4(SYS_SPAWN, (uint32_t)(uintptr_t)path, (uint32_t)argc, (uint32_t)(uintptr_t)argv, wait ? 1U : 0U);
}

size_t strlen(const char *s)
{
    size_t n = 0;
    while (*s++)
        n++;
    return n;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

void putchar(char c)
{
    write(STDOUT_FD, &c, 1);
}

void puts(const char *s)
{
    write(STDOUT_FD, s, (uint32_t)strlen(s));
}

static void print_uint(uint32_t val, uint32_t base, int width, char pad)
{
    char buf[16];
    const char *digs = "0123456789abcdef";
    int n = 0;
    if (val == 0) {
        buf[n++] = '0';
    } else {
        while (val) {
            buf[n++] = digs[val % base];
            val /= base;
        }
    }
    while (n < width)
        buf[n++] = pad;
    while (n > 0)
        putchar(buf[--n]);
}

void printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            putchar(*fmt);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0;
        if (*fmt == '0') { pad = '0'; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        switch (*fmt) {
        case 'c': putchar((char)va_arg(ap, int)); break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            puts(s ? s : "(null)");
            break;
        }
        case 'd': {
            int32_t v = va_arg(ap, int32_t);
            if (v < 0) { putchar('-'); print_uint((uint32_t)(-v), 10, width > 0 ? width - 1 : 0, pad); }
            else print_uint((uint32_t)v, 10, width, pad);
            break;
        }
        case 'u': print_uint(va_arg(ap, uint32_t), 10, width, pad); break;
        case 'x': print_uint(va_arg(ap, uint32_t), 16, width, pad); break;
        case '%': putchar('%'); break;
        default:  putchar(*fmt); break;
        }
    }
    va_end(ap);
}
