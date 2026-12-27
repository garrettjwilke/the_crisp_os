/* the crisp OS — POSIX <stdio.h> */
#ifndef _CRISP_STDIO_H
#define _CRISP_STDIO_H

#include <stddef.h>
#include <stdarg.h>
#include <unistd.h>

#define EOF (-1)

typedef struct _CRISP_FILE {
    int  fd;
    int  eof;
    int  err;
    int  rbuf_pos;
    int  rbuf_len;
    int  wbuf_len;
    char rbuf[512];
    char wbuf[2048];
} FILE;

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

FILE  *fopen(const char *path, const char *mode);
FILE  *fdopen(int fd, const char *mode);
int    fclose(FILE *fp);
size_t fread(void *ptr, size_t size, size_t nmemb, FILE *fp);
size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *fp);
int    fseek(FILE *fp, long offset, int whence);
long   ftell(FILE *fp);
int    remove(const char *path);
int    fgetc(FILE *fp);
int    fputc(int c, FILE *fp);
char  *fgets(char *s, int size, FILE *fp);
ssize_t getline(char **lineptr, size_t *n, FILE *fp);
int    fputs(const char *s, FILE *fp);
int    fflush(FILE *fp);
int    feof(FILE *fp);

int    getchar(void);
int    putchar(int c);
int    puts(const char *s);

int    vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int    snprintf(char *buf, size_t size, const char *fmt, ...);
int    sprintf(char *buf, const char *fmt, ...);
int    vfprintf(FILE *fp, const char *fmt, va_list ap);
int    fprintf(FILE *fp, const char *fmt, ...);
int    printf(const char *fmt, ...);
int    sscanf(const char *str, const char *fmt, ...);
void   perror(const char *s);

#endif
