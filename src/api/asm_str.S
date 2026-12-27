| the crisp API — hand-tuned 68000/68020 ASM string & mem search routines
|
| - strlen, strcmp, strncmp, strcpy, strchr, memcmp, memchr

	.text
	.globl	strlen
strlen:
	movea.l	4(%sp),%a0		| s
	movea.l	%a0,%a1
1:	tst.b	(%a0)+
	bne.s	1b
	subq.l	#1,%a0
	move.l	%a0,%d0
	sub.l	%a1,%d0
	rts

	.globl	strcmp
strcmp:
	movea.l	4(%sp),%a0		| a
	movea.l	8(%sp),%a1		| b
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

	.globl	strncmp
strncmp:
	movea.l	4(%sp),%a0		| a
	movea.l	8(%sp),%a1		| b
	move.l	12(%sp),%d1		| n
	tst.l	%d1
	beq.s	snc_eq
snc_lp:
	move.b	(%a0)+,%d0
	beq.s	snc_end
	cmp.b	(%a1)+,%d0
	bne.s	snc_diff
	subq.l	#1,%d1
	bne.s	snc_lp
snc_eq:
	moveq	#0,%d0
	rts
snc_diff:
	subq.l	#1,%a1
snc_end:
	moveq	#0,%d1
	move.b	(%a1),%d1
	andi.l	#0xFF,%d0
	sub.l	%d1,%d0
	rts

	.globl	strcpy
strcpy:
	movea.l	4(%sp),%a0		| dst
	movea.l	8(%sp),%a1		| src
	move.l	%a0,%d0
1:	move.b	(%a1)+,(%a0)+
	bne.s	1b
	rts

	.globl	strchr
strchr:
	movea.l	4(%sp),%a0		| s
	move.l	8(%sp),%d1		| c
sc_lp:
	move.b	(%a0)+,%d0
	cmp.b	%d1,%d0
	beq.s	sc_hit
	tst.b	%d0
	bne.s	sc_lp
	moveq	#0,%d0
	rts
sc_hit:
	subq.l	#1,%a0
	move.l	%a0,%d0
	rts

	.globl	memcmp
memcmp:
	movea.l	4(%sp),%a0		| a
	movea.l	8(%sp),%a1		| b
	move.l	12(%sp),%d0		| n
	tst.l	%d0
	beq.s	mcmp_eq
	cmpi.l	#8,%d0
	bcs.s	mcmp_bytes

#ifndef __mc68020__
	move.l	%a0,%d1
	move.l	%a1,%d0
	eor.l	%d0,%d1
	move.l	12(%sp),%d0
	btst	#0,%d1
	bne.s	mcmp_bytes
#endif

	move.l	%a0,%d1
	btst	#0,%d1
	beq.s	mcmp_even
	cmpm.b	(%a1)+,(%a0)+
	bne.s	mcmp_diff1
	subq.l	#1,%d0

mcmp_even:
	move.l	%d0,%d1
	lsr.l	#2,%d1
	beq.s	mcmp_tail
mcmp_4:
	cmpm.l	(%a1)+,(%a0)+
	bne.s	mcmp_diff4
	subq.l	#1,%d1
	bne.s	mcmp_4
	andi.l	#3,%d0
mcmp_tail:
	tst.l	%d0
	beq.s	mcmp_eq
mcmp_bytes:
	cmpm.b	(%a1)+,(%a0)+
	bne.s	mcmp_diff1
	subq.l	#1,%d0
	bne.s	mcmp_bytes
mcmp_eq:
	moveq	#0,%d0
	rts
mcmp_diff4:
	subq.l	#4,%a0
	subq.l	#4,%a1
	moveq	#4,%d0
	bra.s	mcmp_bytes
mcmp_diff1:
	moveq	#0,%d0
	moveq	#0,%d1
	move.b	-(%a0),%d0
	move.b	-(%a1),%d1
	sub.l	%d1,%d0
	rts

	.globl	memchr
memchr:
	movea.l	4(%sp),%a0		| s
	move.l	8(%sp),%d1		| c
	move.l	12(%sp),%d0		| n
	tst.l	%d0
	beq.s	mchr_none
	subq.l	#1,%d0
mchr_lp:
	cmp.b	(%a0)+,%d1
	dbeq	%d0,mchr_lp
	beq.s	mchr_hit
	swap	%d0
	subq.w	#1,%d0
	bcs.s	mchr_none
	swap	%d0
	bra.s	mchr_lp
mchr_hit:
	subq.l	#1,%a0
	move.l	%a0,%d0
	rts
mchr_none:
	moveq	#0,%d0
	rts
