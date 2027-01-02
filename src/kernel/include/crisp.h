/*
 * the crisp kernel — core definitions & Macintosh 68k hardware map
 */
#ifndef THE_CRISP_H
#define THE_CRISP_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "../../boot/layout.h"

#define CRISP_VERSION "0.1.0-alpha"

#ifdef CRISP_DEBUG
#define kdebug(...) kprintf(__VA_ARGS__)
#else
#define kdebug(...) ((void)0)
#endif

/* Memory-mapped I/O helpers */
#define MMIO8(addr)  (*(volatile uint8_t  *)(addr))
#define MMIO16(addr) (*(volatile uint16_t *)(addr))
#define MMIO32(addr) (*(volatile uint32_t *)(addr))

/* Macintosh Plus / SE / Classic ROM */
#define MAC_ROM_BASE      0x00400000UL
#define MAC_ROM_VER_PLUS  0x0075U
#define MAC_ROM_VER_SE    0x0276U

/* VIA (6522) — upper data byte, registers 0x200 apart */
#define VIA_BASE          0x00EFE1FEUL
#define VIA_REG(n)        MMIO8(VIA_BASE + ((uint32_t)(n) << 9))
#define VIA_ORB           VIA_REG(0)
#define VIA_DDRB          VIA_REG(2)
#define VIA_DDRA          VIA_REG(3)
#define VIA_T1CL          VIA_REG(4)
#define VIA_T1CH          VIA_REG(5)
#define VIA_T1LL          VIA_REG(6)
#define VIA_T1LH          VIA_REG(7)
#define VIA_T2CL          VIA_REG(8)
#define VIA_T2CH          VIA_REG(9)
#define VIA_SR            VIA_REG(10)
#define VIA_ACR           VIA_REG(11)
#define VIA_PCR           VIA_REG(12)
#define VIA_IFR           VIA_REG(13)
#define VIA_IER           VIA_REG(14)
#define VIA_ORA           VIA_REG(15)

#define VIA_INT_CA2       0x01  /* 1-second RTC */
#define VIA_INT_CA1       0x02  /* VBL (60.15 Hz) */
#define VIA_INT_SR        0x04  /* Shift register (Plus kbd / SE ADB) */
#define VIA_INT_CB2       0x08
#define VIA_INT_CB1       0x10
#define VIA_INT_T2        0x20  /* Timer 2 */
#define VIA_INT_T1        0x40  /* Timer 1 */
#define VIA_INT_ANY       0x80
#define VIA_IER_SET       0x80
#define VIA_CLOCK_HZ      783360UL

/* SCC (Zilog 8530) — separate read/write bases */
#define SCC_RD_BASE       0x009FFFF8UL
#define SCC_WR_BASE       0x00BFFFF9UL
#define SCC_B_CTL         0
#define SCC_A_CTL         2
#define SCC_B_DATA        4
#define SCC_A_DATA        6
#define SCC_RD(off)       MMIO8(SCC_RD_BASE + (off))
#define SCC_WR(off)       MMIO8(SCC_WR_BASE + (off))
#define SCC_PCLK_HZ       3672000UL

/* Built-in compact Mac display */
#define MAC_FB_WIDTH      512U
#define MAC_FB_HEIGHT     342U
#define MAC_FB_STRIDE     64U

/* Linker symbols */
extern uint8_t _kernel_start[];
extern uint8_t _bss_start[];
extern uint8_t _bss_end[];
extern uint8_t _kernel_end[];

/* Interrupt control */
static inline void irq_disable(void)
{
    __asm__ __volatile__("ori.w #0x0700,%%sr" ::: "memory");
}

static inline void irq_enable(void)
{
    __asm__ __volatile__("andi.w #0xF8FF,%%sr" ::: "memory");
}

static inline uint16_t irq_save(void)
{
    uint16_t sr;
    __asm__ __volatile__("move.w %%sr,%0; ori.w #0x0700,%%sr" : "=d"(sr) :: "memory");
    return sr;
}

static inline void irq_restore(uint16_t sr)
{
    __asm__ __volatile__("move.w %0,%%sr" :: "d"(sr) : "memory");
}

void cpu_halt(void);

/* Framebuffer info (abstracted for built-in 512x342 and Radius FPD) */
typedef struct {
    uint8_t  *base;
    uint16_t  width;
    uint16_t  height;
    uint16_t  stride;
} fb_info_t;

/* 68k ASM framebuffer primitives (kernel/arch/m68k/asm_fb.S) */
void fb_clear_asm(void *base, uint32_t longs, uint32_t pattern);
void fb_scroll_asm(void *dst, const void *src, uint32_t longs);
void fb_fill_bytes_asm(void *dst, uint32_t nbytes, uint32_t pattern);
void fb_xor_bytes_asm(void *dst, const void *src, uint32_t nbytes);
void fb_blit_glyph14_asm(void *dst, const uint8_t *glyph, uint32_t stride, uint32_t invert);
void fb_blit_glyph6x12_asm(uint8_t *row_base, const uint8_t *glyph12,
                           uint32_t stride, uint32_t x, uint32_t invert);
void fb_blit_glyph8_aligned_asm(uint8_t *dst, const uint8_t *rows, uint32_t stride,
                                uint32_t height, uint32_t mode);
void fb_blit_glyph8_shifted_asm(uint8_t *dst, uint32_t stride, const uint8_t *rows,
                                uint32_t height, uint32_t width, uint32_t shift,
                                uint32_t mode);
void fb_blit_glyph32_asm(uint8_t *dst, uint32_t stride, const uint32_t *rows,
                         uint32_t height, uint32_t width, uint32_t shift,
                         uint32_t mode);
void fb_vline_asm(uint8_t *base, uint32_t stride, uint32_t x, uint32_t y, uint32_t h);
void fb_invert_rect_asm(uint8_t *base, uint32_t stride, uint32_t x, uint32_t y,
                        uint32_t w, uint32_t h);
void fb_fill_rect_asm(uint8_t *base, uint32_t stride, uint32_t x, uint32_t y,
                      uint32_t w, uint32_t h, uint32_t pattern);
void fb_fill_pat_rect_asm(uint8_t *base, uint32_t stride, uint32_t x, uint32_t y,
                          uint32_t w, uint32_t h, const uint8_t *pat8);
void fb_fill_pat32_rect_asm(uint8_t *base, uint32_t stride, uint32_t x, uint32_t y,
                            uint32_t w, uint32_t h, const uint32_t *rows, uint32_t y_mask);
void fb_dim_rect_asm(uint8_t *base, uint32_t stride, uint32_t x, uint32_t y,
                     uint32_t w, uint32_t h, const uint8_t *pat8);
void fb_copy_rect_asm(uint8_t *dst_base, const uint8_t *src_base, uint32_t stride,
                      uint32_t x, uint32_t y_dst, uint32_t y_src,
                      uint32_t w, uint32_t h, int32_t row_step);

/* Packed request for fb_bitblt_asm. Keep field order in sync with asm_fb.S. */
typedef struct {
    uint8_t       *dst;
    const uint8_t *src;
    uint16_t       dst_stride;
    uint16_t       src_stride;
    uint16_t       dx;
    uint16_t       dy;
    uint16_t       sx;
    uint16_t       sy;
    uint16_t       w;
    uint16_t       h;
    uint16_t       mode;
} fb_bitblt_req_t;

void fb_bitblt_asm(const fb_bitblt_req_t *req);
void fb_blit_tile16_asm(uint8_t *dst, const uint8_t *src, uint32_t stride);
void fb_blit_icon16_asm(uint8_t *dst, uint32_t stride, const uint8_t *bits,
                        const uint8_t *mask, uint32_t h, uint32_t shift);
void fb_blit_icon32_asm(uint8_t *dst, uint32_t stride, const uint8_t *bits,
                        const uint8_t *mask, uint32_t h, uint32_t shift);
void fb_xor_frame_asm(uint8_t *base, uint32_t stride, uint32_t x, uint32_t y,
                      uint32_t w, uint32_t h);
void fb_restore_frame_asm(uint8_t *dst_fb, const uint8_t *src_back,
                          uint32_t stride, uint32_t x, uint32_t y,
                          uint32_t w, uint32_t h);
void fb_blit_glyph16_asm(uint8_t *dst, uint32_t stride, const uint16_t *rows,
                         uint32_t height, uint32_t width, uint32_t shift,
                         uint32_t invert);
typedef struct {
    uint8_t        *fb;
    uint32_t        stride;
    uint16_t        width;
    uint16_t        height;
    int16_t         x;
    int16_t         y;
    int16_t         old_x;
    int16_t         old_y;
    const uint16_t *mask;
    const uint16_t *ink;
    uint8_t        *save;
} fb_cursor_op_t;

void fb_cursor_save_asm(const fb_cursor_op_t *op);
void fb_cursor_restore_asm(const fb_cursor_op_t *op);
void fb_cursor_blit_asm(const fb_cursor_op_t *op);
void fb_cursor_move_asm(fb_cursor_op_t *op);
void fb_cursor_restamp_asm(const fb_cursor_op_t *op);

/* Console (kernel/drivers/fb_console.c) */
void fb_console_init(const fb_info_t *fb);
void fb_console_init_quiet(const fb_info_t *fb);
void fb_console_clear(void);
void fb_console_putc(char c);
void fb_console_puts(const char *s);
void fb_console_write(const char *buf, uint32_t len);
void fb_console_set_cursor(bool visible);
void fb_console_set_cursor_block(bool block);
void fb_console_get_size(uint16_t *cols, uint16_t *rows);
void fb_console_toggle_theme(void);
void fb_console_suspend(void);
void fb_console_resume(void);
void fb_console_attach_back(void);
void fb_console_sync_back(void);
void fb_console_get_fb(fb_info_t *out);
bool fb_console_is_suspended(void);

/* Quiet boot loading screen (kernel/boot_splash.c) */
void boot_splash_begin(bool quiet);
void boot_splash_step(int percent, const char *status);
void boot_splash_mark_dirty(void);
void boot_splash_handoff(void);
void boot_splash_end(void);
bool boot_splash_active(void);

/* Formatted output (kernel/kprintf.c) */
void kprintf(const char *fmt, ...);
void kputc(char c);
void kputs(const char *s);
void panic(const char *msg);
void mach_reboot(void) __attribute__((noreturn));
void mach_poweroff(void) __attribute__((noreturn));

/* VIA & timer (kernel/drivers/via.c) */
void via_init(void);
void via_irq_handler(void);
uint32_t via_get_ticks(void);
uint32_t via_get_seconds(void);
uint32_t rtc_unix_time(void);
void     rtc_set_unix_time(uint32_t unix_time);
bool     via_consume_vbl(void);
uint16_t via_t1_count(void);
static inline uint32_t via_t1_elapsed_us(uint16_t start)
{
    uint16_t dt = (uint16_t)(start - via_t1_count());
    return ((uint32_t)dt * 327U) >> 8; /* 783.36 kHz -> microseconds */
}
void     via_delay_us(uint32_t us);
void     via_delay_ms(uint32_t ms);
void     via_credit_ticks(uint32_t t1_counts);

/* SCC serial (kernel/drivers/scc.c) */
void scc_init(void);
void scc_putc(char c);
int  scc_getc_poll(void);
void scc_irq_handler(void);

/* Keyboard (kernel/drivers/kbd.c) */
void kbd_init(bool use_adb);
void kbd_late_probe(void);
void kbd_via_sr_irq(void);
void kbd_via_t2_irq(void);
void kbd_poll_tick(void);
int  kbd_getc_nonblock(void);
char kbd_getc(void);
uint16_t kbd_mods(void);
int  kbd_gui_poll(uint16_t *key, uint16_t *mods, int *up);
int  kbd_gui_pending(void);
void kbd_gui_flush(void);


#endif /* THE_CRISP_H */
