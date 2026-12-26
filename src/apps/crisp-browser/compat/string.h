/*
 * Compat shim adding POSIX strcasecmp/strncasecmp/memchr/strpbrk for ports/nugsurf/src/.
 */
#ifndef CRISP_BROWSER_COMPAT_STRING_H
#define CRISP_BROWSER_COMPAT_STRING_H

#include_next <string.h>

int   strcasecmp(const char *a, const char *b);
int   strncasecmp(const char *a, const char *b, size_t n);
void *memchr(const void *s, int c, size_t n);
char *strpbrk(const char *s, const char *accept);

#endif /* CRISP_BROWSER_COMPAT_STRING_H */
