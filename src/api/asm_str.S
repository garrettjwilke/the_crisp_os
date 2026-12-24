| the crisp API — hand-tuned 68000 ASM string routines (shared by all apps)
|
| - strlen(s)
| - strcmp(a, b)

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
