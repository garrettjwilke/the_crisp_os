| the crisp API — hand-tuned 68000 ASM memory routines (shared by all apps)
|
| - memcpy(dst, src, n): longword-aligned fast path + byte fallback
| - memset(dst, c, n):   longword-aligned fast path + byte fallback

	.text
	.globl	memcpy
memcpy:
	movea.l	4(%sp),%a0		| dst
	movea.l	8(%sp),%a1		| src
	move.l	12(%sp),%d0		| n
	move.l	%a0,-(%sp)		| save return value
	tst.l	%d0
	beq.s	mc_done

	| Check if both pointers are even (68000 requires even addr for longword ops)
	move.l	%a0,%d1
	andi.w	#1,%d1
	bne.s	mc_byte_chk
	move.l	%a1,%d1
	andi.w	#1,%d1
	bne.s	mc_byte_chk

	| Longword copy loop (16 bytes per iteration when >= 16)
	move.l	%d0,%d1
	lsr.l	#4,%d1
	beq.s	mc_long_chk
	subq.l	#1,%d1
mc_16:
	move.l	(%a1)+,(%a0)+
	move.l	(%a1)+,(%a0)+
	move.l	(%a1)+,(%a0)+
	move.l	(%a1)+,(%a0)+
	dbra	%d1,mc_16
	andi.l	#15,%d0

mc_long_chk:
	move.l	%d0,%d1
	lsr.l	#2,%d1
	beq.s	mc_byte_chk
	subq.w	#1,%d1
mc_4:
	move.l	(%a1)+,(%a0)+
	dbra	%d1,mc_4
	andi.l	#3,%d0

mc_byte_chk:
	tst.l	%d0
	beq.s	mc_done
	subq.l	#1,%d0
mc_1:
	move.b	(%a1)+,(%a0)+
	dbra	%d0,mc_1

mc_done:
	move.l	(%sp)+,%d0		| return dst
	rts

	.globl	memset
memset:
	move.l	%d2,-(%sp)		| save callee-saved d2
	movea.l	8(%sp),%a0		| dst
	move.l	12(%sp),%d1		| c
	move.l	16(%sp),%d0		| n
	move.l	%a0,-(%sp)		| save return value
	tst.l	%d0
	beq.s	ms_done

	| Align odd dst by 1 byte
	move.l	%a0,%d2
	andi.w	#1,%d2
	beq.s	ms_even
	move.b	%d1,(%a0)+
	subq.l	#1,%d0
	beq.s	ms_done

ms_even:
	| Broadcast byte in d1 to all 4 bytes of d1
	andi.w	#0xFF,%d1
	move.w	%d1,%d2
	lsl.w	#8,%d2
	or.w	%d2,%d1
	move.w	%d1,%d2
	swap	%d1
	move.w	%d2,%d1

	move.l	%d0,%d2
	lsr.l	#4,%d2
	beq.s	ms_long_chk
	subq.l	#1,%d2
ms_16:
	move.l	%d1,(%a0)+
	move.l	%d1,(%a0)+
	move.l	%d1,(%a0)+
	move.l	%d1,(%a0)+
	dbra	%d2,ms_16
	andi.l	#15,%d0

ms_long_chk:
	move.l	%d0,%d2
	lsr.l	#2,%d2
	beq.s	ms_byte_chk
	subq.w	#1,%d2
ms_4:
	move.l	%d1,(%a0)+
	dbra	%d2,ms_4
	andi.l	#3,%d0

ms_byte_chk:
	tst.l	%d0
	beq.s	ms_done
	subq.l	#1,%d0
ms_1:
	move.b	%d1,(%a0)+
	dbra	%d0,ms_1

ms_done:
	move.l	(%sp)+,%d0		| return dst
	move.l	(%sp)+,%d2		| restore d2
	rts
