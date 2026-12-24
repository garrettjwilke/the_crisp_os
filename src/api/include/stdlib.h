/* the crisp OS — POSIX <stdlib.h> */
#ifndef _CRISP_STDLIB_H
#define _CRISP_STDLIB_H

#include <stddef.h>
#include <stdint.h>

#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

void  *malloc(size_t size);
void  *calloc(size_t nmemb, size_t size);
void  *realloc(void *ptr, size_t size);
void   free(void *ptr);

void   exit(int status);
void   abort(void);

int    atoi(const char *s);
long   strtol(const char *s, char **endptr, int base);
int    abs(int x);

char  *getenv(const char *name);
int    setenv(const char *name, const char *value, int overwrite);
int    unsetenv(const char *name);

#endif
