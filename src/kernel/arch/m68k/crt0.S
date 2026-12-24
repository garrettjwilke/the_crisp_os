| the crisp kernel — 68k entry point (linked at 0x00001000)

	.section .text.entry, "ax"
	.globl	_start
_start:
	| Ensure supervisor mode, all interrupts masked
	move.w	#0x2700,%sr

	| Set up kernel supervisor stack
	lea	_stack_top,%sp

	| Zero .bss
	lea	_bss_start,%a0
	lea	_bss_end,%a1
	bra.s	bss_chk
bss_clr:
	clr.l	(%a0)+
bss_chk:
	cmpa.l	%a1,%a0
	blo.s	bss_clr

	| Install the crisp exception & interrupt vector table at 0x0000
	jsr	vectors_init

	| Enter C kernel main
	jsr	kmain

	| Should never return
halt_loop:
	stop	#0x2700
	bra.s	halt_loop
