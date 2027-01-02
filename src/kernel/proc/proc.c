/*
 * the crisp kernel — fair preemptive 68k scheduler, CRX1 loader & memory reclamation
 *
 * Uses a unified exception-frame context switch (via 60 Hz VIA IRQ and TRAP #2)
 * compatible with both MC68000 (6-byte frame) and MC68020 (8-byte Format 0 frame).
 */
#include "crisp.h"
#include "floppy.h"
#include "proc.h"
#include "syscall.h"
#include "env.h"
#include "kalloc.h"
#include "radius.h"
#include "vfs.h"
#include "kstring.h"
#include "net.h"
#include "netif.h"
#include "gui.h"
#include "pty.h"

static proc_t           g_procs[PROC_MAX];
static proc_t          *g_current;
static volatile uint8_t g_cpu_halted;

void cpu_halt(void)
{
    g_cpu_halted = 1;
    __asm__ __volatile__("stop #0x2000" ::: "memory");
    g_cpu_halted = 0;
}
static uint16_t         g_next_pid = 1;
static volatile int     g_preempt_depth = 0;
static volatile uint16_t g_fg_pid = 0;
static volatile bool     g_sigint_pending = false;

bool proc_has_foreground(void) { return g_fg_pid != 0; }
bool proc_is_cpu_busy(void) { return g_current != NULL && g_current->state == PROC_RUNNING && !g_cpu_halted; }
void proc_request_sigint(void) { if (g_fg_pid != 0) g_sigint_pending = true; }

void preempt_disable(void) { g_preempt_depth++; }
void preempt_enable(void)  { if (g_preempt_depth > 0) g_preempt_depth--; }

void proc_init(void)
{
    kmemset(g_procs, 0, sizeof(g_procs));
    g_procs[0].pid      = 0;
    g_procs[0].ppid     = 0;
    g_procs[0].wait_pid = 0;
    g_procs[0].state    = PROC_RUNNING;
    g_procs[0].priority = PRIO_NORMAL;
    g_procs[0].quantum  = PROC_QUANTUM;
    kstrcpy(g_procs[0].name, "init");
    kstrcpy(g_procs[0].cwd, "/");
    g_procs[0].env = (env_var_t *)kzalloc(sizeof(env_var_t) * ENV_MAX_VARS);
#ifdef __mc68020__
    if (radius_has_fpu())
        g_procs[0].fpu = (proc_fpu_ctx_t *)kzalloc(sizeof(proc_fpu_ctx_t));
#endif
    fd_init_proc(&g_procs[0]);
    g_current = &g_procs[0];
    tty_init();
    pty_init();
}

proc_t *proc_current(void) { return g_current; }

proc_t *proc_get(int index)
{
    if (index < 0 || index >= PROC_MAX)
        return NULL;
    return &g_procs[index];
}

/* Priority-aware round-robin picker */
static proc_t *pick_next(void)
{
    int cur_idx = (int)(g_current - g_procs);
    for (int prio = PRIO_HIGH; prio >= PRIO_LOW; prio--) {
        for (int off = 1; off <= PROC_MAX; off++) {
            int idx = (cur_idx + off) % PROC_MAX;
            if (g_procs[idx].state == PROC_RUNNABLE && (int)g_procs[idx].priority == prio)
                return &g_procs[idx];
        }
    }
    if (g_current->state == PROC_RUNNING || g_current->state == PROC_RUNNABLE)
        return g_current;
    /* Nothing runnable. Do not wake PID 0 or any other sleeper. */
    return NULL;
}

#ifdef __mc68020__
/* Lazy MC68881 FPU context switch: integer-only processes only pay a 4-byte
 * NULL fsave/frestore; processes that actually use FP get full register +
 * internal pipeline state preservation across preemptive switches. */
static void proc_fpu_switch(proc_t *prev, proc_t *next)
{
    if (!radius_has_fpu() || prev == next || !prev->fpu || !next->fpu)
        return;

    __asm__ __volatile__("fsave (%0)" : : "a"(prev->fpu->frame) : "memory");
    if (prev->fpu->frame[0] != 0) {
        __asm__ __volatile__(
            "fmovem.x %%fp0-%%fp7,(%0)\n\t"
            "fmovem.l %%fpcr/%%fpsr/%%fpiar,(%1)"
            : : "a"(prev->fpu->regs), "a"(prev->fpu->ctrl) : "memory"
        );
    }

    if (next->fpu->frame[0] != 0) {
        __asm__ __volatile__(
            "fmovem.l (%0),%%fpcr/%%fpsr/%%fpiar\n\t"
            "fmovem.x (%1),%%fp0-%%fp7"
            : : "a"(next->fpu->ctrl), "a"(next->fpu->regs) : "memory"
        );
    }
    __asm__ __volatile__("frestore (%0)" : : "a"(next->fpu->frame) : "memory");
}
#endif

/* Called from vectors.S (TRAP #2) with full d0-d7/a0-a6 + CPU exception frame on cur_sp */
uint32_t *proc_yield_sched(uint32_t *cur_sp)
{
    proc_t *prev = g_current;
    proc_t *next;
    prev->sp = cur_sp;

    if (prev->state == PROC_RUNNING)
        prev->state = PROC_RUNNABLE;

    next = pick_next();
    if (!next) {
        /* Resume the sleeper so it can halt with stop #0x2000. */
        g_current = prev;
        return prev->sp;
    }
    next->state = PROC_RUNNING;
    next->quantum = PROC_QUANTUM;
    g_current = next;
#ifdef __mc68020__
    proc_fpu_switch(prev, next);
#endif
    /* Detached exits stay zombies until reaped. Do that here so their
     * image/stack/heap return immediately, without waiting for the next spawn. */
    proc_reap_zombies();
    return next->sp;
}

static void proc_halt_while_sleeping(void)
{
    while (g_current && g_current->state == PROC_SLEEPING) {
        net_timer();
        floppy_idle();
        cpu_halt();
    }
}

/* Called from vectors.S on VIA IRQ — only ticks/preempts on 60 Hz VBL */
uint32_t *proc_irq_tick_and_sched(uint32_t *cur_sp)
{
    if (!g_current || !via_consume_vbl())
        return cur_sp;

    /* Halted wait (stop #0x2000) is idle even if the process is still RUNNING. */
    if (g_current->state == PROC_RUNNING && !g_cpu_halted)
        g_current->ticks++;

    /* Wake any sleeping processes whose timer has expired (not waiting on a child) */
    uint32_t now = via_get_ticks();
    int woke = 0;
    for (int i = 0; i < PROC_MAX; i++) {
        if (g_procs[i].state == PROC_SLEEPING &&
            g_procs[i].wait_pid == 0 &&
            (int32_t)(now - g_procs[i].sleep_until) >= 0) {
            g_procs[i].state = PROC_RUNNABLE;
            g_procs[i].wake_pending = 1;
            woke = 1;
        }
    }

    /* Deliver pending Ctrl-C (SIGINT) to foreground child process */
    if (g_preempt_depth == 0 && g_sigint_pending && g_fg_pid != 0) {
        g_sigint_pending = false;
        uint16_t victim = g_fg_pid;
        fb_console_set_cursor(false);
        kputs("^C\n");
        fb_console_set_cursor(true);
        proc_deliver_signal(victim, SIGINT);
        return proc_yield_sched(cur_sp);
    }

    if (g_current->state == PROC_RUNNING && g_current->quantum > 0)
        g_current->quantum--;
    if (g_preempt_depth > 0)
        return cur_sp;
    /* Sleepers must yield so a newly runnable peer can run. A timer expiry
     * or end of timeslice does the same for a running process. */
    if (g_current->state != PROC_RUNNING || woke || g_current->quantum == 0)
        return proc_yield_sched(cur_sp);

    return cur_sp;
}

void proc_yield(void)
{
    __asm__ __volatile__("trap #2" ::: "memory");
}

void proc_sleep_ticks(uint32_t ticks)
{
    if (ticks == 0) {
        proc_yield();
        return;
    }
    if (g_current->wake_pending) {
        g_current->wake_pending = 0;
        return;
    }
    g_current->sleep_until = via_get_ticks() + ticks;
    g_current->state = PROC_SLEEPING;
    proc_yield();

    while (g_current->state == PROC_SLEEPING) {
        net_timer();
        floppy_idle();
        cpu_halt();
        if (g_current->wake_pending) {
            g_current->wake_pending = 0;
            g_current->state = PROC_RUNNING;
            return;
        }
        if ((int32_t)(via_get_ticks() - g_current->sleep_until) >= 0) {
            g_current->state = PROC_RUNNING;
            g_current->wake_pending = 0;
            return;
        }
    }
    g_current->wake_pending = 0;
}

void proc_wake(uint16_t pid)
{
    int i;
    for (i = 0; i < PROC_MAX; i++) {
        if (g_procs[i].pid == pid && g_procs[i].wait_pid == 0) {
            if (g_procs[i].state == PROC_SLEEPING) {
                g_procs[i].state = PROC_RUNNABLE;
                g_procs[i].wake_pending = 1;
                return;
            }
            if (g_procs[i].state == PROC_RUNNING ||
                g_procs[i].state == PROC_RUNNABLE) {
                g_procs[i].wake_pending = 1;
                return;
            }
        }
    }
}

/* Drop I/O as soon as a process exits so pipe readers see EOF.
 * Reap still calls this; fd_close_all is idempotent. */
static void proc_release_io(proc_t *p)
{
    if (!p)
        return;
    fd_close_all(p);
    sock_close_pid(p->pid);
    ui_proc_exit(p->pid);
    ipc_proc_exit(p->pid);
}

static void proc_reap(proc_t *p)
{
    if (p->stack_base) {
        if (*(uint32_t *)p->stack_base != PROC_STACK_CANARY)
            kprintf("proc: stack overflow detected in PID %u (%s)!\n", p->pid, p->name);
#ifdef CRISP_DEBUG
        else {
            uint8_t *s = (uint8_t *)p->stack_base;
            uint32_t unused = 4;
            while (unused < p->stack_size && s[unused] == 0xA5)
                unused++;
            kdebug("stack: %s used %u / %u\n", p->name,
                   p->stack_size - unused, p->stack_size);
        }
#endif
    }

    proc_release_io(p);

    /* Reclaim ALL allocations owned by this PID (image, stack, leaked mallocs!) */
    kalloc_free_pid(p->pid);
    p->image_base = NULL;
    p->stack_base = NULL;
    p->env = NULL;
#ifdef __mc68020__
    p->fpu = NULL;
#endif
    p->state = PROC_UNUSED;
}

static bool proc_parent_alive(uint16_t ppid)
{
    if (ppid == 0)
        return true;
    for (int i = 1; i < PROC_MAX; i++) {
        proc_t *p = &g_procs[i];
        if (p->pid == ppid && p->state != PROC_UNUSED && p->state != PROC_ZOMBIE)
            return true;
    }
    return false;
}

void proc_reap_zombies(void)
{
    for (int i = 1; i < PROC_MAX; i++) {
        proc_t *p = &g_procs[i];
        if (p->state != PROC_ZOMBIE || p == g_current)
            continue;
        if (p->detached || !proc_parent_alive(p->ppid))
            proc_reap(p);
    }
}

/* Mark a process dead, wake anyone blocked on it, and reap immediately when
 * nobody is waiting for its exit status. */
static void proc_set_dead(proc_t *victim, int code)
{
    uint16_t vpid = victim->pid;
    bool has_waiter = false;

    victim->exit_code = code;
    proc_release_io(victim);
    for (int j = 0; j < PROC_MAX; j++) {
        if (g_procs[j].state == PROC_SLEEPING && g_procs[j].wait_pid == vpid) {
            g_procs[j].wait_pid = 0;
            g_procs[j].state = PROC_RUNNABLE;
            has_waiter = true;
        }
    }
    if (victim == g_current || has_waiter)
        victim->state = PROC_ZOMBIE;
    else
        proc_reap(victim);
}

/* Children live only as long as their parent/shell. Close a terminal or kill
 * a shell and its whole process subtree goes away instead of being orphaned. */
static void proc_cascade_children(uint16_t pid)
{
    for (int i = 1; i < PROC_MAX; i++) {
        proc_t *c = &g_procs[i];
        if (c->state == PROC_UNUSED || c->state == PROC_ZOMBIE)
            continue;
        if (c->ppid != pid || c == g_current)
            continue;
        uint16_t cpid = c->pid;
        proc_cascade_children(cpid);
        proc_set_dead(c, 128 + SIGTERM);
    }
}

void proc_exit(int code)
{
    proc_t *cur = g_current;
    if (cur == &g_procs[0])
        return;

    uint16_t pid = cur->pid;
    proc_set_dead(cur, code);
    proc_cascade_children(pid);
    proc_yield();

    for (;;)
        cpu_halt();
}

int proc_kill(uint16_t pid)
{
    if (pid == 0)
        return -1; /* never kill kernel shell */
    return proc_deliver_signal(pid, SIGKILL);
}

static void proc_trampoline(void)
{
    proc_t *cur = g_current;
    typedef int (*entry_fn_t)(int argc, char **argv);
    entry_fn_t fn = (entry_fn_t)(uintptr_t)cur->entry_addr;
    int rc = fn(cur->argc, cur->argv);
    proc_exit(rc);
}

static int proc_spawn_ex(const char *path, int argc, char **argv,
                         bool wait, bool orphan,
                         int in_fd, int out_fd, int err_fd);

int proc_spawn(const char *path, int argc, char **argv, bool wait)
{
    return proc_spawn_ex(path, argc, argv, wait, false, -1, -1, -1);
}

int proc_spawn_orphan(const char *path, int argc, char **argv)
{
    return proc_spawn_ex(path, argc, argv, false, true, -1, -1, -1);
}

int proc_spawn_stdio(const char *path, int argc, char **argv, bool wait,
                     int in_fd, int out_fd, int err_fd)
{
    return proc_spawn_ex(path, argc, argv, wait, false, in_fd, out_fd, err_fd);
}

static int proc_spawn_ex(const char *path, int argc, char **argv,
                         bool wait, bool orphan,
                         int in_fd, int out_fd, int err_fd)
{
    proc_reap_zombies();
    preempt_disable();

    int fd = -1;
    if (arch_is_68020() && path) {
        char alt[VFS_MAX_PATH];
        const char *prefix = NULL;
        const char *rest = NULL;
        if (kstrncmp(path, "/bin/", 5) == 0) {
            prefix = "/bin020/";
            rest = path + 5;
        } else if (kstrncmp(path, "/apps/bin/", 10) == 0) {
            prefix = "/apps/bin020/";
            rest = path + 10;
        }
        if (prefix && rest[0] &&
            kstrlen(prefix) + kstrlen(rest) + 1U <= sizeof(alt)) {
            kstrcpy(alt, prefix);
            kstrcpy(alt + kstrlen(prefix), rest);
            fd = vfs_open(alt, O_RDONLY);
        }
    }
    if (fd < 0)
        fd = vfs_open(path, O_RDONLY);
    if (fd < 0) {
        preempt_enable();
        return -1;
    }

    crx1_hdr_t hdr;
    if (vfs_read(fd, &hdr, sizeof(hdr)) != (int)sizeof(hdr) ||
        hdr.magic != CRX1_MAGIC) {
        vfs_close(fd);
        preempt_enable();
        return -2;
    }

    uint32_t img_size = hdr.text_size + hdr.data_size + hdr.bss_size;
    uint32_t stack_sz = (hdr.stack_size >= 2048U && hdr.stack_size <= 131072U)
                      ? hdr.stack_size : 16384U;
    stack_sz = (stack_sz + 3U) & ~3U;

    proc_t *slot = NULL;
    for (int i = 1; i < PROC_MAX; i++) {
        if (g_procs[i].state == PROC_UNUSED) {
            slot = &g_procs[i];
            break;
        }
    }
    if (!slot) {
        vfs_close(fd);
        preempt_enable();
        return -3;
    }

    uint16_t pid = g_next_pid++;
    if (pid == 0) pid = g_next_pid++;

    uint8_t *base = (uint8_t *)kmalloc_pid(img_size, pid);
    if (!base) {
        vfs_close(fd);
        preempt_enable();
        return -4;
    }

    uint32_t load_bytes = hdr.text_size + hdr.data_size;
    if (load_bytes > 0 && vfs_read(fd, base, load_bytes) != (int)load_bytes) {
        kalloc_free_pid(pid);
        vfs_close(fd);
        preempt_enable();
        return -5;
    }

    if (hdr.bss_size > 0)
        kmemset(base + load_bytes, 0, hdr.bss_size);

    /* Read and apply relocations in 256-entry (1 KB) batches instead of 4B/call */
    uint32_t rel_rem = hdr.reloc_count;
    static uint32_t rel_buf[256];
    while (rel_rem > 0) {
        uint32_t chunk = (rel_rem > 256U) ? 256U : rel_rem;
        uint32_t nbytes = chunk * 4U;
        if (vfs_read(fd, rel_buf, nbytes) != (int)nbytes) {
            kalloc_free_pid(pid);
            vfs_close(fd);
            preempt_enable();
            return -6;
        }
        for (uint32_t i = 0; i < chunk; i++) {
            uint32_t roff = rel_buf[i];
            if (roff + 4 > load_bytes) {
                kalloc_free_pid(pid);
                vfs_close(fd);
                preempt_enable();
                return -6;
            }
            uint32_t *target = (uint32_t *)(base + roff);
            *target += (uint32_t)(uintptr_t)base;
        }
        rel_rem -= chunk;
    }
    vfs_close(fd);

    /* Flush 68020 I-cache so CPU sees freshly relocated instructions! */
    arch_icache_flush();

    void *stack = kmalloc_pid(stack_sz, pid);
    if (!stack) {
        kalloc_free_pid(pid);
        preempt_enable();
        return -4;
    }
#ifdef CRISP_DEBUG
    /* Debug builds use the fill pattern to report unused stack in proc_reap. */
    kmemset(stack, 0xA5, stack_sz);
#endif
    *(uint32_t *)stack = PROC_STACK_CANARY;

    /* Copy argv into PID-owned memory so background jobs never dangle */
    char **argv_copy = NULL;
    if (argc > 0 && argv) {
        argv_copy = (char **)kmalloc_pid((uint32_t)(argc + 1) * sizeof(char *), pid);
        if (argv_copy) {
            for (int i = 0; i < argc; i++) {
                size_t alen = kstrlen(argv[i]) + 1;
                argv_copy[i] = (char *)kmalloc_pid((uint32_t)alen, pid);
                if (argv_copy[i])
                    kmemcpy(argv_copy[i], argv[i], alen);
            }
            argv_copy[argc] = NULL;
        }
    }

    env_var_t *env_buf = (env_var_t *)kmalloc_pid(sizeof(env_var_t) * ENV_MAX_VARS, pid);
    if (!env_buf) {
        kalloc_free_pid(pid);
        preempt_enable();
        return -4;
    }
#ifdef __mc68020__
    proc_fpu_ctx_t *fpu_buf = NULL;
    if (radius_has_fpu()) {
        fpu_buf = (proc_fpu_ctx_t *)kmalloc_pid(sizeof(proc_fpu_ctx_t), pid);
        if (!fpu_buf) {
            kalloc_free_pid(pid);
            preempt_enable();
            return -4;
        }
        kmemset(fpu_buf, 0, sizeof(*fpu_buf));
    }
#endif

    kmemset(slot, 0, sizeof(*slot));
    slot->env        = env_buf;
#ifdef __mc68020__
    slot->fpu        = fpu_buf;
#endif
    slot->pid        = pid;
    slot->ppid       = orphan ? 0 : (g_current ? g_current->pid : 0);
    slot->state      = PROC_RUNNABLE;
    /* Foreground waits, detached orphan relaunches, and children of GUI apps
     * stay interactive. Console background jobs (`cmd &`) remain PRIO_LOW. */
    if (wait || orphan)
        slot->priority = PRIO_NORMAL;
    else if (g_current && (g_current->flags & 1U))
        slot->priority = PRIO_NORMAL;
    else
        slot->priority = PRIO_LOW;
    slot->quantum    = PROC_QUANTUM;
    slot->detached   = orphan || !wait;
    slot->image_base = base;
    slot->image_size = img_size;
    slot->stack_base = stack;
    slot->stack_size = stack_sz;
    slot->entry_addr = (uint32_t)(uintptr_t)(base + hdr.entry_off);
    slot->argc       = argc;
    slot->argv       = argv_copy ? argv_copy : argv;
    slot->flags      = hdr.flags; /* 1 = GUI app; ui_init() takes the screen */
    if (g_current) {
        kstrcpy(slot->cwd, g_current->cwd[0] ? g_current->cwd : "/");
        env_copy(slot->env, g_current->env);
        fd_inherit(slot, g_current);
        if (in_fd >= 0)
            fd_dup2(slot, in_fd, 0);
        if (out_fd >= 0)
            fd_dup2(slot, out_fd, 1);
        if (err_fd >= 0)
            fd_dup2(slot, err_fd, 2);
        /* Newly spawned binaries start with default signal dispositions (SIG_DFL)
         * rather than inheriting a shell's SIG_IGN or parent code pointers. */
        kmemset(slot->sig_handler, 0, sizeof(slot->sig_handler));
    } else {
        kmemset(slot->env, 0, sizeof(env_var_t) * ENV_MAX_VARS);
        kstrcpy(slot->cwd, "/");
        fd_init_proc(slot);
    }

    const char *bn = kstrrchr(path, '/');
    bn = bn ? (bn + 1) : path;
    kstrncpy(slot->name, bn, sizeof(slot->name) - 1);

    /* Build initial exception frame matching vectors.S (rte):
     *   68020: [format/vec:2 = 0x0000] [PC:4] [SR:2 = 0x2000]
     *   68000: [PC:4] [SR:2 = 0x2000]
     *   below that: 15 saved regs (d0-d7, a0-a6 = 60 bytes)
     */
    uint8_t *sp8 = (uint8_t *)stack + stack_sz;
    if (arch_is_68020()) {
        sp8 -= 2;
        *(uint16_t *)sp8 = 0x0000; /* Format 0 */
    }
    sp8 -= 4;
    *(uint32_t *)sp8 = (uint32_t)(uintptr_t)proc_trampoline;
    sp8 -= 2;
    *(uint16_t *)sp8 = 0x2000; /* Supervisor mode, IRQs enabled */

    uint32_t *sp = (uint32_t *)sp8;
    for (int i = 0; i < 15; i++)
        *--sp = 0;
    slot->sp = sp;

    preempt_enable();

    if (!wait)
        return (int)pid;

    /* Block parent cleanly (0% CPU) until child exits and wakes us.
     * Disable preemption around the check/sleep so a fast child cannot
     * exit and miss the wakeup. */
    uint16_t prev_fg = g_fg_pid;
    g_fg_pid = pid;
    g_sigint_pending = false;
    preempt_disable();
    while (slot->state != PROC_ZOMBIE) {
        g_current->wait_pid = pid;
        g_current->state = PROC_SLEEPING;
        preempt_enable();
        proc_yield();
        proc_halt_while_sleeping();
        preempt_disable();
    }
    g_fg_pid = prev_fg;
    g_current->wait_pid = 0;
    g_current->state = PROC_RUNNING;

    int rc = slot->exit_code;
    proc_reap(slot);
    preempt_enable();
    return rc;
}

int proc_deliver_signal(uint16_t pid, int sig)
{
    if (sig <= 0 || sig >= PROC_SIG_MAX)
        return -1;
    for (int i = 0; i < PROC_MAX; i++) {
        proc_t *p = &g_procs[i];
        if (p->state == PROC_UNUSED || p->pid != pid)
            continue;
        if (p->state == PROC_ZOMBIE) {
            if (p->detached || !proc_parent_alive(p->ppid))
                proc_reap(p);
            return 0;
        }
        if (sig != SIGKILL) {
            void (*h)(int) = p->sig_handler[sig];
            if (h == SIG_IGN)
                return 0;
            if (h != SIG_DFL) {
                p->sig_pending |= (uint16_t)(1U << sig);
                if (p->state == PROC_SLEEPING && p->wait_pid == 0)
                    p->state = PROC_RUNNABLE;
                return 0;
            }
        }
        /* Default action (and always SIGKILL): terminate */
        if (p->pid == 0)
            return -1;
        if (p == g_current) {
            proc_exit(128 + sig);
            return 0;
        }
        uint16_t vpid = p->pid;
        proc_set_dead(p, 128 + sig);
        proc_cascade_children(vpid);
        return 0;
    }
    return -1;
}

int proc_waitpid(int pid, int *status, int options)
{
    proc_t *self = g_current;
    if (!self)
        return -1;

    for (;;) {
        proc_t *found = NULL;
        for (int i = 1; i < PROC_MAX; i++) {
            if (g_procs[i].state == PROC_UNUSED)
                continue;
            if (g_procs[i].ppid != self->pid)
                continue;
            if (pid > 0 && g_procs[i].pid != (uint16_t)pid)
                continue;
            if (g_procs[i].state == PROC_ZOMBIE) {
                found = &g_procs[i];
                break;
            }
            found = &g_procs[i];
        }
        if (!found)
            return -1;
        if (found->state == PROC_ZOMBIE) {
            int rc = found->exit_code;
            uint16_t cpid = found->pid;
            if (status)
                *status = rc;
            proc_reap(found);
            return (int)cpid;
        }
        if (options & 1) /* WNOHANG */
            return 0;
        preempt_disable();
        if (found->state == PROC_ZOMBIE) {
            preempt_enable();
            continue;
        }
        self->wait_pid = found->pid;
        self->state = PROC_SLEEPING;
        preempt_enable();
        proc_yield();
        proc_halt_while_sleeping();
        self->wait_pid = 0;
        self->state = PROC_RUNNING;
    }
}
