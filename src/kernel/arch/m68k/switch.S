| the crisp kernel — 68000 cooperative/preemptive context switch
|
| void ctx_switch(uint32_t **old_sp, uint32_t *new_sp)
|
| Saves callee-saved registers (d2-d7, a2-a6) on the current task's stack,
| saves SP into *old_sp, loads new_sp into SP, restores registers, and returns
| into the resumed task.

	.text
	.globl	ctx_switch
ctx_switch:
	movea.l	4(%sp),%a0		| old_sp
	movea.l	8(%sp),%a1		| new_sp
	movem.l	%d2-%d7/%a2-%a6,-(%sp)	| push 11 callee-saved regs (44 bytes)
	move.l	%sp,(%a0)		| *old_sp = SP
	movea.l	%a1,%sp			| SP = new_sp
	movem.l	(%sp)+,%d2-%d7/%a2-%a6	| pop 11 callee-saved regs
	rts
