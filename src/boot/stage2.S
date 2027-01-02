| the crisp OS — unified 68000 / 68020 stage 2 bootloader + one-shot Mac OS chainloader
|
| Loaded at STAGE2_ADDR (0x3C0000) by boot.S.
| 1. Captures Space/Option hotkey from Mac ROM KeyMap (0x174) for /bin/crisp-boot.
| 2. On SCSI disks (rd_len == 0), reads Block 31 (BOOTCFG_OFFSET = 0x3E00):
|    if next_action == BOOT_ACT_MACOS, clears the one-shot flag, installs the
|    target SCSI disk's Apple_Driver, mounts its HFS volume, updates Mac ROM
|    boot globals, loads its boot blocks into the ROM's boot-block buffer, and
|    returns cleanly to Mac ROM StartBoot (zero PRAM changes!).
| 3. Otherwise, probes MC68020, reads the selected Crisp kernel (and optional
|    floppy ramdisk) with a progress bar, populates boot_info_t, masks IRQs,
|    copies the kernel to KERNEL_ADDR (0x1000), and jumps!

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
rom_bb_ptr:
	.long	0			| S2_ROM_BB_PTR (filled by boot.S)
rom_regs:
	.long	0			| S2_ROM_REGS (filled by boot.S)

	| S2_ENTRY (offset 52)
stage2_entry:
	| Capture Space (key 0x31 -> byte 6 bit 1) or Option (key 0x3A -> byte 7 bit 2)
	moveq	#0,%d0
	btst	#1,0x174+6
	bne.s	1f
	btst	#2,0x174+7
	beq.s	2f
1:	ori.l	#BOOT_FLAG_MENU,%d0
2:	| Capture 'V' (key 0x09 -> byte 1 bit 1) for verbose TTY boot
	btst	#1,0x174+1
	beq.s	3f
	ori.l	#BOOT_FLAG_VERBOSE,%d0
3:	lea	boot_flags(%pc),%a0
	move.l	%d0,(%a0)

	| Check Block 31 bootcfg for one-shot Mac OS chainload (skip on floppy ramdisk)
	move.l	rd_len(%pc),%d0
	bne.w	no_chainload

	bsr.w	read_bootcfg
	tst.w	%d0
	bne.w	no_chainload

	lea	cfg_buf(%pc),%a4
	cmpi.l	#BOOTCFG_MAGIC,(%a4)
	bne.w	no_chainload

	| Honor persistent verbose-boot flag (BOOTCFG_FLAG_VERBOSE = bit 1)
	btst	#1,11(%a4)
	beq.s	1f
	lea	boot_flags(%pc),%a0
	ori.l	#BOOT_FLAG_VERBOSE,(%a0)
1:
	cmpi.b	#BOOT_ACT_MACOS,8(%a4)
	bne.w	no_chainload

	| One-shot Mac OS chainload requested! Clear next_action on disk first so
	| the next reboot after Mac OS always returns to HD60 / the crisp OS.
	clr.b	8(%a4)
	bsr.w	write_bootcfg

	| Perform direct Mac ROM chainload to target SCSI disk; falls through to
	| Crisp OS boot if anything fails.
	bsr.w	chainload_macos

no_chainload:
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
	move.l	boot_flags(%pc),%d1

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
	move.l	%d1,(%a0)+		| boot_flags

	| Jump to the crisp kernel!
	jmp	KERNEL_ADDR

| ---------------------------------------------------------------------------
| read_bootcfg / write_bootcfg: read or write 512 bytes at BOOTCFG_OFFSET
| Returns %d0.w = 0 on success.
| ---------------------------------------------------------------------------
read_bootcfg:
	moveq	#0,%d1			| 0 = _Read
	bra.s	rw_bootcfg
write_bootcfg:
	moveq	#1,%d1			| 1 = _Write
rw_bootcfg:
	lea	pb(%pc),%a0
	movea.l	%a0,%a1
	moveq	#24,%d0
0:	clr.w	(%a1)+
	dbra	%d0,0b
	move.w	info_drive(%pc),22(%a0)
	move.w	info_refnum(%pc),24(%a0)
	lea	cfg_buf(%pc),%a1
	move.l	%a1,32(%a0)
	move.l	#512,36(%a0)
	move.w	#1,44(%a0)		| fsFromStart
	move.l	#BOOTCFG_OFFSET,46(%a0)
	tst.w	%d1
	bne.s	1f
	.short	0xA002			| _Read
	rts
1:	.short	0xA003			| _Write
	rts

| ---------------------------------------------------------------------------
| chainload_macos: %a4 = cfg_buf. Installs target disk's Apple_Driver if not
| already installed, mounts its HFS volume, updates Mac ROM boot globals,
| loads its boot blocks into rom_bb_ptr, and returns directly to Mac ROM.
| Returns only on error.
| ---------------------------------------------------------------------------
chainload_macos:
	moveq	#0,%d5
	move.b	9(%a4),%d5		| %d5 = target_scsi (0..6)
	cmpi.w	#6,%d5
	bhi.w	cl_fail

	| Compute refnum = -(33 + target_scsi) -> %d4
	moveq	#-33,%d4
	sub.w	%d5,%d4

	| Check if driver is already installed in UTableBase[32 + target_scsi]
	movea.l	0x11C,%a0		| UTableBase
	moveq	#32,%d0
	add.w	%d5,%d0
	lsl.w	#2,%d0
	tst.l	(%a0,%d0.w)
	bne.s	cl_drv_ready

	| Allocate System Heap buffer for target Apple_Driver
	moveq	#0,%d0
	move.w	24(%a4),%d0		| drv_blocks
	beq.w	cl_fail
	move.l	%d0,%d6			| %d6 = drv_blocks
	lsl.l	#8,%d0
	add.l	%d0,%d0			| %d0 = drv_blocks * 512
	.short	0xA51E			| _NewPtr,SYS -> %a0
	tst.w	%d0
	bne.w	cl_fail
	movea.l	%a0,%a3			| %a3 = driver base ptr

	| Read target Apple_Driver blocks via ROM _SCSIDispatch
	move.l	20(%a4),%d3		| %d3 = drv_start LBA
	movea.l	%a3,%a2			| %a2 = dst buffer
	bsr.w	scsi_read_blocks	| (%d5=id, %d3=lba, %d6=cnt, %a2=buf)
	bne.w	cl_fail

	| Invoke target Apple_Driver install entry with %d5 = target_scsi
	moveq	#0,%d0
	move.w	26(%a4),%d0		| drv_entry offset
	lea	(%a3,%d0.l),%a0
	movem.l	%d4-%d5/%a4,-(%sp)
	jsr	(%a0)
	movem.l	(%sp)+,%d4-%d5/%a4

cl_drv_ready:
	| Walk DrvQHdr.qHead (0x30A) for dQRefNum (8(%a0)) == %d4
	movea.l	0x30A,%a0
1:	cmpa.w	#0,%a0
	beq.w	cl_fail
	cmp.w	8(%a0),%d4
	beq.s	2f
	movea.l	(%a0),%a0
	bra.s	1b
2:	move.w	6(%a0),%d6		| %d6 = target_drvNum

	| Update Mac ROM low-memory boot globals (File Manager is not initialized
	| yet at boot-block time; the ROM itself will mount BootDrive after RTS!)
	move.w	%d6,0x210		| BootDrive = target_drvNum
	move.w	%d4,0xB34		| BtDskRfn  = target_refnum

	| Read target HFS blocks 0-1 (1024 bytes) into Mac ROM's boot-block buffer
	move.l	16(%a4),%d3		| %d3 = target_part LBA
	moveq	#2,%d6			| 2 blocks (1024 bytes)
	movea.l	rom_bb_ptr(%pc),%a2
	bsr.w	scsi_read_blocks
	bne.s	cl_fail

	| Check bbVersion high byte (bit 6 = 0x40 -> execute custom boot code)
	movea.l	rom_bb_ptr(%pc),%a2
	btst	#6,6(%a2)
	bne.s	cl_exec_bb

	| Standard System 6 boot blocks (e.g. 0x0017): restore ROM regs & RTS!
	movea.l	rom_regs(%pc),%sp
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
	rts

cl_exec_bb:
	| Custom boot blocks (e.g. System 7, 0x44xx): shift saved 60-byte reg frame
	| down 4 bytes so we can place (rom_bb_ptr + 2) right on top of ROM ret PC,
	| then restore all 15 registers and RTS into rom_bb_ptr + 2!
	movea.l	rom_regs(%pc),%a0
	lea	-4(%a0),%a1
	movea.l	%a1,%sp
	moveq	#14,%d0			| 15 longwords = 60 bytes
5:	move.l	(%a0)+,(%a1)+
	dbra	%d0,5b
	addq.l	#2,%a2			| rom_bb_ptr + 2
	move.l	%a2,(%a1)		| placed just below original ROM ret PC
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
	rts

cl_fail:
	rts

| ---------------------------------------------------------------------------
| scsi_read_blocks: read %d6 blocks (<= 255) from SCSI ID %d5 at LBA %d3
| into %a2 via ROM _SCSIDispatch (0xA815). Returns %d0.w = 0 on success.
| Preserves %d4, %d5, %a3, %a4.
| ---------------------------------------------------------------------------
scsi_read_blocks:
	lea	sc_cdb(%pc),%a0
	move.b	#0x08,(%a0)		| READ(6)
	move.l	%d3,%d0
	move.b	%d0,3(%a0)
	lsr.l	#8,%d0
	move.b	%d0,2(%a0)
	lsr.l	#8,%d0
	andi.b	#0x1F,%d0
	move.b	%d0,1(%a0)
	move.b	%d6,4(%a0)
	clr.b	5(%a0)

	lea	sc_tib_buf(%pc),%a0
	move.l	%a2,(%a0)
	lea	sc_tib_cnt(%pc),%a0
	move.l	%d6,(%a0)
	lea	sc_fail(%pc),%a0
	clr.w	(%a0)

	subq.w	#2,%sp
	move.w	#1,-(%sp)		| SCSIGet
	.short	0xA815
	tst.w	(%sp)
	bne.s	8f
	move.w	%d5,-(%sp)
	move.w	#2,-(%sp)		| SCSISelect
	.short	0xA815
	tst.w	(%sp)
	bne.s	8f
	pea	sc_cdb(%pc)
	move.w	#6,-(%sp)
	move.w	#3,-(%sp)		| SCSICmd
	.short	0xA815
	tst.w	(%sp)
	bne.s	6f
	pea	sc_tib(%pc)
	move.w	#8,-(%sp)		| SCSIRBlind
	.short	0xA815
	tst.w	(%sp)
	beq.s	7f
6:	lea	sc_fail(%pc),%a0
	st	(%a0)
7:	pea	sc_stat(%pc)
	pea	sc_msg(%pc)
	move.l	#300,-(%sp)
	move.w	#4,-(%sp)		| SCSIComplete
	.short	0xA815
	move.w	(%sp)+,%d0
	bne.s	9f
	move.w	sc_stat(%pc),%d0
	andi.w	#0x1E,%d0
	or.w	sc_fail(%pc),%d0
9:	rts
8:	move.w	(%sp)+,%d0
	rts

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
boot_flags:
	.long	0
prog_total:
	.word	1
prog_done:
	.word	0
sc_cdb:	.byte	0, 0, 0, 0, 0, 0
sc_tib:	.short	1			| scInc: 512 bytes per sector
sc_tib_buf: .long 0
	.long	512
	.short	5			| scLoop
	.long	-10
sc_tib_cnt: .long 0
	.short	7			| scStop
	.long	0, 0
sc_stat: .short	0
sc_msg:	.short	0
sc_fail: .short	0
pb:	.space	50
	.even
cfg_buf: .space	512
