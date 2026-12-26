| the crisp kernel — 68000 memory copies used by every subsystem
|
| Screen save/restore, SCSI blocks, and process loads all go through these.
| movem.l moves 32 bytes per loop when both pointers are even.

	.text

	.globl	kmemcpy
kmemcpy:
	movea.l	4(%sp),%a0		| dst
	movea.l	8(%sp),%a1		| src
	move.l	12(%sp),%d0		| n
	move.l	%a0,-(%sp)		| return dst
	tst.l	%d0
	beq	kmc_done

	move.l	%a0,%d1
	move.l	%a1,%d0
	eor.l	%d0,%d1
	move.l	16(%sp),%d0		| reload n; stack has saved dst
	btst	#0,%d1
	bne	kmc_bytes		| mixed alignment: byte copy

	move.l	%a0,%d1
	btst	#0,%d1
	beq.s	kmc_even
	move.b	(%a1)+,(%a0)+
	subq.l	#1,%d0
	beq	kmc_done

kmc_even:
	movem.l	%d2-%d7/%a2-%a3,-(%sp)
	move.l	%d0,%d1
	lsr.l	#5,%d1			| 32-byte chunks
	beq.s	kmc_longs
kmc_32:
	movem.l	(%a1)+,%d2-%d7/%a2-%a3
	movem.l	%d2-%d7/%a2-%a3,(%a0)
	lea	32(%a0),%a0
	subq.l	#1,%d1
	bne.s	kmc_32
	andi.l	#31,%d0

kmc_longs:
	move.l	%d0,%d1
	lsr.l	#2,%d1
	beq.s	kmc_tail
kmc_4:
	move.l	(%a1)+,(%a0)+
	subq.l	#1,%d1
	bne.s	kmc_4
	andi.l	#3,%d0

kmc_tail:
	movem.l	(%sp)+,%d2-%d7/%a2-%a3
	tst.l	%d0
	beq.s	kmc_done
kmc_bytes:
	subq.l	#1,%d0
kmc_1:
	move.b	(%a1)+,(%a0)+
	subq.l	#1,%d0
	bcc.s	kmc_1

kmc_done:
	move.l	(%sp)+,%d0
	rts

	.globl	kmemset
kmemset:
	move.l	%d2,-(%sp)
	movea.l	8(%sp),%a0		| dst
	move.l	12(%sp),%d1		| c
	move.l	16(%sp),%d0		| n
	move.l	%a0,-(%sp)
	tst.l	%d0
	beq.s	kms_done

	andi.l	#0xFF,%d1
	move.l	%a0,%d2
	btst	#0,%d2
	beq.s	kms_even
	move.b	%d1,(%a0)+
	subq.l	#1,%d0
	beq.s	kms_done

kms_even:
	move.l	%d1,%d2
	lsl.l	#8,%d2
	or.l	%d2,%d1
	move.l	%d1,%d2
	swap	%d2
	or.l	%d2,%d1			| d1 = c repeated 4 times

	movem.l	%d3-%d7/%a2-%a4,-(%sp)
	move.l	%d1,%d2
	move.l	%d1,%d3
	move.l	%d1,%d4
	move.l	%d1,%d5
	move.l	%d1,%d6
	move.l	%d1,%d7
	movea.l	%d1,%a2
	movea.l	%d1,%a3

	move.l	%d0,%d1
	lsr.l	#5,%d1
	beq.s	kms_longs
kms_32:
	movem.l	%d2-%d7/%a2-%a3,(%a0)
	lea	32(%a0),%a0
	subq.l	#1,%d1
	bne.s	kms_32
	andi.l	#31,%d0

kms_longs:
	move.l	%d0,%d1
	lsr.l	#2,%d1
	beq.s	kms_tail
kms_4:
	move.l	%d2,(%a0)+
	subq.l	#1,%d1
	bne.s	kms_4
	andi.l	#3,%d0

kms_tail:
	movem.l	(%sp)+,%d3-%d7/%a2-%a4
	tst.l	%d0
	beq.s	kms_done
	move.l	16(%sp),%d1		| reload c; d1 was used as a counter
	andi.l	#0xFF,%d1
	subq.l	#1,%d0
kms_1:
	move.b	%d1,(%a0)+
	subq.l	#1,%d0
	bcc.s	kms_1

kms_done:
	move.l	(%sp)+,%d0
	move.l	(%sp)+,%d2
	rts

	.globl	kmemmove
kmemmove:
	movea.l	4(%sp),%a0		| dst
	movea.l	8(%sp),%a1		| src
	move.l	12(%sp),%d0		| n
	cmpa.l	%a1,%a0
	beq.s	kmm_ret
	bcs	kmemcpy			| dst < src: forward copy
	move.l	%a2,-(%sp)
	movea.l	%a0,%a2
	adda.l	%d0,%a2
	cmpa.l	%a1,%a2
	bls.s	kmm_forward
	movea.l	(%sp)+,%a2
	bra.s	kmm_backward
kmm_forward:
	movea.l	(%sp)+,%a2
	bra	kmemcpy
kmm_backward:
	| dst > src and overlapping: copy backward
	adda.l	%d0,%a0
	adda.l	%d0,%a1
	move.l	4(%sp),%d1		| original dst
	move.l	%d1,-(%sp)
	tst.l	%d0
	beq.s	kmm_back_done
	subq.l	#1,%d0
kmm_back:
	move.b	-(%a1),-(%a0)
	subq.l	#1,%d0
	bcc.s	kmm_back
kmm_back_done:
	move.l	(%sp)+,%d0
	rts
kmm_ret:
	move.l	%a0,%d0
	rts

| int rt_scan_span_asm(const char *text, int len, const uint8_t *wtab,
|                      rt_scan_state_t *st)
| Fast 68000/68020 word-wrap scanner for rt_layout().
| st offsets: 0=line_w, 4=avail, 8=prior_chars, 12=brk_off, 16=status
	.globl	rt_scan_span_asm
rt_scan_span_asm:
	movem.l	%d2-%d6/%a2-%a3,-(%sp)	| 7 regs = 28 bytes
	movea.l	32(%sp),%a0		| text
	move.l	36(%sp),%d4		| len
	movea.l	40(%sp),%a1		| wtab
	movea.l	44(%sp),%a2		| st

	moveq	#-1,%d5
	move.l	%d5,12(%a2)		| st->brk_off = -1
	clr.l	16(%a2)			| st->status = 0 (end of span)
	tst.l	%d4
	ble	rts_zero

	movea.l	%a0,%a3			| text_start
	move.l	0(%a2),%d2		| line_w
	move.l	4(%a2),%d3		| avail
	move.l	8(%a2),%d6		| prior_chars
	moveq	#0,%d5			| brk_ptr = NULL
	moveq	#0,%d0			| upper 24 bits stay 0
	moveq	#0,%d1			| upper 24 bits stay 0
	subq.l	#1,%d4			| dbra count = len - 1

rts_loop:
	move.b	(%a0)+,%d0		| ch = *text++ (0..255)
	cmpi.b	#45,%d0			| unsigned > '-' (45): letters/digits/high chars
	bhi.s	rts_width

	cmpi.b	#10,%d0			| '\n'?
	beq	rts_nl

	move.b	(%a1,%d0.w),%d1		| cw = wtab[ch]
	add.l	%d1,%d2			| line_w += cw
	cmp.l	%d3,%d2			| line_w > avail?
	bgt.s	rts_ovf_chk

	cmpi.b	#32,%d0			| ' '?
	beq.s	rts_brk
	cmpi.b	#45,%d0			| '-'?
	beq.s	rts_brk
	cmpi.b	#9,%d0			| '\t'?
	beq.s	rts_brk
	dbra	%d4,rts_loop
	bra.s	rts_end

rts_brk:
	move.l	%a0,%d5			| brk_ptr = right after break char
	dbra	%d4,rts_loop
	bra.s	rts_end

rts_width:
	move.b	(%a1,%d0.w),%d1		| cw = wtab[ch]
	add.l	%d1,%d2			| line_w += cw
	cmp.l	%d3,%d2			| line_w > avail?
	bgt.s	rts_ovf_chk
	dbra	%d4,rts_loop

rts_end:
	move.l	%d2,0(%a2)		| st->line_w = line_w
	tst.l	%d5
	beq.s	rts_ret
	sub.l	%a3,%d5			| brk_off = brk_ptr - text_start
	move.l	%d5,12(%a2)
rts_ret:
	move.l	%a0,%d0
	sub.l	%a3,%d0			| consumed = a0 - text_start
	movem.l	(%sp)+,%d2-%d6/%a2-%a3
	rts

rts_ovf_chk:
	| Allow at least 1 char on an empty line (prior_chars == 0 && a0 - 1 == a3)
	tst.l	%d6
	bne.s	rts_ovf
	lea	-1(%a0),%a0
	cmpa.l	%a3,%a0
	bne.s	rts_ovf_backed
	addq.l	#1,%a0
	cmpi.b	#32,%d0
	beq.s	rts_brk
	cmpi.b	#45,%d0
	beq.s	rts_brk
	cmpi.b	#9,%d0
	beq.s	rts_brk
	dbra	%d4,rts_loop
	bra.s	rts_end

rts_ovf:
	subq.l	#1,%a0			| step back before overflowing char
rts_ovf_backed:
	sub.l	%d1,%d2			| restore line_w before overflowing char
	moveq	#2,%d0
	move.l	%d0,16(%a2)		| st->status = 2 (overflow)
	bra.s	rts_end

rts_nl:
	moveq	#1,%d0
	move.l	%d0,16(%a2)		| st->status = 1 (newline)
	bra.s	rts_end

rts_zero:
	moveq	#0,%d0
	movem.l	(%sp)+,%d2-%d6/%a2-%a3
	rts
