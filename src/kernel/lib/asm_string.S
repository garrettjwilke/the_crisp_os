| the crisp kernel — 68000/68020 memory & string routines
|
| Screen save/restore, SCSI blocks, and process loads all go through these.
| - Fast small-copy/fill paths avoid movem.l register spills for n < 32.
| - #ifdef __mc68020__ uses unaligned 32-bit move.l/movem.l/cmpm.l directly.
| - movem.l moves 32 bytes per loop for large copies/fills.

	.text

	.globl	kmemcpy
kmemcpy:
	movea.l	4(%sp),%a0		| dst
	movea.l	8(%sp),%a1		| src
	move.l	12(%sp),%d0		| n
	move.l	%a0,-(%sp)		| return dst
	tst.l	%d0
	beq	kmc_done
	cmpi.l	#8,%d0
	bcs	kmc_bytes		| tiny copy: skip alignment & movem.l

#ifndef __mc68020__
	move.l	%a0,%d1
	move.l	%a1,%d0
	eor.l	%d0,%d1
	move.l	16(%sp),%d0		| reload n; stack has saved dst
	btst	#0,%d1
	bne	kmc_bytes		| 68000 mixed alignment: byte copy
#endif

#ifdef __mc68020__
	move.l	%a0,%d1
	andi.l	#3,%d1
	beq.s	kmc_even
	neg.l	%d1
	addq.l	#4,%d1			| 1..3 bytes to reach 4-byte SRAM boundary
	sub.l	%d1,%d0
	subq.w	#1,%d1
kmc_align4:
	move.b	(%a1)+,(%a0)+
	dbra	%d1,kmc_align4
#else
	btst	#0,3(%sp)		| dst odd? (low byte of big-endian dst)
	beq.s	kmc_even
	move.b	(%a1)+,(%a0)+
	subq.l	#1,%d0
#endif

kmc_even:
	cmpi.l	#32,%d0
	bcs.s	kmc_longs		| < 32 bytes: skip 8-reg movem.l save!

	movem.l	%d2-%d7/%a2-%a3,-(%sp)
	move.l	%d0,%d1
	lsr.l	#5,%d1			| 32-byte chunks
#ifdef __mc68020__
	.balignw	4, 0x4E71
#endif
kmc_32:
	movem.l	(%a1)+,%d2-%d7/%a2-%a3
	movem.l	%d2-%d7/%a2-%a3,(%a0)
	lea	32(%a0),%a0
	subq.l	#1,%d1
	bne.s	kmc_32
	movem.l	(%sp)+,%d2-%d7/%a2-%a3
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
	movea.l	4(%sp),%a0		| dst
	move.l	8(%sp),%d1		| c
	move.l	12(%sp),%d0		| n
	move.l	%a0,-(%sp)		| return dst
	tst.l	%d0
	beq	kms_done
	cmpi.l	#8,%d0
	bcs	kms_bytes		| tiny fill: skip d2/movem.l

	move.l	%d2,-(%sp)
	andi.l	#0xFF,%d1
	move.l	%a0,%d2
#ifdef __mc68020__
	andi.l	#3,%d2
	beq.s	kms_even
	neg.l	%d2
	addq.l	#4,%d2
	sub.l	%d2,%d0
	subq.w	#1,%d2
kms_align4:
	move.b	%d1,(%a0)+
	dbra	%d2,kms_align4
#else
	btst	#0,%d2
	beq.s	kms_even
	move.b	%d1,(%a0)+
	subq.l	#1,%d0
#endif

kms_even:
	move.l	%d1,%d2
	lsl.l	#8,%d2
	or.l	%d2,%d1
	move.l	%d1,%d2
	swap	%d2
	or.l	%d2,%d1			| d1 = c repeated 4 times
	move.l	%d1,%d2

	cmpi.l	#32,%d0
	bcs.s	kms_longs		| < 32 bytes: skip 7-reg movem.l save!

	movem.l	%d3-%d7/%a2-%a3,-(%sp)
	move.l	%d1,%d3
	move.l	%d1,%d4
	move.l	%d1,%d5
	move.l	%d1,%d6
	move.l	%d1,%d7
	movea.l	%d1,%a2
	movea.l	%d1,%a3

	move.l	%d0,%d1
	lsr.l	#5,%d1
#ifdef __mc68020__
	.balignw	4, 0x4E71
#endif
kms_32:
	movem.l	%d2-%d7/%a2-%a3,(%a0)
	lea	32(%a0),%a0
	subq.l	#1,%d1
	bne.s	kms_32
	movem.l	(%sp)+,%d3-%d7/%a2-%a3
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
	move.l	%d2,%d1			| low byte of d2 is c
	move.l	(%sp)+,%d2
	tst.l	%d0
	beq.s	kms_done
kms_bytes:
	subq.l	#1,%d0
kms_1:
	move.b	%d1,(%a0)+
	subq.l	#1,%d0
	bcc.s	kms_1

kms_done:
	move.l	(%sp)+,%d0
	rts

	.globl	kmemmove
kmemmove:
	movea.l	4(%sp),%a0		| dst
	movea.l	8(%sp),%a1		| src
	move.l	12(%sp),%d0		| n
	cmpa.l	%a1,%a0
	beq.s	kmm_ret
	bcs	kmemcpy			| dst < src: forward copy
	move.l	%a0,%d1
	sub.l	%a1,%d1			| d1 = dst - src (> 0)
	cmp.l	%d0,%d1
	bcc	kmemcpy			| dst - src >= n: no overlap, forward copy

	| dst > src and overlapping: copy backward
	move.l	%a0,-(%sp)		| return dst
	adda.l	%d0,%a0
	adda.l	%d0,%a1
	tst.l	%d0
	beq.s	kmm_back_done
	cmpi.l	#8,%d0
	bcs.s	kmm_back_bytes

#ifndef __mc68020__
	move.l	%a0,%d1
	move.l	%a1,%d0
	eor.l	%d0,%d1
	move.l	16(%sp),%d0		| reload n
	btst	#0,%d1
	bne.s	kmm_back_bytes
#endif

#ifdef __mc68020__
	move.l	%a0,%d1
	andi.l	#3,%d1
	beq.s	kmm_back_even
	sub.l	%d1,%d0
	subq.w	#1,%d1
kmm_back_align4:
	move.b	-(%a1),-(%a0)
	dbra	%d1,kmm_back_align4
#else
	move.l	%a0,%d1
	btst	#0,%d1
	beq.s	kmm_back_even
	move.b	-(%a1),-(%a0)
	subq.l	#1,%d0
#endif

kmm_back_even:
	move.l	%d0,%d1
	lsr.l	#2,%d1
	beq.s	kmm_back_tail
#ifdef __mc68020__
	.balignw	4, 0x4E71
#endif
kmm_back_4:
	move.l	-(%a1),-(%a0)
	subq.l	#1,%d1
	bne.s	kmm_back_4
	andi.l	#3,%d0
kmm_back_tail:
	tst.l	%d0
	beq.s	kmm_back_done
kmm_back_bytes:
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

	.globl	kmemcmp
kmemcmp:
	movea.l	4(%sp),%a0		| a
	movea.l	8(%sp),%a1		| b
	move.l	12(%sp),%d0		| n
	tst.l	%d0
	beq.s	kmcmp_eq
	cmpi.l	#8,%d0
	bcs.s	kmcmp_bytes

#ifndef __mc68020__
	move.l	%a0,%d1
	move.l	%a1,%d0
	eor.l	%d0,%d1
	move.l	12(%sp),%d0
	btst	#0,%d1
	bne.s	kmcmp_bytes
#endif

	move.l	%a0,%d1
	btst	#0,%d1
	beq.s	kmcmp_even
	cmpm.b	(%a1)+,(%a0)+
	bne.s	kmcmp_diff1
	subq.l	#1,%d0

kmcmp_even:
	move.l	%d0,%d1
	lsr.l	#2,%d1
	beq.s	kmcmp_tail
kmcmp_4:
	cmpm.l	(%a1)+,(%a0)+
	bne.s	kmcmp_diff4
	subq.l	#1,%d1
	bne.s	kmcmp_4
	andi.l	#3,%d0
kmcmp_tail:
	tst.l	%d0
	beq.s	kmcmp_eq
kmcmp_bytes:
	cmpm.b	(%a1)+,(%a0)+
	bne.s	kmcmp_diff1
	subq.l	#1,%d0
	bne.s	kmcmp_bytes
kmcmp_eq:
	moveq	#0,%d0
	rts
kmcmp_diff4:
	subq.l	#4,%a0
	subq.l	#4,%a1
	moveq	#4,%d0
	bra.s	kmcmp_bytes
kmcmp_diff1:
	moveq	#0,%d0
	moveq	#0,%d1
	move.b	-(%a0),%d0
	move.b	-(%a1),%d1
	sub.l	%d1,%d0
	rts

	.globl	kstrlen
kstrlen:
	movea.l	4(%sp),%a0
	movea.l	%a0,%a1
1:	tst.b	(%a0)+
	bne.s	1b
	subq.l	#1,%a0
	move.l	%a0,%d0
	sub.l	%a1,%d0
	rts

	.globl	kstrcmp
kstrcmp:
	movea.l	4(%sp),%a0
	movea.l	8(%sp),%a1
1:	move.b	(%a0)+,%d0
	beq.s	2f
	cmp.b	(%a1)+,%d0
	beq.s	1b
	subq.l	#1,%a1
2:	moveq	#0,%d1
	move.b	(%a1),%d1
	andi.l	#0xFF,%d0
	sub.l	%d1,%d0
	rts

	.globl	kstrncmp
kstrncmp:
	movea.l	4(%sp),%a0		| a
	movea.l	8(%sp),%a1		| b
	move.l	12(%sp),%d1		| n
	tst.l	%d1
	beq.s	knc_eq
knc_lp:
	move.b	(%a0)+,%d0
	beq.s	knc_end
	cmp.b	(%a1)+,%d0
	bne.s	knc_diff
	subq.l	#1,%d1
	bne.s	knc_lp
knc_eq:
	moveq	#0,%d0
	rts
knc_diff:
	subq.l	#1,%a1
knc_end:
	moveq	#0,%d1
	move.b	(%a1),%d1
	andi.l	#0xFF,%d0
	sub.l	%d1,%d0
	rts

	.globl	kstrcpy
kstrcpy:
	movea.l	4(%sp),%a0		| dst
	movea.l	8(%sp),%a1		| src
	move.l	%a0,%d0
1:	move.b	(%a1)+,(%a0)+
	bne.s	1b
	rts

	.globl	kstrchr
kstrchr:
	movea.l	4(%sp),%a0		| s
	move.l	8(%sp),%d1		| c
ksc_lp:
	move.b	(%a0)+,%d0
	cmp.b	%d1,%d0
	beq.s	ksc_hit
	tst.b	%d0
	bne.s	ksc_lp
	moveq	#0,%d0
	rts
ksc_hit:
	subq.l	#1,%a0
	move.l	%a0,%d0
	rts

| int crisp_u32_to_dec_asm(uint32_t u, char *buf_rev)
| Writes reversed ASCII decimal digits into buf_rev, returns digit count.
	.globl	crisp_u32_to_dec_asm
crisp_u32_to_dec_asm:
	move.l	4(%sp),%d0		| u
	movea.l	8(%sp),%a0		| buf_rev
	movea.l	%a0,%a1
	tst.l	%d0
	bne.s	ku2d_nz
	move.b	#'0',(%a0)+
	moveq	#1,%d0
	rts
ku2d_nz:
#ifdef __mc68020__
ku2d_020:
	divul.l	#10,%d1:%d0		| d0 = q, d1 = rem
	addi.b	#'0',%d1
	move.b	%d1,(%a0)+
	tst.l	%d0
	bne.s	ku2d_020
	move.l	%a0,%d0
	sub.l	%a1,%d0
	rts
#else
	cmpi.l	#655360,%d0
	bcs.s	ku2d_small
	move.l	%d2,-(%sp)
ku2d_big:
	move.l	%d0,%d1
	clr.w	%d1
	swap	%d1			| d1 = hi16
	divu.w	#10,%d1			| d1.w = q_hi, d1.hi = rem_hi
	move.w	%d1,%d2
	move.w	%d0,%d1			| d1 = (rem_hi << 16) | lo16
	divu.w	#10,%d1			| d1.w = q_lo, d1.hi = rem
	swap	%d2
	move.w	%d1,%d2			| d2 = u / 10
	move.l	%d2,%d0
	swap	%d1
	addi.b	#'0',%d1
	move.b	%d1,(%a0)+
	cmpi.l	#655360,%d0
	bcc.s	ku2d_big
	move.l	(%sp)+,%d2
	tst.l	%d0
	beq.s	ku2d_done
ku2d_small:
	divu.w	#10,%d0			| d0.w = q, d0.hi = rem
	swap	%d0
	addi.b	#'0',%d0
	move.b	%d0,(%a0)+
	clr.w	%d0
	swap	%d0
	bne.s	ku2d_small
ku2d_done:
	move.l	%a0,%d0
	sub.l	%a1,%d0
	rts
#endif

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
