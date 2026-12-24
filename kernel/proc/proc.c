/*
 * the crisp kernel — process manager, scheduler & CRX1 relocatable loader
 */
#include "crisp.h"
#include "proc.h"
#include "syscall.h"
#include "kalloc.h"
#include "vfs.h"
#include "kstring.h"

static proc_t   g_procs[PROC_MAX];
static proc_t  *g_current;
static uint16_t g_next_pid = 1;

void proc_init(void)
{
    kmemset(g_procs, 0, sizeof(g_procs));
    g_procs[0].pid = 0;
    g_procs[0].ppid = 0;
    g_procs[0].state = PROC_RUNNING;
    kstrcpy(g_procs[0].name, "shell");
    g_current = &g_procs[0];
}

proc_t *proc_current(void)
{
    return g_current;
}

proc_t *proc_get(int index)
{
    if (index < 0 || index >= PROC_MAX)
        return NULL;
    return &g_procs[index];
}

void proc_tick(void)
{
    if (g_current)
        g_current->ticks++;

    uint32_t now = via_get_ticks();
    for (int i = 0; i < PROC_MAX; i++) {
        if (g_procs[i].state == PROC_SLEEPING && now >= g_procs[i].sleep_until)
            g_procs[i].state = PROC_RUNNABLE;
    }
}

static proc_t *pick_next(void)
{
    int cur_idx = (int)(g_current - g_procs);
    for (int off = 1; off <= PROC_MAX; off++) {
        int idx = (cur_idx + off) % PROC_MAX;
        if (g_procs[idx].state == PROC_RUNNABLE)
            return &g_procs[idx];
    }
    return g_current;
}

void proc_yield(void)
{
    proc_t *prev = g_current;
    proc_t *next = pick_next();
    if (!next || next == prev)
        return;

    if (prev->state == PROC_RUNNING)
        prev->state = PROC_RUNNABLE;
    next->state = PROC_RUNNING;
    g_current = next;
    ctx_switch(&prev->sp, next->sp);
}

void proc_sleep_ticks(uint32_t ticks)
{
    if (ticks == 0) {
        proc_yield();
        return;
    }
    g_current->sleep_until = via_get_ticks() + ticks;
    g_current->state = PROC_SLEEPING;

    for (;;) {
        proc_t *next = pick_next();
        if (next != g_current && next->state == PROC_RUNNABLE) {
            proc_t *prev = g_current;
            next->state = PROC_RUNNING;
            g_current = next;
            ctx_switch(&prev->sp, next->sp);
            if (g_current->state == PROC_RUNNING)
                return;
        } else {
            /* No other runnable task: wait for VBL tick interrupt */
            cpu_halt();
            if (via_get_ticks() >= g_current->sleep_until) {
                g_current->state = PROC_RUNNING;
                return;
            }
        }
    }
}

void proc_exit(int code)
{
    proc_t *cur = g_current;
    if (cur == &g_procs[0]) {
        /* Kernel shell never exits */
        return;
    }
    cur->exit_code = code;
    cur->state = PROC_ZOMBIE;

    proc_t *next = pick_next();
    if (next == cur)
        next = &g_procs[0];
    next->state = PROC_RUNNING;
    g_current = next;
    ctx_switch(&cur->sp, next->sp);

    /* Never reached */
    for (;;)
        cpu_halt();
}

static void proc_reap(proc_t *p)
{
    if (p->image_base) {
        kfree(p->image_base);
        p->image_base = NULL;
    }
    if (p->stack_base) {
        kfree(p->stack_base);
        p->stack_base = NULL;
    }
    p->state = PROC_UNUSED;
}

/* Entry trampoline for newly spawned CRX1 processes */
static void proc_trampoline(void)
{
    proc_t *cur = g_current;
    typedef int (*entry_fn_t)(int argc, char **argv);
    entry_fn_t fn = (entry_fn_t)(uintptr_t)cur->entry_addr;
    int rc = fn(cur->argc, cur->argv);
    proc_exit(rc);
}

int proc_spawn(const char *path, int argc, char **argv, bool wait)
{
    int fd = vfs_open(path, O_RDONLY);
    if (fd < 0)
        return -1;

    crx1_hdr_t hdr;
    if (vfs_read(fd, &hdr, sizeof(hdr)) != (int)sizeof(hdr) ||
        hdr.magic != CRX1_MAGIC) {
        vfs_close(fd);
        return -2;
    }

    uint32_t img_size = hdr.text_size + hdr.data_size + hdr.bss_size;
    uint32_t stack_sz = (hdr.stack_size >= 2048U && hdr.stack_size <= 65536U)
                      ? hdr.stack_size : 8192U;

    /* Find a free process slot */
    proc_t *slot = NULL;
    for (int i = 1; i < PROC_MAX; i++) {
        if (g_procs[i].state == PROC_UNUSED) {
            slot = &g_procs[i];
            break;
        }
    }
    if (!slot) {
        vfs_close(fd);
        return -3;
    }

    uint8_t *base = (uint8_t *)kmalloc(img_size);
    if (!base) {
        vfs_close(fd);
        return -4;
    }

    uint32_t load_bytes = hdr.text_size + hdr.data_size;
    if (load_bytes > 0 && vfs_read(fd, base, load_bytes) != (int)load_bytes) {
        kfree(base);
        vfs_close(fd);
        return -5;
    }

    if (hdr.bss_size > 0)
        kmemset(base + load_bytes, 0, hdr.bss_size);

    /* Apply R_68K_32 relocations */
    for (uint32_t i = 0; i < hdr.reloc_count; i++) {
        uint32_t roff = 0;
        if (vfs_read(fd, &roff, 4) != 4 || roff + 4 > load_bytes) {
            kfree(base);
            vfs_close(fd);
            return -6;
        }
        uint32_t *target = (uint32_t *)(base + roff);
        *target += (uint32_t)(uintptr_t)base;
    }
    vfs_close(fd);

    void *stack = kmalloc(stack_sz);
    if (!stack) {
        kfree(base);
        return -4;
    }

    kmemset(slot, 0, sizeof(*slot));
    slot->pid = g_next_pid++;
    slot->ppid = g_current ? g_current->pid : 0;
    slot->state = PROC_RUNNABLE;
    slot->image_base = base;
    slot->image_size = img_size;
    slot->stack_base = stack;
    slot->stack_size = stack_sz;
    slot->entry_addr = (uint32_t)(uintptr_t)(base + hdr.entry_off);
    slot->argc = argc;
    slot->argv = argv;

    /* Extract basename for ps */
    const char *bn = kstrrchr(path, '/');
    bn = bn ? (bn + 1) : path;
    kstrncpy(slot->name, bn, sizeof(slot->name) - 1);

    /* Build initial stack frame matching ctx_switch:
     *   [11 callee-saved regs (d2-d7, a2-a6) = 44 bytes]
     *   [return address -> proc_trampoline]
     */
    uint32_t *sp = (uint32_t *)((uint8_t *)stack + stack_sz);
    *--sp = (uint32_t)(uintptr_t)proc_trampoline;
    for (int i = 0; i < 11; i++)
        *--sp = 0;
    slot->sp = sp;

    if (!wait)
        return (int)slot->pid;

    /* Run until child reaches PROC_ZOMBIE */
    while (slot->state != PROC_ZOMBIE)
        proc_yield();

    int rc = slot->exit_code;
    proc_reap(slot);
    return rc;
}
