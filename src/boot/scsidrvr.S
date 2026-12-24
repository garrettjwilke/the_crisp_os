| the crisp OS — Mac ROM SCSI disk driver (for .hda images on Snow / BlueSCSI)
|
| Loaded by the Mac Plus / SE / Classic ROM from the Apple Partition Map
| (Driver Descriptor Map type 1 driver). Installs itself as the driver for
| SCSI ID D5 (unit 32 + ID), adds a drive queue element, and handles ROM
| _Read/_Write calls via the ROM SCSI Manager traps so boot.S and stage2.S
| can boot the crisp OS directly from a SCSI hard disk image.

	.text
	.globl	_start
_start:
start:
	bra.w	install

	.even
drvr:					| Mac OS DRVR header
	.short	0x4F00			| needs lock; control, status, write, read
	.short	0, 0, 0			| delay, event mask, menu
	.short	d_open - drvr
	.short	d_prime - drvr
	.short	d_ctl - drvr
	.short	d_stat - drvr
	.short	d_close - drvr
	.byte	10
	.ascii	".CrispSCSI"
	.even

	.ascii	"CRSPDRV0"		| patched by mkimage.py
part_start:	.long	0		| HFS partition start block
part_size:	.long	0		| HFS partition block count
scsi_id:	.short	0
refnum:		.short	0

	.long	0			| drive flags (-4)
dqel:	.long	0			| qLink
	.short	1			| qType: 32-bit block count
	.short	0			| dQDrive
	.short	0			| dQRefNum
	.short	0			| dQFSID
	.short	0			| dQDrvSz (low)
	.short	0			| dQDrvSz2 (high)

cdb:	.byte	0, 0, 0, 0, 0, 0
tib:	.short	1			| scInc: 512 bytes per sector
tib_buf: .long	0
	.long	512
	.short	5			| scLoop
	.long	-10
tib_cnt: .long	0
	.short	7			| scStop
	.long	0, 0
stat:	.short	0
msg:	.short	0

install:
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	lea	scsi_id(%pc),%a2
	move.w	%d5,(%a2)
	moveq	#-33,%d0		| refnum = -(unit + 1), unit = 32 + ID
	sub.w	%d5,%d0
	lea	refnum(%pc),%a2
	move.w	%d0,(%a2)
	lea	drvr(%pc),%a0
	.short	0xA43D			| _DrvrInstall,SYS
	tst.w	%d0
	bne.s	9f
	movea.l	0x11C,%a1		| UTableBase
	moveq	#32,%d1
	add.w	%d5,%d1
	lsl.w	#2,%d1
	movea.l	(%a1,%d1.w),%a1		| DCE handle
	movea.l	(%a1),%a1		| DCE pointer
	lea	drvr(%pc),%a0
	move.l	%a0,(%a1)		| dCtlDriver
	move.w	#0x4F20,4(%a1)		| dCtlFlags (open)
	move.w	refnum(%pc),24(%a1)	| dCtlRefNum
	| Assign next free drive number >= 3
	moveq	#3,%d2
	movea.l	0x30A,%a0		| DrvQHdr.qHead
1:	cmpa.w	#0,%a0
	beq.s	2f
	move.w	6(%a0),%d1		| dQDrive
	cmp.w	%d2,%d1
	blt.s	3f
	move.w	%d1,%d2
	addq.w	#1,%d2
3:	movea.l	(%a0),%a0
	bra.s	1b
2:	lea	dqel(%pc),%a0
	move.b	#8,-3(%a0)		| disk in place, non-ejectable
	move.l	part_size(%pc),%d1
	move.w	%d1,12(%a0)		| dQDrvSz
	swap	%d1
	move.w	%d1,14(%a0)		| dQDrvSz2
	move.w	%d2,%d0
	swap	%d0
	move.w	refnum(%pc),%d0
	.short	0xA04E			| _AddDrive
9:	movem.l	(%sp)+,%d0-%d7/%a0-%a6
	rts

d_open:
d_close:
	moveq	#0,%d0
	rts

d_ctl:
	moveq	#0,%d0
	cmpi.w	#1,26(%a0)		| csCode 1: killIO
	beq.s	done
	moveq	#-17,%d0		| controlErr
	bra.s	done
d_stat:
	moveq	#-18,%d0		| statusErr
done:
	move.l	0x8FC,-(%sp)		| JIODone
	rts

d_prime:
	movem.l	%d3-%d7/%a2-%a4,-(%sp)
	movea.l	%a0,%a3
	movea.l	%a1,%a4
	clr.l	40(%a3)			| ioActCount
	move.l	16(%a4),%d3		| dCtlPosition
	move.l	36(%a3),%d4		| ioReqCount
	move.l	%d3,%d0
	or.l	%d4,%d0
	andi.w	#511,%d0
	bne.s	p_param
	lsr.l	#8,%d3
	lsr.l	#1,%d3
	lsr.l	#8,%d4
	lsr.l	#1,%d4
	move.l	%d3,%d0
	add.l	%d4,%d0
	cmp.l	part_size(%pc),%d0
	bhi.s	p_param
	movea.l	32(%a3),%a2		| ioBuffer
	moveq	#0x0A,%d7		| WRITE(6)
	cmpi.b	#3,7(%a3)		| aWrCmd
	beq.s	1f
	moveq	#0x08,%d7		| READ(6)
1:	tst.l	%d4
	beq.s	p_ok
	move.l	#128,%d5		| up to 64 KB per SCSI command
	cmp.l	%d5,%d4
	bhs.s	2f
	move.l	%d4,%d5
2:	bsr.s	xfer
	bne.s	p_err
	add.l	%d5,%d3
	sub.l	%d5,%d4
	move.l	%d5,%d0
	lsl.l	#8,%d0
	add.l	%d0,%d0
	adda.l	%d0,%a2
	add.l	%d0,40(%a3)
	add.l	%d0,16(%a4)
	bra.s	1b
p_ok:	moveq	#0,%d0
	bra.s	p_out
p_param: moveq	#-50,%d0
	bra.s	p_out
p_err:	moveq	#-36,%d0
p_out:	movea.l	%a3,%a0
	movea.l	%a4,%a1
	movem.l	(%sp)+,%d3-%d7/%a2-%a4
	bra.w	done

xfer:
	moveq	#1,%d6
1:	bsr.s	xfer1
	beq.s	2f
	dbra	%d6,1b
	moveq	#-1,%d0
2:	rts

xfer1:
	lea	cdb(%pc),%a0
	move.b	%d7,(%a0)
	move.l	%d3,%d0
	add.l	part_start(%pc),%d0
	move.b	%d0,3(%a0)
	lsr.l	#8,%d0
	move.b	%d0,2(%a0)
	lsr.l	#8,%d0
	andi.b	#0x1F,%d0
	move.b	%d0,1(%a0)
	move.b	%d5,4(%a0)
	clr.b	5(%a0)
	lea	tib_buf(%pc),%a0
	move.l	%a2,(%a0)
	lea	tib_cnt(%pc),%a0
	move.l	%d5,(%a0)
	lea	fail(%pc),%a0
	clr.w	(%a0)
	subq.w	#2,%sp
	move.w	#1,-(%sp)		| SCSIGet
	.short	0xA815
	tst.w	(%sp)
	bne.s	8f
	move.w	scsi_id(%pc),-(%sp)
	move.w	#2,-(%sp)		| SCSISelect
	.short	0xA815
	tst.w	(%sp)
	bne.s	8f
	pea	cdb(%pc)
	move.w	#6,-(%sp)
	move.w	#3,-(%sp)		| SCSICmd
	.short	0xA815
	tst.w	(%sp)
	bne.s	6f
	pea	tib(%pc)
	moveq	#8,%d0			| SCSIRBlind
	cmpi.b	#0x0A,%d7
	bne.s	3f
	moveq	#6,%d0			| SCSIWrite
3:	move.w	%d0,-(%sp)
	.short	0xA815
	tst.w	(%sp)
	beq.s	7f
6:	lea	fail(%pc),%a0
	st	(%a0)
7:	pea	stat(%pc)
	pea	msg(%pc)
	move.l	#300,-(%sp)
	move.w	#4,-(%sp)		| SCSIComplete
	.short	0xA815
	move.w	(%sp)+,%d0
	bne.s	9f
	move.w	stat(%pc),%d0
	andi.w	#0x1E,%d0
	or.w	fail(%pc),%d0
9:	rts
8:	move.w	(%sp)+,%d0
	rts

fail:	.short	0
