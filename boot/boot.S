| the crisp OS — Mac ROM boot block (stage 1)
|
| Loaded by the Mac Plus / SE / Classic ROM from blocks 0-1 of the boot volume.
| Executed at offset 0x8A via bra.w from byte 2 of the boot block header.
| Position-independent: uses the ROM's _Read trap to load stage 2 into
| STAGE2_ADDR, fills in the stage 2 header, and jumps to S2_ENTRY.

#include "layout.h"

	.text
	.globl	_start
_start:
	bra.s	1f
payload_off:
	.ascii	"CRSP"			| patched by mkimage.py: payload byte offset
kernel_len:
	.long	0			| patched by mkimage.py: kernel byte length (512-aligned)
1:
	| Verify at least 4 MB RAM (MIN_MEMTOP)
	cmpi.l	#MIN_MEMTOP,0x108	| MemTop
	bhs.s	2f
	| Invert top 32 scanlines to signal <4 MB RAM and halt
	movea.l	0x824,%a0		| ScrnBase
	move.w	#(64*32/4)-1,%d1
0:	not.l	(%a0)+
	dbra	%d1,0b
	bra.s	.

2:
	moveq	#3,%d6			| up to 4 attempts
retry:
	lea	pb(%pc),%a0
	| Clear 50-byte IOParam block
	movea.l	%a0,%a1
	moveq	#24,%d0
0:	clr.w	(%a1)+
	dbra	%d0,0b

	move.w	0x210,22(%a0)		| ioVRefNum = BootDrive
	move.w	0xB34,24(%a0)		| ioRefNum  = BtDskRfn (.Sony or .CrispSCSI)
	move.l	#STAGE2_ADDR,32(%a0)	| ioBuffer
	move.l	#STAGE2_SIZE,36(%a0)	| ioReqCount
	move.w	#1,44(%a0)		| ioPosMode = fsFromStart
	move.l	payload_off(%pc),46(%a0)| ioPosOffset
	.short	0xA002			| _Read
	tst.w	%d0
	beq.s	ok
	dbra	%d6,retry

	| Read error: stripe the top of the screen and halt
	movea.l	0x824,%a0
	move.l	#0xAAAA5555,%d2
	move.w	#(64*16/4)-1,%d1
fail_loop:
	move.l	%d2,(%a0)+
	dbra	%d1,fail_loop
	bra.s	.

ok:
	movea.l	#STAGE2_ADDR,%a1
	move.l	payload_off(%pc),S2_INFO_OFF(%a1)
	move.l	kernel_len(%pc),S2_INFO_LEN(%a1)
	move.w	0x210,S2_INFO_DRIVE(%a1)
	move.w	0xB34,S2_INFO_REFNUM(%a1)
	jmp	S2_ENTRY(%a1)

	.even
pb:	.space	50
