/*
 * the crisp kernel — per-process file descriptors, pipes, and TTY modes
 */
#include "crisp.h"
#include "proc.h"
#include "vfs.h"
#include "net.h"
#include "netif.h"
#include "kalloc.h"
#include "kstring.h"
#include "syscall.h"
#include "pty.h"

#define PIPE_MAX      8
#define PIPE_BUF_SIZE 1024

typedef struct {
    bool     used;
    uint16_t rpos;
    uint16_t wpos;
    uint16_t count;
    uint16_t readers;
    uint16_t writers;
    uint8_t *buf;
} kpipe_t;

static kpipe_t g_pipes[PIPE_MAX];

/* Compact termios subset used by ioctl(TCGETS/TCSETS) */
typedef struct {
    uint32_t c_iflag;
    uint32_t c_oflag;
    uint32_t c_cflag;
    uint32_t c_lflag;
    uint8_t  c_cc[20];
} k_termios_t;

#define K_ICANON 0x0002U
#define K_ECHO   0x0008U
#define K_ISIG   0x0001U
#define K_VMIN   6
#define K_VTIME  5

static k_termios_t g_termios;
static bool        g_tty_raw;

void tty_init(void)
{
    kmemset(&g_termios, 0, sizeof(g_termios));
    g_termios.c_lflag = K_ICANON | K_ECHO | K_ISIG;
    g_termios.c_cc[K_VMIN] = 1;
    g_termios.c_cc[K_VTIME] = 0;
    g_tty_raw = false;
}

int tty_is_raw(void) { return g_tty_raw ? 1 : 0; }
int tty_get_vmin(void) { return g_termios.c_cc[K_VMIN]; }
int tty_get_vtime(void) { return g_termios.c_cc[K_VTIME]; }

int tty_ioctl(uint32_t req, uint32_t arg)
{
    if (req == TIOCGWINSZ) {
        crisp_winsize_t *ws = (crisp_winsize_t *)(uintptr_t)arg;
        if (!ws)
            return -1;
        uint16_t cols = 64, rows = 24;
        fb_console_get_size(&cols, &rows);
        ws->ws_col = cols;
        ws->ws_row = rows;
        ws->ws_xpixel = (uint16_t)(cols * 8U);
        ws->ws_ypixel = (uint16_t)(rows * 14U);
        return 0;
    }
    if (req == TCGETS) {
        k_termios_t *t = (k_termios_t *)(uintptr_t)arg;
        if (!t)
            return -1;
        *t = g_termios;
        return 0;
    }
    if (req == TCSETS) {
        const k_termios_t *t = (const k_termios_t *)(uintptr_t)arg;
        if (!t)
            return -1;
        g_termios = *t;
        g_tty_raw = ((g_termios.c_lflag & K_ICANON) == 0);
        return 0;
    }
    if (req == CRISP_TTY_RAW) {
        g_tty_raw = true;
        g_termios.c_lflag &= ~(K_ICANON | K_ECHO | K_ISIG);
        g_termios.c_cc[K_VMIN] = 1;
        g_termios.c_cc[K_VTIME] = 0;
        return 0;
    }
    if (req == CRISP_TTY_COOKED) {
        g_tty_raw = false;
        g_termios.c_lflag |= (K_ICANON | K_ECHO | K_ISIG);
        g_termios.c_cc[K_VMIN] = 1;
        g_termios.c_cc[K_VTIME] = 0;
        return 0;
    }
    return -1;
}

int tty_read(char *buf, uint32_t len)
{
    if (!buf || len == 0)
        return 0;

    if (!g_tty_raw) {
        buf[0] = kbd_getc();
        if (buf[0] == 0x04) /* Ctrl-D: EOF on cooked tty */
            return 0;
        return 1;
    }

    /* Raw mode: honor VMIN/VTIME (tenths of a second). */
    uint8_t vmin = g_termios.c_cc[K_VMIN];
    uint8_t vtime = g_termios.c_cc[K_VTIME];
    uint32_t got = 0;
    uint32_t start = via_get_ticks();
    uint32_t timeout_ticks = (uint32_t)vtime * 6U; /* ~0.1s * vtime at 60 Hz */

    while (got < len) {
        int c = kbd_getc_nonblock();
        if (c >= 0) {
            buf[got++] = (char)c;
            if (vmin == 0 || got >= vmin)
                break;
            continue;
        }
        if (vmin == 0) {
            if (vtime == 0)
                return (int)got;
            if ((via_get_ticks() - start) >= timeout_ticks)
                return (int)got;
        } else if (got > 0 && vtime > 0 && (via_get_ticks() - start) >= timeout_ticks) {
            return (int)got;
        }
        net_poll();
        proc_yield();
    }
    return (int)got;
}

void fd_init_proc(proc_t *p)
{
    if (!p)
        return;
    kmemset(p->fds, 0, sizeof(p->fds));
    p->fds[0].kind = FD_TTY;
    p->fds[0].rd = 1;
    p->fds[1].kind = FD_TTY;
    p->fds[1].wr = 1;
    p->fds[2].kind = FD_TTY;
    p->fds[2].wr = 1;
}

static void fd_incref(proc_fd_t *f)
{
    if (!f || f->kind == FD_FREE || f->kind == FD_TTY)
        return;
    if (f->kind == FD_FILE)
        vfs_ref(f->obj);
    else if (f->kind == FD_PIPE)
        pipe_ref(f->obj, f->pipe_wr);
    else if (f->kind == FD_SOCK)
        sock_ref(f->obj);
    else if (f->kind == FD_PTYM)
        pty_ref(f->obj, 1);
    else if (f->kind == FD_PTYS)
        pty_ref(f->obj, 0);
}

static void fd_decref(proc_fd_t *f)
{
    if (!f || f->kind == FD_FREE || f->kind == FD_TTY)
        return;
    if (f->kind == FD_FILE)
        vfs_close(f->obj);
    else if (f->kind == FD_PIPE)
        pipe_unref(f->obj, f->pipe_wr);
    else if (f->kind == FD_SOCK)
        sock_close_fd(f->obj);
    else if (f->kind == FD_PTYM)
        pty_unref(f->obj, 1);
    else if (f->kind == FD_PTYS)
        pty_unref(f->obj, 0);
}

void fd_inherit(proc_t *child, proc_t *parent)
{
    if (!child)
        return;
    if (!parent) {
        fd_init_proc(child);
        return;
    }
    kmemcpy(child->fds, parent->fds, sizeof(child->fds));
    for (int i = 0; i < PROC_FD_MAX; i++)
        fd_incref(&child->fds[i]);
}

void fd_close_all(proc_t *p)
{
    if (!p)
        return;
    for (int i = 0; i < PROC_FD_MAX; i++) {
        fd_decref(&p->fds[i]);
        kmemset(&p->fds[i], 0, sizeof(p->fds[i]));
    }
}

int fd_alloc(proc_t *p, uint8_t kind, int16_t obj, int rd, int wr, int pipe_wr)
{
    if (!p)
        return -1;
    for (int i = 0; i < PROC_FD_MAX; i++) {
        if (p->fds[i].kind == FD_FREE) {
            p->fds[i].kind = kind;
            p->fds[i].obj = (int16_t)obj;
            p->fds[i].rd = rd ? 1 : 0;
            p->fds[i].wr = wr ? 1 : 0;
            p->fds[i].pipe_wr = pipe_wr ? 1 : 0;
            return i;
        }
    }
    return -1;
}

proc_fd_t *fd_get(proc_t *p, int fd)
{
    if (!p || fd < 0 || fd >= PROC_FD_MAX)
        return NULL;
    if (p->fds[fd].kind == FD_FREE)
        return NULL;
    return &p->fds[fd];
}

int fd_close(proc_t *p, int fd)
{
    proc_fd_t *f = fd_get(p, fd);
    if (!f)
        return -1;
    fd_decref(f);
    kmemset(f, 0, sizeof(*f));
    return 0;
}

int fd_dup(proc_t *p, int fd)
{
    proc_fd_t *f = fd_get(p, fd);
    if (!f)
        return -1;
    int n = fd_alloc(p, f->kind, f->obj, f->rd, f->wr, f->pipe_wr);
    if (n < 0)
        return -1;
    fd_incref(&p->fds[n]);
    return n;
}

int fd_dup2(proc_t *p, int oldfd, int newfd)
{
    proc_fd_t *f = fd_get(p, oldfd);
    if (!f || newfd < 0 || newfd >= PROC_FD_MAX)
        return -1;
    if (oldfd == newfd)
        return newfd;
    if (p->fds[newfd].kind != FD_FREE)
        fd_close(p, newfd);
    p->fds[newfd] = *f;
    fd_incref(&p->fds[newfd]);
    return newfd;
}

void pipe_ref(int idx, int wr)
{
    if (idx < 0 || idx >= PIPE_MAX || !g_pipes[idx].used)
        return;
    if (wr)
        g_pipes[idx].writers++;
    else
        g_pipes[idx].readers++;
}

void pipe_unref(int idx, int wr)
{
    if (idx < 0 || idx >= PIPE_MAX || !g_pipes[idx].used)
        return;
    if (wr) {
        if (g_pipes[idx].writers > 0)
            g_pipes[idx].writers--;
    } else {
        if (g_pipes[idx].readers > 0)
            g_pipes[idx].readers--;
    }
    if (g_pipes[idx].readers == 0 && g_pipes[idx].writers == 0) {
        if (g_pipes[idx].buf)
            kfree(g_pipes[idx].buf);
        kmemset(&g_pipes[idx], 0, sizeof(g_pipes[idx]));
    }
}

int pipe_create_fds(int fds[2])
{
    proc_t *p = proc_current();
    if (!p || !fds)
        return -1;
    int idx = -1;
    for (int i = 0; i < PIPE_MAX; i++) {
        if (!g_pipes[i].used) {
            idx = i;
            break;
        }
    }
    if (idx < 0)
        return -1;
    uint8_t *pbuf = (uint8_t *)kmalloc(PIPE_BUF_SIZE);
    if (!pbuf)
        return -1;
    kmemset(&g_pipes[idx], 0, sizeof(g_pipes[idx]));
    g_pipes[idx].used = true;
    g_pipes[idx].readers = 1;
    g_pipes[idx].writers = 1;
    g_pipes[idx].buf = pbuf;
    int r = fd_alloc(p, FD_PIPE, (int16_t)idx, 1, 0, 0);
    int w = fd_alloc(p, FD_PIPE, (int16_t)idx, 0, 1, 1);
    if (r < 0 || w < 0) {
        if (r >= 0) fd_close(p, r);
        if (w >= 0) fd_close(p, w);
        if (g_pipes[idx].buf)
            kfree(g_pipes[idx].buf);
        kmemset(&g_pipes[idx], 0, sizeof(g_pipes[idx]));
        return -1;
    }
    fds[0] = r;
    fds[1] = w;
    return 0;
}

int pipe_read(int idx, void *buf, uint32_t len)
{
    if (idx < 0 || idx >= PIPE_MAX || !g_pipes[idx].used || !g_pipes[idx].buf || !buf)
        return -1;
    kpipe_t *p = &g_pipes[idx];
    while (p->count == 0) {
        if (p->writers == 0)
            return 0;
        net_poll();
        proc_sleep_ticks(1);
        if (!p->used)
            return -1;
    }
    uint8_t *dst = (uint8_t *)buf;
    uint32_t got = 0;
    while (got < len && p->count > 0) {
        dst[got++] = p->buf[p->rpos];
        p->rpos = (uint16_t)((p->rpos + 1U) % PIPE_BUF_SIZE);
        p->count--;
    }
    return (int)got;
}

int pipe_write(int idx, const void *buf, uint32_t len)
{
    if (idx < 0 || idx >= PIPE_MAX || !g_pipes[idx].used || !g_pipes[idx].buf || !buf)
        return -1;
    kpipe_t *p = &g_pipes[idx];
    const uint8_t *src = (const uint8_t *)buf;
    uint32_t put = 0;
    while (put < len) {
        if (p->readers == 0)
            return put > 0 ? (int)put : -1;
        if (p->count >= PIPE_BUF_SIZE) {
            net_poll();
            proc_sleep_ticks(1);
            if (!p->used)
                return -1;
            continue;
        }
        p->buf[p->wpos] = src[put++];
        p->wpos = (uint16_t)((p->wpos + 1U) % PIPE_BUF_SIZE);
        p->count++;
    }
    return (int)put;
}
