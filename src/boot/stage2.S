| the crisp OS — unified 68000 / 68020 stage 2 bootloader
|
| Loaded at STAGE2_ADDR (0x3C0000) by boot.S.
| 1. Safely probes MC68020 (via movec %cacr catching Illegal Instruction Vec 4).
| 2. Selects either the 68020 kernel (if 68020 detected and S2_K020_LEN != 0)
|    or the 68000 kernel, and reads it into KERNEL_TMP (0x040000) via ROM _Read.
| 3. Captures MemTop, ScrnBase, ROM version, and CPU type into boot_info_t,
|    masks interrupts, copies the kernel to KERNEL_ADDR (0x1000), and jumps!

#include "layout.h"

	.text
	.globl	_start
_start:
	.ascii	"the crisp boot\0\0"	| S2_MAGIC (16 bytes)
info_off:
	.long	0			| S2_INFO_OFF
info_len:
	.long	0			| S2_INFO_LEN (68000 kernel length)
info_drive:
	.word	0			| S2_INFO_DRIVE
info_refnum:
	.word	0			| S2_INFO_REFNUM
k020_off:
	.long	0			| S2_K020_OFF (patched by mkimage.py)
k020_len:
	.long	0			| S2_K020_LEN (patched by mkimage.py)

	| S2_ENTRY (offset 36)
stage2_entry:
	| Draw a thin progress bar at top of screen
	movea.l	0x824,%a0
	moveq	#15,%d0
0:	move.l	#0xFFFFFFFF,(%a0)+
	dbra	%d0,0b

	| Safe 68020 probe: attempt movec %cacr, %d0 catching Vector 4 (0x10)
	move.w	%sr,-(%sp)
	ori.w	#0x0700,%sr
	move.l	0x10,-(%sp)		| save original Vector 4
	movea.l	%sp,%a2
	lea	not_020(%pc),%a0
	move.l	%a0,0x10
	.short	0x4E7A, 0x0002		| movec %cacr, %d0 (illegal on 68000)
	moveq	#20,%d5			| %d5 = 20 (MC68020+)
	bra.s	probe_done
not_020:
	movea.l	%a2,%sp			| unwind exception frame
	moveq	#0,%d5			| %d5 = 0 (MC68000)
probe_done:
	move.l	(%sp)+,0x10		| restore Vector 4
	move.w	(%sp)+,%sr

	| Choose kernel offset (%d4) and length (%d7)
	move.l	info_off(%pc),%d4
	add.l	#STAGE2_SIZE,%d4
	move.l	info_len(%pc),%d7

	tst.w	%d5
	beq.s	do_read
	move.l	k020_len(%pc),%d0
	beq.s	do_read
	move.l	info_off(%pc),%d4
	add.l	k020_off(%pc),%d4
	move.l	%d0,%d7

do_read:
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
	move.l	%d7,36(%a0)		| ioReqCount (512-byte aligned)
	move.w	#1,44(%a0)		| ioPosMode = fsFromStart
	move.l	%d4,46(%a0)		| ioPosOffset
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
	move.l	0x824,%a3		| ScrnBase
	move.w	0x400008,%d6		| ROM version word
	move.w	info_drive(%pc),%d2
	move.w	info_refnum(%pc),%d3

	| Point of no return: mask all interrupts and take over hardware
	ori.w	#0x0700,%sr

	| Copy selected kernel from KERNEL_TMP -> KERNEL_ADDR (longwords)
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

	| Flush 68020 I-cache before jumping to freshly copied kernel
	tst.w	%d5
	beq.s	no_icache
	moveq	#0x08,%d0		| M68020_CACR_C
	.short	0x4E7B, 0x0002		| movec %d0, %cacr
no_icache:

	| Populate boot_info_t at BOOT_INFO_ADDR (0x0400)
	movea.l	#BOOT_INFO_ADDR,%a0
	move.l	#BOOT_INFO_MAGIC,(%a0)+	| magic ("CRSP")
	move.l	%d4,(%a0)+		| memtop
	move.l	%a3,(%a0)+		| scrn_base
	move.l	%d7,(%a0)+		| kernel_size
	move.w	%d6,(%a0)+		| rom_version
	move.w	%d2,(%a0)+		| boot_drive
	move.w	%d3,(%a0)+		| boot_refnum
	move.w	%d5,(%a0)+		| cpu_type (0 = 68000, 20 = 68020+)

	| Jump to the crisp kernel!
	jmp	KERNEL_ADDR

	.even
pb:	.space	50
