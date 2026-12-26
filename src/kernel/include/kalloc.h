/*
 * the crisp kernel — per-PID flat-memory allocator (slab pools + coalescing heap)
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

void     kalloc_init(void *heap_start, uint32_t heap_size);
void    *kmalloc_pid(uint32_t size, uint16_t pid);
void    *kmalloc(uint32_t size);
void    *kzalloc(uint32_t size);
void    *krealloc_pid(void *ptr, uint32_t size, uint16_t pid);
void     kfree(void *ptr);
uint32_t kalloc_free_pid(uint16_t pid);
uint32_t kalloc_pid_bytes(uint16_t pid);
void     kalloc_get_stats(kalloc_stats_t *out);

#endif /* THE_CRISP_KALLOC_H */
