/*
 * the crisp kernel — freestanding string & memory utilities
 */
#include "kstring.h"

void *kmemcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--)
        *d++ = *s++;
    return dst;
}

void *kmemmove(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d < s) {
        while (n--)
            *d++ = *s++;
    } else if (d > s) {
        d += n;
        s += n;
        while (n--)
            *--d = *--s;
    }
    return dst;
}

void *kmemset(void *dst, int c, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    uint8_t v = (uint8_t)c;
    while (n--)
        *d++ = v;
    return dst;
}

int kmemcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    while (n--) {
        if (*pa != *pb)
            return (int)*pa - (int)*pb;
        pa++;
        pb++;
    }
    return 0;
}

size_t kstrlen(const char *s)
{
    size_t n = 0;
    while (*s++)
        n++;
    return n;
}

int kstrcmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

int kstrncmp(const char *a, const char *b, size_t n)
{
    while (n && *a && *a == *b) {
        a++;
        b++;
        n--;
    }
    if (!n)
        return 0;
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

char *kstrcpy(char *dst, const char *src)
{
    char *r = dst;
    while ((*dst++ = *src++) != '\0')
        ;
    return r;
}

char *kstrncpy(char *dst, const char *src, size_t n)
{
    char *r = dst;
    while (n && *src) {
        *dst++ = *src++;
        n--;
    }
    while (n--)
        *dst++ = '\0';
    return r;
}

char *kstrchr(const char *s, int c)
{
    char ch = (char)c;
    for (; *s; s++) {
        if (*s == ch)
            return (char *)s;
    }
    return ch == '\0' ? (char *)s : NULL;
}

char *kstrrchr(const char *s, int c)
{
    char ch = (char)c;
    const char *last = NULL;
    for (; *s; s++) {
        if (*s == ch)
            last = s;
    }
    if (ch == '\0')
        return (char *)s;
    return (char *)last;
}

char *kstrstr(const char *haystack, const char *needle)
{
    size_t nlen = kstrlen(needle);
    if (nlen == 0)
        return (char *)haystack;
    for (; *haystack; haystack++) {
        if (*haystack == *needle && kstrncmp(haystack, needle, nlen) == 0)
            return (char *)haystack;
    }
    return NULL;
}

/* Provide standard symbol aliases in case GCC emits implicit calls */
void *memcpy(void *dst, const void *src, size_t n) { return kmemcpy(dst, src, n); }
void *memmove(void *dst, const void *src, size_t n) { return kmemmove(dst, src, n); }
void *memset(void *dst, int c, size_t n) { return kmemset(dst, c, n); }
int   memcmp(const void *a, const void *b, size_t n) { return kmemcmp(a, b, n); }
size_t strlen(const char *s) { return kstrlen(s); }
int    strcmp(const char *a, const char *b) { return kstrcmp(a, b); }
int    strncmp(const char *a, const char *b, size_t n) { return kstrncmp(a, b, n); }
char  *strcpy(char *dst, const char *src) { return kstrcpy(dst, src); }
char  *strncpy(char *dst, const char *src, size_t n) { return kstrncpy(dst, src, n); }
char  *strchr(const char *s, int c) { return kstrchr(s, c); }
char  *strstr(const char *h, const char *n) { return kstrstr(h, n); }
int    atoi(const char *s)
{
    int n = 0, neg = 0;
    if (!s)
        return 0;
    while (*s == ' ' || *s == '\t')
        s++;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9')
        n = n * 10 + (*s++ - '0');
    return neg ? -n : n;
}
