/*
 * the crisp kernel — flat-memory heap allocator
 */
#ifndef THE_CRISP_KALLOC_H
#define THE_CRISP_KALLOC_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint32_t total_bytes;
    uint32_t used_bytes;
    uint32_t free_bytes;
    uint32_t alloc_count;
} kalloc_stats_t;

void  kalloc_init(void *heap_start, uint32_t heap_size);
void *kmalloc(uint32_t size);
void *kzalloc(uint32_t size);
void  kfree(void *ptr);
void  kalloc_get_stats(kalloc_stats_t *out);

#endif /* THE_CRISP_KALLOC_H */
