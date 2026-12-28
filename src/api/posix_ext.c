/*
 * the crisp OS — extra POSIX libc helpers for porting
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <termios.h>
#include <signal.h>
#include <time.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <getopt.h>
#include <crisp_help.h>
#include "syscall.h"

extern int32_t sys_call0(uint32_t num);
extern int32_t sys_call1(uint32_t num, uint32_t a1);
extern int32_t sys_call2(uint32_t num, uint32_t a1, uint32_t a2);
extern int32_t sys_call3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);

char *optarg = NULL;
int   optind = 1;
int   opterr = 1;
int   optopt = 0;
static int g_optpos = 1;

int dup(int fd)
{
    return sys_call1(SYS_DUP, (uint32_t)fd);
}

int dup2(int oldfd, int newfd)
{
    return sys_call2(SYS_DUP2, (uint32_t)oldfd, (uint32_t)newfd);
}

int rmdir(const char *pathname)
{
    return sys_call1(SYS_RMDIR, (uint32_t)(uintptr_t)pathname);
}

int rename(const char *oldpath, const char *newpath)
{
    return sys_call2(SYS_RENAME, (uint32_t)(uintptr_t)oldpath, (uint32_t)(uintptr_t)newpath);
}

int symlink(const char *target, const char *linkpath)
{
    return sys_call2(SYS_SYMLINK, (uint32_t)(uintptr_t)target, (uint32_t)(uintptr_t)linkpath);
}

int readlink(const char *path, char *buf, size_t cap)
{
    return sys_call3(SYS_READLINK, (uint32_t)(uintptr_t)path, (uint32_t)(uintptr_t)buf, (uint32_t)cap);
}

int chmod(const char *pathname, uint32_t mode)
{
    return sys_call2(SYS_CHMOD, (uint32_t)(uintptr_t)pathname, mode);
}

int statfs(const char *path, struct statfs *out)
{
    return sys_call2(SYS_STATFS, (uint32_t)(uintptr_t)path, (uint32_t)(uintptr_t)out);
}

int mount(const char *dev, const char *mountpoint, const char *fstype)
{
    return sys_call3(SYS_MOUNT, (uint32_t)(uintptr_t)dev,
                     (uint32_t)(uintptr_t)mountpoint, (uint32_t)(uintptr_t)fstype);
}

int umount(const char *mountpoint)
{
    return sys_call1(SYS_UMOUNT, (uint32_t)(uintptr_t)mountpoint);
}

int isatty(int fd)
{
    return sys_call1(SYS_ISATTY, (uint32_t)fd) == 1;
}

int ftruncate(int fd, off_t length)
{
    if (length < 0)
        return -1;
    return sys_call2(SYS_FTRUNCATE, (uint32_t)fd, (uint32_t)length);
}

pid_t waitpid(pid_t pid, int *status, int options)
{
    return (pid_t)sys_call3(SYS_WAIT, (uint32_t)pid, (uint32_t)(uintptr_t)status,
                            (uint32_t)options);
}

pid_t wait(int *status)
{
    return waitpid(-1, status, 0);
}

sighandler_t signal(int sig, sighandler_t handler)
{
    int32_t prev = sys_call2(SYS_SIGNAL, (uint32_t)sig, (uint32_t)(uintptr_t)handler);
    if (prev < 0)
        return SIG_DFL;
    return (sighandler_t)(uintptr_t)prev;
}

int kill(int pid, int sig)
{
    return sys_call2(SYS_KILL, (uint32_t)pid, (uint32_t)sig);
}

int raise(int sig)
{
    return kill((int)getpid(), sig);
}

int tcgetattr(int fd, struct termios *t)
{
    (void)fd;
    return ioctl(0, TCGETS, t);
}

int tcsetattr(int fd, int actions, const struct termios *t)
{
    (void)fd;
    (void)actions;
    return ioctl(0, TCSETS, t);
}

void cfmakeraw(struct termios *t)
{
    if (!t)
        return;
    t->c_iflag &= ~(ICRNL | IXON);
    t->c_oflag &= ~OPOST;
    t->c_lflag &= ~(ECHO | ICANON | ISIG);
    t->c_cc[VMIN] = 1;
    t->c_cc[VTIME] = 0;
}

time_t time(time_t *t)
{
    time_t now = (time_t)sys_call0(SYS_TIME);
    if (t)
        *t = now;
    return now;
}

int crisp_set_time(time_t t)
{
    return (int)sys_call1(SYS_SETTIME, (uint32_t)t);
}

int gettimeofday(struct timeval *tv, void *tz)
{
    (void)tz;
    if (!tv)
        return -1;
    tv->tv_sec = time(NULL);
    tv->tv_usec = 0;
    return 0;
}

static int is_leap(int y)
{
    return ((y % 4) == 0 && (y % 100) != 0) || ((y % 400) == 0);
}

static struct tm g_tm;

static struct tm *time_to_tm(const time_t *tp)
{
    if (!tp)
        return NULL;
    int32_t t = *tp;
    int days = t / 86400;
    int rem = t % 86400;
    if (rem < 0) {
        rem += 86400;
        days--;
    }
    g_tm.tm_sec = rem % 60;
    g_tm.tm_min = (rem / 60) % 60;
    g_tm.tm_hour = rem / 3600;
    g_tm.tm_wday = (days + 4) % 7; /* 1970-01-01 was Thursday */
    if (g_tm.tm_wday < 0)
        g_tm.tm_wday += 7;

    int year = 1970;
    while (days >= (is_leap(year) ? 366 : 365)) {
        days -= is_leap(year) ? 366 : 365;
        year++;
    }
    while (days < 0) {
        year--;
        days += is_leap(year) ? 366 : 365;
    }
    g_tm.tm_year = year - 1900;
    g_tm.tm_yday = days;
    static const int mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int mon = 0;
    while (mon < 12) {
        int dim = mdays[mon] + ((mon == 1 && is_leap(year)) ? 1 : 0);
        if (days < dim)
            break;
        days -= dim;
        mon++;
    }
    g_tm.tm_mon = mon;
    g_tm.tm_mday = days + 1;
    g_tm.tm_isdst = 0;
    return &g_tm;
}

struct tm *gmtime(const time_t *t) { return time_to_tm(t); }
struct tm *localtime(const time_t *t) { return time_to_tm(t); }

time_t mktime(struct tm *tm)
{
    static const int mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int year, mon, days = 0;
    if (!tm)
        return (time_t)-1;
    year = tm->tm_year + 1900;
    for (int y = 1970; y < year; y++)
        days += is_leap(y) ? 366 : 365;
    for (int y = year; y < 1970; y++)
        days -= is_leap(y) ? 366 : 365;
    mon = tm->tm_mon;
    if (mon < 0)
        mon = 0;
    if (mon > 11)
        mon = 11;
    for (int m = 0; m < mon; m++)
        days += mdays[m] + ((m == 1 && is_leap(year)) ? 1 : 0);
    days += tm->tm_mday - 1;
    return (time_t)days * 86400 + tm->tm_hour * 3600 + tm->tm_min * 60 + tm->tm_sec;
}

size_t strftime(char *s, size_t max, const char *fmt, const struct tm *tm)
{
    if (!s || max == 0 || !fmt || !tm)
        return 0;
    size_t n = 0;
    for (; *fmt && n + 1 < max; fmt++) {
        if (*fmt != '%') {
            s[n++] = *fmt;
            continue;
        }
        fmt++;
        char tmp[16];
        const char *out = tmp;
        static const char *const mon_abbr[] = {
            "Jan", "Feb", "Mar", "Apr", "May", "Jun",
            "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
        };
        static const char *const mon_full[] = {
            "January", "February", "March", "April", "May", "June",
            "July", "August", "September", "October", "November", "December"
        };
        static const char *const wday_abbr[] = {
            "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
        };
        static const char *const wday_full[] = {
            "Sunday", "Monday", "Tuesday", "Wednesday",
            "Thursday", "Friday", "Saturday"
        };
        int mon = tm->tm_mon;
        int wday = tm->tm_wday;
        int hour12;

        if (mon < 0)
            mon = 0;
        if (mon > 11)
            mon = 11;
        if (wday < 0)
            wday = 0;
        if (wday > 6)
            wday = 6;
        hour12 = tm->tm_hour % 12;
        if (hour12 == 0)
            hour12 = 12;
        switch (*fmt) {
        case 'Y': snprintf(tmp, sizeof(tmp), "%d", tm->tm_year + 1900); break;
        case 'y': snprintf(tmp, sizeof(tmp), "%02d", (tm->tm_year + 1900) % 100); break;
        case 'm': snprintf(tmp, sizeof(tmp), "%02d", tm->tm_mon + 1); break;
        case 'd': snprintf(tmp, sizeof(tmp), "%02d", tm->tm_mday); break;
        case 'e': snprintf(tmp, sizeof(tmp), "%2d", tm->tm_mday); break;
        case 'H': snprintf(tmp, sizeof(tmp), "%02d", tm->tm_hour); break;
        case 'I': snprintf(tmp, sizeof(tmp), "%02d", hour12); break;
        case 'M': snprintf(tmp, sizeof(tmp), "%02d", tm->tm_min); break;
        case 'S': snprintf(tmp, sizeof(tmp), "%02d", tm->tm_sec); break;
        case 'p': out = (tm->tm_hour < 12) ? "AM" : "PM"; break;
        case 'b':
        case 'h': out = mon_abbr[mon]; break;
        case 'B': out = mon_full[mon]; break;
        case 'a': out = wday_abbr[wday]; break;
        case 'A': out = wday_full[wday]; break;
        case '%': tmp[0] = '%'; tmp[1] = 0; break;
        default: tmp[0] = *fmt; tmp[1] = 0; break;
        }
        while (*out && n + 1 < max)
            s[n++] = *out++;
    }
    s[n] = '\0';
    return n;
}

unsigned long strtoul(const char *s, char **endptr, int base)
{
    return (unsigned long)strtol(s, endptr, base);
}

char *strtok(char *str, const char *delim)
{
    static char *save;
    if (str)
        save = str;
    if (!save)
        return NULL;
    while (*save && strchr(delim, *save))
        save++;
    if (!*save) {
        save = NULL;
        return NULL;
    }
    char *tok = save;
    while (*save && !strchr(delim, *save))
        save++;
    if (*save) {
        *save = '\0';
        save++;
    } else {
        save = NULL;
    }
    return tok;
}

char *strerror(int errnum)
{
    switch (errnum) {
    case 0: return "Success";
    case EPERM: return "Operation not permitted";
    case ENOENT: return "No such file or directory";
    case ESRCH: return "No such process";
    case EINTR: return "Interrupted system call";
    case EIO: return "I/O error";
    case EBADF: return "Bad file descriptor";
    case ENOMEM: return "Out of memory";
    case EACCES: return "Permission denied";
    case EEXIST: return "File exists";
    case ENOTDIR: return "Not a directory";
    case EISDIR: return "Is a directory";
    case EINVAL: return "Invalid argument";
    case ENOSPC: return "No space left on device";
    case ENOSYS: return "Function not implemented";
    default: return "Unknown error";
    }
}

static void swap_bytes(char *a, char *b, size_t size)
{
    while (size--) {
        char t = *a;
        *a++ = *b;
        *b++ = t;
    }
}

void qsort(void *base, size_t nmemb, size_t size,
           int (*compar)(const void *, const void *))
{
    if (!base || !compar || size == 0 || nmemb < 2)
        return;
    char *a = (char *)base;
    for (size_t i = 0; i < nmemb; i++) {
        for (size_t j = i + 1; j < nmemb; j++) {
            if (compar(a + i * size, a + j * size) > 0)
                swap_bytes(a + i * size, a + j * size, size);
        }
    }
}

void *bsearch(const void *key, const void *base, size_t nmemb, size_t size,
              int (*compar)(const void *, const void *))
{
    size_t lo = 0, hi = nmemb;
    const char *b = (const char *)base;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int c = compar(key, b + mid * size);
        if (c == 0)
            return (void *)(b + mid * size);
        if (c < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return NULL;
}

int getopt(int argc, char *const argv[], const char *optstring)
{
    optarg = NULL;
    if (optind >= argc || !argv[optind])
        return -1;
    char *arg = argv[optind];
    if (arg[0] != '-' || arg[1] == '\0')
        return -1;
    if (arg[1] == '-' && arg[2] == '\0') {
        optind++;
        return -1;
    }
    char opt = arg[g_optpos];
    const char *spec = strchr(optstring, opt);
    optopt = opt;
    if (!spec) {
        if (arg[g_optpos + 1] == '\0') {
            optind++;
            g_optpos = 1;
        } else {
            g_optpos++;
        }
        return '?';
    }
    if (spec[1] == ':') {
        if (arg[g_optpos + 1])
            optarg = arg + g_optpos + 1;
        else if (optind + 1 < argc)
            optarg = argv[++optind];
        optind++;
        g_optpos = 1;
        return opt;
    }
    if (arg[g_optpos + 1] == '\0') {
        optind++;
        g_optpos = 1;
    } else {
        g_optpos++;
    }
    return opt;
}

int sscanf(const char *str, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = 0;
    while (*fmt && *str) {
        if (*fmt == ' ') {
            while (*str == ' ' || *str == '\t')
                str++;
            fmt++;
            continue;
        }
        if (*fmt != '%') {
            if (*str != *fmt)
                break;
            str++;
            fmt++;
            continue;
        }
        fmt++;
        if (*fmt == 'd' || *fmt == 'i') {
            int *out = va_arg(ap, int *);
            char *end = NULL;
            long v = strtol(str, &end, 10);
            if (end == str)
                break;
            *out = (int)v;
            str = end;
            n++;
        } else if (*fmt == 'u') {
            unsigned *out = va_arg(ap, unsigned *);
            char *end = NULL;
            *out = (unsigned)strtoul(str, &end, 10);
            if (end == str)
                break;
            str = end;
            n++;
        } else if (*fmt == 'x') {
            unsigned *out = va_arg(ap, unsigned *);
            char *end = NULL;
            *out = (unsigned)strtoul(str, &end, 16);
            if (end == str)
                break;
            str = end;
            n++;
        } else if (*fmt == 's') {
            char *out = va_arg(ap, char *);
            while (*str == ' ' || *str == '\t')
                str++;
            if (!*str)
                break;
            while (*str && *str != ' ' && *str != '\t')
                *out++ = *str++;
            *out = '\0';
            n++;
        } else if (*fmt == 'c') {
            char *out = va_arg(ap, char *);
            *out = *str++;
            n++;
        }
        fmt++;
    }
    va_end(ap);
    return n;
}

int crisp_maybe_help(int argc, char **argv, const char *cmd)
{
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            char *help_argv[3];
            help_argv[0] = "crisp-help";
            help_argv[1] = (char *)(cmd ? cmd : argv[0]);
            help_argv[2] = NULL;
            crisp_spawnp("crisp-help", 2, help_argv, 1);
            return 1;
        }
    }
    return 0;
}

FILE *fdopen(int fd, const char *mode)
{
    (void)mode;
    if (fd < 0)
        return NULL;
    FILE *fp = (FILE *)calloc(1, sizeof(FILE));
    if (!fp)
        return NULL;
    fp->fd = fd;
    return fp;
}

int fseek(FILE *fp, long offset, int whence)
{
    if (!fp)
        return -1;
    fflush(fp);
    if (whence == SEEK_CUR && fp->rbuf_pos < fp->rbuf_len)
        offset -= (long)(fp->rbuf_len - fp->rbuf_pos);
    fp->rbuf_pos = 0;
    fp->rbuf_len = 0;
    fp->eof = 0;
    return lseek(fp->fd, (off_t)offset, whence) < 0 ? -1 : 0;
}

long ftell(FILE *fp)
{
    if (!fp)
        return -1L;
    fflush(fp);
    off_t pos = lseek(fp->fd, 0, SEEK_CUR);
    if (pos < 0)
        return -1L;
    if (fp->rbuf_pos < fp->rbuf_len)
        pos -= (off_t)(fp->rbuf_len - fp->rbuf_pos);
    return (long)pos;
}

int remove(const char *path)
{
    return unlink(path);
}

int sprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, (size_t)0x7FFFFFFF, fmt, ap);
    va_end(ap);
    return n;
}

int vfprintf(FILE *fp, const char *fmt, va_list ap)
{
    char buf[1024];
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    if (n > 0) {
        size_t len = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
        fwrite(buf, 1, len, fp);
    }
    return n;
}

__attribute__((weak))
char *strpbrk(const char *s, const char *accept)
{
    if (!s || !accept)
        return NULL;
    while (*s) {
        const char *a = accept;
        while (*a) {
            if (*s == *a)
                return (char *)s;
            a++;
        }
        s++;
    }
    return NULL;
}

static inline unsigned char to_lower_ascii(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + 32) : c;
}

int strcasecmp(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned char ca = to_lower_ascii((unsigned char)*a);
        unsigned char cb = to_lower_ascii((unsigned char)*b);
        if (ca != cb)
            return (int)ca - (int)cb;
        a++;
        b++;
    }
    return (int)to_lower_ascii((unsigned char)*a) -
           (int)to_lower_ascii((unsigned char)*b);
}

int strncasecmp(const char *a, const char *b, size_t n)
{
    while (n > 0 && *a && *b) {
        unsigned char ca = to_lower_ascii((unsigned char)*a);
        unsigned char cb = to_lower_ascii((unsigned char)*b);
        if (ca != cb)
            return (int)ca - (int)cb;
        a++;
        b++;
        n--;
    }
    if (n == 0)
        return 0;
    return (int)to_lower_ascii((unsigned char)*a) -
           (int)to_lower_ascii((unsigned char)*b);
}

char *strcasestr(const char *haystack, const char *needle)
{
    size_t nlen;
    if (!haystack || !needle)
        return NULL;
    nlen = strlen(needle);
    if (nlen == 0)
        return (char *)haystack;
    for (; *haystack; haystack++) {
        if (to_lower_ascii((unsigned char)*haystack) ==
            to_lower_ascii((unsigned char)*needle) &&
            strncasecmp(haystack, needle, nlen) == 0)
            return (char *)haystack;
    }
    return NULL;
}

unsigned long long strtoull(const char *s, char **endptr, int base)
{
    const char *p = s;
    unsigned long long val = 0;
    int neg = 0;

    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;
    if (*p == '-') { neg = 1; p++; }
    else if (*p == '+') { p++; }

    if (base == 0) {
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
            base = 16; p += 2;
        } else if (p[0] == '0') {
            base = 8; p++;
        } else {
            base = 10;
        }
    } else if (base == 16 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
    }

    const char *start = p;
    while (*p) {
        int d;
        if (*p >= '0' && *p <= '9') d = *p - '0';
        else if (*p >= 'a' && *p <= 'z') d = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'Z') d = *p - 'A' + 10;
        else break;
        if (d >= base) break;
        val = val * (unsigned long long)base + (unsigned long long)d;
        p++;
    }
    if (endptr)
        *endptr = (char *)(p == start ? s : p);
    return neg ? (0ULL - val) : val;
}

long long strtoll(const char *s, char **endptr, int base)
{
    const char *p = s;
    int neg = 0;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;
    if (*p == '-') { neg = 1; p++; }
    else if (*p == '+') { p++; }
    char *ep = NULL;
    unsigned long long u = strtoull(p, &ep, base);
    if (endptr)
        *endptr = (ep == p) ? (char *)s : ep;
    return neg ? -(long long)u : (long long)u;
}

double ldexp(double x, int exp)
{
    if (x == 0.0 || exp == 0)
        return x;
    while (exp > 0) { x *= 2.0; exp--; }
    while (exp < 0) { x *= 0.5; exp++; }
    return x;
}

long double ldexpl(long double x, int exp)
{
    return (long double)ldexp((double)x, exp);
}

double fabs(double x)  { return x < 0.0 ? -x : x; }
double floor(double x) { long long i = (long long)x; return (double)(x < (double)i ? i - 1 : i); }
double ceil(double x)  { long long i = (long long)x; return (double)(x > (double)i ? i + 1 : i); }

double strtod(const char *s, char **endptr)
{
    const char *p = s;
    int neg = 0;
    double val = 0.0;

    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;
    if (*p == '-') { neg = 1; p++; }
    else if (*p == '+') { p++; }

    const char *start = p;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
        while ((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F')) {
            int d = (*p <= '9') ? (*p - '0') : ((*p <= 'F') ? (*p - 'A' + 10) : (*p - 'a' + 10));
            val = val * 16.0 + (double)d;
            p++;
        }
        if (*p == '.') {
            p++;
            double frac = 1.0 / 16.0;
            while ((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F')) {
                int d = (*p <= '9') ? (*p - '0') : ((*p <= 'F') ? (*p - 'A' + 10) : (*p - 'a' + 10));
                val += (double)d * frac;
                frac /= 16.0;
                p++;
            }
        }
        if (*p == 'p' || *p == 'P') {
            p++;
            int eneg = 0, exp = 0;
            if (*p == '-') { eneg = 1; p++; }
            else if (*p == '+') { p++; }
            while (*p >= '0' && *p <= '9') { exp = exp * 10 + (*p - '0'); p++; }
            val = ldexp(val, eneg ? -exp : exp);
        }
    } else {
        while (*p >= '0' && *p <= '9') {
            val = val * 10.0 + (double)(*p - '0');
            p++;
        }
        if (*p == '.') {
            p++;
            double frac = 0.1;
            while (*p >= '0' && *p <= '9') {
                val += (double)(*p - '0') * frac;
                frac *= 0.1;
                p++;
            }
        }
        if (p != start && (*p == 'e' || *p == 'E')) {
            p++;
            int eneg = 0, exp = 0;
            if (*p == '-') { eneg = 1; p++; }
            else if (*p == '+') { p++; }
            while (*p >= '0' && *p <= '9') { exp = exp * 10 + (*p - '0'); p++; }
            while (exp-- > 0) val = eneg ? (val * 0.1) : (val * 10.0);
        }
    }

    if (endptr)
        *endptr = (char *)(p == start ? s : p);
    return neg ? -val : val;
}

float strtof(const char *s, char **endptr)
{
    return (float)strtod(s, endptr);
}

long double strtold(const char *s, char **endptr)
{
    return (long double)strtod(s, endptr);
}

char *realpath(const char *path, char *resolved_path)
{
    char tmp[256];
    char out[256];
    if (!path || !*path)
        return NULL;
    if (path[0] == '/') {
        strncpy(tmp, path, sizeof(tmp) - 1);
        tmp[sizeof(tmp) - 1] = '\0';
    } else {
        if (!getcwd(tmp, sizeof(tmp)))
            return NULL;
        size_t len = strlen(tmp);
        if (len + 1 + strlen(path) >= sizeof(tmp))
            return NULL;
        if (len == 0 || tmp[len - 1] != '/')
            tmp[len++] = '/';
        strcpy(tmp + len, path);
    }

    size_t olen = 0;
    const char *p = tmp;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *seg = p;
        while (*p && *p != '/') p++;
        size_t slen = (size_t)(p - seg);
        if (slen == 1 && seg[0] == '.') {
            continue;
        } else if (slen == 2 && seg[0] == '.' && seg[1] == '.') {
            while (olen > 0 && out[olen - 1] != '/') olen--;
            if (olen > 0) olen--;
        } else {
            if (olen + 1 + slen >= sizeof(out))
                return NULL;
            out[olen++] = '/';
            memcpy(out + olen, seg, slen);
            olen += slen;
        }
    }
    if (olen == 0)
        out[olen++] = '/';
    out[olen] = '\0';

    if (!resolved_path) {
        resolved_path = (char *)malloc(olen + 1);
        if (!resolved_path)
            return NULL;
    }
    memcpy(resolved_path, out, olen + 1);
    return resolved_path;
}
