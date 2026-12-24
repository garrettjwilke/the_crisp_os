| the crisp OS — stage 2 bootloader
|
| Loaded at STAGE2_ADDR (0x3C0000) by boot.S.
| 1. Reads the crisp kernel binary from disk into KERNEL_TMP (0x040000)
|    using the Mac ROM _Read trap while the ROM is still intact.
| 2. Captures MemTop, ScrnBase, ROM version, and boot drive metadata.
| 3. Disables all interrupts, copies the crisp kernel to KERNEL_ADDR (0x1000),
|    writes boot_info_t at BOOT_INFO_ADDR (0x0400), and jumps to KERNEL_ADDR.

#include "layout.h"

	.text
	.globl	_start
_start:
	.ascii	"the crisp boot\0\0"	| S2_MAGIC (16 bytes)
info_off:
	.long	0			| S2_INFO_OFF
info_len:
	.long	0			| S2_INFO_LEN
info_drive:
	.word	0			| S2_INFO_DRIVE
info_refnum:
	.word	0			| S2_INFO_REFNUM

	| S2_ENTRY (offset 28)
stage2_entry:
	| Draw a thin progress bar at top of screen so we know stage 2 started
	movea.l	0x824,%a0
	moveq	#15,%d0
0:	move.l	#0xFFFFFFFF,(%a0)+
	dbra	%d0,0b

	| Read the crisp kernel into KERNEL_TMP (0x040000)
	moveq	#3,%d6
retry_read:
	lea	pb(%pc),%a0
	movea.l	%a0,%a1
	moveq	#24,%d0
0:	clr.w	(%a1)+
	dbra	%d0,0b

	move.w	info_drive(%pc),22(%a0)	| ioVRefNum
	move.w	info_refnum(%pc),24(%a0)| ioRefNum
	move.l	#KERNEL_TMP,32(%a0)	| ioBuffer
	move.l	info_len(%pc),36(%a0)	| ioReqCount (512-byte aligned)
	move.w	#1,44(%a0)		| ioPosMode = fsFromStart
	move.l	info_off(%pc),%d0
	add.l	#STAGE2_SIZE,%d0	| kernel starts immediately after stage 2
	move.l	%d0,46(%a0)		| ioPosOffset
	.short	0xA002			| _Read
	tst.w	%d0
	beq.s	read_ok
	dbra	%d6,retry_read

	| Stage 2 read failure: invert screen and halt
	movea.l	0x824,%a0
	move.w	#(64*342/4)-1,%d1
fail_s2:
	not.l	(%a0)+
	dbra	%d1,fail_s2
	bra.s	.

read_ok:
	| Capture Mac ROM low-memory info before taking over the machine
	move.l	0x108,%d4		| MemTop
	move.l	0x824,%d5		| ScrnBase
	move.w	0x400008,%d6		| ROM version word (0x0075 Plus, 0x0276 SE)
	move.l	info_len(%pc),%d7	| kernel size in bytes
	move.w	info_drive(%pc),%d2
	move.w	info_refnum(%pc),%d3

	| Point of no return: mask all interrupts and take over hardware
	ori.w	#0x0700,%sr

	| Copy the crisp kernel from KERNEL_TMP -> KERNEL_ADDR (longwords)
	movea.l	#KERNEL_TMP,%a0
	movea.l	#KERNEL_ADDR,%a1
	move.l	%d7,%d0
	addq.l	#3,%d0
	lsr.l	#2,%d0
	bra.s	copy_chk
copy_loop:
	move.l	(%a0)+,(%a1)+
copy_chk:
	subq.l	#1,%d0
	bpl.s	copy_loop

	| Populate boot_info_t at BOOT_INFO_ADDR (0x0400)
	movea.l	#BOOT_INFO_ADDR,%a0
	move.l	#BOOT_INFO_MAGIC,(%a0)+	| magic ("CRSP")
	move.l	%d4,(%a0)+		| memtop
	move.l	%d5,(%a0)+		| scrn_base
	move.l	%d7,(%a0)+		| kernel_size
	move.w	%d6,(%a0)+		| rom_version
	move.w	%d2,(%a0)+		| boot_drive
	move.w	%d3,(%a0)+		| boot_refnum
	clr.w	(%a0)+			| cpu_type (probed by kernel)

	| Jump to the crisp kernel!
	jmp	KERNEL_ADDR

	.even
pb:	.space	50
