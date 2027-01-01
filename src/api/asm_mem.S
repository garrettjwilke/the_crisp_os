| the crisp API — hand-tuned 68000/68020 ASM memory routines (shared by all apps)
|
| memcpy / memset / memmove:
| - Fast small-copy/fill paths avoid movem.l register spills for n < 32.
| - #ifdef __mc68020__ uses unaligned 32-bit move.l/movem.l directly.
| - movem.l moves 32 bytes per loop for large copies/fills.

	.text
	.globl	memcpy
memcpy:
	movea.l	4(%sp),%a0		| dst
	movea.l	8(%sp),%a1		| src
	move.l	12(%sp),%d0		| n
	move.l	%a0,-(%sp)		| return dst
	tst.l	%d0
	beq	mc_done
	cmpi.l	#8,%d0
	bcs	mc_bytes		| tiny copy: skip alignment & movem.l

#ifndef __mc68020__
	move.l	%a0,%d1
	move.l	%a1,%d0
	eor.l	%d0,%d1
	move.l	16(%sp),%d0		| reload n
	btst	#0,%d1
	bne	mc_bytes		| 68000 mixed alignment: byte copy
#endif

#ifdef __mc68020__
	move.l	%a0,%d1
	andi.l	#3,%d1
	beq.s	mc_even
	neg.l	%d1
	addq.l	#4,%d1			| 1..3 bytes to reach 4-byte SRAM boundary
	sub.l	%d1,%d0
	subq.w	#1,%d1
mc_align4:
	move.b	(%a1)+,(%a0)+
	dbra	%d1,mc_align4
#else
	btst	#0,3(%sp)
	beq.s	mc_even
	move.b	(%a1)+,(%a0)+
	subq.l	#1,%d0
#endif

mc_even:
	cmpi.l	#32,%d0
	bcs.s	mc_longs		| < 32 bytes: skip 8-reg movem.l save!

	movem.l	%d2-%d7/%a2-%a3,-(%sp)
	move.l	%d0,%d1
	lsr.l	#5,%d1
#ifdef __mc68020__
	.balignw	4, 0x4E71
#endif
mc_32:
	movem.l	(%a1)+,%d2-%d7/%a2-%a3
	movem.l	%d2-%d7/%a2-%a3,(%a0)
	lea	32(%a0),%a0
	subq.l	#1,%d1
	bne.s	mc_32
	movem.l	(%sp)+,%d2-%d7/%a2-%a3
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
	movea.l	4(%sp),%a0		| dst
	move.l	8(%sp),%d1		| c
	move.l	12(%sp),%d0		| n
	move.l	%a0,-(%sp)
	tst.l	%d0
	beq	ms_done
	cmpi.l	#8,%d0
	bcs	ms_bytes		| tiny fill: skip d2/movem.l

	move.l	%d2,-(%sp)
	andi.l	#0xFF,%d1
	move.l	%a0,%d2
#ifdef __mc68020__
	andi.l	#3,%d2
	beq.s	ms_even
	neg.l	%d2
	addq.l	#4,%d2
	sub.l	%d2,%d0
	subq.w	#1,%d2
ms_align4:
	move.b	%d1,(%a0)+
	dbra	%d2,ms_align4
#else
	btst	#0,%d2
	beq.s	ms_even
	move.b	%d1,(%a0)+
	subq.l	#1,%d0
#endif

ms_even:
	move.l	%d1,%d2
	lsl.l	#8,%d2
	or.l	%d2,%d1
	move.l	%d1,%d2
	swap	%d2
	or.l	%d2,%d1
	move.l	%d1,%d2

	cmpi.l	#32,%d0
	bcs.s	ms_longs		| < 32 bytes: skip 7-reg movem.l save!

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
ms_32:
	movem.l	%d2-%d7/%a2-%a3,(%a0)
	lea	32(%a0),%a0
	subq.l	#1,%d1
	bne.s	ms_32
	movem.l	(%sp)+,%d3-%d7/%a2-%a3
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
	move.l	%d2,%d1
	move.l	(%sp)+,%d2
	tst.l	%d0
	beq.s	ms_done
ms_bytes:
	subq.l	#1,%d0
ms_1:
	move.b	%d1,(%a0)+
	subq.l	#1,%d0
	bcc.s	ms_1

ms_done:
	move.l	(%sp)+,%d0
	rts

	.globl	memmove
memmove:
	movea.l	4(%sp),%a0		| dst
	movea.l	8(%sp),%a1		| src
	move.l	12(%sp),%d0		| n
	cmpa.l	%a1,%a0
	beq.s	mm_ret
	bcs	memcpy			| dst < src: forward copy
	move.l	%a0,%d1
	sub.l	%a1,%d1			| d1 = dst - src (> 0)
	cmp.l	%d0,%d1
	bcc	memcpy			| dst - src >= n: no overlap, forward copy

	| dst > src and overlapping: copy backward
	move.l	%a0,-(%sp)
	adda.l	%d0,%a0
	adda.l	%d0,%a1
	tst.l	%d0
	beq.s	mm_back_done
	cmpi.l	#8,%d0
	bcs.s	mm_back_bytes

#ifndef __mc68020__
	move.l	%a0,%d1
	move.l	%a1,%d0
	eor.l	%d0,%d1
	move.l	16(%sp),%d0
	btst	#0,%d1
	bne.s	mm_back_bytes
#endif

#ifdef __mc68020__
	move.l	%a0,%d1
	andi.l	#3,%d1
	beq.s	mm_back_even
	sub.l	%d1,%d0
	subq.w	#1,%d1
mm_back_align4:
	move.b	-(%a1),-(%a0)
	dbra	%d1,mm_back_align4
#else
	move.l	%a0,%d1
	btst	#0,%d1
	beq.s	mm_back_even
	move.b	-(%a1),-(%a0)
	subq.l	#1,%d0
#endif

mm_back_even:
	move.l	%d0,%d1
	lsr.l	#2,%d1
	beq.s	mm_back_tail
#ifdef __mc68020__
	.balignw	4, 0x4E71
#endif
mm_back_4:
	move.l	-(%a1),-(%a0)
	subq.l	#1,%d1
	bne.s	mm_back_4
	andi.l	#3,%d0
mm_back_tail:
	tst.l	%d0
	beq.s	mm_back_done
mm_back_bytes:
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
