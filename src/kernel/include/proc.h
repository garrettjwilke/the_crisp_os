/*
 * the crisp kernel — preemptive process manager & CRX1 executable loader
 */
#ifndef THE_CRISP_PROC_H
#define THE_CRISP_PROC_H

#include <stdint.h>
#include <stdbool.h>
#include "env.h"
#include "vfs.h"

#define PROC_MAX          16
#define PROC_CWD_MAX      256
#define PROC_QUANTUM      3U   /* 3 VBL ticks (~50 ms) per timeslice */
#define PROC_STACK_CANARY 0xDEADBEEFUL
#define PROC_FD_MAX       16
#define PROC_SIG_MAX      16

#define FD_FREE  0
#define FD_TTY   1
#define FD_FILE  2
#define FD_PIPE  3
#define FD_SOCK  4
#define FD_PTYM  5
#define FD_PTYS  6

#define SIGHUP    1
#define SIGINT    2
#define SIGQUIT   3
#define SIGKILL   9
#define SIGTERM  15
#define SIGCHLD  17
#define SIG_DFL  ((void (*)(int))0)
#define SIG_IGN  ((void (*)(int))1)

typedef enum {
    PROC_UNUSED   = 0,
    PROC_RUNNABLE = 1,
    PROC_RUNNING  = 2,
    PROC_SLEEPING = 3,
    PROC_ZOMBIE   = 4
} proc_state_t;

typedef enum {
    PRIO_LOW    = 0,
    PRIO_NORMAL = 1,
    PRIO_HIGH   = 2
} proc_prio_t;

typedef struct {
    uint8_t kind;
    uint8_t rd;
    uint8_t wr;
    uint8_t pipe_wr;
    int16_t obj;
} proc_fd_t;

#ifdef __mc68020__
typedef struct {
    uint8_t  frame[216];   /* MC68881/68882 fsave state frame (byte 0 == 0 -> NULL) */
    uint8_t  regs[96];     /* fp0..fp7 (8 x 96-bit extended) */
    uint32_t ctrl[3];      /* fpcr, fpsr, fpiar */
} proc_fpu_ctx_t;
#endif

typedef struct proc {
    uint16_t     pid;
    uint16_t     ppid;
    uint16_t     wait_pid;    /* non-zero when blocked waiting for child PID */
    uint16_t     pad_align;   /* keep 4-byte enums naturally aligned on 68000 */
    proc_state_t state;
    proc_prio_t  priority;
    uint8_t      quantum;     /* remaining ticks in current timeslice */
    bool         detached;    /* background job (&): auto-reap on exit */
    char         name[16];
    uint32_t    *sp;          /* saved exception frame SP for unified rte switch */
    void        *image_base;
    uint32_t     image_size;
    void        *stack_base;
    uint32_t     stack_size;
    int          exit_code;
    uint32_t     sleep_until;
    uint32_t     ticks;
    uint32_t     entry_addr;
    int          argc;
    char       **argv;
    uint32_t     flags;       /* CRX1 flags: 0 = console, 1 = GUI */
    char         cwd[PROC_CWD_MAX];
    proc_fd_t    fds[PROC_FD_MAX];
    env_var_t   *env;
    void       (*sig_handler[PROC_SIG_MAX])(int);
    uint16_t     sig_pending;
    uint8_t      wake_pending; /* set if proc_wake raced with sleep entry */
    uint8_t      pad_wake;
#ifdef __mc68020__
    proc_fpu_ctx_t *fpu;
#endif
} proc_t;

void    proc_init(void);
proc_t *proc_current(void);
proc_t *proc_get(int index);
void    proc_yield(void);
void    proc_sleep_ticks(uint32_t ticks);
void    proc_wake(uint16_t pid);
void    proc_exit(int code);
int     proc_kill(uint16_t pid);
void    proc_reap_zombies(void);
bool    proc_has_foreground(void);
bool    proc_is_cpu_busy(void);
void    proc_request_sigint(void);
int     proc_waitpid(int pid, int *status, int options);
int     proc_deliver_signal(uint16_t pid, int sig);

/* Preemption lock (protects SCSI / VFS critical sections) */
void    preempt_disable(void);
void    preempt_enable(void);

/* Called from vectors.S on 60 Hz VIA IRQ and TRAP #2 yield */
uint32_t *proc_irq_tick_and_sched(uint32_t *cur_sp);
uint32_t *proc_yield_sched(uint32_t *cur_sp);

/* Load and run a CRX1 binary; wait==false spawns a background job */
int     proc_spawn(const char *path, int argc, char **argv, bool wait);
int     proc_spawn_orphan(const char *path, int argc, char **argv);
int     proc_spawn_stdio(const char *path, int argc, char **argv, bool wait,
                         int in_fd, int out_fd, int err_fd);

/* Per-process file descriptors */
void      fd_init_proc(proc_t *p);
void      fd_inherit(proc_t *child, proc_t *parent);
void      fd_close_all(proc_t *p);
int       fd_alloc(proc_t *p, uint8_t kind, int16_t obj, int rd, int wr, int pipe_wr);
proc_fd_t *fd_get(proc_t *p, int fd);
int       fd_close(proc_t *p, int fd);
int       fd_dup(proc_t *p, int fd);
int       fd_dup2(proc_t *p, int oldfd, int newfd);

/* Pipes */
int  pipe_create_fds(int fds[2]);
int  pipe_read(int idx, void *buf, uint32_t len);
int  pipe_write(int idx, const void *buf, uint32_t len);
void pipe_ref(int idx, int wr);
void pipe_unref(int idx, int wr);

/* TTY / termios */
void tty_init(void);
int  tty_is_raw(void);
int  tty_ioctl(uint32_t req, uint32_t arg);
int  tty_read(char *buf, uint32_t len);
int  tty_get_vmin(void);
int  tty_get_vtime(void);

/* TRAP #0 C dispatcher & transitional kernel-shell stdio hooks */
int32_t syscall_dispatch(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);
void    syscall_set_stdio(const char *in_buf, uint32_t in_len,
                          char *out_buf, uint32_t *out_len, uint32_t out_cap,
                          int redir_vfd);
void    syscall_clear_stdio(void);

#endif /* THE_CRISP_PROC_H */
