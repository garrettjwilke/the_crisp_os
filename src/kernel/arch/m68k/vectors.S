| the crisp kernel — 68000 / 68020 exception, IRQ, syscall & preemptive switch vectors

	.text
	.globl	vectors_init
vectors_init:
	| Fill vectors 2..63 with default unexpected-exception handler
	lea	0x00000008,%a0
	lea	vec_unhandled,%a1
	moveq	#61,%d0
1:	move.l	%a1,(%a0)+
	dbra	%d0,1b

	| Specific fault handlers
	move.l	#vec_bus_err,0x0008	| Vector 2: Bus Error
	move.l	#vec_addr_err,0x000C	| Vector 3: Address Error
	move.l	#vec_illegal,0x0010	| Vector 4: Illegal Instruction
	move.l	#vec_divzero,0x0014	| Vector 5: Zero Divide
	move.l	#vec_priv,0x0020	| Vector 8: Privilege Violation
	move.l	#vec_linea,0x0028	| Vector 10: Line-A
	move.l	#vec_linef,0x002C	| Vector 11: Line-F

	| Mac Plus / SE / Classic autovectored IRQs
	move.l	#vec_irq_via,0x0064	| Level 1: VIA (60 Hz VBL + kbd/ADB)
	move.l	#vec_irq_scc,0x0068	| Level 2: SCC
	move.l	#vec_irq_both,0x006C	| Level 3: VIA + SCC
	move.l	#vec_irq_nmi,0x0070	| Level 4: Programmer's switch
	move.l	#vec_irq_nmi,0x0074	| Level 5
	move.l	#vec_irq_nmi,0x0078	| Level 6
	move.l	#vec_irq_nmi,0x007C	| Level 7

	| System call, GUI API & cooperative yield traps
	move.l	#vec_trap0,0x0080	| TRAP #0: the crisp Unix syscall ABI
	move.l	#vec_trap1,0x0084	| TRAP #1: the crisp shared GUI/GFX API
	move.l	#vec_trap2,0x0088	| TRAP #2: cooperative yield / resched
	rts

| ---- Level 1 VIA IRQ (preemptive 60 Hz scheduler) ----

vec_irq_via:
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	jsr	via_irq_handler
	move.l	%sp,-(%sp)
	jsr	proc_irq_tick_and_sched
	movea.l	%d0,%sp			| switch to returned task stack (may be same)
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
	rte

vec_irq_scc:
	movem.l	%d0-%d1/%a0-%a1,-(%sp)
	jsr	scc_irq_handler
	movem.l	(%sp)+,%d0-%d1/%a0-%a1
	rte

vec_irq_both:
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	jsr	via_irq_handler
	jsr	scc_irq_handler
	move.l	%sp,-(%sp)
	jsr	proc_irq_tick_and_sched
	movea.l	%d0,%sp
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
	rte

vec_irq_nmi:
	rte

| ---- TRAP #0: the crisp Unix syscall ABI ----
| Input:  d0 = syscall #, d1..d4 = args 1..4
| Output: d0 = return value

vec_trap0:
	movem.l	%d1-%d7/%a0-%a6,-(%sp)
	move.l	%d4,-(%sp)
	move.l	%d3,-(%sp)
	move.l	%d2,-(%sp)
	move.l	%d1,-(%sp)
	move.l	%d0,-(%sp)
	jsr	syscall_dispatch
	lea	20(%sp),%sp
	movem.l	(%sp)+,%d1-%d7/%a0-%a6
	rte

| ---- TRAP #1: the crisp shared GUI/GFX API ----
| Input:  d0 = function #, d1..d4 = args 1..4
| Output: d0 = return value

vec_trap1:
	movem.l	%d1-%d7/%a0-%a6,-(%sp)
	move.l	%d4,-(%sp)
	move.l	%d3,-(%sp)
	move.l	%d2,-(%sp)
	move.l	%d1,-(%sp)
	move.l	%d0,-(%sp)
	jsr	api_dispatch
	lea	20(%sp),%sp
	movem.l	(%sp)+,%d1-%d7/%a0-%a6
	rte

| ---- TRAP #2: unified yield / scheduler switch ----

vec_trap2:
	ori.w	#0x0700,%sr		| atomic context switch (rte restores SR)
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	move.l	%sp,-(%sp)
	jsr	proc_yield_sched
	movea.l	%d0,%sp
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
	rte

| ---- Exception panic handlers ----

vec_bus_err:
	move.l	#2,-(%sp)
	bra.s	exc_common
vec_addr_err:
	move.l	#3,-(%sp)
	bra.s	exc_common
vec_illegal:
	move.l	#4,-(%sp)
	bra.s	exc_common
vec_divzero:
	move.l	#5,-(%sp)
	bra.s	exc_common
vec_priv:
	move.l	#8,-(%sp)
	bra.s	exc_common
vec_linea:
	move.l	#10,-(%sp)
	bra.s	exc_common
vec_linef:
	move.l	#11,-(%sp)
	bra.s	exc_common
vec_unhandled:
	move.l	#0,-(%sp)

exc_common:
	move.l	%sp,%a0
	addq.l	#4,%a0
	move.l	%a0,-(%sp)
	jsr	exception_handler
	stop	#0x2700
	bra.s	.
