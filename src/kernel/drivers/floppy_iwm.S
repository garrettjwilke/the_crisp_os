| the crisp kernel — IWM GCR byte capture
|
| A Sony 800K drive delivers one GCR byte about every 16 us. This loop
| polls the IWM data register and stores each ready byte. Callers must
| mask interrupts and put the IWM in data mode first.
|
| int floppy_iwm_capture(uint8_t *dst, int nbytes)
| Returns 0, or -1 if a byte did not arrive in time.

	.text
	.globl	floppy_iwm_capture

	.equ	Q6L, 0xDFF9FF
	.equ	IDLE_POLLS, 200
	| A formatted 800K track delivers bytes steadily. Cap total polls so a
	| blank or noisy disk cannot keep interrupts masked for seconds.
	.equ	POLL_BUDGET, 300000

floppy_iwm_capture:
	| d2/d3 are callee-saved. Callers keep the saved SR in d2 across this
	| routine; clobbering it made irq_restore() write a poll counter into SR
	| and drop the machine into user mode.
	movem.l	%d2-%d3,-(%sp)
	move.l	12(%sp),%a0		| dst
	move.l	16(%sp),%d1		| nbytes
	ble	.Lfail
	subq.l	#1,%d1
	lea	Q6L,%a1
	move.l	#POLL_BUDGET,%d3
.Lnext:
	move.w	#IDLE_POLLS,%d2
.Lpoll:
	subq.l	#1,%d3
	beq	.Lfail
	move.b	(%a1),%d0
	bmi.s	.Lgot
	dbra	%d2,.Lpoll
	bra	.Lfail
.Lgot:
	move.b	%d0,(%a0)+
	dbra	%d1,.Lnext
	| dbra counts a 16-bit value; nbytes fits because callers stay under 32K.
	moveq	#0,%d0
	movem.l	(%sp)+,%d2-%d3
	rts
.Lfail:
	moveq	#-1,%d0
	movem.l	(%sp)+,%d2-%d3
	rts
