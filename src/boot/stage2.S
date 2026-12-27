| the crisp OS — unified 68000 / 68020 stage 2 bootloader
|
| Loaded at STAGE2_ADDR (0x3C0000) by boot.S.
| 1. Safely probes MC68020 (via movec %cacr catching Illegal Instruction Vec 4).
| 2. Selects either the 68020 kernel (if 68020 detected and S2_K020_LEN != 0)
|    or the 68000 kernel, and reads it into KERNEL_TMP (0x040000) in 16 KB
|    chunks via ROM _Read while updating a visible progress bar on screen.
| 3. If S2_RD_LEN != 0, reads the RAM disk image (raw or CRDZ-compressed)
|    into STAGE2_ADDR - S2_RD_LEN using the same chunked progress reader.
| 4. Captures MemTop, ScrnBase, ROM version, CPU type, and RAM disk info
|    into boot_info_t, masks interrupts, copies the kernel to KERNEL_ADDR
|    (0x1000), and jumps!

#include "layout.h"

#define READ_CHUNK  0x4000		/* 16 KB per _Read call */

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
rd_off:
	.long	0			| S2_RD_OFF (patched by mkimage.py)
rd_len:
	.long	0			| S2_RD_LEN (patched by mkimage.py)

	| S2_ENTRY (offset 44)
stage2_entry:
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
	beq.s	kern_chosen
	move.l	k020_len(%pc),%d0
	beq.s	kern_chosen
	move.l	info_off(%pc),%d4
	add.l	k020_off(%pc),%d4
	move.l	%d0,%d7

kern_chosen:
	| Initialize progress bar totals (in 512-byte blocks)
	move.l	%d7,%d0
	add.l	rd_len(%pc),%d0
	lsr.l	#8,%d0
	lsr.l	#1,%d0
	tst.w	%d0
	bne.s	1f
	moveq	#1,%d0
1:	lea	prog_total(%pc),%a0
	move.w	%d0,(%a0)
	lea	prog_done(%pc),%a0
	clr.w	(%a0)

	| Draw centered progress bar frame on screen (y=270..285, x=96..415)
	bsr.w	draw_bar_frame

	| Read kernel in 16 KB chunks into KERNEL_TMP
	move.l	%d7,-(%sp)		| save kernel_size across read
	movea.l	#KERNEL_TMP,%a2
	bsr.w	read_chunked
	move.l	(%sp)+,%d7		| restore kernel_size

	| Optional RAM disk load (used by single-floppy .dsk builds)
	suba.l	%a4,%a4			| %a4 = ramdisk_addr (0 = none)
	suba.l	%a5,%a5			| %a5 = ramdisk_size (0 = none)
	move.l	rd_len(%pc),%d0
	beq.s	rd_done

	movea.l	%d0,%a5			| %a5 = ramdisk_size
	movea.l	#STAGE2_ADDR,%a4
	suba.l	%a5,%a4			| %a4 = STAGE2_ADDR - ramdisk_size
	move.l	info_off(%pc),%d4
	add.l	rd_off(%pc),%d4		| %d4 = file offset of ramdisk

	move.l	%d7,-(%sp)		| save kernel_size
	move.l	%a5,%d7			| %d7 = ramdisk_size
	movea.l	%a4,%a2			| %a2 = ramdisk_addr
	bsr.w	read_chunked
	move.l	(%sp)+,%d7		| restore kernel_size

rd_done:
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
	move.l	%a4,(%a0)+		| ramdisk_addr
	move.l	%a5,(%a0)+		| ramdisk_size

	| Jump to the crisp kernel!
	jmp	KERNEL_ADDR

| ---------------------------------------------------------------------------
| read_chunked: read %d7 bytes from file offset %d4 into %a2 in 16 KB chunks,
| updating the on-screen progress bar after each chunk.
| Preserves %d5, %a4, %a5. Halts with inverted screen on unrecoverable error.
| ---------------------------------------------------------------------------
read_chunked:
	tst.l	%d7
	beq.s	rc_done
rc_loop:
	move.l	#READ_CHUNK,%d3
	cmp.l	%d7,%d3
	bls.s	1f
	move.l	%d7,%d3			| clamp final chunk to remaining bytes
1:
	moveq	#3,%d6
rc_retry:
	lea	pb(%pc),%a0
	movea.l	%a0,%a1
	moveq	#24,%d0
0:	clr.w	(%a1)+
	dbra	%d0,0b

	move.w	info_drive(%pc),22(%a0)	| ioVRefNum
	move.w	info_refnum(%pc),24(%a0)| ioRefNum
	move.l	%a2,32(%a0)		| ioBuffer
	move.l	%d3,36(%a0)		| ioReqCount
	move.w	#1,44(%a0)		| ioPosMode = fsFromStart
	move.l	%d4,46(%a0)		| ioPosOffset
	.short	0xA002			| _Read
	tst.w	%d0
	beq.s	rc_ok
	dbra	%d6,rc_retry

	| Read failure: invert screen and halt
	movea.l	0x824,%a0
	move.w	#(64*342/4)-1,%d1
rc_fail:
	not.l	(%a0)+
	dbra	%d1,rc_fail
	bra.s	.

rc_ok:
	adda.l	%d3,%a2
	add.l	%d3,%d4
	sub.l	%d3,%d7

	| Advance prog_done by (chunk >> 9) blocks and redraw progress bar
	move.l	%d3,%d0
	lsr.l	#8,%d0
	lsr.l	#1,%d0
	lea	prog_done(%pc),%a0
	add.w	%d0,(%a0)
	bsr.s	draw_bar_fill

	tst.l	%d7
	bne.s	rc_loop
rc_done:
	rts

| ---------------------------------------------------------------------------
| draw_bar_frame: draw a 320x16 px black-framed white bar at x=96..415, y=270..285
| ---------------------------------------------------------------------------
draw_bar_frame:
	movea.l	0x824,%a0
	adda.l	#(270*64+12),%a0	| y=270, x=96 (byte 12)
	moveq	#15,%d2			| 16 rows (0..15)
dbf_row:
	movea.l	%a0,%a1
	cmpi.w	#14,%d2			| top 2 rows (15, 14) -> solid black
	bhs.s	dbf_solid
	cmpi.w	#1,%d2			| bottom 2 rows (1, 0) -> solid black
	bls.s	dbf_solid
	| Middle rows: 2px black left border, 38 white bytes, 2px black right border
	move.b	#0xC0,(%a1)+
	moveq	#37,%d1
0:	clr.b	(%a1)+
	dbra	%d1,0b
	move.b	#0x03,(%a1)+
	bra.s	dbf_next
dbf_solid:
	moveq	#9,%d1			| 10 longwords = 40 bytes = 320 px
1:	move.l	#0xFFFFFFFF,(%a1)+
	dbra	%d1,1b
dbf_next:
	adda.w	#64,%a0
	dbra	%d2,dbf_row
	rts

| ---------------------------------------------------------------------------
| draw_bar_fill: fill interior of progress bar proportionally to prog_done/prog_total
| ---------------------------------------------------------------------------
draw_bar_fill:
	moveq	#0,%d0
	move.w	prog_done(%pc),%d0
	mulu.w	#38,%d0			| 38 interior bytes (304 px)
	move.w	prog_total(%pc),%d1
	beq.s	dbf_rts
	divu.w	%d1,%d0			| %d0.w = filled byte count (0..38)
	cmpi.w	#38,%d0
	bls.s	1f
	moveq	#38,%d0
1:	tst.w	%d0
	beq.s	dbf_rts
	subq.w	#1,%d0			| dbra count

	movea.l	0x824,%a0
	adda.l	#(273*64+13),%a0	| y=273, x=104 (byte 13)
	moveq	#9,%d2			| 10 interior rows (y=273..282)
df_row:
	movea.l	%a0,%a1
	move.w	%d0,%d1
0:	st	(%a1)+			| write 0xFF (black)
	dbra	%d1,0b
	adda.w	#64,%a0
	dbra	%d2,df_row
dbf_rts:
	rts

	.even
prog_total:
	.word	1
prog_done:
	.word	0
pb:	.space	50
