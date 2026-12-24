| the crisp API — hand-tuned 68000 ASM memory routines (shared by all apps)
|
| memcpy / memset / memmove. movem.l moves 32 bytes per loop when both
| pointers are even.

	.text
	.globl	memcpy
memcpy:
	movea.l	4(%sp),%a0		| dst
	movea.l	8(%sp),%a1		| src
	move.l	12(%sp),%d0		| n
	move.l	%a0,-(%sp)		| return dst
	tst.l	%d0
	beq	mc_done

	move.l	%a0,%d1
	move.l	%a1,%d0
	eor.l	%d0,%d1
	move.l	16(%sp),%d0		| reload n
	btst	#0,%d1
	bne	mc_bytes		| mixed alignment: byte copy

	move.l	%a0,%d1
	btst	#0,%d1
	beq.s	mc_even
	move.b	(%a1)+,(%a0)+
	subq.l	#1,%d0
	beq	mc_done

mc_even:
	movem.l	%d2-%d7/%a2-%a3,-(%sp)
	move.l	%d0,%d1
	lsr.l	#5,%d1
	beq.s	mc_longs
mc_32:
	movem.l	(%a1)+,%d2-%d7/%a2-%a3
	movem.l	%d2-%d7/%a2-%a3,(%a0)
	lea	32(%a0),%a0
	subq.l	#1,%d1
	bne.s	mc_32
	andi.l	#31,%d0

mc_longs:
	move.l	%d0,%d1
	lsr.l	#2,%d1
	beq.s	mc_tail
mc_4:
	move.l	(%a1)+,(%a0)+
	subq.l	#1,%d1
	bne.s	mc_4
	andi.l	#3,%d0

mc_tail:
	movem.l	(%sp)+,%d2-%d7/%a2-%a3
	tst.l	%d0
	beq.s	mc_done
mc_bytes:
	subq.l	#1,%d0
mc_1:
	move.b	(%a1)+,(%a0)+
	subq.l	#1,%d0
	bcc.s	mc_1

mc_done:
	move.l	(%sp)+,%d0
	rts

	.globl	memset
memset:
	move.l	%d2,-(%sp)
	movea.l	8(%sp),%a0		| dst
	move.l	12(%sp),%d1		| c
	move.l	16(%sp),%d0		| n
	move.l	%a0,-(%sp)
	tst.l	%d0
	beq.s	ms_done

	andi.l	#0xFF,%d1
	move.l	%a0,%d2
	btst	#0,%d2
	beq.s	ms_even
	move.b	%d1,(%a0)+
	subq.l	#1,%d0
	beq.s	ms_done

ms_even:
	move.l	%d1,%d2
	lsl.l	#8,%d2
	or.l	%d2,%d1
	move.l	%d1,%d2
	swap	%d2
	or.l	%d2,%d1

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
	beq.s	ms_longs
ms_32:
	movem.l	%d2-%d7/%a2-%a3,(%a0)
	lea	32(%a0),%a0
	subq.l	#1,%d1
	bne.s	ms_32
	andi.l	#31,%d0

ms_longs:
	move.l	%d0,%d1
	lsr.l	#2,%d1
	beq.s	ms_tail
ms_4:
	move.l	%d2,(%a0)+
	subq.l	#1,%d1
	bne.s	ms_4
	andi.l	#3,%d0

ms_tail:
	movem.l	(%sp)+,%d3-%d7/%a2-%a4
	tst.l	%d0
	beq.s	ms_done
	move.l	16(%sp),%d1
	andi.l	#0xFF,%d1
	subq.l	#1,%d0
ms_1:
	move.b	%d1,(%a0)+
	subq.l	#1,%d0
	bcc.s	ms_1

ms_done:
	move.l	(%sp)+,%d0
	move.l	(%sp)+,%d2
	rts

	.globl	memmove
memmove:
	movea.l	4(%sp),%a0		| dst
	movea.l	8(%sp),%a1		| src
	move.l	12(%sp),%d0		| n
	cmpa.l	%a1,%a0
	beq.s	mm_ret
	bcs	memcpy			| dst < src: forward copy
	move.l	%a2,-(%sp)
	movea.l	%a0,%a2
	adda.l	%d0,%a2
	cmpa.l	%a1,%a2
	bls.s	mm_forward
	movea.l	(%sp)+,%a2
	bra.s	mm_backward
mm_forward:
	movea.l	(%sp)+,%a2
	bra	memcpy
mm_backward:
	adda.l	%d0,%a0
	adda.l	%d0,%a1
	move.l	4(%sp),%d1
	move.l	%d1,-(%sp)
	tst.l	%d0
	beq.s	mm_back_done
	subq.l	#1,%d0
mm_back:
	move.b	-(%a1),-(%a0)
	subq.l	#1,%d0
	bcc.s	mm_back
mm_back_done:
	move.l	(%sp)+,%d0
	rts
mm_ret:
	move.l	%a0,%d0
	rts
