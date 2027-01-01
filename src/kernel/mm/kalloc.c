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

/* Small-object slab pools (contiguous payloads for O(1) index lookup) */
#define SLAB64_COUNT  64
#define SLAB128_COUNT 48

typedef struct heap_blk {
    uint32_t         size;      /* usable payload size (includes 4B guard at end) */
    uint16_t         magic;     /* BLK_MAGIC */
    uint16_t         used;      /* 0 = free, 1 = allocated */
    uint16_t         owner_pid; /* owning PID (0 = kernel) */
    uint16_t         pad;
    struct heap_blk *next;
    struct heap_blk *prev;
} heap_blk_t; /* 20 bytes, 4-byte aligned */

static uint8_t     g_slab64_data[SLAB64_COUNT][64] __attribute__((aligned(4)));
static uint8_t     g_slab64_used[SLAB64_COUNT];
static uint16_t    g_slab64_pid[SLAB64_COUNT];
static uint8_t     g_slab64_free[SLAB64_COUNT];
static int         g_slab64_free_n;

static uint8_t     g_slab128_data[SLAB128_COUNT][128] __attribute__((aligned(4)));
static uint8_t     g_slab128_used[SLAB128_COUNT];
static uint16_t    g_slab128_pid[SLAB128_COUNT];
static uint8_t     g_slab128_free[SLAB128_COUNT];
static int         g_slab128_free_n;

typedef struct free_links {
    heap_blk_t *fnext;
    heap_blk_t *fprev;
} free_links_t;

static heap_blk_t *g_head;
static heap_blk_t *g_free_head;
static uint32_t    g_total_bytes;

static inline free_links_t *blk_flinks(heap_blk_t *b)
{
    return (free_links_t *)(b + 1);
}

static void flist_add(heap_blk_t *b)
{
    free_links_t *fl = blk_flinks(b);
    fl->fprev = NULL;
    fl->fnext = g_free_head;
    if (g_free_head)
        blk_flinks(g_free_head)->fprev = b;
    g_free_head = b;
}

static void flist_remove(heap_blk_t *b)
{
    free_links_t *fl = blk_flinks(b);
    if (fl->fprev)
        blk_flinks(fl->fprev)->fnext = fl->fnext;
    else
        g_free_head = fl->fnext;
    if (fl->fnext)
        blk_flinks(fl->fnext)->fprev = fl->fprev;
    fl->fprev = NULL;
    fl->fnext = NULL;
}

void kalloc_init(void *heap_start, uint32_t heap_size)
{
    int i;
    kmemset(g_slab64_used, 0, sizeof(g_slab64_used));
    kmemset(g_slab64_pid, 0, sizeof(g_slab64_pid));
    for (i = 0; i < SLAB64_COUNT; i++)
        g_slab64_free[i] = (uint8_t)(SLAB64_COUNT - 1 - i);
    g_slab64_free_n = SLAB64_COUNT;

    kmemset(g_slab128_used, 0, sizeof(g_slab128_used));
    kmemset(g_slab128_pid, 0, sizeof(g_slab128_pid));
    for (i = 0; i < SLAB128_COUNT; i++)
        g_slab128_free[i] = (uint8_t)(SLAB128_COUNT - 1 - i);
    g_slab128_free_n = SLAB128_COUNT;

    uintptr_t start = ((uintptr_t)heap_start + 3U) & ~3U;
    uint32_t adj = (uint32_t)(start - (uintptr_t)heap_start);
    if (heap_size <= adj + sizeof(heap_blk_t) + 16U) {
        g_head = NULL;
        g_free_head = NULL;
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
    g_free_head       = NULL;
    flist_add(g_head);
    g_total_bytes     = heap_size + sizeof(g_slab64_data) + sizeof(g_slab128_data);
}

void *kmalloc_pid(uint32_t size, uint16_t pid)
{
    if (size == 0 || size > 0x10000000U)
        return NULL;

    uint16_t sr = irq_save();

    /* O(1) fast path: 64-byte slab pool */
    if (size <= 64U && g_slab64_free_n > 0) {
        uint8_t idx = g_slab64_free[--g_slab64_free_n];
        g_slab64_used[idx] = 1;
        g_slab64_pid[idx] = pid;
        irq_restore(sr);
        return g_slab64_data[idx];
    }

    /* O(1) fast path: 128-byte slab pool */
    if (size <= 128U && g_slab128_free_n > 0) {
        uint8_t idx = g_slab128_free[--g_slab128_free_n];
        g_slab128_used[idx] = 1;
        g_slab128_pid[idx] = pid;
        irq_restore(sr);
        return g_slab128_data[idx];
    }

    if (!g_head) {
        irq_restore(sr);
        return NULL;
    }

    /* Main coalescing heap: 4-byte align + 4-byte trailing guard cookie.
     * Walk only g_free_head (O(free blocks)) so thousands of allocated blocks
     * never stall allocations or hold IRQs off. */
    uint32_t req = ((size + 3U) & ~3U) + 4U;
    if (req < (uint32_t)sizeof(free_links_t))
        req = (uint32_t)sizeof(free_links_t);
    heap_blk_t *b = g_free_head;
    while (b) {
        heap_blk_t *fnext = blk_flinks(b)->fnext;
        if (b->size >= req) {
            flist_remove(b);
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
                flist_add(nb);
            }
            b->used      = 1;
            b->owner_pid = pid;
            uint8_t *payload = (uint8_t *)(b + 1);
            *(uint32_t *)(payload + b->size - 4U) = GUARD_COOKIE;
            irq_restore(sr);
            return payload;
        }
        b = fnext;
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
        flist_remove(nxt);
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
    } else {
        flist_add(b);
    }
}

static uint32_t usable_size(void *ptr)
{
    uintptr_t p = (uintptr_t)ptr;

    if (p >= (uintptr_t)g_slab64_data && p < (uintptr_t)(g_slab64_data + SLAB64_COUNT)) {
        uint32_t off = (uint32_t)(p - (uintptr_t)g_slab64_data);
        if ((off & 63U) == 0) {
            uint32_t idx = off >> 6;
            return g_slab64_used[idx] ? 64U : 0;
        }
        return 0;
    }
    if (p >= (uintptr_t)g_slab128_data && p < (uintptr_t)(g_slab128_data + SLAB128_COUNT)) {
        uint32_t off = (uint32_t)(p - (uintptr_t)g_slab128_data);
        if ((off & 127U) == 0) {
            uint32_t idx = off >> 7;
            return g_slab128_used[idx] ? 128U : 0;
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

    /* O(1) check slab64 */
    if (p >= (uintptr_t)g_slab64_data && p < (uintptr_t)(g_slab64_data + SLAB64_COUNT)) {
        uint32_t off = (uint32_t)(p - (uintptr_t)g_slab64_data);
        if ((off & 63U) == 0) {
            uint32_t idx = off >> 6;
            if (g_slab64_used[idx]) {
                g_slab64_used[idx] = 0;
                g_slab64_pid[idx] = 0;
                g_slab64_free[g_slab64_free_n++] = (uint8_t)idx;
            }
            irq_restore(sr);
            return;
        }
    }

    /* O(1) check slab128 */
    if (p >= (uintptr_t)g_slab128_data && p < (uintptr_t)(g_slab128_data + SLAB128_COUNT)) {
        uint32_t off = (uint32_t)(p - (uintptr_t)g_slab128_data);
        if ((off & 127U) == 0) {
            uint32_t idx = off >> 7;
            if (g_slab128_used[idx]) {
                g_slab128_used[idx] = 0;
                g_slab128_pid[idx] = 0;
                g_slab128_free[g_slab128_free_n++] = (uint8_t)idx;
            }
            irq_restore(sr);
            return;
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
        if (g_slab64_used[i] && g_slab64_pid[i] == pid) {
            g_slab64_used[i] = 0;
            g_slab64_pid[i] = 0;
            g_slab64_free[g_slab64_free_n++] = (uint8_t)i;
            reclaimed += 64U;
        }
    }
    for (int i = 0; i < SLAB128_COUNT; i++) {
        if (g_slab128_used[i] && g_slab128_pid[i] == pid) {
            g_slab128_used[i] = 0;
            g_slab128_pid[i] = 0;
            g_slab128_free[g_slab128_free_n++] = (uint8_t)i;
            reclaimed += 128U;
        }
    }

    /* O(N) sweep: free_heap_blk coalesces at most b->prev and b->next, so
     * the next unvisited block is always b->next->next if b->next is free. */
    heap_blk_t *b = g_head;
    while (b) {
        if (b->used && b->owner_pid == pid) {
            heap_blk_t *nxt = (b->next && !b->next->used) ? b->next->next : b->next;
            reclaimed += b->size;
            free_heap_blk(b);
            b = nxt;
            continue;
        }
        b = b->next;
    }

    irq_restore(sr);
    return reclaimed;
}

uint32_t kalloc_pid_bytes(uint16_t pid)
{
    uint32_t total = 0;
    uint16_t sr = irq_save();

    for (int i = 0; i < SLAB64_COUNT; i++)
        if (g_slab64_used[i] && g_slab64_pid[i] == pid)
            total += 64U;
    for (int i = 0; i < SLAB128_COUNT; i++)
        if (g_slab128_used[i] && g_slab128_pid[i] == pid)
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
        if (g_slab64_used[i]) { out->used_bytes += 64U; out->alloc_count++; }
        else                  { out->free_bytes += 64U; }
    }
    for (int i = 0; i < SLAB128_COUNT; i++) {
        if (g_slab128_used[i]) { out->used_bytes += 128U; out->alloc_count++; }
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
