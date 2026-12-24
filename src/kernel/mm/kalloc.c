/*
 * the crisp kernel — flat-memory coalescing block allocator
 *
 * Manages the ~3.85 MB RAM pool between _kernel_end and the framebuffer.
 * All allocations are 4-byte aligned (68000 safe) with immediate neighbor
 * coalescing on kfree().
 */
#include "crisp.h"
#include "kalloc.h"
#include "kstring.h"

#define BLK_MAGIC 0xC5A1U

typedef struct heap_blk {
    uint32_t         size;      /* usable payload size in bytes */
    uint16_t         magic;     /* BLK_MAGIC */
    uint16_t         used;      /* 0 = free, 1 = allocated */
    struct heap_blk *next;
    struct heap_blk *prev;
} heap_blk_t; /* 16 bytes, 4-byte aligned */

static heap_blk_t *g_head;
static uint32_t    g_total_bytes;

void kalloc_init(void *heap_start, uint32_t heap_size)
{
    uintptr_t start = ((uintptr_t)heap_start + 3U) & ~3U;
    uint32_t adj = (uint32_t)(start - (uintptr_t)heap_start);
    if (heap_size <= adj + sizeof(heap_blk_t) + 16U) {
        g_head = NULL;
        g_total_bytes = 0;
        return;
    }
    heap_size = (heap_size - adj) & ~3U;

    g_head = (heap_blk_t *)start;
    g_head->size  = heap_size - sizeof(heap_blk_t);
    g_head->magic = BLK_MAGIC;
    g_head->used  = 0;
    g_head->next  = NULL;
    g_head->prev  = NULL;
    g_total_bytes = heap_size;
}

void *kmalloc(uint32_t size)
{
    if (size == 0 || !g_head)
        return NULL;

    /* 4-byte align requested size */
    size = (size + 3U) & ~3U;

    uint16_t sr = irq_save();
    heap_blk_t *b = g_head;
    while (b) {
        if (!b->used && b->size >= size) {
            /* Split block if remainder can hold another header + 16 bytes */
            if (b->size >= size + sizeof(heap_blk_t) + 16U) {
                heap_blk_t *nb = (heap_blk_t *)((uint8_t *)(b + 1) + size);
                nb->size  = b->size - size - sizeof(heap_blk_t);
                nb->magic = BLK_MAGIC;
                nb->used  = 0;
                nb->next  = b->next;
                nb->prev  = b;
                if (b->next)
                    b->next->prev = nb;
                b->next = nb;
                b->size = size;
            }
            b->used = 1;
            irq_restore(sr);
            return (void *)(b + 1);
        }
        b = b->next;
    }
    irq_restore(sr);
    return NULL;
}

void *kzalloc(uint32_t size)
{
    void *p = kmalloc(size);
    if (p)
        kmemset(p, 0, size);
    return p;
}

void kfree(void *ptr)
{
    if (!ptr)
        return;

    uint16_t sr = irq_save();
    heap_blk_t *b = ((heap_blk_t *)ptr) - 1;
    if (b->magic != BLK_MAGIC || !b->used) {
        irq_restore(sr);
        return;
    }
    b->used = 0;

    /* Coalesce with next block if free */
    if (b->next && !b->next->used) {
        heap_blk_t *nxt = b->next;
        b->size += sizeof(heap_blk_t) + nxt->size;
        b->next = nxt->next;
        if (nxt->next)
            nxt->next->prev = b;
    }

    /* Coalesce with previous block if free */
    if (b->prev && !b->prev->used) {
        heap_blk_t *prv = b->prev;
        prv->size += sizeof(heap_blk_t) + b->size;
        prv->next = b->next;
        if (b->next)
            b->next->prev = prv;
    }
    irq_restore(sr);
}

void kalloc_get_stats(kalloc_stats_t *out)
{
    kmemset(out, 0, sizeof(*out));
    out->total_bytes = g_total_bytes;

    uint16_t sr = irq_save();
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
