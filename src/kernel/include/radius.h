/*
 * the crisp kernel — MC68020 & Radius Accelerator 16 hardware driver
 */
#ifndef THE_CRISP_RADIUS_H
#define THE_CRISP_RADIUS_H

#include <stdint.h>
#include <stdbool.h>

#define RADIUS_ROM_BASE     0x00C80000UL
#define RADIUS_ROM_MAGIC    0x55AAAA55UL
#define RADIUS_ROM_ID_MASK  0xFFFF0000UL
#define RADIUS_ROM_ID_RA    0x52410000UL  /* "RA" */

#define RADIUS_CACHE_REG    0x00800000UL  /* write=enable 32KB SRAM, read=disable */
#define RADIUS_FALLBACK_REG 0x00880000UL

#define M68020_CACR_E       0x00000001UL  /* Enable 256B I-cache */
#define M68020_CACR_C       0x00000008UL  /* Clear 256B I-cache */

void        radius_init(void);
bool        arch_is_68020(void);
bool        radius_is_present(void);
bool        radius_has_fpu(void);
bool        radius_sram_active(void);
const char *radius_board_name(void);
const char *radius_rom_date(void);

#include "syscall.h"

void        arch_icache_flush(void);
void        radius_prepare_reset(void);
uint32_t    radius_cache_suspend(void);
void        radius_cache_resume(uint32_t state);
void        radius_run_cache_bench(sys_cache_bench_t *out);
void        radius_run_fpu_test(sys_fpu_test_t *out);

#endif /* THE_CRISP_RADIUS_H */
