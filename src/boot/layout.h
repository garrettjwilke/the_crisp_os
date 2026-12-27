/*
 * the crisp OS — boot memory layout shared by boot.S, stage2.S, mkimage.py,
 * and the crisp kernel.
 */
#ifndef THE_CRISP_BOOT_LAYOUT_H
#define THE_CRISP_BOOT_LAYOUT_H

#define BOOT_INFO_ADDR  0x00000400
#define BOOT_INFO_MAGIC 0x43525350  /* "CRSP" */

#define KERNEL_ADDR     0x00001000  /* the crisp kernel load & link address */
#define KERNEL_TMP      0x00040000  /* temp buffer while ROM _Read is active */
#define STAGE2_ADDR     0x003C0000  /* stage 2 load address (4 KB) */
#define STAGE2_SIZE     0x00001000
#define MIN_MEMTOP      0x00400000  /* 4 MB baseline */

/* Offsets in stage 2 header at STAGE2_ADDR */
#define S2_MAGIC        0   /* 16 bytes: "the crisp boot\0\0" */
#define S2_INFO_OFF     16  /* long: payload byte offset on boot volume */
#define S2_INFO_LEN     20  /* long: 68000 kernel size in bytes (512-byte aligned) */
#define S2_INFO_DRIVE   24  /* word: BootDrive (0x210) */
#define S2_INFO_REFNUM  26  /* word: BtDskRfn (0xB34) */
#define S2_K020_OFF     28  /* long: 68020 kernel offset from payload_off (0 = none) */
#define S2_K020_LEN     32  /* long: 68020 kernel size in bytes (512-byte aligned) */
#define S2_RD_OFF       36  /* long: ramdisk offset from payload_off (0 = none) */
#define S2_RD_LEN       40  /* long: ramdisk size in bytes (512-byte aligned) */
#define S2_ENTRY        44  /* stage 2 code entry point */

#ifndef __ASSEMBLER__
#include <stdint.h>

typedef struct {
    uint32_t magic;        /* BOOT_INFO_MAGIC ("CRSP") */
    uint32_t memtop;       /* Mac ROM MemTop (e.g. 0x00400000) */
    uint32_t scrn_base;    /* Mac ROM ScrnBase (e.g. 0x003FA700) */
    uint32_t kernel_size;  /* Kernel binary size in bytes */
    uint16_t rom_version;  /* Word at 0x400008 (0x0075=Plus, 0x0276=SE/Classic) */
    uint16_t boot_drive;   /* BootDrive */
    int16_t  boot_refnum;  /* BtDskRfn */
    uint16_t cpu_type;     /* 0 = 68000, 20 = 68020+ */
    uint32_t ramdisk_addr; /* Physical RAM address of loaded rootfs (0 = none) */
    uint32_t ramdisk_size; /* Ramdisk byte length (0 = none) */
} boot_info_t;
#endif

#endif /* THE_CRISP_BOOT_LAYOUT_H */
