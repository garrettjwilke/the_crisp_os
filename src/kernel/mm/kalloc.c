/*
 * the crisp kernel — per-PID flat-memory allocator with slab pools & guard cookies
 *
 * - Small allocations (<= 64B and <= 128B) are served from fixed slab pools to
 *   prevent heap fragmentation during long multi-app sessions.
 * - Larger allocations use a 4-byte-aligned coalescing free-list heap.
 * - Every allocation records its owning PID and a trailing guard cookie so
 *   kalloc_free_pid(pid) reclaims 100% of a process's memory on exit/kill.
 */
#include "crisp.h"
#include "kalloc.h"
#include "kstring.h"

#define BLK_MAGIC    0xC5A1U
#define GUARD_COOKIE 0xCAFEBABEUL

/* Small-object slab pools */
#define SLAB64_COUNT  64
#define SLAB128_COUNT 48

typedef struct {
    bool     used;
    uint16_t owner_pid;
    uint8_t  data[64];
} slab64_t;

typedef struct {
    bool     used;
    uint16_t owner_pid;
    uint8_t  data[128];
} slab128_t;

typedef struct heap_blk {
    uint32_t         size;      /* usable payload size (includes 4B guard at end) */
    uint16_t         magic;     /* BLK_MAGIC */
    uint16_t         used;      /* 0 = free, 1 = allocated */
    uint16_t         owner_pid; /* owning PID (0 = kernel) */
    uint16_t         pad;
    struct heap_blk *next;
    struct heap_blk *prev;
} heap_blk_t; /* 20 bytes, 4-byte aligned */

static slab64_t    g_slab64[SLAB64_COUNT];
static slab128_t   g_slab128[SLAB128_COUNT];
static heap_blk_t *g_head;
static uint32_t    g_total_bytes;

void kalloc_init(void *heap_start, uint32_t heap_size)
{
    kmemset(g_slab64, 0, sizeof(g_slab64));
    kmemset(g_slab128, 0, sizeof(g_slab128));

    uintptr_t start = ((uintptr_t)heap_start + 3U) & ~3U;
    uint32_t adj = (uint32_t)(start - (uintptr_t)heap_start);
    if (heap_size <= adj + sizeof(heap_blk_t) + 16U) {
        g_head = NULL;
        g_total_bytes = 0;
        return;
    }
    heap_size = (heap_size - adj) & ~3U;

    g_head = (heap_blk_t *)start;
    g_head->size      = heap_size - sizeof(heap_blk_t);
    g_head->magic     = BLK_MAGIC;
    g_head->used      = 0;
    g_head->owner_pid = 0;
    g_head->next      = NULL;
    g_head->prev      = NULL;
    g_total_bytes     = heap_size + sizeof(g_slab64) + sizeof(g_slab128);
}

void *kmalloc_pid(uint32_t size, uint16_t pid)
{
    if (size == 0)
        return NULL;

    uint16_t sr = irq_save();

    /* Fast path: 64-byte slab pool */
    if (size <= 64U) {
        for (int i = 0; i < SLAB64_COUNT; i++) {
            if (!g_slab64[i].used) {
                g_slab64[i].used = true;
                g_slab64[i].owner_pid = pid;
                irq_restore(sr);
                return g_slab64[i].data;
            }
        }
    }

    /* Fast path: 128-byte slab pool */
    if (size <= 128U) {
        for (int i = 0; i < SLAB128_COUNT; i++) {
            if (!g_slab128[i].used) {
                g_slab128[i].used = true;
                g_slab128[i].owner_pid = pid;
                irq_restore(sr);
                return g_slab128[i].data;
            }
        }
    }

    if (!g_head) {
        irq_restore(sr);
        return NULL;
    }

    /* Main coalescing heap: 4-byte align + 4-byte trailing guard cookie */
    uint32_t req = ((size + 3U) & ~3U) + 4U;
    heap_blk_t *b = g_head;
    while (b) {
        if (!b->used && b->size >= req) {
            if (b->size >= req + sizeof(heap_blk_t) + 16U) {
                heap_blk_t *nb = (heap_blk_t *)((uint8_t *)(b + 1) + req);
                nb->size      = b->size - req - sizeof(heap_blk_t);
                nb->magic     = BLK_MAGIC;
                nb->used      = 0;
                nb->owner_pid = 0;
                nb->next      = b->next;
                nb->prev      = b;
                if (b->next)
                    b->next->prev = nb;
                b->next = nb;
                b->size = req;
            }
            b->used      = 1;
            b->owner_pid = pid;
            uint8_t *payload = (uint8_t *)(b + 1);
            *(uint32_t *)(payload + b->size - 4U) = GUARD_COOKIE;
            irq_restore(sr);
            return payload;
        }
        b = b->next;
    }

    irq_restore(sr);
    return NULL;
}

void *kmalloc(uint32_t size)
{
    return kmalloc_pid(size, 0);
}

void *kzalloc(uint32_t size)
{
    void *p = kmalloc_pid(size, 0);
    if (p)
        kmemset(p, 0, size);
    return p;
}

static void free_heap_blk(heap_blk_t *b)
{
    if (b->magic != BLK_MAGIC || !b->used)
        return;

    uint8_t *payload = (uint8_t *)(b + 1);
    if (*(uint32_t *)(payload + b->size - 4U) != GUARD_COOKIE) {
        kprintf("kalloc: guard corruption in PID %u block @ %p!\n", b->owner_pid, payload);
    }

    b->used = 0;
    b->owner_pid = 0;

    if (b->next && !b->next->used) {
        heap_blk_t *nxt = b->next;
        b->size += sizeof(heap_blk_t) + nxt->size;
        b->next = nxt->next;
        if (nxt->next)
            nxt->next->prev = b;
    }
    if (b->prev && !b->prev->used) {
        heap_blk_t *prv = b->prev;
        prv->size += sizeof(heap_blk_t) + b->size;
        prv->next = b->next;
        if (b->next)
            b->next->prev = prv;
    }
}

static uint32_t usable_size(void *ptr)
{
    uintptr_t p = (uintptr_t)ptr;

    if (p >= (uintptr_t)g_slab64 && p < (uintptr_t)(g_slab64 + SLAB64_COUNT)) {
        for (int i = 0; i < SLAB64_COUNT; i++) {
            if (g_slab64[i].used && g_slab64[i].data == (uint8_t *)ptr)
                return 64U;
        }
        return 0;
    }
    if (p >= (uintptr_t)g_slab128 && p < (uintptr_t)(g_slab128 + SLAB128_COUNT)) {
        for (int i = 0; i < SLAB128_COUNT; i++) {
            if (g_slab128[i].used && g_slab128[i].data == (uint8_t *)ptr)
                return 128U;
        }
        return 0;
    }

    heap_blk_t *b = ((heap_blk_t *)ptr) - 1;
    if (b->magic != BLK_MAGIC || !b->used || b->size < 4U)
        return 0;
    return b->size - 4U;
}

void *krealloc_pid(void *ptr, uint32_t size, uint16_t pid)
{
    uint32_t old;
    void *np;

    if (!ptr)
        return kmalloc_pid(size, pid);
    if (size == 0) {
        kfree(ptr);
        return NULL;
    }

    {
        uint16_t sr = irq_save();
        old = usable_size(ptr);
        irq_restore(sr);
    }
    if (old == 0)
        return NULL;
    if (size <= old)
        return ptr;

    np = kmalloc_pid(size, pid);
    if (!np)
        return NULL;
    kmemcpy(np, ptr, old);
    kfree(ptr);
    return np;
}

void kfree(void *ptr)
{
    if (!ptr)
        return;

    uint16_t sr = irq_save();
    uintptr_t p = (uintptr_t)ptr;

    /* Check slab64 */
    if (p >= (uintptr_t)g_slab64 && p < (uintptr_t)(g_slab64 + SLAB64_COUNT)) {
        for (int i = 0; i < SLAB64_COUNT; i++) {
            if (g_slab64[i].data == (uint8_t *)ptr) {
                g_slab64[i].used = false;
                g_slab64[i].owner_pid = 0;
                irq_restore(sr);
                return;
            }
        }
    }

    /* Check slab128 */
    if (p >= (uintptr_t)g_slab128 && p < (uintptr_t)(g_slab128 + SLAB128_COUNT)) {
        for (int i = 0; i < SLAB128_COUNT; i++) {
            if (g_slab128[i].data == (uint8_t *)ptr) {
                g_slab128[i].used = false;
                g_slab128[i].owner_pid = 0;
                irq_restore(sr);
                return;
            }
        }
    }

    free_heap_blk(((heap_blk_t *)ptr) - 1);
    irq_restore(sr);
}

uint32_t kalloc_free_pid(uint16_t pid)
{
    if (pid == 0)
        return 0;

    uint32_t reclaimed = 0;
    uint16_t sr = irq_save();

    for (int i = 0; i < SLAB64_COUNT; i++) {
        if (g_slab64[i].used && g_slab64[i].owner_pid == pid) {
            g_slab64[i].used = false;
            g_slab64[i].owner_pid = 0;
            reclaimed += 64U;
        }
    }
    for (int i = 0; i < SLAB128_COUNT; i++) {
        if (g_slab128[i].used && g_slab128[i].owner_pid == pid) {
            g_slab128[i].used = false;
            g_slab128[i].owner_pid = 0;
            reclaimed += 128U;
        }
    }

    heap_blk_t *b = g_head;
    while (b) {
        heap_blk_t *nxt = b->next;
        if (b->used && b->owner_pid == pid) {
            reclaimed += b->size;
            free_heap_blk(b);
            /* Restart safely after coalescing */
            b = g_head;
            continue;
        }
        b = nxt;
    }

    irq_restore(sr);
    return reclaimed;
}

uint32_t kalloc_pid_bytes(uint16_t pid)
{
    uint32_t total = 0;
    uint16_t sr = irq_save();

    for (int i = 0; i < SLAB64_COUNT; i++)
        if (g_slab64[i].used && g_slab64[i].owner_pid == pid)
            total += 64U;
    for (int i = 0; i < SLAB128_COUNT; i++)
        if (g_slab128[i].used && g_slab128[i].owner_pid == pid)
            total += 128U;
    for (heap_blk_t *b = g_head; b; b = b->next)
        if (b->used && b->owner_pid == pid)
            total += b->size + sizeof(heap_blk_t);

    irq_restore(sr);
    return total;
}

void kalloc_get_stats(kalloc_stats_t *out)
{
    kmemset(out, 0, sizeof(*out));
    out->total_bytes = g_total_bytes;

    uint16_t sr = irq_save();
    for (int i = 0; i < SLAB64_COUNT; i++) {
        if (g_slab64[i].used) { out->used_bytes += 64U; out->alloc_count++; }
        else                  { out->free_bytes += 64U; }
    }
    for (int i = 0; i < SLAB128_COUNT; i++) {
        if (g_slab128[i].used) { out->used_bytes += 128U; out->alloc_count++; }
        else                   { out->free_bytes += 128U; }
    }
    for (heap_blk_t *b = g_head; b; b = b->next) {
        if (b->used) {
            out->used_bytes += b->size + sizeof(heap_blk_t);
            out->alloc_count++;
        } else {
            out->free_bytes += b->size;
        }
    }
    irq_restore(sr);
}
