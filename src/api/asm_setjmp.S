| the crisp OS — MC68000 setjmp / longjmp

	.text
	.globl	setjmp
setjmp:
	movea.l	4(%sp),%a0		| env pointer
	move.l	(%sp),(%a0)+		| save return PC
	movem.l	%d2-%d7/%a2-%a7,(%a0)	| save callee-saved regs + %sp
	moveq	#0,%d0
	rts

	.globl	longjmp
longjmp:
	movea.l	4(%sp),%a0		| env pointer
	move.l	8(%sp),%d0		| val
	bne.s	1f
	moveq	#1,%d0			| longjmp(env, 0) returns 1
1:
	movea.l	(%a0)+,%a1		| saved return PC
	movem.l	(%a0),%d2-%d7/%a2-%a7	| restore callee-saved regs + %sp
	addq.l	#4,%sp			| pop saved return PC slot
	jmp	(%a1)			| return to setjmp caller
