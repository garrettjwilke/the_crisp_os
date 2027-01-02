/*
 * the crisp OS — POSIX C library (libcrisp.a)
 *
 * Implements standard POSIX/C99 functions on top of TRAP #0 syscalls:
 *   <string.h>, <stdlib.h>, <unistd.h>, <fcntl.h>, <sys/stat.h>,
 *   <sys/ioctl.h>, <dirent.h>, <stdio.h>, <errno.h>.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "errno.h"
#include "ctype.h"
#include "string.h"
#include "stdlib.h"
#include "unistd.h"
#include "fcntl.h"
#include "sys/stat.h"
#include "sys/ioctl.h"
#include "termios.h"
#include "dirent.h"
#include "stdio.h"
#include "crisp_tty.h"
#include "syscall.h"

/* Raw TRAP #0 stubs from crt0.S */
extern int32_t sys_call0(uint32_t num);
extern int32_t sys_call1(uint32_t num, uint32_t a1);
extern int32_t sys_call2(uint32_t num, uint32_t a1, uint32_t a2);
extern int32_t sys_call3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);
extern int32_t sys_call4(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);
extern int crisp_u32_to_dec_asm(uint32_t u, char *buf_rev);

int errno = 0;
static int g_stdio_raw;

/* =========================================================================
 * <string.h>
 * ========================================================================= */
/* memcpy, memset, memmove live in src/api/asm_mem.S
 * strlen, strcmp, strncmp, strcpy, strchr, memcmp, memchr live in src/api/asm_str.S */

char *strncpy(char *dst, const char *src, size_t n)
{
    char *r = dst;
    while (n && *src) { *dst++ = *src++; n--; }
    while (n--) *dst++ = '\0';
    return r;
}

char *strcat(char *dst, const char *src)
{
    strcpy(dst + strlen(dst), src);
    return dst;
}

char *strrchr(const char *s, int c)
{
    char ch = (char)c;
    const char *last = NULL;
    for (; *s; s++) {
        if (*s == ch) last = s;
    }
    return ch == '\0' ? (char *)s : (char *)last;
}

char *strstr(const char *h, const char *n)
{
    size_t nl = strlen(n);
    if (!nl) return (char *)h;
    for (; *h; h++) {
        if (*h == *n && strncmp(h, n, nl) == 0)
            return (char *)h;
    }
    return NULL;
}

char *strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

/* =========================================================================
 * <stdlib.h>
 * ========================================================================= */
void *malloc(size_t size)
{
    return (void *)(uintptr_t)sys_call1(SYS_MALLOC, (uint32_t)size);
}

void *calloc(size_t nmemb, size_t size)
{
    size_t tot = nmemb * size;
    void *p = malloc(tot);
    if (p) memset(p, 0, tot);
    return p;
}

void *realloc(void *ptr, size_t size)
{
    return (void *)(uintptr_t)sys_call2(SYS_REALLOC, (uint32_t)(uintptr_t)ptr, (uint32_t)size);
}

void free(void *ptr)
{
    if (ptr)
        sys_call1(SYS_FREE, (uint32_t)(uintptr_t)ptr);
}

void _exit(int status)
{
    sys_call1(SYS_EXIT, (uint32_t)status);
    for (;;) {}
}

#define ATEXIT_MAX 8
static void (*g_atexit[ATEXIT_MAX])(void);
static int g_atexit_n;

int atexit(void (*fn)(void))
{
    if (!fn || g_atexit_n >= ATEXIT_MAX)
        return -1;
    g_atexit[g_atexit_n++] = fn;
    return 0;
}

void exit(int status)
{
    fflush(stdout);
    while (g_atexit_n > 0) {
        void (*fn)(void) = g_atexit[--g_atexit_n];
        if (fn) fn();
    }
    _exit(status);
}
void abort(void) { _exit(134); }
int  abs(int x) { return x < 0 ? -x : x; }

long strtol(const char *s, char **endptr, int base)
{
    while (isspace((unsigned char)*s)) s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') { s++; }

    if (base == 0) {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
        else if (s[0] == '0') { base = 8; s++; }
        else base = 10;
    } else if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }

    long val = 0;
    while (*s) {
        int d;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'z') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'Z') d = *s - 'A' + 10;
        else break;
        if (d >= base) break;
        val = val * base + d;
        s++;
    }
    if (endptr) *endptr = (char *)s;
    return neg ? -val : val;
}

int atoi(const char *s) { return (int)strtol(s, NULL, 10); }

static char g_getenv_bufs[4][512];
static char g_getenv_names[4][24];
static uint8_t g_getenv_used[4];
static int  g_getenv_slot;

static void getenv_cache_clear(void)
{
    g_getenv_slot = 0;
    for (int i = 0; i < 4; i++) {
        g_getenv_used[i] = 0;
        g_getenv_names[i][0] = '\0';
    }
}

char *getenv(const char *name)
{
    int idx, i;
    size_t len;
    char *buf;

    if (!name || !name[0]) return NULL;
    len = strlen(name);
    if (len < sizeof(g_getenv_names[0])) {
        for (i = 0; i < 4; i++) {
            if (g_getenv_used[i] && strcmp(g_getenv_names[i], name) == 0)
                return g_getenv_bufs[i];
        }
    }
    idx = g_getenv_slot & 3;
    g_getenv_slot++;
    buf = g_getenv_bufs[idx];
    g_getenv_used[idx] = 0;
    int r = sys_call3(SYS_GETENV, (uint32_t)(uintptr_t)name,
                      (uint32_t)(uintptr_t)buf, sizeof(g_getenv_bufs[0]));
    if (r < 0)
        return NULL;
    if (len < sizeof(g_getenv_names[0])) {
        memcpy(g_getenv_names[idx], name, len + 1);
        g_getenv_used[idx] = 1;
    }
    return buf;
}

int setenv(const char *name, const char *value, int overwrite)
{
    if (!overwrite && getenv(name) != NULL)
        return 0;
    int rc = sys_call2(SYS_SETENV, (uint32_t)(uintptr_t)name, (uint32_t)(uintptr_t)value);
    if (rc == 0)
        getenv_cache_clear();
    return rc;
}

int unsetenv(const char *name)
{
    int rc = sys_call1(SYS_UNSETENV, (uint32_t)(uintptr_t)name);
    getenv_cache_clear();
    return rc;
}

/* =========================================================================
 * <unistd.h>, <fcntl.h>, <sys/stat.h>, <sys/ioctl.h>, <dirent.h>
 * ========================================================================= */
ssize_t read(int fd, void *buf, size_t count)
{
    return (ssize_t)sys_call3(SYS_READ, (uint32_t)fd, (uint32_t)(uintptr_t)buf, (uint32_t)count);
}

ssize_t write(int fd, const void *buf, size_t count)
{
    return (ssize_t)sys_call3(SYS_WRITE, (uint32_t)fd, (uint32_t)(uintptr_t)buf, (uint32_t)count);
}

int open(const char *pathname, int flags, ...)
{
    return sys_call2(SYS_OPEN, (uint32_t)(uintptr_t)pathname, (uint32_t)flags);
}

int close(int fd) { return sys_call1(SYS_CLOSE, (uint32_t)fd); }

off_t lseek(int fd, off_t offset, int whence)
{
    return (off_t)sys_call3(SYS_LSEEK, (uint32_t)fd, (uint32_t)offset, (uint32_t)whence);
}

ssize_t pread(int fd, void *buf, size_t count, off_t offset)
{
    off_t cur = lseek(fd, 0, SEEK_CUR);
    ssize_t n;
    if (cur < 0)
        return -1;
    if (lseek(fd, offset, SEEK_SET) < 0)
        return -1;
    n = read(fd, buf, count);
    lseek(fd, cur, SEEK_SET);
    return n;
}

int fstat(int fd, struct stat *st)
{
    off_t cur, end;
    if (!st)
        return -1;
    cur = lseek(fd, 0, SEEK_CUR);
    if (cur < 0)
        return -1;
    end = lseek(fd, 0, SEEK_END);
    if (end < 0) {
        lseek(fd, cur, SEEK_SET);
        return -1;
    }
    lseek(fd, cur, SEEK_SET);
    memset(st, 0, sizeof(*st));
    st->st_mode = S_IFREG | 0644U;
    st->st_nlink = 1;
    st->st_size = (uint32_t)end;
    return 0;
}

int pipe(int fds[2])
{
    return sys_call1(SYS_PIPE, (uint32_t)(uintptr_t)fds);
}

int unlink(const char *pathname) { return sys_call1(SYS_UNLINK, (uint32_t)(uintptr_t)pathname); }
int chdir(const char *path)      { return sys_call1(SYS_CHDIR, (uint32_t)(uintptr_t)path); }

char *getcwd(char *buf, size_t size)
{
    int r = sys_call2(SYS_GETCWD, (uint32_t)(uintptr_t)buf, (uint32_t)size);
    return (r >= 0) ? buf : NULL;
}

pid_t getpid(void) { return (pid_t)sys_call0(SYS_GETPID); }
/* isatty() lives in posix_ext.c */

unsigned sleep(unsigned seconds)
{
    sys_call1(SYS_SLEEP, (uint32_t)(seconds * 60U));
    return 0;
}

int usleep(uint32_t usec)
{
    uint32_t ticks = usec / 16666U;
    if (ticks == 0 && usec > 0) ticks = 1;
    sys_call1(SYS_SLEEP, ticks);
    return 0;
}

int stat(const char *pathname, struct stat *st)
{
    return sys_call2(SYS_STAT, (uint32_t)(uintptr_t)pathname, (uint32_t)(uintptr_t)st);
}

int mkdir(const char *pathname, uint32_t mode)
{
    (void)mode;
    return sys_call1(SYS_MKDIR, (uint32_t)(uintptr_t)pathname);
}

int ioctl(int fd, unsigned long request, ...)
{
    va_list ap;
    va_start(ap, request);
    uint32_t arg = va_arg(ap, uint32_t);
    va_end(ap);
    int rc = sys_call3(SYS_IOCTL, (uint32_t)fd, (uint32_t)request, arg);
    if (rc == 0 && request == CRISP_TTY_RAW)
        g_stdio_raw = 1;
    else if (rc == 0 && request == CRISP_TTY_COOKED) {
        fflush(stdout);
        g_stdio_raw = 0;
    } else if (rc == 0 && request == TCSETS && arg) {
        const struct termios *t = (const struct termios *)(uintptr_t)arg;
        int raw = (t->c_lflag & ICANON) == 0;
        if (!raw)
            fflush(stdout);
        g_stdio_raw = raw;
    }
    return rc;
}

DIR *opendir(const char *name)
{
    struct stat st;
    if (stat(name, &st) != 0 || !S_ISDIR(st.st_mode))
        return NULL;
    DIR *d = (DIR *)malloc(sizeof(DIR));
    if (!d) return NULL;
    strncpy(d->path, name, sizeof(d->path) - 1);
    d->path[sizeof(d->path) - 1] = '\0';
    d->index = 0;
    d->buf_pos = 0;
    d->buf_len = 0;
    return d;
}

struct dirent *readdir(DIR *dirp)
{
    if (!dirp) return NULL;
    if (dirp->buf_pos >= dirp->buf_len) {
        int n = sys_call4(SYS_GETDENTS, (uint32_t)(uintptr_t)dirp->path,
                          dirp->index, (uint32_t)(uintptr_t)dirp->buf,
                          DIR_BATCH_MAX);
        if (n <= 0)
            return NULL;
        dirp->buf_pos = 0;
        dirp->buf_len = (uint32_t)n;
        dirp->index += (uint32_t)n;
    }
    return &dirp->buf[dirp->buf_pos++];
}

int closedir(DIR *dirp)
{
    free(dirp);
    return 0;
}

int crisp_spawn(const char *path, int argc, char **argv, int wait)
{
    return sys_call4(SYS_SPAWN, (uint32_t)(uintptr_t)path, (uint32_t)argc,
                     (uint32_t)(uintptr_t)argv, wait ? 1U : 0U);
}

int crisp_spawn_detached(const char *path, int argc, char **argv)
{
    return sys_call4(SYS_SPAWN, (uint32_t)(uintptr_t)path, (uint32_t)argc,
                     (uint32_t)(uintptr_t)argv, 2U);
}

int crisp_spawn_stdio(const char *path, int argc, char **argv, int wait,
                      int in_fd, int out_fd, int err_fd)
{
    sys_spawnfd_t rq;
    rq.path = path;
    rq.argc = argc;
    rq.argv = argv;
    rq.wait = wait;
    rq.in_fd = in_fd;
    rq.out_fd = out_fd;
    rq.err_fd = err_fd;
    return sys_call1(SYS_SPAWNFD, (uint32_t)(uintptr_t)&rq);
}

int crisp_proc_list(sys_procinfo_t *out, int max)
{
    return sys_call2(SYS_PROCTAB, (uint32_t)(uintptr_t)out, (uint32_t)max);
}

static int spawn_or_shebang(const char *path, int argc, char **argv, int wait)
{
    int rc = crisp_spawn(path, argc, argv, wait);
    if (rc >= 0)
        return rc;

    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    char hdr[128];
    ssize_t n = read(fd, hdr, sizeof(hdr) - 1);
    close(fd);
    if (n < 2 || hdr[0] != '#' || hdr[1] != '!')
        return -1;
    hdr[n] = '\0';

    char *p = hdr + 2;
    while (*p == ' ' || *p == '\t')
        p++;
    char *eol = p;
    while (*eol && *eol != '\n' && *eol != '\r')
        eol++;
    *eol = '\0';
    if (!*p)
        return -1;

    char *interp = p;
    char *opt = NULL;
    while (*p && *p != ' ' && *p != '\t')
        p++;
    if (*p) {
        *p++ = '\0';
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p)
            opt = p;
    }

    char *sargv[34];
    int sargc = 0;
    sargv[sargc++] = interp;
    if (opt)
        sargv[sargc++] = opt;
    sargv[sargc++] = (char *)path;
    for (int i = 1; i < argc && sargc < 33; i++)
        sargv[sargc++] = argv[i];
    sargv[sargc] = NULL;
    return crisp_spawn(interp, sargc, sargv, wait);
}

int crisp_spawnp(const char *file, int argc, char **argv, int wait)
{
    if (!file || !file[0]) return -1;
    if (strchr(file, '/'))
        return spawn_or_shebang(file, argc, argv, wait);

    const char *path_env = getenv("PATH");
    if (!path_env) path_env = "/bin";

    char full[512];
    const char *p = path_env;
    while (*p) {
        const char *sep = strchr(p, ':');
        size_t dlen = sep ? (size_t)(sep - p) : strlen(p);
        if (dlen > 0 && dlen + 1 + strlen(file) < sizeof(full)) {
            memcpy(full, p, dlen);
            full[dlen] = '/';
            strcpy(full + dlen + 1, file);
            struct stat st;
            if (stat(full, &st) == 0 && S_ISREG(st.st_mode))
                return spawn_or_shebang(full, argc, argv, wait);
        }
        if (!sep) break;
        p = sep + 1;
    }
    return -1;
}

/* =========================================================================
 * <stdio.h>
 * ========================================================================= */
static FILE g_stdin_file  = { STDIN_FILENO,  0, 0, 0, 0, 0, {0}, {0} };
static FILE g_stdout_file = { STDOUT_FILENO, 0, 0, 0, 0, 0, {0}, {0} };
static FILE g_stderr_file = { STDERR_FILENO, 0, 0, 0, 0, 0, {0}, {0} };

FILE *stdin  = &g_stdin_file;
FILE *stdout = &g_stdout_file;
FILE *stderr = &g_stderr_file;

int fflush(FILE *fp)
{
    if (!fp)
        fp = stdout;
    if (fp->wbuf_len > 0) {
        ssize_t n = write(fp->fd, fp->wbuf, (size_t)fp->wbuf_len);
        fp->wbuf_len = 0;
        if (n < 0) {
            fp->err = 1;
            return EOF;
        }
    }
    return 0;
}

static int stdio_write_buf(FILE *fp, const char *buf, size_t len)
{
    if (!fp || len == 0)
        return 0;
    if (fp->fd == STDERR_FILENO)
        return (write(fp->fd, buf, len) == (ssize_t)len) ? 0 : EOF;

    if (len >= sizeof(fp->wbuf)) {
        if (fflush(fp) == EOF)
            return EOF;
        return (write(fp->fd, buf, len) == (ssize_t)len) ? 0 : EOF;
    }

    if ((size_t)fp->wbuf_len + len > sizeof(fp->wbuf)) {
        if (fflush(fp) == EOF)
            return EOF;
    }

    memcpy(fp->wbuf + fp->wbuf_len, buf, len);
    fp->wbuf_len += (int)len;

    if (fp->fd == STDOUT_FILENO && !g_stdio_raw) {
        for (size_t i = 0; i < len; i++) {
            if (buf[i] == '\n')
                return fflush(fp);
        }
    }
    return 0;
}

FILE *fopen(const char *path, const char *mode)
{
    int flags = O_RDONLY;
    if (mode[0] == 'w') flags = O_WRONLY | O_CREAT | O_TRUNC;
    else if (mode[0] == 'a') flags = O_WRONLY | O_CREAT | O_APPEND;
    else if (mode[0] == 'r' && mode[1] == '+') flags = O_RDWR;

    int fd = open(path, flags);
    if (fd < 0) { errno = ENOENT; return NULL; }
    FILE *fp = (FILE *)malloc(sizeof(FILE));
    if (!fp) { close(fd); return NULL; }
    fp->fd = fd;
    fp->eof = 0;
    fp->err = 0;
    fp->rbuf_pos = 0;
    fp->rbuf_len = 0;
    fp->wbuf_len = 0;
    return fp;
}

int fclose(FILE *fp)
{
    if (!fp) return EOF;
    fflush(fp);
    int r = close(fp->fd);
    if (fp != stdin && fp != stdout && fp != stderr)
        free(fp);
    return r;
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *fp)
{
    if (!fp || size == 0 || nmemb == 0) return 0;
    ssize_t n = read(fp->fd, ptr, size * nmemb);
    if (n <= 0) { fp->eof = 1; return 0; }
    return (size_t)n / size;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *fp)
{
    if (!fp || size == 0 || nmemb == 0) return 0;
    size_t total = size * nmemb;
    if (stdio_write_buf(fp, (const char *)ptr, total) != 0) {
        fp->err = 1;
        return 0;
    }
    return nmemb;
}

int fgetc(FILE *fp)
{
    if (!fp) return EOF;
    /* Interactive stdin stays unbuffered; flush stdout first so prompts appear */
    if (fp->fd == STDIN_FILENO) {
        fflush(stdout);
        unsigned char c;
        if (read(fp->fd, &c, 1) != 1) { fp->eof = 1; return EOF; }
        return (int)c;
    }
    if (fp->rbuf_pos >= fp->rbuf_len) {
        ssize_t n = read(fp->fd, fp->rbuf, sizeof(fp->rbuf));
        if (n <= 0) { fp->eof = 1; return EOF; }
        fp->rbuf_pos = 0;
        fp->rbuf_len = (int)n;
    }
    return (unsigned char)fp->rbuf[fp->rbuf_pos++];
}

int fputc(int c, FILE *fp)
{
    if (!fp) return EOF;
    unsigned char ch = (unsigned char)c;
    if (fp->fd == STDERR_FILENO)
        return (write(fp->fd, &ch, 1) == 1) ? c : EOF;
    if (fp->wbuf_len >= (int)sizeof(fp->wbuf)) {
        if (fflush(fp) == EOF)
            return EOF;
    }
    fp->wbuf[fp->wbuf_len++] = (char)ch;
    if ((fp->fd == STDOUT_FILENO && ch == '\n' && !g_stdio_raw) ||
        fp->wbuf_len >= (int)sizeof(fp->wbuf)) {
        if (fflush(fp) == EOF)
            return EOF;
    }
    return c;
}

char *fgets(char *s, int size, FILE *fp)
{
    if (size <= 0) return NULL;
    int i = 0;
    while (i + 1 < size) {
        int c = fgetc(fp);
        if (c == EOF) {
            if (i == 0) return NULL;
            break;
        }
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    s[i] = '\0';
    return s;
}

ssize_t getline(char **lineptr, size_t *n, FILE *fp)
{
    if (!lineptr || !n || !fp)
        return -1;
    if (!*lineptr || *n == 0) {
        *n = 128;
        *lineptr = (char *)malloc(*n);
        if (!*lineptr) return -1;
    }
    size_t i = 0;
    for (;;) {
        int c = fgetc(fp);
        if (c == EOF) {
            if (i == 0) return -1;
            break;
        }
        if (i + 2 > *n) {
            size_t nn = *n * 2;
            char *np = (char *)realloc(*lineptr, nn);
            if (!np) return -1;
            *lineptr = np;
            *n = nn;
        }
        (*lineptr)[i++] = (char)c;
        if (c == '\n') break;
    }
    (*lineptr)[i] = '\0';
    return (ssize_t)i;
}

int fputs(const char *s, FILE *fp)
{
    size_t n = strlen(s);
    return stdio_write_buf(fp, s, n);
}

int feof(FILE *fp)   { return fp ? fp->eof : 1; }
int getchar(void)    { return fgetc(stdin); }
int putchar(int c)   { return fputc(c, stdout); }

int puts(const char *s)
{
    if (fputs(s, stdout) == EOF) return EOF;
    return fputc('\n', stdout);
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    size_t pos = 0;
    #define EMIT(ch) do { if (pos + 1 < size) buf[pos] = (ch); pos++; } while (0)

    for (; *fmt; fmt++) {
        if (*fmt != '%') { EMIT(*fmt); continue; }
        fmt++;
        int left_align = 0;
        char pad = ' ';
        int width = 0;
        int precision = -1;
        if (*fmt == '-') { left_align = 1; fmt++; }
        if (*fmt == '0') { if (!left_align) pad = '0'; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); fmt++; }
        if (*fmt == '.') {
            fmt++;
            precision = 0;
            while (*fmt >= '0' && *fmt <= '9') {
                precision = precision * 10 + (*fmt - '0');
                fmt++;
            }
        }
        if (*fmt == 'l') fmt++;

        switch (*fmt) {
        case 'c':
            EMIT((char)va_arg(ap, int));
            break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            int slen = (int)strlen(s);
            if (precision >= 0 && slen > precision) slen = precision;
            if (!left_align) {
                while (slen < width) { EMIT(pad); width--; }
            }
            for (int i = 0; i < slen; i++) EMIT(s[i]);
            if (left_align) {
                while (slen < width) { EMIT(' '); slen++; }
            }
            break;
        }
        case 'd':
        case 'i': {
            int32_t v = va_arg(ap, int32_t);
            uint32_t u = (v < 0) ? (uint32_t)(-v) : (uint32_t)v;
            char tmp[16];
            int n = crisp_u32_to_dec_asm(u, tmp);
            if (v < 0) tmp[n++] = '-';
            while (n < width) tmp[n++] = pad;
            while (n > 0) EMIT(tmp[--n]);
            break;
        }
        case 'u': {
            uint32_t u = va_arg(ap, uint32_t);
            char tmp[16];
            int n = crisp_u32_to_dec_asm(u, tmp);
            while (n < width) tmp[n++] = pad;
            while (n > 0) EMIT(tmp[--n]);
            break;
        }
        case 'x':
        case 'X': {
            uint32_t u = va_arg(ap, uint32_t);
            const char *digs = (*fmt == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";
            char tmp[16]; int n = 0;
            if (u == 0) tmp[n++] = '0';
            else while (u) { tmp[n++] = digs[u & 15U]; u >>= 4; }
            while (n < width) tmp[n++] = pad;
            while (n > 0) EMIT(tmp[--n]);
            break;
        }
        case '%':
            EMIT('%');
            break;
        default:
            EMIT(*fmt);
            break;
        }
    }
    if (size > 0) buf[pos < size ? pos : size - 1] = '\0';
    return (int)pos;
    #undef EMIT
}

int snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return r;
}

int fprintf(FILE *fp, const char *fmt, ...)
{
    char tmp[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    size_t len = (size_t)n < sizeof(tmp) ? (size_t)n : sizeof(tmp) - 1;
    stdio_write_buf(fp, tmp, len);
    return n;
}

int printf(const char *fmt, ...)
{
    char tmp[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    size_t len = (size_t)n < sizeof(tmp) ? (size_t)n : sizeof(tmp) - 1;
    stdio_write_buf(stdout, tmp, len);
    return n;
}

void perror(const char *s)
{
    if (s && s[0]) fprintf(stderr, "%s: error %d\n", s, errno);
    else fprintf(stderr, "error %d\n", errno);
}

/* Extra crisp helpers */
void yield(void) { sys_call0(SYS_YIELD); }
void sleep_ticks(uint32_t ticks) { sys_call1(SYS_SLEEP, ticks); }
uint32_t get_ticks(void) { return (uint32_t)sys_call0(SYS_TICKS); }
int meminfo(sys_meminfo_t *out) { return sys_call1(SYS_MEMINFO, (uint32_t)(uintptr_t)out); }
void crisp_reboot(void) { sys_call0(SYS_REBOOT); }
void crisp_poweroff(void) { sys_call0(SYS_POWEROFF); }
ssize_t getrandom(void *buf, size_t len, unsigned int flags)
{
    (void)flags;
    return (ssize_t)sys_call2(SYS_GETRANDOM, (uint32_t)(uintptr_t)buf, (uint32_t)len);
}

/* =========================================================================
 * <crisp_tty.h> — Shared consistent CLI line editor
 * ========================================================================= */
static void tty_redraw(const char *prompt, const char *buf, size_t len, size_t cursor)
{
    fputs("\x1b[?25l\r", stdout);
    if (prompt)
        fputs(prompt, stdout);
    if (len > 0)
        fwrite(buf, 1, len, stdout);
    fputs("\x1b[K", stdout);
    size_t back = len - cursor;
    if (back > 0)
        printf("\x1b[%uD", (uint32_t)back);
    fputs("\x1b[?25h", stdout);
    fflush(stdout);
}

#define CRISP_HIST_MAX 16
#define CRISP_HIST_LEN 160
static char g_hist[CRISP_HIST_MAX][CRISP_HIST_LEN];
static int  g_hist_count;
static crisp_tab_fn g_tab_fn;

void crisp_history_add(const char *line)
{
    if (!line || !line[0])
        return;
    if (g_hist_count > 0 && strcmp(g_hist[g_hist_count - 1], line) == 0)
        return;
    if (g_hist_count < CRISP_HIST_MAX) {
        strncpy(g_hist[g_hist_count], line, CRISP_HIST_LEN - 1);
        g_hist[g_hist_count][CRISP_HIST_LEN - 1] = '\0';
        g_hist_count++;
    } else {
        for (int i = 1; i < CRISP_HIST_MAX; i++)
            strcpy(g_hist[i - 1], g_hist[i]);
        strncpy(g_hist[CRISP_HIST_MAX - 1], line, CRISP_HIST_LEN - 1);
        g_hist[CRISP_HIST_MAX - 1][CRISP_HIST_LEN - 1] = '\0';
    }
}

void crisp_set_tab_completer(crisp_tab_fn fn)
{
    g_tab_fn = fn;
}

int crisp_readline(const char *prompt, char *buf, size_t cap, crisp_char_filter_t filter)
{
    if (!buf || cap == 0)
        return -1;
    size_t len = 0;
    size_t cursor = 0;
    int hist_idx = g_hist_count;
    int ret = -1;
    struct termios saved_t;
    int have_t = (tcgetattr(STDIN_FILENO, &saved_t) == 0);
    if (have_t && (saved_t.c_lflag & (ICANON | ISIG))) {
        struct termios raw_t = saved_t;
        raw_t.c_lflag &= ~(ICANON | ISIG);
        tcsetattr(STDIN_FILENO, TCSANOW, &raw_t);
    }
    buf[0] = '\0';

    if (prompt)
        fputs(prompt, stdout);
    fputs("\x1b[?25h", stdout);
    fflush(stdout);

    for (;;) {
        int c = getchar();
        if (c == EOF) {
            buf[len] = '\0';
            ret = -1;
            break;
        }
        if (c == '\r' || c == '\n') {
            fputs("\x1b[?25l\n\x1b[?25h", stdout);
            fflush(stdout);
            buf[len] = '\0';
            ret = (int)len;
            break;
        }
        if (c == 0x03) { /* Ctrl-C: cancel current line and return empty */
            fputs("\x1b[?25l^C\n\x1b[?25h", stdout);
            fflush(stdout);
            buf[0] = '\0';
            ret = 0;
            break;
        }
        if (c == 0x01) { /* Ctrl-A: start of line */
            cursor = 0;
            tty_redraw(prompt, buf, len, cursor);
        } else if (c == 0x02) { /* Ctrl-B: backward char */
            if (cursor > 0) { cursor--; tty_redraw(prompt, buf, len, cursor); }
        } else if (c == 0x05) { /* Ctrl-E: end of line */
            cursor = len;
            tty_redraw(prompt, buf, len, cursor);
        } else if (c == 0x06) { /* Ctrl-F: forward char */
            if (cursor < len) { cursor++; tty_redraw(prompt, buf, len, cursor); }
        } else if (c == 0x0B) { /* Ctrl-K: kill to end */
            len = cursor;
            buf[len] = '\0';
            tty_redraw(prompt, buf, len, cursor);
        } else if (c == 0x0C) { /* Ctrl-L: clear screen & redraw */
            fputs("\x1b[2J\x1b[H", stdout);
            tty_redraw(prompt, buf, len, cursor);
        } else if (c == 0x14) { /* Ctrl-T: transpose two chars */
            if (len >= 2 && cursor > 0) {
                size_t p = (cursor == len) ? (len - 1) : cursor;
                char tmp = buf[p - 1];
                buf[p - 1] = buf[p];
                buf[p] = tmp;
                if (cursor < len) cursor++;
                tty_redraw(prompt, buf, len, cursor);
            }
        } else if (c == 0x15) { /* Ctrl-U: kill from start to cursor */
            if (cursor > 0) {
                memmove(buf, buf + cursor, len - cursor + 1);
                len -= cursor;
                cursor = 0;
                tty_redraw(prompt, buf, len, cursor);
            }
        } else if (c == 0x17) { /* Ctrl-W: delete previous word */
            size_t old = cursor;
            while (cursor > 0 && buf[cursor - 1] == ' ') cursor--;
            while (cursor > 0 && buf[cursor - 1] != ' ') cursor--;
            size_t del = old - cursor;
            if (del > 0) {
                memmove(buf + cursor, buf + old, len - old + 1);
                len -= del;
                tty_redraw(prompt, buf, len, cursor);
            }
        } else if (c == 0x04) { /* Ctrl-D: forward delete (or EOF on empty line) */
            if (len == 0) {
                fputs("\x1b[?25l\n\x1b[?25h", stdout);
                fflush(stdout);
                buf[0] = '\0';
                ret = -1;
                break;
            }
            if (cursor < len) {
                memmove(buf + cursor, buf + cursor + 1, len - cursor);
                len--;
                tty_redraw(prompt, buf, len, cursor);
            }
        } else if (c == '\b' || c == 0x7F) {
            if (cursor > 0) {
                memmove(buf + cursor - 1, buf + cursor, len - cursor + 1);
                cursor--;
                len--;
                tty_redraw(prompt, buf, len, cursor);
            }
        } else if (c == 0x1B) {
            if (getchar() == '[') {
                int c2 = getchar();
                if (c2 == 'D' && cursor > 0) {
                    cursor--;
                    tty_redraw(prompt, buf, len, cursor);
                } else if (c2 == 'C' && cursor < len) {
                    cursor++;
                    tty_redraw(prompt, buf, len, cursor);
                } else if (c2 == 'A') { /* Up: history */
                    if (hist_idx > 0) {
                        hist_idx--;
                        strncpy(buf, g_hist[hist_idx], cap - 1);
                        buf[cap - 1] = '\0';
                        len = strlen(buf);
                        cursor = len;
                        tty_redraw(prompt, buf, len, cursor);
                    }
                } else if (c2 == 'B') { /* Down: history */
                    if (hist_idx < g_hist_count) {
                        hist_idx++;
                        if (hist_idx == g_hist_count) {
                            buf[0] = '\0';
                            len = 0;
                            cursor = 0;
                        } else {
                            strncpy(buf, g_hist[hist_idx], cap - 1);
                            buf[cap - 1] = '\0';
                            len = strlen(buf);
                            cursor = len;
                        }
                        tty_redraw(prompt, buf, len, cursor);
                    }
                } else if (c2 == 'H') { /* Home */
                    cursor = 0;
                    tty_redraw(prompt, buf, len, cursor);
                } else if (c2 == 'F') { /* End */
                    cursor = len;
                    tty_redraw(prompt, buf, len, cursor);
                } else if (c2 >= '0' && c2 <= '9') {
                    int c3 = getchar(); /* consume '~' */
                    if (c2 == '3' && c3 == '~' && cursor < len) { /* Forward Delete */
                        memmove(buf + cursor, buf + cursor + 1, len - cursor);
                        len--;
                        tty_redraw(prompt, buf, len, cursor);
                    } else if (c2 == '1' && c3 == '~') {
                        cursor = 0;
                        tty_redraw(prompt, buf, len, cursor);
                    } else if (c2 == '4' && c3 == '~') {
                        cursor = len;
                        tty_redraw(prompt, buf, len, cursor);
                    }
                }
            }
        } else if (c == '\t') {
            if (g_tab_fn) {
                g_tab_fn(buf, &len, &cursor, cap);
                tty_redraw(prompt, buf, len, cursor);
            }
        } else if (isprint(c)) {
            int out_c = filter ? filter(c) : c;
            if (out_c && len + 1 < cap) {
                memmove(buf + cursor + 1, buf + cursor, len - cursor + 1);
                buf[cursor++] = (char)out_c;
                len++;
                if (cursor == len) {
                    putchar(out_c);
                } else {
                    tty_redraw(prompt, buf, len, cursor);
                }
            }
        }
    }
    if (have_t && (saved_t.c_lflag & (ICANON | ISIG)))
        tcsetattr(STDIN_FILENO, TCSANOW, &saved_t);
    return ret;
}
