/*
 * the crisp kernel — freestanding string & memory utilities
 */
#ifndef THE_CRISP_KSTRING_H
#define THE_CRISP_KSTRING_H

#include <stddef.h>
#include <stdint.h>

void  *kmemcpy(void *dst, const void *src, size_t n);
void  *kmemmove(void *dst, const void *src, size_t n);
void  *kmemset(void *dst, int c, size_t n);
int    kmemcmp(const void *a, const void *b, size_t n);

size_t kstrlen(const char *s);
int    kstrcmp(const char *a, const char *b);
int    kstrncmp(const char *a, const char *b, size_t n);
char  *kstrcpy(char *dst, const char *src);
char  *kstrncpy(char *dst, const char *src, size_t n);
char  *kstrchr(const char *s, int c);
char  *kstrrchr(const char *s, int c);
char  *kstrstr(const char *haystack, const char *needle);

#endif /* THE_CRISP_KSTRING_H */
