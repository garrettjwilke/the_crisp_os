/*
 * the crisp kernel — preemptive process manager & CRX1 executable loader
 */
#ifndef THE_CRISP_PROC_H
#define THE_CRISP_PROC_H

#include <stdint.h>
#include <stdbool.h>

#define PROC_MAX          16
#define PROC_QUANTUM      3U   /* 3 VBL ticks (~50 ms) per timeslice */
#define PROC_STACK_CANARY 0xDEADBEEFUL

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

typedef struct proc {
    uint16_t     pid;
    uint16_t     ppid;
    uint16_t     wait_pid;    /* non-zero when blocked waiting for child PID */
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
} proc_t;

void    proc_init(void);
proc_t *proc_current(void);
proc_t *proc_get(int index);
void    proc_yield(void);
void    proc_sleep_ticks(uint32_t ticks);
void    proc_exit(int code);
int     proc_kill(uint16_t pid);
void    proc_reap_zombies(void);
bool    proc_has_foreground(void);
void    proc_request_sigint(void);

/* Preemption lock (protects SCSI / VFS critical sections) */
void    preempt_disable(void);
void    preempt_enable(void);

/* Called from vectors.S on 60 Hz VIA IRQ and TRAP #2 yield */
uint32_t *proc_irq_tick_and_sched(uint32_t *cur_sp);
uint32_t *proc_yield_sched(uint32_t *cur_sp);

/* Load and run a CRX1 binary; wait==false spawns a background job */
int     proc_spawn(const char *path, int argc, char **argv, bool wait);

/* TRAP #0 C dispatcher & stdio redirection hooks */
int32_t syscall_dispatch(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);
void    syscall_set_stdio(const char *in_buf, uint32_t in_len,
                          char *out_buf, uint32_t *out_len, uint32_t out_cap,
                          int redir_vfd);
void    syscall_clear_stdio(void);

#endif /* THE_CRISP_PROC_H */
