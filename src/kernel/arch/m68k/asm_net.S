| the crisp kernel — hand-tuned 68000/68020 lwIP Internet Checksum
|
| uint16_t crisp_inet_chksum_asm(const void *dataptr, int len)
| Returns non-inverted 16-bit Internet sum in host (big-endian) byte order,
| matching lwip_standard_chksum() exactly.

	.text
	.globl	crisp_inet_chksum_asm
crisp_inet_chksum_asm:
	movem.l	%d2-%d7,-(%sp)		| 6 regs = 24 bytes
	movea.l	28(%sp),%a0		| dataptr
	move.l	32(%sp),%d1		| len
	moveq	#0,%d0			| sum = 0
	tst.l	%d1
	ble	ics_ret

	moveq	#0,%d3			| constant 0 for addx
	moveq	#0,%d7			| odd flag (bit 0)

	move.l	%a0,%d2
	btst	#0,%d2
	beq.s	ics_even
	moveq	#1,%d7			| remember odd start
	moveq	#0,%d4
	move.b	(%a0)+,%d4		| low byte of first 16-bit word
	add.l	%d4,%d0
	subq.l	#1,%d1
	beq.s	ics_fold

ics_even:
	| 16-byte chunks via movem.l + addx.l carry chain
	move.l	%d1,%d2
	lsr.l	#4,%d2
	beq.s	ics_words
	subq.l	#1,%d2			| dbra count (len <= 65535 -> d2 < 4096)
	add.l	%d3,%d3			| clear X flag
ics_16:
	movem.l	(%a0)+,%d4-%d6/%a1
	addx.l	%d4,%d0
	addx.l	%d5,%d0
	addx.l	%d6,%d0
	move.l	%a1,%d4
	addx.l	%d4,%d0
	dbra	%d2,ics_16
	addx.l	%d3,%d0
	addx.l	%d3,%d0
	andi.l	#15,%d1

ics_words:
	move.l	%d1,%d2
	lsr.l	#1,%d2
	beq.s	ics_tail
	subq.w	#1,%d2
	moveq	#0,%d4
	add.l	%d3,%d3			| clear X
ics_2:
	move.w	(%a0)+,%d4
	addx.l	%d4,%d0
	dbra	%d2,ics_2
	addx.l	%d3,%d0
	addx.l	%d3,%d0

ics_tail:
	btst	#0,%d1
	beq.s	ics_fold
	moveq	#0,%d4
	move.b	(%a0),%d4
	lsl.w	#8,%d4			| high byte of final 16-bit word
	add.l	%d4,%d0
	addx.l	%d3,%d0

ics_fold:
	move.l	%d0,%d4
	swap	%d4
	andi.l	#0xFFFF,%d0
	andi.l	#0xFFFF,%d4
	add.l	%d4,%d0
	move.l	%d0,%d4
	swap	%d4
	add.w	%d4,%d0
	andi.l	#0xFFFF,%d0

	tst.w	%d7
	beq.s	ics_ret
	rol.w	#8,%d0			| swap bytes for odd start address

ics_ret:
	movem.l	(%sp)+,%d2-%d7
	rts
