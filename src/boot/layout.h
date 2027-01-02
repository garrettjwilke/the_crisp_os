/*
 * the crisp OS — boot memory layout shared by boot.S, stage2.S, mkimage.py,
 * /bin/crisp-boot, and the crisp kernel.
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

/* Block 31 (0x3E00) on the Crisp HFS boot partition: persistent boot config */
#define BOOTCFG_OFFSET  0x00003E00
#define BOOTCFG_MAGIC   0x43424346  /* "CBCF" */
#define BOOTCFG_VERSION 1

#define BOOT_ACT_NONE   0
#define BOOT_ACT_MACOS  1

/* bootcfg_t.flags bits (offset 11 in Block 31) */
#define BOOTCFG_FLAG_SKIP_MENU 0x01 /* Skip boot menu unless Space/Option held */
#define BOOTCFG_FLAG_VERBOSE   0x02 /* Disable quiet boot, show kernel/TTY logs */

/* boot_info_t.boot_flags bits */
#define BOOT_FLAG_MENU    0x00000001  /* Space or Option held at ROM startup */
#define BOOT_FLAG_VERBOSE 0x00000002  /* 'V' held at ROM startup for TTY logs */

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
#define S2_ROM_BB_PTR   44  /* long: Mac ROM 1024-byte boot-block buffer address */
#define S2_ROM_REGS     48  /* long: %sp pointing to saved d0-d7/a0-a6 + ROM ret PC */
#define S2_ENTRY        52  /* stage 2 code entry point */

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
    uint32_t boot_flags;   /* BOOT_FLAG_* bits */
} boot_info_t;

typedef struct {
    uint32_t magic;         /* BOOTCFG_MAGIC ("CBCF") */
    uint16_t version;       /* BOOTCFG_VERSION (1) */
    uint16_t timeout_sec;   /* Countdown seconds (default 5) */
    uint8_t  next_action;   /* BOOT_ACT_NONE / BOOT_ACT_MACOS */
    uint8_t  target_scsi;   /* SCSI ID to chainload (0..6) */
    uint8_t  last_scsi;     /* Remembered default SCSI ID (0xFF = self) */
    uint8_t  flags;         /* BOOTCFG_FLAG_* bits */
    uint32_t last_part_lba; /* Remembered default partition start LBA */
    uint32_t target_part;   /* Target HFS partition start LBA */
    uint32_t drv_start;     /* Target Apple_Driver start LBA */
    uint16_t drv_blocks;    /* Target Apple_Driver block count */
    uint16_t drv_entry;     /* Target Apple_Driver entry byte offset */
} bootcfg_t;
#endif

#endif /* THE_CRISP_BOOT_LAYOUT_H */
