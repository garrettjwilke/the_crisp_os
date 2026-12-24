/*
 * the crisp kernel — lightweight IPC queues and 68k TAS locks
 */
#include "gui.h"
#include "proc.h"
#include "kstring.h"

#define IPC_QDEPTH 8

typedef struct {
    uint8_t   head;
    uint8_t   tail;
    uint8_t   count;
    ipc_msg_t slot[IPC_QDEPTH];
} ipc_queue_t;

static ipc_queue_t g_q[PROC_MAX];

static int slot_of_pid(uint16_t pid)
{
    int i;
    for (i = 0; i < PROC_MAX; i++) {
        proc_t *p = proc_get(i);
        if (p && p->state != PROC_UNUSED && p->pid == pid)
            return i;
    }
    return -1;
}

void ipc_init(void)
{
    kmemset(g_q, 0, sizeof(g_q));
}

void ipc_proc_exit(uint16_t pid)
{
    int s = slot_of_pid(pid);
    if (s >= 0)
        kmemset(&g_q[s], 0, sizeof(g_q[s]));
}

int ipc_send(uint16_t dest_pid, const ipc_msg_t *msg)
{
    int s;
    ipc_queue_t *q;
    uint16_t sr;
    if (!msg)
        return -1;
    s = slot_of_pid(dest_pid);
    if (s < 0)
        return -1;
    q = &g_q[s];
    sr = irq_save();
    if (q->count >= IPC_QDEPTH) {
        irq_restore(sr);
        return -1;
    }
    q->slot[q->head] = *msg;
    q->head = (uint8_t)((q->head + 1U) % IPC_QDEPTH);
    q->count++;
    irq_restore(sr);
    return 0;
}

int ipc_recv(ipc_msg_t *out, int wait)
{
    proc_t *cur = proc_current();
    int s;
    ipc_queue_t *q;
    if (!out || !cur)
        return -1;
    s = slot_of_pid(cur->pid);
    if (s < 0)
        return -1;
    q = &g_q[s];
    for (;;) {
        uint16_t sr = irq_save();
        if (q->count > 0) {
            *out = q->slot[q->tail];
            q->tail = (uint8_t)((q->tail + 1U) % IPC_QDEPTH);
            q->count--;
            irq_restore(sr);
            return 0;
        }
        irq_restore(sr);
        if (!wait)
            return -1;
        proc_sleep_ticks(1);
    }
}

void crisp_lock_acquire(volatile uint8_t *lock)
{
    if (!lock)
        return;
    for (;;) {
        uint8_t old;
        __asm__ __volatile__(
            "tas %1; sne %0"
            : "=d"(old), "+m"(*lock)
            :
            : "cc");
        if (old == 0)
            return;
        proc_yield();
    }
}

void crisp_lock_release(volatile uint8_t *lock)
{
    if (lock)
        *lock = 0;
}
