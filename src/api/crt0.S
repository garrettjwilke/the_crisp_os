| the crisp OS — userland C runtime startup & TRAP #0 syscall stubs

	.section .text.entry, "ax"
	.globl	_start
_start:
	| Stack on entry from proc_trampoline: [ret][argc][argv]
	move.l	8(%sp),-(%sp)		| argv
	move.l	8(%sp),-(%sp)		| argc
	jsr	main
	addq.l	#8,%sp
	| Exit via libc exit() so buffered stdout is flushed
	move.l	%d0,-(%sp)
	jsr	exit
	addq.l	#4,%sp
	rts

	.text
	.globl	sys_call0
sys_call0:
	move.l	4(%sp),%d0
	trap	#0
	rts

	.globl	sys_call1
sys_call1:
	move.l	4(%sp),%d0
	move.l	8(%sp),%d1
	trap	#0
	rts

	.globl	sys_call2
sys_call2:
	move.l	%d2,-(%sp)
	move.l	8(%sp),%d0
	move.l	12(%sp),%d1
	move.l	16(%sp),%d2
	trap	#0
	move.l	(%sp)+,%d2
	rts

	.globl	sys_call3
sys_call3:
	movem.l	%d2-%d3,-(%sp)
	move.l	12(%sp),%d0
	move.l	16(%sp),%d1
	move.l	20(%sp),%d2
	move.l	24(%sp),%d3
	trap	#0
	movem.l	(%sp)+,%d2-%d3
	rts

	.globl	sys_call4
sys_call4:
	movem.l	%d2-%d4,-(%sp)
	move.l	16(%sp),%d0
	move.l	20(%sp),%d1
	move.l	24(%sp),%d2
	move.l	28(%sp),%d3
	move.l	32(%sp),%d4
	trap	#0
	movem.l	(%sp)+,%d2-%d4
	rts

	| TRAP #1: the crisp shared GUI/GFX API (same register convention as TRAP #0)
	.globl	api_raw_call0
api_raw_call0:
	move.l	4(%sp),%d0
	trap	#1
	rts

	.globl	api_raw_call1
api_raw_call1:
	move.l	4(%sp),%d0
	move.l	8(%sp),%d1
	trap	#1
	rts

	.globl	api_raw_call2
api_raw_call2:
	move.l	%d2,-(%sp)
	move.l	8(%sp),%d0
	move.l	12(%sp),%d1
	move.l	16(%sp),%d2
	trap	#1
	move.l	(%sp)+,%d2
	rts

	.globl	api_raw_call3
api_raw_call3:
	movem.l	%d2-%d3,-(%sp)
	move.l	12(%sp),%d0
	move.l	16(%sp),%d1
	move.l	20(%sp),%d2
	move.l	24(%sp),%d3
	trap	#1
	movem.l	(%sp)+,%d2-%d3
	rts

	.globl	api_raw_call4
api_raw_call4:
	movem.l	%d2-%d4,-(%sp)
	move.l	16(%sp),%d0
	move.l	20(%sp),%d1
	move.l	24(%sp),%d2
	move.l	28(%sp),%d3
	move.l	32(%sp),%d4
	trap	#1
	movem.l	(%sp)+,%d2-%d4
	rts
