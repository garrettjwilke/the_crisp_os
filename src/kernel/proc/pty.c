/*
 * the crisp kernel — pseudo-terminal pairs
 *
 * Master writes become slave input (with optional echo). Slave writes become
 * master output. Each pair has its own termios and winsize so a GUI Terminal
 * never fights the physical Mac console.
 */
#include "crisp.h"
#include "pty.h"
#include "proc.h"
#include "syscall.h"
#include "kstring.h"
#include "netif.h"
#include "gui.h"
#include "kalloc.h"

#define PTY_BUF 1024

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

typedef struct {
    uint8_t  used;
    uint8_t  master_refs;
    uint8_t  slave_refs;
    uint8_t  raw;
    uint16_t in_r, in_w, in_n;     /* master -> slave */
    uint16_t out_r, out_w, out_n;  /* slave -> master */
    uint8_t *in_buf;
    uint8_t *out_buf;
    k_termios_t termios;
    crisp_winsize_t winsize;
    uint16_t master_pid;
    uint16_t slave_pid;
} kpty_t;

static kpty_t g_pty[PTY_MAX];

static void pty_reset_termios(kpty_t *p)
{
    kmemset(&p->termios, 0, sizeof(p->termios));
    p->termios.c_lflag = K_ICANON | K_ECHO | K_ISIG;
    p->termios.c_cc[6] = 1;
    p->raw = 0;
}

void pty_init(void)
{
    kmemset(g_pty, 0, sizeof(g_pty));
}

static kpty_t *pty_get(int idx)
{
    if (idx < 0 || idx >= PTY_MAX || !g_pty[idx].used)
        return NULL;
    return &g_pty[idx];
}

int pty_index_from_name(const char *rel)
{
    int n = 0;
    if (!rel)
        return -1;
    if (rel[0] == '/')
        rel++;
    if (kstrncmp(rel, "pts/", 4) != 0)
        return -1;
    rel += 4;
    if (*rel < '0' || *rel > '9')
        return -1;
    while (*rel >= '0' && *rel <= '9') {
        n = n * 10 + (*rel - '0');
        rel++;
    }
    if (*rel != '\0' || n < 0 || n >= PTY_MAX)
        return -1;
    return n;
}

int pty_open_master(void)
{
    int i;
    for (i = 0; i < PTY_MAX; i++) {
        if (!g_pty[i].used) {
            uint8_t *in_buf = (uint8_t *)kmalloc(PTY_BUF);
            uint8_t *out_buf = (uint8_t *)kmalloc(PTY_BUF);
            if (!in_buf || !out_buf) {
                if (in_buf)
                    kfree(in_buf);
                if (out_buf)
                    kfree(out_buf);
                return -1;
            }
            kmemset(&g_pty[i], 0, sizeof(g_pty[i]));
            g_pty[i].used = 1;
            g_pty[i].master_refs = 1;
            g_pty[i].in_buf = in_buf;
            g_pty[i].out_buf = out_buf;
            pty_reset_termios(&g_pty[i]);
            g_pty[i].winsize.ws_col = 80;
            g_pty[i].winsize.ws_row = 24;
            g_pty[i].winsize.ws_xpixel = 640;
            g_pty[i].winsize.ws_ypixel = 336;
            return i;
        }
    }
    return -1;
}

int pty_open_slave(int idx)
{
    kpty_t *p = pty_get(idx);
    if (!p || p->master_refs == 0)
        return -1;
    p->slave_refs++;
    return 0;
}

void pty_ref(int idx, int master)
{
    kpty_t *p = pty_get(idx);
    if (!p)
        return;
    if (master)
        p->master_refs++;
    else
        p->slave_refs++;
}

void pty_unref(int idx, int master)
{
    kpty_t *p;
    if (idx < 0 || idx >= PTY_MAX || !g_pty[idx].used)
        return;
    p = &g_pty[idx];
    if (master) {
        if (p->master_refs > 0)
            p->master_refs--;
    } else {
        if (p->slave_refs > 0)
            p->slave_refs--;
    }
    if (p->master_refs == 0 && p->slave_refs == 0) {
        if (p->in_buf)
            kfree(p->in_buf);
        if (p->out_buf)
            kfree(p->out_buf);
        kmemset(p, 0, sizeof(*p));
    }
}

static int ring_put(uint8_t *buf, uint16_t *w, uint16_t *n, uint8_t c)
{
    if (*n >= PTY_BUF)
        return -1;
    buf[*w] = c;
    *w = (uint16_t)((*w + 1U) % PTY_BUF);
    (*n)++;
    return 0;
}

static int ring_get(uint8_t *buf, uint16_t *r, uint16_t *n, uint8_t *c)
{
    if (*n == 0)
        return -1;
    *c = buf[*r];
    *r = (uint16_t)((*r + 1U) % PTY_BUF);
    (*n)--;
    return 0;
}

static void pty_note_master(kpty_t *p)
{
    proc_t *cur = proc_current();
    if (p && cur)
        p->master_pid = cur->pid;
}

static void pty_note_slave(kpty_t *p)
{
    proc_t *cur = proc_current();
    if (p && cur)
        p->slave_pid = cur->pid;
}

static void pty_wake_pid(uint16_t pid)
{
    if (pid)
        proc_wake(pid);
}

static void pty_signal_slave_readers(int idx, int sig)
{
    int i, f;
    for (i = 1; i < PROC_MAX; i++) {
        proc_t *pr = proc_get(i);
        if (!pr || pr->state == PROC_UNUSED)
            continue;
        for (f = 0; f < PROC_FD_MAX; f++) {
            if (pr->fds[f].kind == FD_PTYS && pr->fds[f].obj == (int16_t)idx) {
                proc_deliver_signal(pr->pid, sig);
                break;
            }
        }
    }
}

int pty_master_write(int idx, const void *buf, uint32_t len)
{
    kpty_t *p = pty_get(idx);
    const uint8_t *src = (const uint8_t *)buf;
    uint32_t i;
    if (!p || !buf)
        return -1;
    if (p->slave_refs == 0)
        return -1;
    pty_note_master(p);
    for (i = 0; i < len; i++) {
        uint8_t c = src[i];
        if ((p->termios.c_lflag & K_ISIG) && c == 0x03) {
            pty_signal_slave_readers(idx, SIGINT);
            if (p->termios.c_lflag & K_ECHO) {
                static const uint8_t echo_ctrlc[4] = { '^', 'C', '\r', '\n' };
                for (uint32_t k = 0; k < sizeof(echo_ctrlc) && p->out_n < PTY_BUF; k++)
                    ring_put(p->out_buf, &p->out_w, &p->out_n, echo_ctrlc[k]);
                pty_wake_pid(p->master_pid);
                if (ui_gui_active())
                    ui_wake_waiters();
            }
            continue;
        }
        while (p->in_n >= PTY_BUF) {
            net_poll();
            proc_sleep_ticks(1);
            if (!p->used)
                return -1;
        }
        ring_put(p->in_buf, &p->in_w, &p->in_n, c);
    }
    pty_wake_pid(p->slave_pid);
    return (int)len;
}

int pty_master_read(int idx, void *buf, uint32_t len)
{
    kpty_t *p = pty_get(idx);
    uint8_t *dst = (uint8_t *)buf;
    uint32_t got = 0;
    if (!p || !buf)
        return -1;
    pty_note_master(p);
    /* Non-blocking: GUI Terminal polls the master. */
    while (got < len && p->out_n > 0) {
        uint8_t c = 0;
        ring_get(p->out_buf, &p->out_r, &p->out_n, &c);
        dst[got++] = c;
    }
    if (got == 0 && p->slave_refs == 0)
        return 0;
    return (int)got;
}

int pty_slave_write(int idx, const void *buf, uint32_t len)
{
    kpty_t *p = pty_get(idx);
    const uint8_t *src = (const uint8_t *)buf;
    uint32_t put = 0;
    if (!p || !buf)
        return -1;
    pty_note_slave(p);
    while (put < len) {
        if (p->master_refs == 0)
            return put > 0 ? (int)put : -1;
        if (p->out_n >= PTY_BUF) {
            pty_wake_pid(p->master_pid);
            if (ui_gui_active())
                ui_wake_waiters();
            net_poll();
            proc_sleep_ticks(1);
            if (!p->used)
                return -1;
            continue;
        }
        ring_put(p->out_buf, &p->out_w, &p->out_n, src[put++]);
    }
    pty_wake_pid(p->master_pid);
    if (ui_gui_active())
        ui_wake_waiters();
    return (int)put;
}

int pty_slave_read(int idx, void *buf, uint32_t len)
{
    kpty_t *p = pty_get(idx);
    uint8_t *dst = (uint8_t *)buf;
    uint32_t got = 0;
    if (!p || !buf || len == 0)
        return -1;
    pty_note_slave(p);

    if (p->raw) {
        uint8_t vmin = p->termios.c_cc[6];
        uint8_t vtime = p->termios.c_cc[5];
        uint32_t limit = (uint32_t)vtime * 6U; /* tenths of a second -> 60Hz ticks */
        uint32_t t0 = via_get_ticks();
        if (vmin == 0 && vtime == 0) {
            while (got < len && p->in_n > 0) {
                uint8_t c = 0;
                ring_get(p->in_buf, &p->in_r, &p->in_n, &c);
                dst[got++] = c;
            }
            return (int)got;
        }
        while (p->in_n == 0) {
            if (p->master_refs == 0)
                return 0;
            net_poll();
            if (vtime > 0 && (via_get_ticks() - t0) >= limit)
                return 0;
            proc_sleep_ticks(1);
            if (!p->used)
                return -1;
        }
        while (got < len && p->in_n > 0) {
            uint8_t c = 0;
            ring_get(p->in_buf, &p->in_r, &p->in_n, &c);
            dst[got++] = c;
        }
        return (int)got;
    }

    while (p->in_n == 0) {
        if (p->master_refs == 0)
            return 0;
        net_poll();
        /* Sleep until the master writes. A 1-tick poll kept the shell
         * awake 60 times a second and made GUI typing fight the scheduler. */
        proc_sleep_ticks(60);
        if (!p->used)
            return -1;
    }
    while (got < len && p->in_n > 0) {
        uint8_t c = 0;
        ring_get(p->in_buf, &p->in_r, &p->in_n, &c);
        dst[got++] = c;
        if (!p->raw)
            break;
    }
    return (int)got;
}

int pty_ioctl(int idx, int master, uint32_t req, uint32_t arg)
{
    kpty_t *p = pty_get(idx);
    (void)master;
    if (!p)
        return -1;
    if (req == TIOCGWINSZ) {
        crisp_winsize_t *ws = (crisp_winsize_t *)(uintptr_t)arg;
        if (!ws)
            return -1;
        *ws = p->winsize;
        return 0;
    }
    if (req == TIOCSWINSZ) {
        const crisp_winsize_t *ws = (const crisp_winsize_t *)(uintptr_t)arg;
        if (!ws)
            return -1;
        p->winsize = *ws;
        return 0;
    }
    if (req == TCGETS) {
        k_termios_t *t = (k_termios_t *)(uintptr_t)arg;
        if (!t)
            return -1;
        *t = p->termios;
        return 0;
    }
    if (req == TCSETS) {
        const k_termios_t *t = (const k_termios_t *)(uintptr_t)arg;
        if (!t)
            return -1;
        p->termios = *t;
        p->raw = ((p->termios.c_lflag & K_ICANON) == 0);
        return 0;
    }
    if (req == CRISP_TTY_RAW) {
        p->raw = 1;
        p->termios.c_lflag &= ~(K_ICANON | K_ECHO | K_ISIG);
        p->termios.c_cc[6] = 1;
        return 0;
    }
    if (req == CRISP_TTY_COOKED) {
        pty_reset_termios(p);
        return 0;
    }
    if (req == CRISP_PTY_INDEX) {
        int *out = (int *)(uintptr_t)arg;
        if (!out)
            return -1;
        *out = idx;
        return 0;
    }
    return -1;
}
