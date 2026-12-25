/* the crisp OS — POSIX <time.h> */
#ifndef _CRISP_TIME_H
#define _CRISP_TIME_H

#include <stddef.h>
#include <stdint.h>

typedef int32_t time_t;
typedef int32_t clock_t;

struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
};

struct timeval {
    time_t tv_sec;
    int32_t tv_usec;
};

time_t time(time_t *t);
int    crisp_set_time(time_t t);
int    gettimeofday(struct timeval *tv, void *tz);
struct tm *localtime(const time_t *t);
struct tm *gmtime(const time_t *t);
time_t mktime(struct tm *tm);
size_t strftime(char *s, size_t max, const char *fmt, const struct tm *tm);

#endif
