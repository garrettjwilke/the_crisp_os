/*
 * the crisp kernel — process manager & CRX1 executable loader
 */
#ifndef THE_CRISP_PROC_H
#define THE_CRISP_PROC_H

#include <stdint.h>
#include <stdbool.h>

#define PROC_MAX 16

typedef enum {
    PROC_UNUSED   = 0,
    PROC_RUNNABLE = 1,
    PROC_RUNNING  = 2,
    PROC_SLEEPING = 3,
    PROC_ZOMBIE   = 4
} proc_state_t;

typedef struct proc {
    uint16_t     pid;
    uint16_t     ppid;
    proc_state_t state;
    char         name[16];
    uint32_t    *sp;          /* saved kernel/task stack pointer for ctx_switch */
    void        *image_base;  /* loaded CRX1 image (NULL for kernel task) */
    uint32_t     image_size;
    void        *stack_base;  /* allocated stack (NULL for kernel task) */
    uint32_t     stack_size;
    int          exit_code;
    uint32_t     sleep_until;
    uint32_t     ticks;
    /* Launch args passed to trampoline */
    uint32_t     entry_addr;
    int          argc;
    char       **argv;
} proc_t;

void    proc_init(void);
proc_t *proc_current(void);
proc_t *proc_get(int index);
void    proc_yield(void);
void    proc_sleep_ticks(uint32_t ticks);
void    proc_exit(int code);
void    proc_tick(void);

/* Load and run a CRX1 binary; if wait==true, blocks until exit and returns exit code */
int     proc_spawn(const char *path, int argc, char **argv, bool wait);

/* 68k context switch (kernel/arch/m68k/switch.S) */
void    ctx_switch(uint32_t **old_sp, uint32_t *new_sp);

/* TRAP #0 C dispatcher & stdio redirection hooks (kernel/proc/syscall.c) */
int32_t syscall_dispatch(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);
void    syscall_set_stdio(const char *in_buf, uint32_t in_len,
                          char *out_buf, uint32_t *out_len, uint32_t out_cap,
                          int redir_vfd);
void    syscall_clear_stdio(void);

#endif /* THE_CRISP_PROC_H */
